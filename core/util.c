#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "../headers/util.h"

static int has_bad_chars(const char *s) {
    for (; *s; s++)
        if ((unsigned char)*s <= ' ' || *s == 127) return 1;
        return 0;
}

int parse_url(const char *url, url_t *out) {
    if (has_bad_chars(url)) return -1;

    const char *p;
    if (strncmp(url, "https://", 8) == 0) {
        out->use_ssl = 1; out->port = 443; p = url + 8;
    } else if (strncmp(url, "http://", 7) == 0) {
        out->use_ssl = 0; out->port = 80; p = url + 7;
    } else {
        return -1;
    }

    size_t auth_len = strcspn(p, "/?#");
    const char *rest = p + auth_len;
    if (auth_len == 0 || memchr(p, '@', auth_len)) return -1;

    const char *host = p, *port = NULL;
    size_t host_len = auth_len;
    if (*p == '[') {
        const char *end = memchr(p, ']', auth_len);
        if (!end) return -1;
        host = p + 1;
        host_len = (size_t)(end - host);
        if (end + 1 < rest) {
            if (end[1] != ':') return -1;
            port = end + 2;
        }
    } else {
        const char *colon = memchr(p, ':', auth_len);
        if (colon) {
            host_len = (size_t)(colon - p);
            port = colon + 1;
        }
    }

    if (host_len == 0 || host_len >= sizeof(out->host)) return -1;
    memcpy(out->host, host, host_len);
    out->host[host_len] = '\0';

    if (port) {
        char *end;
        long v = strtol(port, &end, 10);
        if (end != rest || v < 1 || v > 65535) return -1;
        out->port = (int)v;
    }

    int path_len = (int)strcspn(rest, "#");
    int n = snprintf(out->path, sizeof(out->path), "%s%.*s",
                     *rest == '/' ? "" : "/", path_len, rest);
    return (n < 0 || n >= (int)sizeof(out->path)) ? -1 : 0;
}

int resolve_redirect(const url_t *base, const char *location, url_t *out) {
    if (strncmp(location, "http://", 7) == 0 || strncmp(location, "https://", 8) == 0)
        return parse_url(location, out);

    char full[8192];
    const char *scheme = base->use_ssl ? "https" : "http";
    int v6 = strchr(base->host, ':') != NULL;

    if (strncmp(location, "//", 2) == 0) {
        snprintf(full, sizeof(full), "%s:%s", scheme, location);
    } else {
        char dir[2048] = "";
        if (location[0] != '/') {
            size_t q = strcspn(base->path, "?");
            while (q > 0 && base->path[q - 1] != '/') q--;
            memcpy(dir, base->path, q);
            dir[q] = '\0';
        }
        int n = snprintf(full, sizeof(full), "%s://%s%s%s:%d%s%s", scheme,
                         v6 ? "[" : "", base->host, v6 ? "]" : "",
                         base->port, dir, location);
        if (n < 0 || n >= (int)sizeof(full)) return -1;
    }
    return parse_url(full, out);
}
