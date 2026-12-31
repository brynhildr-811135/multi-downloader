#include <stdio.h>

#include "../headers/job.h"

static int stopping(job_t *j) {
    return atomic_load(&j->cancel) || atomic_load(&j->failed);
}

void job_fail(job_t *j, const char *msg) {
    int expected = 0;
    if (atomic_compare_exchange_strong(&j->failed, &expected, 1))
        snprintf(j->error, sizeof(j->error), "%s", msg);
}

static void fatal(job_t *j, const char *msg, int status) {
    char text[200];
    snprintf(text, sizeof(text), "%s (HTTP %d).", msg, status);
    job_fail(j, text);
}

static void fetch_once(worker_t *w) {
    job_t *j = w->job;
    const file_info_t *info = &j->info;
    part_t *p = w->part;
    long long len = p->end - p->start + 1;
    long long done = atomic_load(&p->done);
    int ranged = info->ranges_supported;

    if (!ranged && done > 0) {
        atomic_store(&p->done, 0);
        done = 0;
    }

    conn_t c;
    response_t r;
    if (http_get(&c, &info->url, ranged ? p->start + done : -1, p->end,
        info->validator, j->insecure, &r, NULL, 0) != 0)
        return;

    if (ranged) {
        if (r.status == 200) {
            fatal(j, "File changed on the server or Range was ignored", r.status);
            goto out;
        }
        if (r.status != 206 || r.range_start != p->start + done || r.chunked) {
            if (r.status >= 400 && r.status < 500 && r.status != 408 && r.status != 429)
                fatal(j, "Server refused the request", r.status);
            goto out;
        }
        if (r.range_total != info->size) {
            fatal(j, "File size changed on the server", r.status);
            goto out;
        }
    } else if (r.status != 200 || r.chunked || r.content_length != info->size) {
        goto out;
    }

    const char *data = r.buf + r.body_off;
    int n = r.body_len;
    char buf[BUF_SIZE];

    while (!stopping(j)) {
        if (n > len - done) n = (int)(len - done);
        if (n > 0) {
            if (plat_write_at(j->fd, data, n, p->start + done) != 0) {
                job_fail(j, "Write error (disk full?).");
                break;
            }
            done += n;
            atomic_store(&p->done, done);
        }
        if (done >= len) break;
        n = conn_read(&c, buf, sizeof(buf));
        if (n <= 0) break;
        data = buf;
    }
    out:
    conn_close(&c);
}

void *download_part(void *arg) {
    worker_t *w = arg;
    job_t *j = w->job;
    part_t *p = w->part;
    long long len = p->end - p->start + 1;
    long long best = atomic_load(&p->done);
    int failures = 0;

    while (!stopping(j) && atomic_load(&p->done) < len) {
        fetch_once(w);
        long long now = atomic_load(&p->done);
        if (now >= len || stopping(j)) break;

        if (now > best) { best = now; failures = 0; }
        else failures++;
        if (failures >= MAX_RETRIES) break;

        for (int i = 0; i < (5 << failures) && !stopping(j); i++)
            plat_sleep_ms(100);
    }

    w->ok = atomic_load(&p->done) == len;
    atomic_fetch_add(&j->workers_finished, 1);
    return NULL;
}
