#include <stdio.h>
#include <string.h>

#include <openssl/err.h>
#include <openssl/x509v3.h>

#include "../headers/net.h"
#include "../headers/config.h"

static SSL_CTX *ctx;

int net_init(void) {
    ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) return -1;
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
    SSL_CTX_set_default_verify_paths(ctx);
    #if defined(_WIN32) && OPENSSL_VERSION_NUMBER >= 0x30200000L
    SSL_CTX_load_verify_store(ctx, "org.openssl.winstore://");
    #endif
    return 0;
}

void net_cleanup(void) { SSL_CTX_free(ctx); }

static sock_t tcp_connect(const char *host, int port) {
    struct addrinfo hints, *res, *p;
    char portstr[16];
    sock_t sock = SOCK_INVALID;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    snprintf(portstr, sizeof(portstr), "%d", port);
    if (getaddrinfo(host, portstr, &hints, &res) != 0)
        return SOCK_INVALID;

    for (p = res; p; p = p->ai_next) {
        sock = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (sock == SOCK_INVALID) continue;
        plat_set_timeouts(sock, IO_TIMEOUT_SEC);
        if (connect(sock, p->ai_addr, (int)p->ai_addrlen) == 0)
            break;
        plat_close_socket(sock);
        sock = SOCK_INVALID;
    }

    freeaddrinfo(res);
    return sock;
}

static int is_ip_literal(const char *host) {
    return strchr(host, ':') || strspn(host, "0123456789.") == strlen(host);
}

int conn_open(conn_t *c, const url_t *u, int insecure, char *err, int errlen) {
    int verify = !insecure;
    c->ssl = NULL;
    c->sock = tcp_connect(u->host, u->port);
    if (c->sock == SOCK_INVALID) return -1;
    if (!u->use_ssl) return 0;

    c->ssl = SSL_new(ctx);
    if (!c->ssl) goto fail;
    SSL_set_verify(c->ssl, verify ? SSL_VERIFY_PEER : SSL_VERIFY_NONE, NULL);

    if (is_ip_literal(u->host)) {
        if (verify &&
            !X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(c->ssl), u->host))
            goto fail;
    } else {
        SSL_set_tlsext_host_name(c->ssl, u->host);
        if (verify && !SSL_set1_host(c->ssl, u->host)) goto fail;
    }

    SSL_set_fd(c->ssl, (int)c->sock);
    if (SSL_connect(c->ssl) != 1) {
        long v = SSL_get_verify_result(c->ssl);
        if (verify && v != X509_V_OK)
            if (err) snprintf(err, errlen, "TLS certificate error for %s: %s",
                u->host, X509_verify_cert_error_string(v));
        goto fail;
    }
    return 0;

    fail:
    conn_close(c);
    return -1;
}

int conn_read(conn_t *c, void *buf, int len) {
    return c->ssl ? SSL_read(c->ssl, buf, len) : plat_recv(c->sock, buf, len);
}

int conn_write_all(conn_t *c, const char *buf, int len) {
    while (len > 0) {
        int n = c->ssl ? SSL_write(c->ssl, buf, len) : plat_send(c->sock, buf, len);
        if (n <= 0) return -1;
        buf += n;
        len -= n;
    }
    return 0;
}

void conn_close(conn_t *c) {
    if (c->ssl) SSL_free(c->ssl);
    if (c->sock != SOCK_INVALID) plat_close_socket(c->sock);
    c->ssl = NULL;
    c->sock = SOCK_INVALID;
    ERR_clear_error();
}
