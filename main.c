#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/time.h>

#include <openssl/ssl.h>

#include "headers/util.h"
#include "headers/http.h"
#include "headers/downloader.h"
#include "headers/progress.h"
#include "headers/config.h"

int main(int argc, char **argv) {
    if (argc < 3 || argc > 4) {
        fprintf(stderr, "Usage: %s <url> <output> [threads]\n", argv[0]);
        return 1;
    }

    char host[256], path[1024];
    int port, ssl;
    if (parse_url(argv[1], host, path, &port, &ssl) != 0) {
        fprintf(stderr, "Invalid URL\n");
        return 1;
    }

    SSL_library_init();
    SSL_load_error_strings();

    file_info_t info = get_file_info(host, path, port, ssl);
    if (info.size <= 0) {
        fprintf(stderr, "Failed to get file size or file is empty.\n");
        return 1;
    }
    total_size = info.size;   // global
    printf("File size: %lld bytes, Range support: %s\n",
           total_size, info.ranges_supported ? "yes" : "no");

    int fd = open(argv[2], O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) {
        perror("open");
        return 1;
    }
    if (ftruncate(fd, total_size) == -1) {
        perror("ftruncate");
        close(fd);
        return 1;
    }

    int threads;
    if (argc == 4) {
        threads = atoi(argv[3]);
        if (threads <= 0) {
            fprintf(stderr, "Thread count must be positive.\n");
            return 1;
        }
    } else {
        if (!info.ranges_supported) {
            printf("Server doesn't support partial downloads, using 1 thread.\n");
            threads = 1;
        } else {
            const long long MIN_CHUNK = 1024 * 1024; // 1 MB
            threads = (int)(total_size / MIN_CHUNK);
            if (threads < 1) threads = 1;
            if (threads > MAX_THREADS) threads = MAX_THREADS; // defined in config.h
            printf("Auto-detected %d threads (chunk ~1 MB).\n", threads);
        }
    }

    pthread_t tid[threads], prog;
    thread_data_t data[threads];

    gettimeofday(&start_time, NULL);
    pthread_create(&prog, NULL, progress_thread, NULL);

    long long chunk = total_size / threads;

    for (int i = 0; i < threads; i++) {
        data[i] = (thread_data_t){
            .port = port,
            .use_ssl = ssl,
            .start = i * chunk,
            .end = (i == threads - 1) ? total_size - 1 : (i + 1) * chunk - 1,
            .fd = fd
        };
        strcpy(data[i].host, host);
        strcpy(data[i].path, path);
        pthread_create(&tid[i], NULL, download_range, &data[i]);
    }

    for (int i = 0; i < threads; i++)
        pthread_join(tid[i], NULL);

    running = 0;
    pthread_join(prog, NULL);

    printf("\n%sDownload complete.%s\n", C_GREEN, C_RESET);
    close(fd);
    return 0;
}
