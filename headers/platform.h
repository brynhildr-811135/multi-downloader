#pragma once

#include <stddef.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define SOCK_INVALID INVALID_SOCKET
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
typedef int sock_t;
#define SOCK_INVALID (-1)
#endif

int plat_init(void);
void plat_close_socket(sock_t s);
void plat_set_timeouts(sock_t s, int seconds);
int plat_recv(sock_t s, void *buf, int len);
int plat_send(sock_t s, const void *buf, int len);

int plat_open(const char *path, int truncate);
int plat_close(int fd);
int plat_resize(int fd, long long size);
long long plat_file_size(const char *path);
int plat_write_at(int fd, const void *buf, size_t len, long long off);
int plat_sync(int fd);
int plat_replace(const char *from, const char *to);

void plat_sleep_ms(int ms);
double plat_now(void);
