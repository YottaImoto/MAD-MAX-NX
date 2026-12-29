#pragma once

#include "calls.h"

#include "../pm4/late.h"
#include "../pm4/far.h"

struct Target {
    Image *image;
    DkImageView view;
    DkImageFormat format;
    bool clear, whole;
    float color[4];
};

struct Pass {
    Target colors[8], depth;
    bool stencil, depth_write;
    float clear_depth;
    u32 clear_stencil, width, height;

    bool only_depth(void) const {
        for (const Target &color : colors)
            if (color.image) return false;
        return depth.image;
    }
    bool shadow(void) const { return !stencil && only_depth(); }
};

struct Bound {
    u32 images[128][16];
    std::vector<Image *> written, sampled;
};

extern Late<Stage> late;
extern bool state_known;
extern u64 states_kept, constants_copied, sharing;

void textures_prepare(Stage &stage, Bound &bound);
bool stage_bind(const GpuState *state, Stage &stage, const Bound &bound, DkStage where, u32 groups, bool sharp);

const Pass *targets_find(const GpuState *state);
bool pass_continues(const Pass &pass, const Bound *bounds);
void pass_begin(const Pass &pass);
void clears_only(const Pass &pass);
void layers_settle(const Bound &bound);

DkPrimitive primitive(AmdGpu::PrimitiveType type);
void state_set(const AmdGpu::Regs &registers, const Pass &pass);
