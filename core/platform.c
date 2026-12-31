#ifndef _WIN32
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#endif

#include <stdio.h>
#include <fcntl.h>
#include <sys/stat.h>

#include "../headers/platform.h"

#ifdef _WIN32

#include <windows.h>
#include <io.h>

int plat_init(void) {
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w) != 0) return -1;

    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(h, &mode))
        SetConsoleMode(h, mode | 0x0004 );
    return 0;
}

void plat_close_socket(sock_t s) { closesocket(s); }

void plat_set_timeouts(sock_t s, int seconds) {
    DWORD ms = seconds * 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof(ms));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&ms, sizeof(ms));
}

int plat_recv(sock_t s, void *buf, int len) { return recv(s, buf, len, 0); }
int plat_send(sock_t s, const void *buf, int len) { return send(s, buf, len, 0); }

int plat_open(const char *path, int truncate) {
    return _open(path, _O_CREAT | _O_RDWR | _O_BINARY | (truncate ? _O_TRUNC : 0),
                 _S_IREAD | _S_IWRITE);
}

int plat_close(int fd) { return _close(fd); }
int plat_resize(int fd, long long size) { return _chsize_s(fd, size) ? -1 : 0; }

long long plat_file_size(const char *path) {
    struct _stat64 st;
    return _stat64(path, &st) == 0 ? (long long)st.st_size : -1;
}

int plat_write_at(int fd, const void *buf, size_t len, long long off) {
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    const char *p = buf;
    while (len > 0) {
        OVERLAPPED ov = {0};
        ov.Offset = (DWORD)(off & 0xffffffffu);
        ov.OffsetHigh = (DWORD)(off >> 32);
        DWORD n = 0;
        if (!WriteFile(h, p, (DWORD)len, &n, &ov) || n == 0) return -1;
        p += n; off += n; len -= n;
    }
    return 0;
}

int plat_sync(int fd) { return _commit(fd); }

int plat_replace(const char *from, const char *to) {
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
}

void plat_sleep_ms(int ms) { Sleep(ms); }
double plat_now(void) { return GetTickCount64() / 1000.0; }

#else

#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/time.h>

int plat_init(void) {
    signal(SIGPIPE, SIG_IGN);
    return 0;
}

void plat_close_socket(sock_t s) { close(s); }

void plat_set_timeouts(sock_t s, int seconds) {
    struct timeval tv = { seconds, 0 };
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

int plat_recv(sock_t s, void *buf, int len) { return (int)recv(s, buf, len, 0); }
int plat_send(sock_t s, const void *buf, int len) { return (int)send(s, buf, len, 0); }

int plat_open(const char *path, int truncate) {
    return open(path, O_CREAT | O_RDWR | (truncate ? O_TRUNC : 0), 0644);
}

int plat_close(int fd) { return close(fd); }
int plat_resize(int fd, long long size) { return ftruncate(fd, size); }

long long plat_file_size(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 ? (long long)st.st_size : -1;
}

int plat_write_at(int fd, const void *buf, size_t len, long long off) {
    const char *p = buf;
    while (len > 0) {
        ssize_t n = pwrite(fd, p, len, off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n; off += n; len -= (size_t)n;
    }
    return 0;
}

int plat_sync(int fd) { return fsync(fd); }
int plat_replace(const char *from, const char *to) { return rename(from, to); }

void plat_sleep_ms(int ms) {
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

double plat_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

#endif
