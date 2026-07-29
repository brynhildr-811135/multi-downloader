#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "../headers/util.h"

int parse_url(const char *url, char *host, char *path, int *port, int *use_ssl) {
    char buf[2048];
    strncpy(buf, url, sizeof(buf)-1);
    buf[sizeof(buf)-1] = '\0';

    char *protocol = NULL;
    if (strncmp(buf, "https://", 8) == 0) {
        protocol = "https";
        *use_ssl = 1;
        *port = 443;
    } else if (strncmp(buf, "http://", 7) == 0) {
        protocol = "http";
        *use_ssl = 0;
        *port = 80;
    } else {
        return -1;
    }

    char *start = buf + strlen(protocol) + 3;
    char *slash = strchr(start, '/');
    char *port_start = strchr(start, ':');

    if (slash && port_start && port_start < slash) {
        // host:port/path
        int host_len = port_start - start;
        strncpy(host, start, host_len);
        host[host_len] = '\0';
        *port = atoi(port_start + 1);
        strcpy(path, slash);
    } else if (slash && (!port_start || port_start > slash)) {
        // host/path (default port)
        int host_len = slash - start;
        strncpy(host, start, host_len);
        host[host_len] = '\0';
        strcpy(path, slash);
    } else if (port_start && !slash) {
        // host:port (without path)
        int host_len = port_start - start;
        strncpy(host, start, host_len);
        host[host_len] = '\0';
        *port = atoi(port_start + 1);
        strcpy(path, "/");
    } else {
        // only host
        strncpy(host, start, 255);
        host[255] = '\0';
        strcpy(path, "/");
    }

    return 0;
}
