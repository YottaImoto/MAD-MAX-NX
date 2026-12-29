#pragma once

#include <vector>

#include "../pm4/numbers.h"
#include "../shader/pack.h"

void library_start(void);
const PackProgram *library_find(u64 whole, u32 stage);
std::vector<const PackProgram *> library_similar(u64 hash, u32 stage);
std::vector<u8> library_take(const PackProgram *program);
void library_scene(void);
void library_print(void);
