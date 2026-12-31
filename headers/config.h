#pragma once

#define BUF_SIZE 16384
#define MAX_HEADER 16384
#define MAX_URL 4096
#define MAX_REDIRECTS 5
#define MAX_THREADS 16
#define MAX_MANUAL_THREADS 64
#define MAX_RETRIES 5
#define IO_TIMEOUT_SEC 20
#define MIN_CHUNK (1024 * 1024)

/* ---------- colors ---------- */
#define C_RESET  "\033[0m"
#define C_GREEN  "\033[32m"
#define C_BLUE   "\033[34m"
#define C_RED    "\033[31m"
#define C_YELLOW "\033[33m"
