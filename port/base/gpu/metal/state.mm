#include "draw.h"

#include <string.h>
#include <unordered_map>

using AmdGpu::PrimitiveType;

namespace {

struct PipelineKey {
    u64 vertex, fragment;
    u32 formats[8], blends[8], depth, masks, kind;
    bool operator==(const PipelineKey &other) const { return !memcmp(this, &other, sizeof *this); }
};

struct KeyHash {
    size_t operator()(const PipelineKey &key) const {
        u64 hash = 0xCBF29CE484222325ull;
        for (size_t k = 0; k < sizeof key / 4; ++k) hash = (hash ^ ((const u32 *)&key)[k]) * 0x100000001B3ull;
        return hash;
    }
};

std::unordered_map<PipelineKey, id<MTLRenderPipelineState>, KeyHash> pipelines;
std::unordered_map<u64, id<MTLDepthStencilState>> depth_states;

MTLBlendFactor factor(AmdGpu::BlendControl::BlendFactor value) {
    using F = AmdGpu::BlendControl::BlendFactor;
    switch (value) {
    case F::Zero: return MTLBlendFactorZero;
    case F::SrcColor: return MTLBlendFactorSourceColor;
    case F::OneMinusSrcColor: return MTLBlendFactorOneMinusSourceColor;
    case F::SrcAlpha: return MTLBlendFactorSourceAlpha;
    case F::OneMinusSrcAlpha: return MTLBlendFactorOneMinusSourceAlpha;
    case F::DstAlpha: return MTLBlendFactorDestinationAlpha;
    case F::OneMinusDstAlpha: return MTLBlendFactorOneMinusDestinationAlpha;
    case F::DstColor: return MTLBlendFactorDestinationColor;
    case F::OneMinusDstColor: return MTLBlendFactorOneMinusDestinationColor;
    case F::SrcAlphaSaturate: return MTLBlendFactorSourceAlphaSaturated;
    case F::ConstantColor: return MTLBlendFactorBlendColor;
    case F::OneMinusConstantColor: return MTLBlendFactorOneMinusBlendColor;
    case F::Src1Color: return MTLBlendFactorSource1Color;
    case F::InvSrc1Color: return MTLBlendFactorOneMinusSource1Color;
    case F::Src1Alpha: return MTLBlendFactorSource1Alpha;
    case F::InvSrc1Alpha: return MTLBlendFactorOneMinusSource1Alpha;
    case F::ConstantAlpha: return MTLBlendFactorBlendAlpha;
    case F::OneMinusConstantAlpha: return MTLBlendFactorOneMinusBlendAlpha;
    default: return MTLBlendFactorOne;
    }
}

MTLBlendOperation operation(AmdGpu::BlendControl::BlendFunc value) {
    static const MTLBlendOperation all[8] = {MTLBlendOperationAdd, MTLBlendOperationSubtract, MTLBlendOperationMin, MTLBlendOperationMax, MTLBlendOperationReverseSubtract};
    return all[(u32)value];
}

MTLStencilOperation stencil(AmdGpu::StencilFunc value) {
    using S = AmdGpu::StencilFunc;
    switch (value) {
    case S::Zero: return MTLStencilOperationZero;
    case S::Ones: case S::ReplaceTest: case S::ReplaceOp: return MTLStencilOperationReplace;
    case S::AddClamp: return MTLStencilOperationIncrementClamp;
    case S::SubClamp: return MTLStencilOperationDecrementClamp;
    case S::Invert: return MTLStencilOperationInvert;
    case S::AddWrap: return MTLStencilOperationIncrementWrap;
    case S::SubWrap: return MTLStencilOperationDecrementWrap;
    default: return MTLStencilOperationKeep;
    }
}

void depth_set(const AmdGpu::Regs &registers, const Pass &pass) {
    const AmdGpu::DepthControl &control = registers.depth_control;
    u32 raw[3];
    memcpy(&raw[0], &control, 4);
    memcpy(&raw[1], &registers.stencil_control, 4);
    raw[2] = registers.stencil_ref_front.stencil_mask | registers.stencil_ref_front.stencil_write_mask << 8 | registers.stencil_ref_back.stencil_mask << 16 | (u32)registers.stencil_ref_back.stencil_write_mask << 24;
    if (!pass.depth.texture) raw[0] = raw[1] = raw[2] = 0;
    if (pass.depth.texture && !pass.depth_write) raw[0] &= ~4u;
    u64 key = ((raw[0] * 0x9E3779B97F4A7C15ull) ^ raw[1]) * 0x9E3779B97F4A7C15ull ^ raw[2];
    __strong id<MTLDepthStencilState> &have = depth_states[key];
    if (!have) {
        MTLDepthStencilDescriptor *about = [MTLDepthStencilDescriptor new];
        if (raw[0] & 2) {
            about.depthCompareFunction = (MTLCompareFunction)control.depth_func;
            about.depthWriteEnabled = raw[0] >> 2 & 1;
        }
        if (raw[0] & 1 && pass.stencil) {
            MTLStencilDescriptor *front = [MTLStencilDescriptor new];
            front.stencilCompareFunction = (MTLCompareFunction)control.stencil_ref_func;
            front.stencilFailureOperation = stencil(registers.stencil_control.stencil_fail_front);
            front.depthStencilPassOperation = stencil(registers.stencil_control.stencil_zpass_front);
            front.depthFailureOperation = stencil(registers.stencil_control.stencil_zfail_front);
            front.readMask = registers.stencil_ref_front.stencil_mask;
            front.writeMask = registers.stencil_ref_front.stencil_write_mask;
            about.frontFaceStencil = front;
            about.backFaceStencil = front;
            if (control.backface_enable) {
                MTLStencilDescriptor *back = [MTLStencilDescriptor new];
                back.stencilCompareFunction = (MTLCompareFunction)control.stencil_bf_func;
                back.stencilFailureOperation = stencil(registers.stencil_control.stencil_fail_back);
                back.depthStencilPassOperation = stencil(registers.stencil_control.stencil_zpass_back);
                back.depthFailureOperation = stencil(registers.stencil_control.stencil_zfail_back);
                back.readMask = registers.stencil_ref_back.stencil_mask;
                back.writeMask = registers.stencil_ref_back.stencil_write_mask;
                about.backFaceStencil = back;
            }
        }
        have = [device newDepthStencilStateWithDescriptor:about];
    }
    [encoder setDepthStencilState:have];
    auto reference = [](const AmdGpu::StencilRefMask &mask, AmdGpu::StencilFunc function) -> u32 { return function == AmdGpu::StencilFunc::ReplaceOp ? mask.stencil_op_val : function == AmdGpu::StencilFunc::Ones ? 255 : mask.stencil_test_val; };
    [encoder setStencilFrontReferenceValue:reference(registers.stencil_ref_front, registers.stencil_control.stencil_zpass_front)
                        backReferenceValue:reference(control.backface_enable ? registers.stencil_ref_back : registers.stencil_ref_front, control.backface_enable ? registers.stencil_control.stencil_zpass_back : registers.stencil_control.stencil_zpass_front)];
}

}

