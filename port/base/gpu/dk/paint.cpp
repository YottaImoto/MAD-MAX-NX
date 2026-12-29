#include "paint.h"

#include "../stretch/generated/switch.h"
#include "draw.h"

namespace {

constexpr u32 SIZES = 5;

const DkShader *screen;
u32 linear;

DkImageView image_view(u64 image) {
    DkImageView view;
    dkImageViewDefaults(&view, (const DkImage *)image);
    view.type = DkImageType_2D;
    view.layerCount = view.mipLevelCount = 1;
    return view;
}

void targets_bind(DkCmdBuf list, const Paint &what) {
    DkImageView views[2], mask;
    const DkImageView *targets[2];
    u32 count = 0;
    for (const PaintTarget &to : what.to)
        if (to.view) views[count] = to.view(to.detail), targets[count] = &views[count], ++count;
    if (what.mask.view) mask = what.mask.view(what.mask.detail);
    dkCmdBufBindRenderTargets(list, targets, count, what.mask.view ? &mask : NULL);
}

void state_bind(DkCmdBuf list, const Paint &what) {
    float width = (float)what.width, height = (float)what.height, depth = what.depth;
    DkViewport view = what.marks ? DkViewport{0, 0, width, height, 0, 1} : DkViewport{0, 0, width, height, depth, depth};
    DkViewportSwizzle axes = {DkSwizzle_PositiveX, DkSwizzle_PositiveY, DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
    DkScissor area = {0, 0, what.width, what.height};
    DkRasterizerState raster;
    DkColorState color;
    DkColorWriteState writes;
    DkDepthStencilState tests;
    dkRasterizerStateDefaults(&raster);
    dkColorStateDefaults(&color);
    dkColorWriteStateDefaults(&writes);
    dkDepthStencilStateDefaults(&tests);
    raster.cullMode = DkFace_None;
    tests.depthTestEnable = what.mask.view != nullptr;
    tests.depthWriteEnable = what.marks;
    tests.depthCompareOp = what.marks ? DkCompareOp_Always : DkCompareOp_Less;
    tests.stencilTestEnable = 0;
    dkCmdBufSetViewports(list, 0, &view, 1);
    dkCmdBufSetViewportSwizzles(list, 0, &axes, 1);
    dkCmdBufSetScissors(list, 0, &area, 1);
    dkCmdBufBindRasterizerState(list, &raster);
    dkCmdBufSetPrimitiveRestart(list, false, 0);
    dkCmdBufBindColorState(list, &color);
    dkCmdBufBindColorWriteState(list, &writes);
    dkCmdBufBindDepthStencilState(list, &tests);
}

}

void paint_start(void) {
    if (screen) return;
    screen = code_own(screen_code, sizeof screen_code);
    DkSampler about;
    dkSamplerDefaults(&about);
    about.minFilter = about.magFilter = DkFilter_Linear;
    about.wrapMode[0] = about.wrapMode[1] = about.wrapMode[2] = DkWrapMode_ClampToEdge;
    linear = descriptor_sampler(about);
}

u32 paint_sampler(void) { return linear; }

PaintTarget paint_image(const DkImage *image) { return {image_view, (u64)image}; }

void paint_wait(void) {
    put([](DkCmdBuf list) { dkCmdBufBarrier(list, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Zcull); });
}

void paint(const Paint &what) {
    DkGpuAddr values = upload(&what.sizes, sizeof what.sizes).gpu;
    gpu_stamp(what.name, 0, what.width, what.height);
    put([=](DkCmdBuf list) {
        const DkShader *codes[2] = {screen, what.shader};
        targets_bind(list, what);
        state_bind(list, what);
        if (what.clears) dkCmdBufClearColorFloat(list, 0, DkColorMask_RGBA, 0, 0, 0, 0);
        dkCmdBufBindShaders(list, DkStageFlag_GraphicsMask, codes, 2);
        dkCmdBufBindUniformBuffer(list, DkStage_Fragment, SIZES, values, 256);
        dkCmdBufBindTextures(list, DkStage_Fragment, 0, what.from, what.pictures);
        dkCmdBufDraw(list, DkPrimitive_Triangles, 3, 1, 0, 0);
    }, call_add({.kind = CALL_SCREEN, .width = what.width, .height = what.height}));
}

void paint_end(void) {
    state_known = false;
    pass_forget();
}
