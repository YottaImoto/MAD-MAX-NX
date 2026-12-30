#include "draw.h"
#include "../../menu/panel.h"

#include <algorithm>
#include <math.h>
#include <stddef.h>
#include <string.h>

using AmdGpu::PrimitiveType;

bool state_known;
u64 states_kept;

namespace {

struct State {
    DkViewport view;
    DkScissor scissor;
    u32 upside_down;
    DkRasterizerState raster;
    float bias[3];
    u32 restart, restart_index;
    DkColorState color;
    DkColorWriteState writes;
    DkBlendState blends[8];
    float constants[4];
    DkDepthStencilState depth;
    u8 marks[2][3];
};

void alpha_factors_send(DkCmdBuf to, const State &state) {
    constexpr u32 ONE_WORD = 1u << 29 | 1u << 16, ALPHA_TARGET = 0x786, NEXT = 8;
    for (u32 k = 0; k < 8; ++k) {
        u32 factor = state.blends[k].dstAlphaBlendFactor;
        if (!(state.color.blendEnableMask >> k & 1) || factor == (u32)state.blends[k].dstColorBlendFactor) continue;
        u32 words[2] = {ONE_WORD | (ALPHA_TARGET + NEXT * k), (factor & 0x1F) | (factor & 0x20 ? 0xC000 : 0)};
        dkCmdBufReplayCmds(to, words, 2);
    }
}

void state_send(DkCmdBuf to, const State &state, u32 changed) {
    if (changed & 1) {
        DkViewportSwizzle axes = {DkSwizzle_PositiveX, state.upside_down ? DkSwizzle_NegativeY : DkSwizzle_PositiveY, DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
        dkCmdBufSetViewports(to, 0, &state.view, 1);
        dkCmdBufSetViewportSwizzles(to, 0, &axes, 1);
        dkCmdBufSetScissors(to, 0, &state.scissor, 1);
    }
    if (changed & 2) {
        dkCmdBufBindRasterizerState(to, &state.raster);
        dkCmdBufSetDepthBias(to, state.bias[0], state.bias[1], state.bias[2]);
        dkCmdBufSetPrimitiveRestart(to, state.restart, state.restart_index);
    }
    if (changed & 4) {
        dkCmdBufBindColorState(to, &state.color);
        dkCmdBufBindColorWriteState(to, &state.writes);
        if (state.color.blendEnableMask) {
            dkCmdBufBindBlendStates(to, 0, state.blends, 8);
            alpha_factors_send(to, state);
            dkCmdBufSetBlendConst(to, state.constants[0], state.constants[1], state.constants[2], state.constants[3]);
        }
    }
    if (changed & 8) {
        dkCmdBufSetStencil(to, DkFace_Front, state.marks[0][0], state.marks[0][1], state.marks[0][2]);
        dkCmdBufSetStencil(to, DkFace_Back, state.marks[1][0], state.marks[1][1], state.marks[1][2]);
        dkCmdBufBindDepthStencilState(to, &state.depth);
    }
}

DkBlendFactor factor(AmdGpu::BlendControl::BlendFactor value) {
    using F = AmdGpu::BlendControl::BlendFactor;
    switch (value) {
    case F::Zero: return DkBlendFactor_Zero;
    case F::SrcColor: return DkBlendFactor_SrcColor;
    case F::OneMinusSrcColor: return DkBlendFactor_InvSrcColor;
    case F::SrcAlpha: return DkBlendFactor_SrcAlpha;
    case F::OneMinusSrcAlpha: return DkBlendFactor_InvSrcAlpha;
    case F::DstAlpha: return DkBlendFactor_DstAlpha;
    case F::OneMinusDstAlpha: return DkBlendFactor_InvDstAlpha;
    case F::DstColor: return DkBlendFactor_DstColor;
    case F::OneMinusDstColor: return DkBlendFactor_InvDstColor;
    case F::SrcAlphaSaturate: return DkBlendFactor_SrcAlphaSaturate;
    case F::ConstantColor: return DkBlendFactor_ConstColor;
    case F::OneMinusConstantColor: return DkBlendFactor_InvConstColor;
    case F::Src1Color: return DkBlendFactor_Src1Color;
    case F::InvSrc1Color: return DkBlendFactor_InvSrc1Color;
    case F::Src1Alpha: return DkBlendFactor_Src1Alpha;
    case F::InvSrc1Alpha: return DkBlendFactor_InvSrc1Alpha;
    case F::ConstantAlpha: return DkBlendFactor_ConstAlpha;
    case F::OneMinusConstantAlpha: return DkBlendFactor_InvConstAlpha;
    default: return DkBlendFactor_One;
    }
}

DkBlendOp operation(AmdGpu::BlendControl::BlendFunc value) {
    static const DkBlendOp all[8] = {DkBlendOp_Add, DkBlendOp_Sub, DkBlendOp_Min, DkBlendOp_Max, DkBlendOp_RevSub, DkBlendOp_Add, DkBlendOp_Add, DkBlendOp_Add};
    return all[(u32)value];
}

DkStencilOp stencil(AmdGpu::StencilFunc value) {
    using S = AmdGpu::StencilFunc;
    switch (value) {
    case S::Zero: return DkStencilOp_Zero;
    case S::Ones: case S::ReplaceTest: case S::ReplaceOp: return DkStencilOp_Replace;
    case S::AddClamp: return DkStencilOp_Incr;
    case S::SubClamp: return DkStencilOp_Decr;
    case S::Invert: return DkStencilOp_Invert;
    case S::AddWrap: return DkStencilOp_IncrWrap;
    case S::SubWrap: return DkStencilOp_DecrWrap;
    default: return DkStencilOp_Keep;
    }
}

struct AlphaBlend {
    DkBlendOp op;
    DkBlendFactor source, target;
};

AlphaBlend alpha_blend(const AmdGpu::BlendControl &blend) {
    using B = AmdGpu::BlendControl;
    if (!blend.separate_alpha_blend) return {operation(blend.color_func), factor(blend.color_src_factor), factor(blend.color_dst_factor)};
    bool fades = blend.alpha_func == B::BlendFunc::ReverseSubtract && blend.alpha_src_factor == B::BlendFactor::DstAlpha && blend.alpha_dst_factor == B::BlendFactor::One;
    if (fades) return {DkBlendOp_Add, DkBlendFactor_Zero, DkBlendFactor_InvSrcAlpha};
    return {operation(blend.alpha_func), factor(blend.alpha_src_factor), factor(blend.alpha_dst_factor)};
}

void blend_set(State &state, const AmdGpu::Regs &registers, const Pass &pass) {
    DkColorState &color = state.color;
    DkColorWriteState &writes = state.writes;
    DkBlendState *blends = state.blends;
    dkColorStateDefaults(&color);
    writes.masks = 0;
    for (u32 k = 0; k < 8; ++k) {
        dkBlendStateDefaults(&blends[k]);
        if (!pass.colors[k].image) continue;
        const AmdGpu::ColorBuffer &target = registers.color_buffers[k];
        AmdGpu::CompMapping order = target.Swizzle();
        u32 given = registers.color_target_mask.GetMask(k) & registers.color_shader_mask.GetMask(k), mask = 0;
        AmdGpu::CompSwizzle from[4] = {order.r, order.g, order.b, order.a};
        for (u32 n = 0; n < 4; ++n)
            if ((u32)from[n] >= 4 && given >> ((u32)from[n] - 4) & 1) mask |= 1u << n;
        dkColorWriteStateSetMask(&writes, k, given == 15 ? 15 : mask);
        const AmdGpu::BlendControl &blend = registers.blend_control[k];
        if (!blend.enable || pass.colors[k].whole || target.info.blend_bypass) continue;
        dkColorStateSetBlendEnable(&color, k, true);
        AlphaBlend alpha = alpha_blend(blend);
        dkBlendStateSetOps(&blends[k], operation(blend.color_func), alpha.op);
        dkBlendStateSetFactors(&blends[k], factor(blend.color_src_factor), factor(blend.color_dst_factor), alpha.source, alpha.target);
    }
    memcpy(state.constants, &registers.blend_constants[0], sizeof state.constants);
}

void depth_set(State &all, const AmdGpu::Regs &registers, const Pass &pass) {
    const AmdGpu::DepthControl &control = registers.depth_control;
    DkDepthStencilState &state = all.depth;
    dkDepthStencilStateDefaults(&state);
    state.depthTestEnable = pass.depth.image && control.depth_enable;
    state.depthWriteEnable = state.depthTestEnable && pass.depth_write;
    state.depthCompareOp = (DkCompareOp)((u32)control.depth_func + 1);
    state.stencilTestEnable = pass.depth.image && pass.stencil && control.stencil_enable;
    if (state.stencilTestEnable) {
        const auto &ops = registers.stencil_control;
        state.stencilFrontFailOp = stencil(ops.stencil_fail_front);
        state.stencilFrontPassOp = stencil(ops.stencil_zpass_front);
        state.stencilFrontDepthFailOp = stencil(ops.stencil_zfail_front);
        state.stencilFrontCompareOp = (DkCompareOp)((u32)control.stencil_ref_func + 1);
        bool two = control.backface_enable;
        state.stencilBackFailOp = two ? stencil(ops.stencil_fail_back) : state.stencilFrontFailOp;
        state.stencilBackPassOp = two ? stencil(ops.stencil_zpass_back) : state.stencilFrontPassOp;
        state.stencilBackDepthFailOp = two ? stencil(ops.stencil_zfail_back) : state.stencilFrontDepthFailOp;
        state.stencilBackCompareOp = two ? (DkCompareOp)((u32)control.stencil_bf_func + 1) : state.stencilFrontCompareOp;
        auto reference = [](const AmdGpu::StencilRefMask &mask, AmdGpu::StencilFunc function) -> u8 { return (u8)(function == AmdGpu::StencilFunc::ReplaceOp ? mask.stencil_op_val : function == AmdGpu::StencilFunc::Ones ? 255 : mask.stencil_test_val); };
        const auto &front = registers.stencil_ref_front, &back = two ? registers.stencil_ref_back : registers.stencil_ref_front;
        u8 marks[2][3] = {{(u8)front.stencil_write_mask, reference(front, ops.stencil_zpass_front), (u8)front.stencil_mask},
                          {(u8)back.stencil_write_mask, reference(back, two ? ops.stencil_zpass_back : ops.stencil_zpass_front), (u8)back.stencil_mask}};
        memcpy(all.marks, marks, sizeof marks);
    }
}

}

DkPrimitive primitive(PrimitiveType type) {
    switch (type) {
    case PrimitiveType::PointList: return DkPrimitive_Points;
    case PrimitiveType::LineList: return DkPrimitive_Lines;
    case PrimitiveType::LineStrip: return DkPrimitive_LineStrip;
    case PrimitiveType::LineLoop: return DkPrimitive_LineLoop;
    case PrimitiveType::TriangleStrip: return DkPrimitive_TriangleStrip;
    case PrimitiveType::TriangleFan: return DkPrimitive_TriangleFan;
    case PrimitiveType::QuadList: return DkPrimitive_Quads;
    case PrimitiveType::QuadStrip: return DkPrimitive_QuadStrip;
    case PrimitiveType::Polygon: return DkPrimitive_Polygon;
    default: return DkPrimitive_Triangles;
    }
}

void state_set(const AmdGpu::Regs &registers, const Pass &pass) {
    static State last;
    State state;
    memset(&state, 0, sizeof state);
    const AmdGpu::ViewportBounds &port = registers.viewports[0];
    DkViewport &view = state.view;
    view = {0, 0, 16384, 16384, 0, 1};
    bool upside_down = false;
    if (!registers.IsClipDisabled()) {
        view.x = port.xoffset - port.xscale;
        view.width = 2 * port.xscale;
        view.y = port.yoffset - fabsf(port.yscale);
        view.height = 2 * fabsf(port.yscale);
        upside_down = port.yscale > 0;
    }
    float scale = registers.viewport_control.zscale_enable ? port.zscale : 1, offset = registers.viewport_control.zoffset_enable ? port.zoffset : 0;
    bool symmetric = registers.clipper_control.clip_space == AmdGpu::ClipSpace::MinusWToW;
    view.near = std::clamp(symmetric ? offset - scale : offset, 0.0f, 1.0f);
    view.far = std::clamp(offset + scale, 0.0f, 1.0f);
    state.upside_down = upside_down;
    s32 left = std::max<s32>(registers.screen_scissor.top_left_x, 0), top = std::max<s32>(registers.screen_scissor.top_left_y, 0), right = registers.screen_scissor.bottom_right_x, bottom = registers.screen_scissor.bottom_right_y;
    s32 shift_x = registers.window_scissor.window_offset_disable ? 0 : registers.window_offset.window_x_offset, shift_y = registers.window_scissor.window_offset_disable ? 0 : registers.window_offset.window_y_offset;
    auto cut = [&](const AmdGpu::ViewportScissor &area, s32 x, s32 y) {
        left = std::max<s32>(left, area.top_left_x + x);
        top = std::max<s32>(top, area.top_left_y + y);
        right = std::min<s32>(right, area.bottom_right_x + x);
        bottom = std::min<s32>(bottom, area.bottom_right_y + y);
    };
    cut(registers.window_scissor, shift_x, shift_y);
    cut(registers.generic_scissor, 0, 0);
    if (registers.mode_control.vport_scissor_enable) cut(registers.viewport_scissors[0], 0, 0);
    if (pass.colors[0].image && pass.colors[0].image->sharp_screen && !pass.depth.image) {
        const Image *sc = pass.colors[0].image;
        float sx = (float)SCREEN_WIDTH / (float)sc->surface.width;
        float sy = (float)SCREEN_HEIGHT / (float)sc->surface.height;
        view.x *= sx;
        view.width *= sx;
        view.y *= sy;
        view.height *= sy;
        left = (s32)lroundf((float)left * sx);
        top = (s32)lroundf((float)top * sy);
        right = (s32)lroundf((float)right * sx);
        bottom = (s32)lroundf((float)bottom * sy);
    }
    right = std::min(right, (s32)pass.width);
    bottom = std::min(bottom, (s32)pass.height);
    if (left >= right || top >= bottom) left = top = 0, right = bottom = 1;
    state.scissor = {(u32)left, (u32)top, (u32)(right - left), (u32)(bottom - top)};
    const AmdGpu::PolygonControl &polygon = registers.polygon_control;
    DkRasterizerState &raster = state.raster;
    dkRasterizerStateDefaults(&raster);
    raster.fillRectangleEnable = registers.primitive_type == PrimitiveType::RectList;
    raster.cullMode = raster.fillRectangleEnable ? DkFace_None : (DkFace)((polygon.cull_front ? 1 : 0) | (polygon.cull_back ? 2 : 0));
    raster.frontFace = polygon.front_face == AmdGpu::FrontFace::Clockwise ? DkFrontFace_CW : DkFrontFace_CCW;
    raster.provokingVertex = DkProvokingVertex_First;
    raster.depthClampEnable = !registers.clipper_control.ZclipEnable();
    if (polygon.NeedsBias()) {
        bool front = polygon.enable_polygon_offset_front;
        raster.depthBiasEnableMask = DkPolygonFlag_All;
        state.bias[0] = front ? registers.poly_offset.front_offset : registers.poly_offset.back_offset;
        state.bias[1] = registers.poly_offset.depth_bias;
        state.bias[2] = (front ? registers.poly_offset.front_scale : registers.poly_offset.back_scale) / 16;
    }
    state.restart = registers.enable_primitive_restart & 1;
    state.restart_index = state.restart ? registers.primitive_restart_index : 0;
    blend_set(state, registers, pass);
    depth_set(state, registers, pass);
    static u32 diag_draws;
    if (diag_draws < 12) {
        ++diag_draws;
        say("state#%u: pass %ux%u view=(%.0f,%.0f %.0fx%.0f z=%.2f..%.2f flip=%u) sc=(%u,%u %ux%u) raw=(scr=%d,%d win=%u,%u gen=%u,%u) mask=%#x prim=%u cull=%u depth=%u",
            diag_draws, pass.width, pass.height, view.x, view.y, view.width, view.height, view.near, view.far, state.upside_down,
            state.scissor.x, state.scissor.y, state.scissor.width, state.scissor.height,
            registers.screen_scissor.bottom_right_x, registers.screen_scissor.bottom_right_y,
            registers.window_scissor.bottom_right_x, registers.window_scissor.bottom_right_y,
            registers.generic_scissor.bottom_right_x, registers.generic_scissor.bottom_right_y,
            state.writes.masks, (u32)registers.primitive_type, (u32)state.raster.cullMode, (u32)state.depth.depthTestEnable);
    }
    if (state_known && !memcmp(&state, &last, sizeof state)) return void(++states_kept);
    bool all = !state_known;
    u32 changed = 0;
    if (all || memcmp(&state.view, &last.view, offsetof(State, raster) - offsetof(State, view))) changed |= 1;
    if (all || memcmp(&state.raster, &last.raster, offsetof(State, color) - offsetof(State, raster))) changed |= 2;
    if (all || memcmp(&state.color, &last.color, offsetof(State, depth) - offsetof(State, color))) changed |= 4;
    if (all || memcmp(&state.depth, &last.depth, sizeof state - offsetof(State, depth))) changed |= 8;
    last = state;
    state_known = true;
    put([=](DkCmdBuf to) { state_send(to, state, changed); });
}
