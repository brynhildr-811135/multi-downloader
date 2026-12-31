#pragma once

typedef struct {
    char host[256];
    char path[2048];
    int port;
    int use_ssl;
} url_t;

int parse_url(const char *url, url_t *out);

int resolve_redirect(const url_t *base, const char *location, url_t *out);
