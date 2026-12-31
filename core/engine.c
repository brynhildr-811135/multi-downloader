#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#include <openssl/evp.h>

#include "../headers/engine.h"
#include "../headers/job.h"
#include "../headers/state.h"

struct download {
    job_t job;
    pthread_t thread;
    pthread_mutex_t lock;
    dl_status_t status;
    char url[MAX_URL], output[4096], sha256[65];
    char part_path[4104], meta_path[4112];
    int threads, insecure;
};

int dl_global_init(void) {
    return (plat_init() != 0 || net_init() != 0) ? -1 : 0;
}

void dl_global_cleanup(void) { net_cleanup(); }

int dl_finished(const dl_status_t *s) {
    return s->state == DL_DONE || s->state == DL_STOPPED || s->state == DL_ERROR;
}

static void set_state(download_t *d, dl_state_t st, const char *msg) {
    pthread_mutex_lock(&d->lock);
    d->status.state = st;
    if (msg) snprintf(d->status.message, sizeof(d->status.message), "%s", msg);
    pthread_mutex_unlock(&d->lock);
}

static long long total_done(download_t *d, int n) {
    long long t = 0;
    for (int i = 0; i < n; i++) t += atomic_load(&d->job.parts[i].done);
    return t;
}

static void publish(download_t *d, int n, long long initial, double elapsed) {
    long long have = total_done(d, n);
    pthread_mutex_lock(&d->lock);
    dl_status_t *s = &d->status;
    s->have = have;
    s->elapsed = elapsed;
    s->speed = elapsed > 0 ? (have - initial) / elapsed : 0;
    for (int i = 0; i < n; i++) {
        part_t *p = &d->job.parts[i];
        s->part_progress[i] =
        (float)((double)atomic_load(&p->done) / (p->end - p->start + 1));
    }
    pthread_mutex_unlock(&d->lock);
}

