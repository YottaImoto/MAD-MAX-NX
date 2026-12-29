#pragma once

#include "../stretch/stretch.h"

enum SmoothKind { SMOOTH_OFF, SMOOTH_GAME, SMOOTH_SMAA, SMOOTH_KINDS };

constexpr float SMOOTH_MOST = 0.1f, SMOOTH_LEAST = 0.04f, SMOOTH_SHARE = 0.5f, SMOOTH_ON_EDGES = 0.75f, SMOOTH_NEAR_EDGES = 0.25f;

inline StretchSizes smooth_sizes(float width, float height) { return {{1 / width, 1 / height}, {width, height}, SMOOTH_MOST, SMOOTH_LEAST, {SMOOTH_SHARE}}; }