MTLPrimitiveType primitive(PrimitiveType type) {
    switch (type) {
    case PrimitiveType::PointList: return MTLPrimitiveTypePoint;
    case PrimitiveType::LineList: return MTLPrimitiveTypeLine;
    case PrimitiveType::LineStrip: case PrimitiveType::LineLoop: return MTLPrimitiveTypeLineStrip;
    case PrimitiveType::TriangleStrip: case PrimitiveType::QuadStrip: return MTLPrimitiveTypeTriangleStrip;
    default: return MTLPrimitiveTypeTriangle;
    }
}

id<MTLRenderPipelineState> pipeline(const AmdGpu::Regs &registers, const Pass &pass, Built *vertex, Built *fragment, u32 kind, MTLPrimitiveTopologyClass shape) {
    PipelineKey key = {};
    key.vertex = vertex->number;
    key.fragment = fragment ? fragment->number : 0;
    key.kind = kind | (u32)shape << 8;
    key.depth = (u32)pass.depth.format;
    for (u32 k = 0; k < 8; ++k) {
        if (!pass.colors[k].texture) continue;
        key.formats[k] = (u32)pass.colors[k].format;
        memcpy(&key.blends[k], &registers.blend_control[k], 4);
        key.masks |= (registers.color_target_mask.GetMask(k) & registers.color_shader_mask.GetMask(k)) << 4 * k;
    }
    auto found = pipelines.find(key);
    if (found != pipelines.end()) return found->second;
    MTLRenderPipelineDescriptor *about = [MTLRenderPipelineDescriptor new];
    about.vertexFunction = kind == KIND_CAPTURE ? vertex->capture : kind == KIND_EXPAND ? vertex->expand : vertex->function;
    about.rasterizationEnabled = kind != KIND_CAPTURE;
    about.inputPrimitiveTopology = shape;
    if (kind != KIND_CAPTURE && fragment) about.fragmentFunction = fragment->function;
    for (u32 k = 0; k < 8; ++k) {
        if (!key.formats[k]) continue;
        MTLRenderPipelineColorAttachmentDescriptor *color = about.colorAttachments[k];
        color.pixelFormat = (MTLPixelFormat)key.formats[k];
        const AmdGpu::ColorBuffer &target = registers.color_buffers[k];
        AmdGpu::CompMapping order = target.Swizzle();
        u32 given = key.masks >> 4 * k & 15, mask = 0;
        AmdGpu::CompSwizzle from[4] = {order.r, order.g, order.b, order.a};
        for (u32 n = 0; n < 4; ++n)
            if ((u32)from[n] >= 4 && given >> ((u32)from[n] - 4) & 1) mask |= 8 >> n;
        color.writeMask = given == 15 ? MTLColorWriteMaskAll : (MTLColorWriteMask)mask;
        const AmdGpu::BlendControl &blend = registers.blend_control[k];
        AmdGpu::NumberFormat number = target.GetNumberFmt();
        if (!blend.enable || number == AmdGpu::NumberFormat::Uint || number == AmdGpu::NumberFormat::Sint || target.info.blend_bypass) continue;
        color.blendingEnabled = YES;
        color.sourceRGBBlendFactor = factor(blend.color_src_factor);
        color.destinationRGBBlendFactor = factor(blend.color_dst_factor);
        color.rgbBlendOperation = operation(blend.color_func);
        color.sourceAlphaBlendFactor = factor(blend.separate_alpha_blend ? blend.alpha_src_factor : blend.color_src_factor);
        color.destinationAlphaBlendFactor = factor(blend.separate_alpha_blend ? blend.alpha_dst_factor : blend.color_dst_factor);
        color.alphaBlendOperation = operation(blend.separate_alpha_blend ? blend.alpha_func : blend.color_func);
    }
    about.depthAttachmentPixelFormat = pass.depth.format;
    if (pass.stencil) about.stencilAttachmentPixelFormat = pass.depth.format;
    NSError *error = nil;
    id<MTLRenderPipelineState> made = about.vertexFunction ? [device newRenderPipelineStateWithDescriptor:about error:&error] : nil;
    static u32 told;
    if (!made && told++ < 12) say("Metal refused a pipeline, kind %u, shaders %llu and %llu: %.400s", kind, key.vertex, key.fragment, error.localizedDescription.UTF8String);
    if (made) library_save(about);
    pipelines[key] = made;
    return made;
}

