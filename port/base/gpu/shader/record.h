#pragma once

#include "../pm4/numbers.h"
#include "gcn_recompiler.h"

enum { RECORD_MARK = 0x31435254 };

typedef struct {
    u32 mark, stage;
    u64 hash, code;
    u32 user[16];
    gcn_runtime_info runtime;
} RecordHead;

typedef struct {
    u64 at, size;
} RecordRead;
