#pragma once

#include <math.h>

enum StretchKind { STRETCH_OFF, STRETCH_FSR_LITE, STRETCH_FSR_FULL, STRETCH_MAKO, STRETCH_KINDS };

struct StretchSizes {
    float texel[2], ratio[2], strength, flatness, rest[2];
};

constexpr float STRETCH_FLATNESS = 1.0f / 32, STRETCH_SOFT = 2, MAKO_STRENGTH = 0.8f, RCAS_STOPS = 0.25f;

inline StretchSizes easu_sizes(u32 kind, float width, float height, float to_width, float to_height) {
    return {{1 / width, 1 / height}, {width / to_width, height / to_height}, 0, kind == STRETCH_OFF ? STRETCH_SOFT : STRETCH_FLATNESS, {}};
}

inline StretchSizes mako_sizes(float width, float height) {
    return {{1 / width, 1 / height}, {width, height}, MAKO_STRENGTH, STRETCH_FLATNESS, {}};
}

inline StretchSizes rcas_sizes(void) { return {{}, {}, exp2f(-RCAS_STOPS), STRETCH_FLATNESS, {}}; }