void state_set(const AmdGpu::Regs &registers, const Pass &pass) {
    const AmdGpu::ViewportBounds &port = registers.viewports[0];
    MTLViewport view = {0, 0, 16384, 16384, 0, 1};
    if (!registers.IsClipDisabled()) {
        view.originX = port.xoffset - port.xscale;
        view.width = 2 * port.xscale;
        view.originY = port.yscale < 0 ? port.yoffset + port.yscale : port.yoffset - port.yscale;
        view.height = 2 * fabsf(port.yscale);
    }
    float scale = registers.viewport_control.zscale_enable ? port.zscale : 1, offset = registers.viewport_control.zoffset_enable ? port.zoffset : 0;
    bool symmetric = registers.clipper_control.clip_space == AmdGpu::ClipSpace::MinusWToW;
    view.znear = MIN(MAX(symmetric ? offset - scale : offset, 0.0f), 1.0f);
    view.zfar = MIN(MAX(offset + scale, 0.0f), 1.0f);
    [encoder setViewport:view];
    s32 left = MAX(registers.screen_scissor.top_left_x, 0), top = MAX(registers.screen_scissor.top_left_y, 0), right = registers.screen_scissor.bottom_right_x, bottom = registers.screen_scissor.bottom_right_y;
    s32 shift_x = registers.window_scissor.window_offset_disable ? 0 : registers.window_offset.window_x_offset, shift_y = registers.window_scissor.window_offset_disable ? 0 : registers.window_offset.window_y_offset;
    auto cut = [&](const AmdGpu::ViewportScissor &area, s32 x, s32 y) {
        left = MAX(left, area.top_left_x + x);
        top = MAX(top, area.top_left_y + y);
        right = MIN(right, area.bottom_right_x + x);
        bottom = MIN(bottom, area.bottom_right_y + y);
    };
    cut(registers.window_scissor, shift_x, shift_y);
    cut(registers.generic_scissor, 0, 0);
    if (registers.mode_control.vport_scissor_enable) cut(registers.viewport_scissors[0], 0, 0);
    right = MIN(right, (s32)pass.width);
    bottom = MIN(bottom, (s32)pass.height);
    if (left >= right || top >= bottom) left = top = 0, right = bottom = 1;
    [encoder setScissorRect:{(NSUInteger)left, (NSUInteger)top, (NSUInteger)(right - left), (NSUInteger)(bottom - top)}];
    const AmdGpu::PolygonControl &polygon = registers.polygon_control;
    bool rectangle = registers.primitive_type == PrimitiveType::RectList;
    [encoder setCullMode:rectangle ? MTLCullModeNone : polygon.cull_back ? MTLCullModeBack : polygon.cull_front ? MTLCullModeFront : MTLCullModeNone];
    [encoder setFrontFacingWinding:(polygon.front_face == AmdGpu::FrontFace::Clockwise) != (port.yscale > 0) ? MTLWindingClockwise : MTLWindingCounterClockwise];
    [encoder setDepthClipMode:registers.clipper_control.ZclipEnable() ? MTLDepthClipModeClip : MTLDepthClipModeClamp];
    [encoder setTriangleFillMode:MTLTriangleFillModeFill];
    if (polygon.NeedsBias()) {
        bool front = polygon.enable_polygon_offset_front;
        [encoder setDepthBias:front ? registers.poly_offset.front_offset : registers.poly_offset.back_offset slopeScale:(front ? registers.poly_offset.front_scale : registers.poly_offset.back_scale) / 16 clamp:registers.poly_offset.depth_bias];
    } else {
        [encoder setDepthBias:0 slopeScale:0 clamp:0];
    }
    [encoder setBlendColorRed:registers.blend_constants[0] green:registers.blend_constants[1] blue:registers.blend_constants[2] alpha:registers.blend_constants[3]];
    depth_set(registers, pass);
}
