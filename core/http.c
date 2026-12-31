#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "../headers/http.h"

static int ieq_n(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
    }
    return 1;
}

static int header_value(const char *head, const char *name, char *out, size_t max) {
    size_t n = strlen(name);
    out[0] = '\0';
    for (const char *line = strstr(head, "\r\n"); line; line = strstr(line, "\r\n")) {
        line += 2;
        if (strlen(line) <= n || !ieq_n(line, name, n) || line[n] != ':') continue;
        const char *v = line + n + 1;
        while (*v == ' ' || *v == '\t') v++;
        size_t len = strcspn(v, "\r\n");
        while (len > 0 && (v[len - 1] == ' ' || v[len - 1] == '\t')) len--;
        if (len >= max) return 0;
        memcpy(out, v, len);
        out[len] = '\0';
        return 1;
    }
    return 0;
}

static long long parse_ll(const char *s) {
    char *end;
    long long v = strtoll(s, &end, 10);
    return (end == s || v < 0) ? -1 : v;
}

static int read_response(conn_t *c, response_t *r) {
    int len = 0;
    char *end = NULL;
    while (!end) {
        if (len >= MAX_HEADER - 1) return -1;
        int n = conn_read(c, r->buf + len, MAX_HEADER - 1 - len);
        if (n <= 0) return -1;
        len += n;
        r->buf[len] = '\0';
        end = strstr(r->buf, "\r\n\r\n");
    }

    r->body_off = (int)(end + 4 - r->buf);
    r->body_len = len - r->body_off;
    end[2] = '\0';

    if (sscanf(r->buf, "HTTP/%*s %d", &r->status) != 1) return -1;

    char v[128];
    r->content_length = header_value(r->buf, "Content-Length", v, sizeof(v))
    ? parse_ll(v) : -1;
    r->range_start = r->range_total = -1;
    if (header_value(r->buf, "Content-Range", v, sizeof(v)) && ieq_n(v, "bytes ", 6)) {
        r->range_start = parse_ll(v + 6);
        const char *slash = strchr(v, '/');
        if (slash) r->range_total = parse_ll(slash + 1);
    }
    r->chunked = header_value(r->buf, "Transfer-Encoding", v, sizeof(v));
    header_value(r->buf, "ETag", r->etag, sizeof(r->etag));
    header_value(r->buf, "Last-Modified", r->last_modified, sizeof(r->last_modified));
    header_value(r->buf, "Location", r->location, sizeof(r->location));
    return 0;
}

int http_get(conn_t *c, const url_t *u, long long start, long long end,
             const char *if_range, int insecure, response_t *r,
             char *err, int errlen) {
    char host[300], extra[400] = "", req[MAX_URL + 1024];
    int v6 = strchr(u->host, ':') != NULL;
    int def = u->port == (u->use_ssl ? 443 : 80);

    int n = snprintf(host, sizeof(host), "%s%s%s", v6 ? "[" : "", u->host, v6 ? "]" : "");
    if (!def) snprintf(host + n, sizeof(host) - n, ":%d", u->port);

    if (start >= 0) {
        n = snprintf(extra, sizeof(extra), "Range: bytes=%lld-%lld\r\n", start, end);
        if (if_range && *if_range)
            snprintf(extra + n, sizeof(extra) - n, "If-Range: %s\r\n", if_range);
    }

    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.1\r\n"
                 "Host: %s\r\n"
                 "User-Agent: multi-downloader\r\n"
                 "Accept: */*\r\n"
                 "Accept-Encoding: identity\r\n"
                 "%s"
                 "Connection: close\r\n\r\n",
                 u->path, host, extra);

    if (conn_open(c, u, insecure, err, errlen) != 0) return -1;
    if (conn_write_all(c, req, n) != 0 || read_response(c, r) != 0) {
        conn_close(c);
        return -1;
    }
    return 0;
}

int get_file_info(const url_t *u, int insecure, file_info_t *info,
                char *err, int errlen) {
    url_t cur = *u;

    for (int hop = 0; hop <= MAX_REDIRECTS; hop++) {
        conn_t c;
        response_t r;
        if (errlen > 0) err[0] = '\0';
        if (http_get(&c, &cur, 0, 0, NULL, insecure, &r, err, errlen) != 0) {
            if (!err[0]) snprintf(err, errlen, "Could not get a response from %s.", cur.host);
            return -1;
        }
        conn_close(&c);

        if (r.status == 301 || r.status == 302 || r.status == 303 ||
            r.status == 307 || r.status == 308) {
            url_t next;
        if (!r.location[0] || resolve_redirect(&cur, r.location, &next) != 0) {
            snprintf(err, errlen, "Invalid redirect.");
            return -1;
        }
        if (cur.use_ssl && !next.use_ssl) {
            snprintf(err, errlen, "Refusing redirect from HTTPS to HTTP.");
            return -1;
        }
        cur = next;
        continue;
            }

            if (r.status == 206 && r.range_total > 0) {
                info->size = r.range_total;
                info->ranges_supported = 1;
            } else if (r.status == 200 && !r.chunked && r.content_length > 0) {
                info->size = r.content_length;
                info->ranges_supported = 0;
            } else {
                snprintf(err, errlen, "Server answered %d without a usable file size.", r.status);
                return -1;
            }

            const char *val = (r.etag[0] && strncmp(r.etag, "W/", 2) != 0)
            ? r.etag : r.last_modified;
            snprintf(info->validator, sizeof(info->validator), "%s", val);
            info->url = cur;
            return 0;
    }

    snprintf(err, errlen, "Too many redirects.");
    return -1;
}
