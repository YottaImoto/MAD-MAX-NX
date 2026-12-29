#pragma once

#include "runtime.h"

void blur_return(void);
void scene_again(void);
void scene_screen(u64 *width, u64 *height);
void scene_target_size(u64 target, u64 *width, u64 *height);
void scene_target_made(u64 targets, u64 device, u64 heap, u64 target, u64 width, u64 height, u64 rsp, Thread *c);
