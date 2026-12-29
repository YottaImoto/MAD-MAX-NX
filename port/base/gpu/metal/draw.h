#pragma once

#include "metal.h"

#include "../pm4/late.h"
#include "../pm4/far.h"

struct Target {
    Image *image;
    id<MTLTexture> texture;
    MTLPixelFormat format;
    bool clear;
    MTLClearColor color;
};

struct Pass {
    Target colors[8], depth;
    bool stencil, depth_write;
    double clear_depth;
    u32 clear_stencil, width, height;

    bool only_depth(void) const {
        for (const Target &color : colors)
            if (color.image) return false;
        return depth.image;
    }
    bool shadow(void) const { return !stencil && only_depth(); }
};

enum { KIND_PLAIN, KIND_CAPTURE, KIND_EXPAND };

struct Bound {
    id<MTLTexture> textures[128];
    std::vector<Image *> written, sampled;
};

extern id<MTLRenderCommandEncoder> encoder;
extern Hazards hazards;
extern u64 drawn;
extern Late<Stage> late;

bool targets_find(const GpuState *state, Pass &pass);
bool pass_continues(const Pass &pass, const Bound *bounds);
void pass_begin(const Pass &pass);
void pass_samples(const Pass &pass, const Bound *bounds);
void clears_only(const Pass &pass);
void layers_settle(const Bound &bound);

MTLPrimitiveType primitive(AmdGpu::PrimitiveType type);
id<MTLRenderPipelineState> pipeline(const AmdGpu::Regs &registers, const Pass &pass, Built *vertex, Built *fragment, u32 kind, MTLPrimitiveTopologyClass shape);
void state_set(const AmdGpu::Regs &registers, const Pass &pass);
