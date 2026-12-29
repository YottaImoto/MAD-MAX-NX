#pragma once

#include "dk.h"

constexpr u32 GENERATOR_PICTURES = 2, GENERATOR_WAYS = 2;

struct GeneratorPictures {
    const DkImage *scenes[GENERATOR_PICTURES], *made[GENERATOR_PICTURES];
};

bool generator_start(u32 way, const GeneratorPictures &pictures);
u32 generator_turn(void);
bool generator_make(void);
bool generator_skip(void);
