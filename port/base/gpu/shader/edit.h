#pragma once

#include "../pm4/numbers.h"

typedef struct {
    u64 hash;
    u32 word, before, after;
} ShaderEdit;

typedef struct {
    u32 word;
    bool down, inverse;
} SceneNumber;

#ifdef __cplusplus
extern "C" {
#endif
extern const ShaderEdit shader_edits[];
extern const u32 shader_edit_count;
extern const SceneNumber scene_numbers[];
extern const u32 scene_number_count;
extern const u32 scene_sizes[];
extern const u32 scene_size_count;
#ifdef __cplusplus
}
#endif

static inline const SceneNumber *scene_number(u32 word) {
    for (const SceneNumber *number = scene_numbers; number < scene_numbers + scene_number_count; ++number)
        if (number->word == word) return number;
    return 0;
}

static inline u32 scene_word(const SceneNumber *number, u32 scene) {
    float side = (float)(number->down ? scene & 0xFFFF : scene >> 16) / 4, value = number->inverse ? 1 / side : side;
    u32 word;
    __builtin_memcpy(&word, &value, sizeof word);
    return word;
}

static inline void scene_fit(u32 *words, u64 count, u32 scene) {
    for (u32 *word = words; word < words + count; ++word) {
        const SceneNumber *number = scene_number(*word);
        if (number) *word = scene_word(number, scene);
    }
}

static inline bool shader_edit(u64 hash, u64 code, u64 at, void *out, u64 size) {
    bool expected = true;
    for (const ShaderEdit *edit = shader_edits; edit < shader_edits + shader_edit_count; ++edit) {
        u64 from = code + 4ull * edit->word;
        if (edit->hash != hash || from < at || from + 4 > at + size) continue;
        u32 *word = (u32 *)((u8 *)out + (from - at));
        if (*word == edit->before) *word = edit->after;
        else expected = false;
    }
    return expected;
}
