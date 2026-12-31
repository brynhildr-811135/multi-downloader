#pragma once

#include <stdatomic.h>

#include "http.h"

typedef struct {
    long long start, end;
    atomic_llong done;
} part_t;

typedef struct {
    file_info_t info;
    part_t parts[MAX_MANUAL_THREADS];
    int fd;
    int insecure;
    atomic_int cancel;
    atomic_int failed;
    atomic_int workers_finished;
    char error[256];
} job_t;

typedef struct {
    job_t *job;
    part_t *part;
    int ok;
} worker_t;

void job_fail(job_t *j, const char *msg);
void *download_part(void *arg);
