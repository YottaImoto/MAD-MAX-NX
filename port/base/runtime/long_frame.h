#pragma once

#include "../gpu/pm4/numbers.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { BESIDE_READ, BESIDE_READ_TIME, BESIDE_THREADS, BESIDE_SHADERS, BESIDE_SHADER_TIME, BESIDE_IMAGES, BESIDE_CHUNKS, BESIDE_BLOCKS, BESIDE_JOURNAL, BESIDE_PROFILE, BESIDE_GPU_WAIT, BESIDES } Beside;

void beside(Beside what, u64 more);
void picture_held(u32 refreshes);
void long_frame_look(void);

#ifdef __cplusplus
}
#endif
