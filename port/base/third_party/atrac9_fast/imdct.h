#pragma once

#include "structures.h"

void InitImdct(int frameBits);
void RunImdct(Mdct* mdct, const float* input, short* output);
