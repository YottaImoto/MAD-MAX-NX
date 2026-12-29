#include "paint.h"

#include "../stretch/generated/mac.h"

namespace {

constexpr NSUInteger SIZES = 5;

id<MTLRenderPipelineState> pipeline(const Paint &what) {
    static id<MTLFunction> screen = function_of(screen_text, MTLFunctionTypeVertex, "the vertices of a whole picture");
    static NSMutableDictionary<NSString *, id<MTLRenderPipelineState>> *made = [NSMutableDictionary new];
    NSMutableString *name = [NSMutableString stringWithUTF8String:what.name];
    for (id<MTLTexture> to in what.to) [name appendFormat:@" %lu", (unsigned long)to.pixelFormat];
    if (made[name]) return made[name];
    MTLRenderPipelineDescriptor *about = [MTLRenderPipelineDescriptor new];
    about.vertexFunction = screen;
    about.fragmentFunction = function_of(what.text, MTLFunctionTypeFragment, what.name);
    for (NSUInteger k = 0; k < what.to.count; ++k) about.colorAttachments[k].pixelFormat = what.to[k].pixelFormat;
    if (what.mask) about.depthAttachmentPixelFormat = what.mask.pixelFormat;
    NSError *error = nil;
    made[name] = [device newRenderPipelineStateWithDescriptor:about error:&error];
    if (!made[name]) stop("Metal refused %s: %s", what.name, error.localizedDescription.UTF8String);
    return made[name];
}

id<MTLDepthStencilState> tests_make(bool marks) {
    MTLDepthStencilDescriptor *about = [MTLDepthStencilDescriptor new];
    about.depthCompareFunction = marks ? MTLCompareFunctionAlways : MTLCompareFunctionLess;
    about.depthWriteEnabled = marks;
    return [device newDepthStencilStateWithDescriptor:about];
}

id<MTLSamplerState> sampler_make(void) {
    MTLSamplerDescriptor *about = [MTLSamplerDescriptor new];
    about.minFilter = about.magFilter = MTLSamplerMinMagFilterLinear;
    return [device newSamplerStateWithDescriptor:about];
}

}

id<MTLTexture> paint_target(MTLPixelFormat format, NSUInteger width, NSUInteger height) {
    MTLTextureDescriptor *about = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:width height:height mipmapped:NO];
    about.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    about.storageMode = MTLStorageModePrivate;
    return [device newTextureWithDescriptor:about];
}

void paint(const Paint &what) {
    static id<MTLSamplerState> linear = sampler_make();
    static id<MTLDepthStencilState> marks = tests_make(true), reads = tests_make(false);
    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor new];
    for (NSUInteger k = 0; k < what.to.count; ++k) {
        pass.colorAttachments[k].texture = what.to[k];
        pass.colorAttachments[k].loadAction = what.clears ? MTLLoadActionClear : what.mask && !what.marks ? MTLLoadActionLoad : MTLLoadActionDontCare;
        pass.colorAttachments[k].clearColor = MTLClearColorMake(0, 0, 0, 0);
        pass.colorAttachments[k].storeAction = MTLStoreActionStore;
    }
    if (what.mask) {
        pass.depthAttachment.texture = what.mask;
        pass.depthAttachment.loadAction = what.marks ? MTLLoadActionDontCare : MTLLoadActionLoad;
        pass.depthAttachment.storeAction = MTLStoreActionStore;
    }
    id<MTLRenderPipelineState> shader = pipeline(what);
    id<MTLRenderCommandEncoder> list = render_encoder(pass);
    [list setRenderPipelineState:shader];
    if (what.mask) {
        double width = (double)what.mask.width, height = (double)what.mask.height;
        [list setDepthStencilState:what.marks ? marks : reads];
        [list setViewport:{0, 0, width, height, what.marks ? 0 : what.depth, what.marks ? 1 : what.depth}];
    }
    [list setFragmentBytes:&what.sizes length:sizeof what.sizes atIndex:SIZES];
    for (NSUInteger k = 0; k < what.from.count; ++k) {
        [list setFragmentTexture:what.from[k] atIndex:k];
        [list setFragmentSamplerState:linear atIndex:k];
    }
    [list drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
}
