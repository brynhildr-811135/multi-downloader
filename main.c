#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "headers/engine.h"
#include "headers/platform.h"

static volatile sig_atomic_t interrupted = 0;

static void on_interrupt(int sig) {
    interrupted = 1;
    signal(sig, SIG_DFL);
}

static int usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s [--sha256 <hex>] [--insecure] <url> <output> [threads]\n", prog);
    return 1;
}

static void format_time(double seconds, char *out, size_t len) {
    long s = (long)seconds;
    snprintf(out, len, "%02ld:%02ld:%02ld", s / 3600, (s % 3600) / 60, s % 60);
}

static void print_progress(const dl_status_t *s) {
    char elapsed[32], eta[32];
    format_time(s->elapsed, elapsed, sizeof(elapsed));
    format_time(s->speed > 0 ? (s->total - s->have) / s->speed : 0, eta, sizeof(eta));
    printf("\r%sProgress:%s %.2f%% | %s%.2f MB/s%s | Elapsed %s | ETA %s   ",
           C_BLUE, C_RESET, (double)s->have * 100.0 / s->total,
           C_GREEN, s->speed / (1024 * 1024), C_RESET, elapsed, eta);
    fflush(stdout);
}

static void print_header(const dl_status_t *s) {
    printf("File size: %lld bytes, Range support: %s\n",
           s->total, s->ranges_supported ? "yes" : "no");
    if (s->state_discarded)
        printf("Saved state can't be used, starting over.\n");
    if (s->resumed > 0)
        printf("Resuming: %lld bytes already downloaded (%d parts).\n",
               s->resumed, s->parts);
        else if (!s->ranges_supported)
            printf("Server doesn't support partial downloads: 1 thread, no resume.\n");
    else
        printf("Using %d threads.\n", s->parts);
}

int main(int argc, char **argv) {
    dl_options_t opt = {0};
    const char *args[3];
    int nargs = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--insecure")) opt.insecure = 1;
        else if (!strcmp(argv[i], "--sha256") && i + 1 < argc) {
            opt.sha256 = argv[++i];
            if (strlen(opt.sha256) != 64) {
                fprintf(stderr, "--sha256 expects 64 hex characters.\n");
                return 1;
            }
        }
        else if (argv[i][0] != '-' && nargs < 3) args[nargs++] = argv[i];
        else return usage(argv[0]);
    }
    if (nargs < 2) return usage(argv[0]);
    opt.url = args[0];
    opt.output = args[1];
    if (nargs == 3) {
        char *end;
        long v = strtol(args[2], &end, 10);
        if (*end || v < 1 || v > MAX_MANUAL_THREADS) {
            fprintf(stderr, "Threads must be between 1 and %d.\n", MAX_MANUAL_THREADS);
            return 1;
        }
        opt.threads = (int)v;
    }
    if (strlen(opt.url) >= MAX_URL || strlen(opt.output) >= 4096) {
        fprintf(stderr, "URL or output path too long.\n");
        return 1;
    }

    if (dl_global_init() != 0) {
        fprintf(stderr, "Initialization failed.\n");
        return 1;
    }
    signal(SIGINT, on_interrupt);
    signal(SIGTERM, on_interrupt);

    download_t *d = dl_start(&opt);
    if (!d) { fprintf(stderr, "Could not start the download.\n"); return 1; }

    dl_status_t s;
    int header = 0;
    for (;;) {
        if (interrupted) dl_cancel(d);
        dl_poll(d, &s);
        if (s.total > 0 && !header) { print_header(&s); header = 1; }
        if (header) print_progress(&s);
        if (dl_finished(&s)) break;
        plat_sleep_ms(200);
    }
    if (header) printf("\n");

    dl_free(d);
    dl_global_cleanup();

    if (s.state == DL_DONE) {
        if (s.message[0]) printf("%s\n", s.message);
        printf("%sDownload complete.%s\n", C_GREEN, C_RESET);
        return 0;
    }
    if (s.message[0]) fprintf(stderr, "%s%s%s\n", C_RED, s.message, C_RESET);
    if (s.resumable)
        fprintf(stderr, "%sDownload incomplete.%s Run the same command to resume.\n",
                C_YELLOW, C_RESET);
        return interrupted ? 130 : 1;
}
