#ifndef HTTP_H
#define HTTP_H

typedef struct {
    long long size;
    int ranges_supported;
} file_info_t;

int read_http_header(int sock, SSL *ssl, int use_ssl, char *out, int max);
void dump_http_header(const char *title, const char *header);
file_info_t get_file_info(const char *host, const char *path, int port, int ssl);

#endif