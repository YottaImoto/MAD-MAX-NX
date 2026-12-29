#pragma once

#include "../pm4/numbers.h"

enum { PACK_MARK = 0x34415053, PACK_DICTIONARY = 65536, PACK_MAKER = 64, PACK_LEVELS = 31, PACK_LEVEL_NAME = 32 };

#define PACK_RARE (1u << PACK_LEVELS)
#define PACK_ENTRY 456
#define PACK_QUOTED(value) #value
#define PACK_TEXT(value) PACK_QUOTED(value)

enum { PACK_TEXTURES = 32, PACK_STORAGE = 8, PACK_BUFFERS = 32, PACK_BOUND = 16, PACK_REST = 1, PACK_FLAT = 2, PACK_SCRATCH = 32768, PACK_POINTER = 0xFFFF };

typedef struct {
    u32 mark, entry_size, programs, dictionary;
    u64 variants, bytes;
    char maker[PACK_MAKER], levels[PACK_LEVELS][PACK_LEVEL_NAME];
    u32 scene, zero;
} PackHead;

#define PACK_PLACE(program_at, inside) ((u64)(program_at) << 24 | (inside))

typedef struct {
    u64 hash, whole, at;
    u32 stage, variants, packed, plain, levels, scene;
} PackProgram;

typedef struct {
    u64 hash, whole, blob_at, code_at, fast_at;
    u32 stage, variant, blob_size, code_size, fast_size, split, wide, push, flat, words, idle, table_slot, table_from, table_words, rated, texture_count, storage_count, buffer_count, scene;
    u16 textures[PACK_TEXTURES][2], storage[PACK_STORAGE], buffers[PACK_BUFFERS], constants[PACK_BUFFERS][2];
} PackEntry;

static_assert(sizeof(PackEntry) == PACK_ENTRY, "the layout of a pack changed");
