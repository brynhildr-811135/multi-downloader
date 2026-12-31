#pragma once

#include <openssl/ssl.h>

#include "platform.h"
#include "util.h"

typedef struct {
    sock_t sock;
    SSL *ssl;
} conn_t;

int net_init(void);
void net_cleanup(void);

int conn_open(conn_t *c, const url_t *u, int insecure, char *err, int errlen);
int conn_read(conn_t *c, void *buf, int len);
int conn_write_all(conn_t *c, const char *buf, int len);
void conn_close(conn_t *c);
