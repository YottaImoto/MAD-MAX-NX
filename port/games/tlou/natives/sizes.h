#pragma once

#include "runtime.h"

void shadows_shrink(u64 targets);
u64 shadows_farthest(void);
bool shadows_end_near(void);
void sizes_changed(void);
void sizes_placed(void);
void vanish_frame(void);
