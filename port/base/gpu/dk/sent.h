#pragma once

#include "dk.h"

struct Sent {
    DkGpuAddr at;
    const u32 *cpu;
    u64 copy;
    u32 count, flags;
    bool lasting;
};

struct Seen {
    DkGpuAddr at;
    const u32 *words;
    u64 size;
};

void sent_start(bool keep);
bool sent_kept(void);
u64 sent_now(void);
void sent_taken(u64 end);
u64 sent_most(void);
const Sent *sent_piece(u64 index);
const u32 *sent_copy(const Sent &piece);
u32 sent_changed(const Sent &piece);
std::vector<bool> sent_reused(u64 first, u64 end);
void sent_check(u64 batch, u64 first, u64 end);
void sent_seen(u64 batch, u64 first, u64 end, const Seen &seen);
void sent_print(u64 first);
const u32 *commands_cpu(DkGpuAddr at, u64 size, bool *lasting);
