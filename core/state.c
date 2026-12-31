#include <stdio.h>
#include <string.h>

#include "../headers/state.h"

#define MAGIC "MDSTATE1"

int state_save(const char *meta, int data_fd, const char *url,
               const file_info_t *info, part_t *parts, int n) {
    long long done[MAX_MANUAL_THREADS];
    for (int i = 0; i < n; i++)
        done[i] = atomic_load(&parts[i].done);

    if (plat_sync(data_fd) != 0) return -1;

    char tmp[4200];
    snprintf(tmp, sizeof(tmp), "%s.tmp", meta);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;

    fprintf(f, "%s\n%s\n%s\n%lld %d\n", MAGIC, url, info->validator, info->size, n);
    for (int i = 0; i < n; i++)
        fprintf(f, "%lld %lld %lld\n", parts[i].start, parts[i].end, done[i]);

    int bad = fflush(f) != 0 || plat_sync(fileno(f)) != 0;
    if (fclose(f) != 0 || bad) return -1;
    return plat_replace(tmp, meta);
}

static int read_line(FILE *f, char *out, int max) {
    if (!fgets(out, max, f)) return -1;
    char *nl = strchr(out, '\n');
    if (!nl) return -1;
    *nl = '\0';
    return 0;
}

int state_load(const char *meta, const char *url,
                const file_info_t *info, part_t *parts) {
    FILE *f = fopen(meta, "rb");
    if (!f) return 0;

    char magic[32], saved_url[MAX_URL + 2], validator[300];
    long long size;
    int n = 0, result = 0;

    if (read_line(f, magic, sizeof(magic)) || strcmp(magic, MAGIC)) goto out;
    if (read_line(f, saved_url, sizeof(saved_url)) || strcmp(saved_url, url)) goto out;
    if (read_line(f, validator, sizeof(validator))) goto out;
    if (!validator[0] || strcmp(validator, info->validator)) goto out;
    if (fscanf(f, "%lld %d", &size, &n) != 2 || size != info->size ||
        n < 1 || n > MAX_MANUAL_THREADS)
        goto out;

    long long next = 0;
    for (int i = 0; i < n; i++) {
        long long s, e, d;
        if (fscanf(f, "%lld %lld %lld", &s, &e, &d) != 3 ||
            s != next || e < s || e >= size || d < 0 || d > e - s + 1)
            goto out;
        parts[i].start = s;
        parts[i].end = e;
        atomic_store(&parts[i].done, d);
        next = e + 1;
    }
    if (next == size) result = n;
    out:
    fclose(f);
    return result;
}
