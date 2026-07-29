#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <strings.h>

#include <openssl/ssl.h>

#include "../headers/http.h"
#include "../headers/tcp.h"
#include "../headers/config.h"
#include "../headers/util.h"

int read_http_header(int sock, SSL *ssl, int use_ssl, char *out, int max) {
    int len = 0, n;
    while (len < max - 1) {
        n = use_ssl ? SSL_read(ssl, out + len, max - len - 1)
                    : read(sock, out + len, max - len - 1);
        if (n <= 0) break;
        len += n;
        out[len] = 0;
        if (strstr(out, "\r\n\r\n"))
            return len;
    }
    return -1;
}

void dump_http_header(const char *title, const char *header) {
    fprintf(stderr,
        "\n%s========== %s ==========%s\n%s%s================================\n",
        C_YELLOW, title, C_RESET,
        header,
        C_YELLOW
    );
}

static file_info_t get_file_info_internal(
    const char *host, const char *path, int port, int use_ssl, int depth)
{
    file_info_t info = { -1, 0 };
    if (depth > MAX_REDIRECTS) return info;

    int sock = connect_tcp(host, port);
    if (sock < 0) return info;

    SSL_CTX *ctx = NULL;
    SSL *ssl = NULL;

    if (use_ssl) {
        ctx = SSL_CTX_new(TLS_client_method());
        ssl = SSL_new(ctx);
        SSL_set_tlsext_host_name(ssl, host);
        SSL_set_fd(ssl, sock);
        if (SSL_connect(ssl) <= 0) goto cleanup;
    }

    char req[1024];
    snprintf(req, sizeof(req),
        "HEAD %s HTTP/1.1\r\n"
        "Host: %s\r\n"
        "User-Agent: multi-downloader\r\n"
        "Accept: */*\r\n"
        "Connection: close\r\n\r\n",
        path, host);

    if (use_ssl)
        SSL_write(ssl, req, strlen(req));
    else
        write(sock, req, strlen(req));

    char header[MAX_HEADER];
    if (read_http_header(sock, ssl, use_ssl, header, sizeof(header)) < 0)
        goto cleanup;

    dump_http_header("HEAD RESPONSE", header);

    int status = 0;
    char *first_line_end = strstr(header, "\r\n");
    if (first_line_end) {
        if (sscanf(header, "HTTP/%*s %d", &status) == 1) {
            if (status == 301 || status == 302 || status == 307 || status == 308) {
                char *loc = strcasestr(header, "Location:");
                if (loc) {
                    loc += 9;
                    while (*loc == ' ') loc++;
                    char new_url[1024];
                    int i = 0;
                    while (loc[i] && loc[i] != '\r' && loc[i] != '\n' && i < 1023) {
                        new_url[i] = loc[i];
                        i++;
                    }
                    new_url[i] = '\0';

                    char new_host[256], new_path[1024];
                    int new_port, new_ssl;
                    if (parse_url(new_url, new_host, new_path, &new_port, &new_ssl) == 0) {
                        if (use_ssl) { SSL_free(ssl); SSL_CTX_free(ctx); }
                        close(sock);
                        return get_file_info_internal(new_host, new_path, new_port, new_ssl, depth+1);
                    }
                }
            }
        }
    }

    // Content-Length
    char *cl = strcasestr(header, "Content-Length:");
    if (cl) {
        if (sscanf(cl, "Content-Length: %lld", &info.size) != 1)
            info.size = -1;
    }

    // Accept-Ranges: bytes
    char *ar = strcasestr(header, "Accept-Ranges:");
    if (ar && strstr(ar, "bytes") != NULL)
        info.ranges_supported = 1;

cleanup:
    if (use_ssl) { SSL_free(ssl); SSL_CTX_free(ctx); }
    close(sock);
    return info;
}

file_info_t get_file_info(const char *host, const char *path, int port, int ssl) {
    return get_file_info_internal(host, path, port, ssl, 0);
}