static int check_sha256(download_t *d) {
    FILE *f = fopen(d->part_path, "rb");
    if (!f) return -1;
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    unsigned char buf[65536], hash[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    size_t n;
    int ok = md && EVP_DigestInit_ex(md, EVP_sha256(), NULL);
    while (ok && !atomic_load(&d->job.cancel) && (n = fread(buf, 1, sizeof(buf), f)) > 0)
        ok = EVP_DigestUpdate(md, buf, n);
    ok = ok && !atomic_load(&d->job.cancel) && !ferror(f) &&
    EVP_DigestFinal_ex(md, hash, &len);
    EVP_MD_CTX_free(md);
    fclose(f);
    if (!ok) return -1;

    char hex[2 * EVP_MAX_MD_SIZE + 1] = "";
    for (unsigned int i = 0; i < len; i++)
        snprintf(hex + i * 2, 3, "%02x", hash[i]);
    for (int i = 0; i < 64; i++)
        if ((d->sha256[i] | 32) != hex[i]) return 0;
        return 1;
}

static void run(download_t *d) {
    job_t *j = &d->job;
    file_info_t *info = &j->info;
    char err[256] = "";

    url_t url;
    if (!d->url[0] || parse_url(d->url, &url) != 0) {
        set_state(d, DL_ERROR, "Invalid URL.");
        return;
    }
    if (!d->output[0]) { set_state(d, DL_ERROR, "Output path is empty."); return; }
    if (d->sha256[0] && (strlen(d->sha256) != 64 ||
        strspn(d->sha256, "0123456789abcdefABCDEF") != 64)) {
        set_state(d, DL_ERROR, "SHA-256 expects 64 hex characters.");
    return;
        }

        if (get_file_info(&url, d->insecure, info, err, sizeof(err)) != 0) {
            set_state(d, atomic_load(&j->cancel) ? DL_STOPPED : DL_ERROR, err);
            return;
        }
        if (atomic_load(&j->cancel)) { set_state(d, DL_STOPPED, NULL); return; }

        part_t *parts = j->parts;
        int n = 0;
        if (info->ranges_supported && plat_file_size(d->part_path) == info->size)
            n = state_load(d->meta_path, d->url, info, parts);

    int resuming = n > 0;
    int discarded = !resuming && plat_file_size(d->meta_path) >= 0;
    if (!resuming) {
        long long t = info->size / MIN_CHUNK;
        if (!info->ranges_supported) n = 1;
        else if (d->threads > 0) n = d->threads;
        else n = t < 1 ? 1 : t > MAX_THREADS ? MAX_THREADS : (int)t;
        if (n > info->size) n = (int)info->size;

        long long chunk = info->size / n;
        for (int i = 0; i < n; i++) {
            parts[i].start = i * chunk;
            parts[i].end = (i == n - 1) ? info->size - 1 : (i + 1) * chunk - 1;
            atomic_store(&parts[i].done, 0);
        }
        remove(d->meta_path);
    }

    j->fd = plat_open(d->part_path, !resuming);
    if (j->fd < 0 || plat_resize(j->fd, info->size) != 0) {
        if (j->fd >= 0) plat_close(j->fd);
        set_state(d, DL_ERROR, "Could not create the output file.");
        return;
    }

    int keep = info->ranges_supported;
    if (keep && state_save(d->meta_path, j->fd, d->url, info, parts, n) != 0) {
        plat_close(j->fd);
        set_state(d, DL_ERROR, "Could not save the resume state.");
        return;
    }

    long long initial = total_done(d, n);
    pthread_mutex_lock(&d->lock);
    d->status.state = DL_DOWNLOADING;
    d->status.total = info->size;
    d->status.have = d->status.resumed = initial;
    d->status.parts = n;
    d->status.ranges_supported = info->ranges_supported;
    d->status.state_discarded = discarded;
    pthread_mutex_unlock(&d->lock);

    pthread_t tid[MAX_MANUAL_THREADS];
    worker_t workers[MAX_MANUAL_THREADS];
    double t0 = plat_now(), last_save = t0;

    int started = 0;
    for (; started < n; started++) {
        workers[started] = (worker_t){ j, &parts[started], 0 };
        if (pthread_create(&tid[started], NULL, download_part, &workers[started]) != 0) {
            job_fail(j, "Could not create thread.");
            break;
        }
    }

    while (atomic_load(&j->workers_finished) < started) {
        plat_sleep_ms(100);
        double now = plat_now();
        publish(d, n, initial, now - t0);
        if (keep && now - last_save >= 1.0) {
            if (state_save(d->meta_path, j->fd, d->url, info, parts, n) != 0)
                set_state(d, DL_DOWNLOADING, "Warning: could not save resume state.");
            last_save = now;
        }
    }

    int ok = started == n;
    for (int i = 0; i < started; i++) {
        pthread_join(tid[i], NULL);
        ok = ok && workers[i].ok;
    }
    publish(d, n, initial, plat_now() - t0);

    if (!ok) {
        int saved = keep && state_save(d->meta_path, j->fd, d->url, info, parts, n) == 0;
        plat_close(j->fd);
        pthread_mutex_lock(&d->lock);
        d->status.resumable = saved;
        pthread_mutex_unlock(&d->lock);
        const char *why = atomic_load(&j->failed) ? j->error
        : atomic_load(&j->cancel) ? "Stopped." : "Connection failed.";
        set_state(d, atomic_load(&j->failed) ? DL_ERROR : DL_STOPPED, why);
        return;
    }

    int bad = plat_sync(j->fd) != 0;
    bad |= plat_close(j->fd) != 0;
    if (bad) { set_state(d, DL_ERROR, "Could not write the file to disk."); return; }

    if (d->sha256[0]) {
        set_state(d, DL_VERIFYING, NULL);
        int r = check_sha256(d);
        if (r < 0) {
            pthread_mutex_lock(&d->lock);
            d->status.resumable = keep;
            pthread_mutex_unlock(&d->lock);
            set_state(d, DL_STOPPED, "Verification interrupted.");
            return;
        }
        if (r == 0) {
            remove(d->meta_path);
            set_state(d, DL_ERROR, "SHA-256 mismatch. Data kept in the .part file.");
            return;
        }
    }

    if (plat_replace(d->part_path, d->output) != 0) {
        set_state(d, DL_ERROR, "Could not rename the .part file.");
        return;
    }
    remove(d->meta_path);
    set_state(d, DL_DONE, d->sha256[0] ? "SHA-256 OK." : "");
}

static void *engine_thread(void *arg) {
    run(arg);
    return NULL;
}

static int copy(char *dst, size_t max, const char *src) {
    if (!src) src = "";
    if (strlen(src) >= max) { dst[0] = '\0'; return 0; }
    strcpy(dst, src);
    return 1;
}

download_t *dl_start(const dl_options_t *opt) {
    download_t *d = calloc(1, sizeof(*d));
    if (!d) return NULL;

    copy(d->url, sizeof(d->url), opt->url);
    copy(d->output, sizeof(d->output), opt->output);
    if (!copy(d->sha256, sizeof(d->sha256), opt->sha256)) strcpy(d->sha256, "invalid");
    snprintf(d->part_path, sizeof(d->part_path), "%s.part", d->output);
    snprintf(d->meta_path, sizeof(d->meta_path), "%s.meta", d->part_path);
    d->threads = opt->threads < 0 ? 0
    : opt->threads > MAX_MANUAL_THREADS ? MAX_MANUAL_THREADS : opt->threads;
    d->insecure = opt->insecure;
    d->job.insecure = opt->insecure;
    d->status.state = DL_CONNECTING;
    pthread_mutex_init(&d->lock, NULL);

    if (pthread_create(&d->thread, NULL, engine_thread, d) != 0) {
        pthread_mutex_destroy(&d->lock);
        free(d);
        return NULL;
    }
    return d;
}

void dl_poll(download_t *d, dl_status_t *out) {
    pthread_mutex_lock(&d->lock);
    *out = d->status;
    pthread_mutex_unlock(&d->lock);
}

void dl_cancel(download_t *d) { atomic_store(&d->job.cancel, 1); }

void dl_free(download_t *d) {
    if (!d) return;
    pthread_join(d->thread, NULL);
    pthread_mutex_destroy(&d->lock);
    free(d);
}
