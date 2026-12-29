#pragma once

#include <stdbool.h>
#include <stdint.h>

bool folder_exists(const char *path);
bool folder_copy(const char *from, const char *to);
uint64_t folder_sum(const char *path);
bool folder_flush(const char *path);
void folder_remove(const char *path);
