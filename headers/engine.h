#pragma once

#include "config.h"

typedef enum {
    DL_CONNECTING,
    DL_DOWNLOADING,
    DL_VERIFYING,
    DL_DONE,
    DL_STOPPED,
    DL_ERROR
} dl_state_t;

typedef struct {
    const char *url;
    const char *output;
    const char *sha256;
    int threads;
    int insecure;
} dl_options_t;

typedef struct {
    dl_state_t state;
    long long total;
    long long have;
    long long resumed;
    double speed;
    double elapsed;
    int ranges_supported;
    int state_discarded;
    int resumable;
    int parts;
    float part_progress[MAX_MANUAL_THREADS];
    char message[256];
} dl_status_t;

typedef struct download download_t;

int dl_global_init(void);
void dl_global_cleanup(void);


download_t *dl_start(const dl_options_t *opt);
void dl_poll(download_t *d, dl_status_t *out);
int dl_finished(const dl_status_t *s);
void dl_cancel(download_t *d);
void dl_free(download_t *d);
