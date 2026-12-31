#pragma once

#include "net.h"
#include "config.h"

typedef struct {
    int status;
    long long content_length;
    long long range_start;
    long long range_total;
    int chunked;
    char etag[256];
    char last_modified[64];
    char location[2048];

    char buf[MAX_HEADER];
    int body_off, body_len;
} response_t;

int http_get(conn_t *c, const url_t *u, long long start, long long end,
             const char *if_range, int insecure, response_t *r,
             char *err, int errlen);

typedef struct {
    long long size;
    int ranges_supported;
    char validator[256];
    url_t url;
} file_info_t;

int get_file_info(const url_t *u, int insecure, file_info_t *info,
                  char *err, int errlen);
