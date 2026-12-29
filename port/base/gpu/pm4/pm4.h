#pragma once

#include "render.h"
#include "runtime.h"

enum {
    OP_NOP = 0x10, OP_SET_BASE = 0x11, OP_CLEAR_STATE = 0x12, OP_INDEX_BUFFER_SIZE = 0x13, OP_DISPATCH_DIRECT = 0x15, OP_DISPATCH_INDIRECT = 0x16,
    OP_DRAW_INDIRECT = 0x24, OP_DRAW_INDEX_INDIRECT = 0x25, OP_INDEX_BASE = 0x26, OP_DRAW_INDEX_2 = 0x27, OP_CONTEXT_CONTROL = 0x28,
    OP_INDEX_TYPE = 0x2A, OP_DRAW_INDIRECT_MULTI = 0x2C, OP_DRAW_INDEX_AUTO = 0x2D, OP_NUM_INSTANCES = 0x2F, OP_INDIRECT_CONSTANTS = 0x33,
    OP_DRAW_INDEX_OFFSET_2 = 0x35, OP_WRITE_DATA = 0x37, OP_DRAW_INDEX_INDIRECT_MULTI = 0x38, OP_WAIT_REG_MEM = 0x3C, OP_INDIRECT = 0x3F,
    OP_COPY_DATA = 0x40, OP_PFP_SYNC_ME = 0x42, OP_SURFACE_SYNC = 0x43, OP_EVENT_WRITE = 0x46, OP_EVENT_WRITE_EOP = 0x47, OP_EVENT_WRITE_EOS = 0x48,
    OP_RELEASE_MEM = 0x49, OP_DMA_DATA = 0x50, OP_ACQUIRE_MEM = 0x58, OP_REWIND = 0x59, OP_SET_CONFIG = 0x68, OP_SET_CONTEXT = 0x69,
    OP_SET_SHADER = 0x76, OP_SET_UCONFIG = 0x79, OP_LOAD_CONST_RAM = 0x80, OP_WRITE_CONST_RAM = 0x81, OP_DUMP_CONST_RAM = 0x83,
    OP_INCREMENT_CE = 0x84, OP_INCREMENT_DE = 0x85, OP_WAIT_CE = 0x86, OP_WAIT_DE_DIFF = 0x88, OP_DRAW_INDEX_INDIRECT_COUNT_MULTI = 0x9D,
};

enum { FLIP_MARK = 0x68750777, COMPUTE_QUEUES = 64 };

typedef struct {
    u64 draws, dispatches, waits, labels, copies, copied, counters, samples, samples_found, words, unknown;
} GpuCounters;

static inline u32 pm4_header(u32 operation, u32 body, bool compute) { return 3u << 30 | (body - 1) << 16 | operation << 8 | (u32)compute << 1; }

void gpu_submit_graphics(const u32 *commands, u32 words, const u32 *constants, u32 constant_words);
void gpu_submit_flip(i32 index, i64 argument);
void gpu_submit_scene(u32 width, u32 height);
void gpu_submit_compute(u32 queue, const u32 *commands, u32 words);
void gpu_wait_idle(void);
u32 gpu_map_compute(u32 pipe, u64 ring, u32 words, u32 *read_pointer);
void gpu_unmap_compute(u32 queue);
void gpu_ring(u32 queue, u32 offset);
u64 gpu_clock(void);
u64 gpu_draws(void);
void gpu_print(void);
void gpu_stuck(void);
bool video_screen(i32 index, Screen *out);
u64 *video_labels(void);
i32 video_submit(i32 index, i64 argument);
