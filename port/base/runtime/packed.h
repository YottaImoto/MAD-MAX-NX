#pragma once

#include "runtime.h"

typedef struct Packed Packed;

Packed *packed_open(int file, const char *path);
void packed_close(Packed *packed);
u64 packed_size(const Packed *packed);
i64 packed_read(Packed *packed, void *out, u64 size, u64 at);
