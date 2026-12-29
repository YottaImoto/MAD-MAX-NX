#pragma once

#include "runtime.h"

typedef struct {
    u32 word, before, after;
} Edit;

typedef struct {
    const Edit *items;
    u32 count;
    const char *archive;
} Edits;

void edits_start(void);
u64 skip_level_from(void);
Edits edits_for(const char *path);
void edits_apply(const Edits *edits, u8 *out, u64 size, u64 at);
