#pragma once

#include "job.h"

int state_save(const char *meta, int data_fd, const char *url,
               const file_info_t *info, part_t *parts, int n);

int state_load(const char *meta, const char *url,
               const file_info_t *info, part_t *parts);
