#include "metal.h"

#include <algorithm>
#include <map>
#include <string>
#include <string.h>
#include <unordered_map>

#include "../../menu/panel.h"
#include "../pm4/leaving.h"

#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>

namespace {

using AmdGpu::DataFormat;
using AmdGpu::NumberFormat;

std::multimap<u64, Image *> images;
std::unordered_multimap<u64, Place> smaller;
std::unordered_map<u64, Meta> metas;
std::unordered_map<u64, id<MTLSamplerState>> samplers;
id<MTLTexture> nothing[4];
u64 loads, stores, made, depths_resized, bytes_total, longest, cleaned, cubes_torn, cube_torn, answers;
u64 *touched;

constexpr u64 PAGES = 1ull << 20, KEEP_FRAMES = 120, CLEAN_FRAMES = 30;
enum Access { READ, WRITE };

constexpr u32 RECENT = 2048, ALTERED = 4096, FACES = 6;
struct Recent {
    u32 words[8];
    Place place;
    u64 page, frame, order;
    u32 slot, altered;
} recent[RECENT];
u32 altered[ALTERED];
std::vector<Image *> stencilled;

u32 slot_of(u64 address) { return (u32)((address >> 8 ^ address >> 20) % ALTERED); }
void alter(u64 address) { ++altered[slot_of(address)]; }

u64 touched_last(u64 at, u64 size) {
    u64 last = 0;
    for (u64 page = at >> 16; page <= (at + size - 1) >> 16; ++page) last = MAX(last, touched[page % PAGES]);
    return last;
}

u64 fingerprint(u64 at, u64 size) {
    u64 hash = 0xCBF29CE484222325ull ^ memory_writes(at), step = size / 64 & ~7ull;
    step = step < 8 ? 8 : step;
    for (u64 k = 0; k + 8 <= size; k += step) hash = (hash ^ *(const u64 *)(at + k)) * 0x100000001B3ull;
    return hash;
}

std::vector<Image *> unchanged_around(u64 at, u64 size);
Leaving<Span, Image> leaving(touched_last, fingerprint, unchanged_around);

bool compressed(MTLPixelFormat format) { return format >= MTLPixelFormatBC1_RGBA && format <= MTLPixelFormatBC7_RGBAUnorm_sRGB; }

MTLPixelFormat linear(MTLPixelFormat format) {
    switch (format) {
    case MTLPixelFormatBC1_RGBA_sRGB: return MTLPixelFormatBC1_RGBA;
    case MTLPixelFormatBC2_RGBA_sRGB: return MTLPixelFormatBC2_RGBA;
    case MTLPixelFormatBC3_RGBA_sRGB: return MTLPixelFormatBC3_RGBA;
    case MTLPixelFormatBC7_RGBAUnorm_sRGB: return MTLPixelFormatBC7_RGBAUnorm;
    default: return format;
    }
}

void levels_forget(Image *image) {
    for (u32 k = 1; k < image->surface.levels; ++k) {
        auto parts = smaller.equal_range(image->address + image->levels[k].offset);
        for (auto at = parts.first; at != parts.second;) at = at->second.image == image ? smaller.erase(at) : std::next(at);
    }
}

void levels_remember(Image *image) {
    if (image->surface.block || image->surface.volume) return;
    for (u32 k = 1; k < image->surface.levels; ++k) smaller.emplace(image->address + image->levels[k].offset, Place{image, k});
}

void retire(Image *image) {
    if (image->is_depth) layers_forget(image);
    alter(image->address);
    if (image->stencil) std::erase(stencilled, image);
    levels_forget(image);
    auto range = images.equal_range(image->address);
    for (auto at = range.first; at != range.second; ++at)
        if (at->second == image) {
            images.erase(at);
            break;
        }
    bytes_total -= image->bytes;
    delete image;
}

std::map<std::string, u32> reasons;

void reason(const char *what, const Image *image, const Image *other) {
    char text[200];
    if (watched_frame == frame_number) say("    %s %#llx order %llu seen %llu, other %#llx order %llu", what, image->address, image->order, image->seen, other ? other->address : 0, other ? other->order : 0);
    int size = snprintf(text, sizeof text, "%s %#llx %ux%u bits %u levels %u format %lu tile %u", what, image->address, image->surface.width, image->surface.height, image->surface.bits, image->surface.levels, (unsigned long)image->format, image->surface.tile_mode);
    if (other) snprintf(text + size, sizeof text - (size_t)size, " <- %#llx %ux%u bits %u levels %u format %lu tile %u", other->address, other->surface.width, other->surface.height, other->surface.bits, other->surface.levels, (unsigned long)other->format, other->surface.tile_mode);
    ++reasons[text];
}

void load(Image *image) {
    if (image->is_depth) layers_forget(image);
    if (!image->filled) leaving.finish(image->address, image->bytes), guest_wait(image->address, image->bytes);
    const Surface &surface = image->surface;
    const u8 *from = (const u8 *)image->address;
    for (u32 k = 0; k < surface.levels; ++k) {
        const Level &level = image->levels[k];
        u64 row = (u64)level.columns * surface.bits / 8, slice = row * level.rows;
        u8 *data;
        Span span = upload_room(slice * level.slices, &data);
        if (image->filled) std::fill_n((u32 *)data, (slice * level.slices + 3) / 4, image->fill);
        else for (u32 s = 0; s < level.slices; ++s) surface_read(&surface, &level, from, s, data + slice * s, row);
        picture_loaded(image->address, k, surface.width, surface.height, surface.bits, data, row);
        u32 width = surface.width >> k ? surface.width >> k : 1, height = surface.height >> k ? surface.height >> k : 1;
        MTLBlitOption how = image->format == MTLPixelFormatDepth32Float_Stencil8 ? MTLBlitOptionDepthFromDepthStencil : MTLBlitOptionNone;
        for (u32 s = 0; s < (surface.volume ? 1 : level.slices); ++s)
            [blit_encoder() copyFromBuffer:span.buffer sourceOffset:span.offset + slice * s sourceBytesPerRow:row sourceBytesPerImage:slice sourceSize:MTLSizeMake(width, height, surface.volume ? level.slices : 1)
                                 toTexture:image->texture destinationSlice:s destinationLevel:k destinationOrigin:MTLOriginMake(0, 0, 0) options:how];
    }
    movie_picture_loaded(image->address);
    image->painted.all();
    image->print = image->filled ? 0 : fingerprint(image->address, image->bytes);
    image->order = ++work_order;
    image->checked = frame_number;
    image->on_gpu = false;
    image->stale = false;
    alter(image->address);
    image->blank_slices = 0;
    image->filled = 0;
    ++loads;
}

template <typename Each>
void overlapping(u64 at, u64 size, Each each) {
    for (auto k = images.lower_bound(at > longest ? at - longest : 0); k != images.end() && k->first < at + size; ++k)
        if (k->first + k->second->bytes > at) each(k->second);
}

std::vector<Image *> unchanged_around(u64 at, u64 size) {
    std::vector<Image *> found;
    overlapping(at, size, [&](Image *image) {
        if (image->print && image->print == fingerprint(image->address, image->bytes)) found.push_back(image);
    });
    return found;
}

bool can_store(const Image *image) { return !image->is_depth || image->surface.bits != 16 || image->format == MTLPixelFormatDepth16Unorm; }

void copy_out(const Image *image, u32 k, id<MTLBuffer> buffer, u64 offset) {
    const Surface &surface = image->surface;
    const Level &level = image->levels[k];
    u64 row = (u64)level.columns * surface.bits / 8, slice = row * level.rows;
    u32 width = surface.width >> k ? surface.width >> k : 1, height = surface.height >> k ? surface.height >> k : 1;
    MTLBlitOption how = image->format == MTLPixelFormatDepth32Float_Stencil8 ? MTLBlitOptionDepthFromDepthStencil : MTLBlitOptionNone;
    for (u32 s = 0; s < (surface.volume ? 1 : level.slices); ++s) {
        if (!image->painted.has(k, s)) continue;
        [blit_encoder() copyFromTexture:image->texture sourceSlice:s sourceLevel:k sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(width, height, surface.volume ? level.slices : 1)
                               toBuffer:buffer destinationOffset:offset + slice * s destinationBytesPerRow:row destinationBytesPerImage:slice options:how];
    }
}

bool leave(const Image *image) {
    Span room;
    if (!leaving.add(image, &room)) return false;
    for (u32 k = 0; k < image->surface.levels; ++k) copy_out(image, k, room.buffer, leaving.start_of(image->surface, image->levels, k));
    return true;
}

void store(Image *image) {
    if (image->stored == image->order || !can_store(image)) return;
    leaving.finish(image->address, image->bytes);
    const Surface &surface = image->surface;
    std::vector<Span> spans;
    for (u32 k = 0; k < surface.levels; ++k) {
        const Level &level = image->levels[k];
        u64 row = (u64)level.columns * surface.bits / 8, slice = row * level.rows;
        u8 *data;
        Span span = upload_room(slice * level.slices, &data);
        spans.push_back(span);
        copy_out(image, k, span.buffer, span.offset);
    }
    render_drain();
    for (u32 k = 0; k < surface.levels; ++k) {
        const Level &level = image->levels[k];
        u64 row = (u64)level.columns * surface.bits / 8, slice = row * level.rows;
        const u8 *data = (const u8 *)spans[k].buffer.contents + spans[k].offset;
        for (u32 s = 0; s < level.slices; ++s)
            if (image->painted.has(k, s)) surface_write(&surface, &level, (u8 *)image->address, s, data + slice * s, row);
    }
    overlapping(image->address, image->bytes, [](Image *other) { other->print = fingerprint(other->address, other->bytes); });
    image->stored = image->order;
    filled.wrote(image->address, image->bytes);
    ++stores;
}

bool memory_older(const Image *image) {
    if (!image->on_gpu || image->stale || image->order != touched_last(image->address, image->bytes) || !guest_present(image->address, image->bytes)) return false;
    return !image->print || fingerprint(image->address, image->bytes) == image->print;
}

void clean(void) {
    static const bool late = option(SET_LATE_WRITE_BACK);
    bool full = false;
    leaving.step();
    layers_step();
    if (frame_number < cleaned + CLEAN_FRAMES) return;
    cleaned = frame_number;
    std::vector<Image *> old;
    for (auto &[at, image] : images)
        if (image->used + KEEP_FRAMES < frame_number) old.push_back(image);
    for (Image *image : old) {
        if (image->stored != image->order && can_store(image) && memory_older(image)) {
            if (!late) store(image);
            else if (full || !leave(image)) {
                full = true;
                continue;
            }
        }
        retire(image);
    }
    if (full) cleaned = frame_number + 1 - CLEAN_FRAMES;
}

void refresh(Image *image, Access access) {
    image->used = frame_number;
    if (access == READ && touched_last(image->address, image->bytes) > MAX(image->order, image->seen)) {
        Image *newest = nullptr;
        overlapping(image->address, image->bytes, [&](Image *other) {
            if (other != image && other->on_gpu && other->order > image->order && (!newest || other->order > newest->order)) newest = other;
        });
        bool whole = newest && newest->address <= image->address && newest->address + newest->bytes >= image->address + image->bytes;
        image->seen = work_order;
        if (newest && (!image->on_gpu || whole)) {
            reason("read", image, newest);
            if (newest->order > image->filled) image->filled = 0;
            store(newest);
            return load(image);
        }
    }
    if (image->stale) return reason("GPU wrote", image, nullptr), load(image);
    if (image->checked == frame_number) return;
    image->checked = frame_number;
    if (image->answered) {
        if (access != READ || batch_done() < image->answered) return;
        image->answered = 0;
    }
    if (fingerprint(image->address, image->bytes) != image->print) reason("CPU wrote", image, nullptr), load(image);
}

id<MTLTexture> create(const Surface &surface, MTLPixelFormat format, bool depth) {
    MTLTextureDescriptor *about = [MTLTextureDescriptor new];
    about.textureType = surface.volume ? MTLTextureType3D : MTLTextureType2DArray;
    about.pixelFormat = format;
    about.width = surface.width;
    about.height = surface.height;
    about.depth = surface.volume ? surface.depth : 1;
    about.arrayLength = surface.volume ? 1 : surface.layers;
    about.mipmapLevelCount = surface.levels;
    about.storageMode = MTLStorageModePrivate;
    about.hazardTrackingMode = MTLHazardTrackingModeUntracked;
    about.usage = MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView;
    if (!compressed(format)) about.usage |= MTLTextureUsageRenderTarget;
    if (!compressed(format) && !depth && format != MTLPixelFormatRGB9E5Float) about.usage |= MTLTextureUsageShaderWrite;
    id<MTLTexture> texture = [device newTextureWithDescriptor:about];
    if (!texture) stop("Metal refused a texture %ux%ux%u, %u layers, %u levels, format %lu", surface.width, surface.height, surface.depth, surface.layers, surface.levels, (unsigned long)format);
    return texture;
}

bool fits(const Image *image, const Surface &wanted, const Level &level, MTLPixelFormat format, bool depth) {
    const Surface &have = image->surface;
    return have.bits == wanted.bits && have.block == wanted.block && have.volume == wanted.volume && image->levels[0].pitch == level.pitch && image->levels[0].height == level.height &&
           have.levels >= wanted.levels && have.layers >= wanted.layers && have.depth >= wanted.depth && have.tile_mode == wanted.tile_mode && (!depth || image->is_depth) && (!wanted.block || linear(image->format) == linear(format));
}

u32 levels_most(const Surface &surface) { return 32 - (u32)__builtin_clz(MAX(MAX(surface.width, surface.height), surface.volume ? surface.depth : 1)); }

void resize(Image *image, const Surface &wanted) {
    if (image->is_depth) layers_forget(image);
    Surface surface = image->surface;
    u32 layers = surface.layers;
    surface.width = wanted.width;
    surface.height = wanted.height;
    surface.layers = MAX(layers, wanted.layers);
    surface.levels = MIN(surface.levels, levels_most(surface));
    levels_forget(image);
    id<MTLTexture> texture = create(surface, image->format, image->is_depth);
    alter(image->address);
    id<MTLTexture> from = image->texture;
    image->texture = texture;
    image->surface = surface;
    image->views.clear();
    if (image->is_depth) layers_empty(image);
    for (u32 k = 0; k < surface.levels && !compressed(image->format); ++k)
        for (u32 s = 0; s < layers; ++s) {
            u32 width = MIN(from.width >> k, texture.width >> k), height = MIN(from.height >> k, texture.height >> k);
            [blit_encoder() copyFromTexture:from sourceSlice:s sourceLevel:k sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(width ? width : 1, height ? height : 1, 1)
                                  toTexture:texture destinationSlice:s destinationLevel:k destinationOrigin:MTLOriginMake(0, 0, 0)];
        }
    bytes_total -= image->bytes;
    image->bytes = surface_layout(&surface, image->levels);
    bytes_total += image->bytes;
    longest = MAX(longest, image->bytes);
    levels_remember(image);
    if (compressed(image->format)) return load(image);
    image->print = fingerprint(image->address, image->bytes);
}

Place find(u64 address, const Surface &wanted, MTLPixelFormat format, bool depth, bool exact, Access access) {
    Level levels[MAX_LEVELS];
    u64 bytes = surface_layout(&wanted, levels);
    if (access == WRITE && wanted.levels == 1 && !depth) {
        Place best = {};
        auto parts = smaller.equal_range(address);
        for (auto at = parts.first; at != parts.second; ++at)
            if (at->second.image->surface.bits == wanted.bits && at->second.image->levels[at->second.level].pitch == levels[0].pitch && (!best.image || at->second.image->used > best.image->used)) best = at->second;
        if (best.image) return best;
        auto whole = images.equal_range(address);
        for (auto at = whole.first; at != whole.second; ++at)
            if (at->second->surface.levels > 1 && !at->second->surface.volume && fits(at->second, wanted, levels[0], format, depth)) return {at->second, 0};
    }
    auto range = images.equal_range(address);
    for (auto at = range.first; at != range.second; ++at) {
        Image *image = at->second;
        Surface there = wanted;
        if (depth) there.layers = MIN(wanted.layers, image->surface.layers);
        if (!fits(image, there, levels[0], format, depth)) continue;
        if (there.layers < wanted.layers) {
            there = image->surface;
            there.layers = wanted.layers;
            resize(image, there);
        }
        if (exact && (image->surface.width != wanted.width || image->surface.height != wanted.height) && !image->surface.volume) resize(image, wanted);
        return {image, 0};
    }
    if (!bytes || !guest_present(address, bytes)) return {};
    if (access == READ) images_flush(address, bytes);
    Image *image = new Image();
    image->address = address;
    image->bytes = bytes;
    image->surface = wanted;
    memcpy(image->levels, levels, sizeof levels);
    image->format = format;
    image->is_depth = depth;
    image->fresh = true;
    image->texture = create(wanted, format, depth);
    alter(address);
    images.emplace(address, image);
    levels_remember(image);
    longest = MAX(longest, bytes);
    bytes_total += bytes;
    ++made;
    if (option(SET_TRACE_IMAGES)) say("frame %llu: image %#llx %ux%ux%u pitch %u levels %u layers %u bits %u block %d tile %u format %lu depth %d, level 0 %ux%u macro %d, %llu KB", frame_number, address, wanted.width, wanted.height, wanted.depth, wanted.pitch, wanted.levels, wanted.layers, wanted.bits, wanted.block, wanted.tile_mode, (unsigned long)format, depth, levels[0].pitch, levels[0].height, levels[0].macro, bytes >> 10);
    image->used = frame_number;
    if (access == READ || touched_last(address, bytes) == 0) load(image);
    else image->print = fingerprint(address, bytes), image->order = work_order, image->checked = frame_number;
    return {image, 0};
}

MTLTextureSwizzle channel(u32 select) {
    switch (select) {
    case 0: return MTLTextureSwizzleZero;
    case 1: return MTLTextureSwizzleOne;
    case 5: return MTLTextureSwizzleGreen;
    case 6: return MTLTextureSwizzleBlue;
    case 7: return MTLTextureSwizzleAlpha;
    default: return MTLTextureSwizzleRed;
    }
}

id<MTLTexture> view(Image *image, View wanted) {
    for (const View &have : image->views)
        if (have.format == wanted.format && have.type == wanted.type && have.level == wanted.level && have.levels == wanted.levels && have.layer == wanted.layer && have.layers == wanted.layers &&
            have.swizzle == wanted.swizzle)
            return have.texture;
    MTLTextureSwizzleChannels swizzle = MTLTextureSwizzleChannelsMake(channel(wanted.swizzle & 7), channel(wanted.swizzle >> 4 & 7), channel(wanted.swizzle >> 8 & 7), channel(wanted.swizzle >> 12 & 7));
    NSRange levels = NSMakeRange(wanted.level, wanted.levels), layers = NSMakeRange(wanted.layer, wanted.layers);
    wanted.texture = wanted.swizzle == 0x7654 ? [image->texture newTextureViewWithPixelFormat:wanted.format textureType:wanted.type levels:levels slices:layers]
                                              : [image->texture newTextureViewWithPixelFormat:wanted.format textureType:wanted.type levels:levels slices:layers swizzle:swizzle];
    if (wanted.texture) image->views.push_back(wanted);
    return wanted.texture;
}

void stencil_place(Image *image, u64 at) {
    if (image->stencil == at) return;
    if (!image->stencil) stencilled.push_back(image);
    image->stencil = at;
    alter(at);
}

bool stencil_copy(u64 to, u64 from) {
    Image *source = nullptr, *twin = nullptr;
    for (Image *image : stencilled)
        if (image->is_depth && image->on_gpu && image->stencil == from && (!source || image->order > source->order)) source = image;
    if (!source) return false;
    for (auto &[start, image] : images)
        if (image->on_gpu && image->twin == source->order && (!twin || image->order > twin->order)) twin = image;
    if (twin) stencil_place(twin, to);
    return twin;
}

}

MTLPixelFormat color_format(DataFormat data, NumberFormat number) {
    bool srgb = number == NumberFormat::Srgb, snorm = number == NumberFormat::Snorm, real = number == NumberFormat::Float, whole = number == NumberFormat::Uint, negative = number == NumberFormat::Sint;
    switch (data) {
    case DataFormat::Format8: return whole ? MTLPixelFormatR8Uint : negative ? MTLPixelFormatR8Sint : snorm ? MTLPixelFormatR8Snorm : srgb ? MTLPixelFormatR8Unorm_sRGB : MTLPixelFormatR8Unorm;
    case DataFormat::Format16: return real ? MTLPixelFormatR16Float : whole ? MTLPixelFormatR16Uint : negative ? MTLPixelFormatR16Sint : snorm ? MTLPixelFormatR16Snorm : MTLPixelFormatR16Unorm;
    case DataFormat::Format8_8: return whole ? MTLPixelFormatRG8Uint : negative ? MTLPixelFormatRG8Sint : snorm ? MTLPixelFormatRG8Snorm : srgb ? MTLPixelFormatRG8Unorm_sRGB : MTLPixelFormatRG8Unorm;
    case DataFormat::Format32: return whole ? MTLPixelFormatR32Uint : negative ? MTLPixelFormatR32Sint : MTLPixelFormatR32Float;
    case DataFormat::Format16_16: return real ? MTLPixelFormatRG16Float : whole ? MTLPixelFormatRG16Uint : negative ? MTLPixelFormatRG16Sint : snorm ? MTLPixelFormatRG16Snorm : MTLPixelFormatRG16Unorm;
    case DataFormat::Format10_11_11: case DataFormat::Format11_11_10: return MTLPixelFormatRG11B10Float;
    case DataFormat::Format2_10_10_10: case DataFormat::Format10_10_10_2: return whole ? MTLPixelFormatRGB10A2Uint : MTLPixelFormatRGB10A2Unorm;
    case DataFormat::Format8_8_8_8:
        return whole ? MTLPixelFormatRGBA8Uint : negative ? MTLPixelFormatRGBA8Sint : snorm ? MTLPixelFormatRGBA8Snorm : srgb ? MTLPixelFormatRGBA8Unorm_sRGB : MTLPixelFormatRGBA8Unorm;
    case DataFormat::Format32_32: return whole ? MTLPixelFormatRG32Uint : negative ? MTLPixelFormatRG32Sint : MTLPixelFormatRG32Float;
    case DataFormat::Format16_16_16_16:
        return real ? MTLPixelFormatRGBA16Float : whole ? MTLPixelFormatRGBA16Uint : negative ? MTLPixelFormatRGBA16Sint : snorm ? MTLPixelFormatRGBA16Snorm : MTLPixelFormatRGBA16Unorm;
    case DataFormat::Format32_32_32_32: return whole ? MTLPixelFormatRGBA32Uint : negative ? MTLPixelFormatRGBA32Sint : MTLPixelFormatRGBA32Float;
    case DataFormat::Format5_6_5: return MTLPixelFormatB5G6R5Unorm;
    case DataFormat::Format1_5_5_5: case DataFormat::Format5_5_5_1: return MTLPixelFormatBGR5A1Unorm;
    case DataFormat::Format4_4_4_4: return MTLPixelFormatABGR4Unorm;
    case DataFormat::Format5_9_9_9: return MTLPixelFormatRGB9E5Float;
    case DataFormat::FormatBc1: return srgb ? MTLPixelFormatBC1_RGBA_sRGB : MTLPixelFormatBC1_RGBA;
    case DataFormat::FormatBc2: return srgb ? MTLPixelFormatBC2_RGBA_sRGB : MTLPixelFormatBC2_RGBA;
    case DataFormat::FormatBc3: return srgb ? MTLPixelFormatBC3_RGBA_sRGB : MTLPixelFormatBC3_RGBA;
    case DataFormat::FormatBc4: return snorm ? MTLPixelFormatBC4_RSnorm : MTLPixelFormatBC4_RUnorm;
    case DataFormat::FormatBc5: return snorm ? MTLPixelFormatBC5_RGSnorm : MTLPixelFormatBC5_RGUnorm;
    case DataFormat::FormatBc6: return snorm ? MTLPixelFormatBC6H_RGBFloat : MTLPixelFormatBC6H_RGBUfloat;
    case DataFormat::FormatBc7: return srgb ? MTLPixelFormatBC7_RGBAUnorm_sRGB : MTLPixelFormatBC7_RGBAUnorm;
    default: return MTLPixelFormatInvalid;
    }
}

void images_start(void) {
    touched = (u64 *)calloc(PAGES, 8);
    Surface one = {.width = 1, .height = 1, .depth = 1, .pitch = 1, .levels = 1, .layers = 1, .bits = 32};
    MTLTextureType types[4] = {MTLTextureType2D, MTLTextureType2DArray, MTLTextureType3D, MTLTextureTypeCube};
    for (u32 k = 0; k < 4; ++k) {
        MTLTextureDescriptor *about = [MTLTextureDescriptor new];
        about.textureType = types[k];
        about.pixelFormat = MTLPixelFormatRGBA8Unorm;
        about.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        about.width = about.height = one.width;
        nothing[k] = [device newTextureWithDescriptor:about];
        u32 black = 0;
        for (u32 face = 0; face < (types[k] == MTLTextureTypeCube ? FACES : 1); ++face) [nothing[k] replaceRegion:MTLRegionMake3D(0, 0, 0, 1, 1, 1) mipmapLevel:0 slice:face withBytes:&black bytesPerRow:4 bytesPerImage:4];
    }
}

static MTLTextureType type_of(u32 view_type) { return view_type == 11 ? MTLTextureTypeCube : view_type == 10 ? MTLTextureType3D : view_type == 9 || view_type == 8 ? MTLTextureType2D : MTLTextureType2DArray; }

id<MTLTexture> image_null(const gcn_image_binding &binding) {
    MTLTextureType type = type_of(binding.view_type);
    return nothing[type == MTLTextureType2D ? 0 : type == MTLTextureType2DArray ? 1 : type == MTLTextureType3D ? 2 : 3];
}

static void depth_resize(Image *image, const Surface &wanted) {
    Level levels[MAX_LEVELS];
    surface_layout(&wanted, levels);
    if (levels[0].height == image->levels[0].height) resize(image, wanted), ++depths_resized;
}

static Place image_search(const u32 *words, bool written, bool *kept) {
    AmdGpu::Image about;
    memcpy(&about, words, 32);
    DataFormat data = about.GetDataFmt();
    MTLPixelFormat format = color_format(data, about.GetNumberFmt());
    if (format == MTLPixelFormatInvalid || about.NumSamples() > 1) return {};
    Surface surface = {};
    surface.width = (u32)about.width + 1;
    surface.height = (u32)about.height + 1;
    surface.volume = about.GetType() == AmdGpu::ImageType::Color3D;
    surface.depth = surface.volume ? (u32)about.depth + 1 : 1;
    surface.pitch = about.Pitch();
    surface.levels = MIN(MAX(about.NumLevels(), 1u), 16u);
    surface.layers = surface.volume ? 1 : MAX(about.NumLayers(), 1u);
    surface.bits = format_bits((u32)data);
    surface.block = format_block((u32)data);
    surface.tile_mode = (u32)about.GetTileMode();
    surface.pow2 = about.pow2pad;
    u64 address = about.Address();
    auto range = images.equal_range(address);
    Image *newest = nullptr;
    for (auto at = range.first; at != range.second; ++at)
        if (at->second->on_gpu && (!newest || at->second->order > newest->order)) newest = at->second;
    if (newest && newest->is_depth && !written && newest->surface.pitch == surface.pitch && newest->surface.bits == surface.bits && !newest->stale) {
        if (newest->surface.width != surface.width || newest->surface.height != surface.height) depth_resize(newest, surface);
        return newest->used = frame_number, Place{newest, 0};
    }
    Image *owner = nullptr;
    if (surface.bits == 8)
        for (Image *image : stencilled)
            if (image->is_depth && image->stencil == address && (!owner || image->order > owner->order)) owner = image;
    *kept = !owner;
    if (owner && (!newest || owner->order > newest->order)) return owner->used = frame_number, Place{owner, 0};
    Access access = written ? WRITE : READ;
    Place place = find(address, surface, format, false, true, access);
    if (place.image) refresh(place.image, access);
    return place;
}

Place image_of(const u32 *words, bool written) {
    bool kept = true;
    if (written) return image_search(words, true, &kept);
    u64 hash = 0;
    for (u32 k = 0; k < 4; ++k) hash = (hash ^ ((const u64 *)words)[k]) * 0x9E3779B97F4A7C15ull, hash ^= hash >> 32;
    Recent &last = recent[hash % RECENT];
    const Image *image = last.place.image;
    bool same = image && altered[last.slot] == last.altered && !memcmp(last.words, words, sizeof last.words) && !image->stale;
    if (same && touched[last.page] <= last.order && touched_last(image->address, image->bytes) <= last.order) {
        if (last.frame == frame_number) return last.place;
        if (ways.images && !image->is_depth) {
            refresh(last.place.image, READ);
            last.frame = frame_number, last.order = work_order, last.altered = altered[last.slot];
            return last.place;
        }
    }
    Place place = image_search(words, false, &kept);
    if (!place.image || !kept) return place;
    AmdGpu::Image about;
    memcpy(&about, words, 32);
    memcpy(last.words, words, sizeof last.words);
    last.page = (about.Address() >> 16) % PAGES, last.slot = slot_of(about.Address()), last.altered = altered[last.slot];
    last.place = place, last.frame = frame_number, last.order = work_order;
    return place;
}

static void image_painted(Image *image, u32 level, u32 layer, u32 layers) { image->surface.volume ? image->painted.add(level) : image->painted.add(level, layer, layers); }

id<MTLTexture> image_view(const Place &place, const u32 *words, const gcn_image_binding &binding, u32 level) {
    Image *image = place.image;
    AmdGpu::Image about;
    memcpy(&about, words, 32);
    View wanted = {};
    wanted.type = type_of(binding.view_type);
    bool cube = wanted.type == MTLTextureTypeCube;
    if (cube && ((u32)about.base_array + FACES > image->surface.layers || image->surface.width != image->surface.height)) {
        ++cubes_torn, cube_torn = about.Address();
        return image_null(binding);
    }
    wanted.format = color_format(about.GetDataFmt(), about.GetNumberFmt());
    wanted.level = MIN(place.level + about.base_level + level, image->surface.levels - 1);
    wanted.levels = binding.is_storage || binding.num_bindings > 1 ? 1 : MIN(about.NumViewLevels(binding.is_array), image->surface.levels - wanted.level);
    wanted.layer = image->surface.volume ? 0 : MIN((u32)about.base_array, image->surface.layers - 1);
    wanted.layers = cube ? FACES : wanted.type == MTLTextureType2DArray ? MIN(about.NumViewLayers(binding.is_array), image->surface.layers - wanted.layer) : 1;
    auto select = about.DstSelect();
    wanted.swizzle = binding.is_storage ? 0x7654 : (u32)select.r | (u32)select.g << 4 | (u32)select.b << 8 | (u32)select.a << 12;
    if (image->is_depth) {
        bool stencil = image->stencil == about.Address() && image->stencil != image->address;
        wanted.format = !stencil ? image->format : MTLPixelFormatX32_Stencil8;
        u32 only = 0;
        for (u32 k = 0; k < 4; ++k) only |= ((wanted.swizzle >> 4 * k & 7) == 1 ? 1 : (wanted.swizzle >> 4 * k & 7) == 0 ? 0 : 4) << 4 * k;
        wanted.swizzle = only;
    }
    if (binding.is_storage) image_painted(image, wanted.level, wanted.layer, wanted.layers);
    if (image->surface.volume && wanted.type != MTLTextureType3D) wanted.type = MTLTextureType3D;
    return view(image, wanted);
}

id<MTLTexture> target_view(const Place &place, MTLPixelFormat format, u32 layer) {
    Image *image = place.image;
    image_painted(image, place.level, MIN(layer, image->surface.layers - 1), 1);
    if (image->surface.volume) return image->texture;
    return view(image, {format, MTLTextureType2D, place.level, 1, MIN(layer, image->surface.layers - 1), 1, 0x7654, nil});
}

Place image_color(const AmdGpu::ColorBuffer &target, u32 width, u32 height) {
    DataFormat data = target.GetDataFmt();
    MTLPixelFormat format = color_format(data, target.GetNumberFmt());
    if (format == MTLPixelFormatInvalid) return {};
    Surface surface = {};
    surface.pitch = target.Pitch();
    surface.width = MIN(surface.pitch, width);
    surface.height = target.Height();
    if (height < surface.height && height + 128 > surface.height) surface.height = height;
    surface.depth = surface.levels = 1;
    surface.layers = target.BaseSlice() + 1;
    surface.bits = format_bits((u32)data);
    surface.tile_mode = (u32)target.GetTileMode();
    Place place = find(target.Address(), surface, format, false, false, WRITE);
    if (place.image) refresh(place.image, WRITE);
    return place;
}

Image *image_depth(const AmdGpu::Regs &registers, u32 width, u32 height) {
    const AmdGpu::DepthBuffer &depth = registers.depth_buffer;
    if (!depth.DepthValid()) return nullptr;
    bool half = depth.z_info.format == AmdGpu::DepthBuffer::ZFormat::Z16, stencil = depth.StencilValid();
    Surface surface = {};
    surface.pitch = depth.Pitch();
    surface.width = MIN(surface.pitch, width);
    surface.height = depth.Height();
    if (height < surface.height && height + 128 > surface.height) surface.height = height;
    surface.depth = surface.levels = 1;
    surface.layers = registers.depth_view.slice_start + 1;
    surface.bits = half ? 16 : 32;
    surface.tile_mode = depth.z_info.tile_mode_index;
    MTLPixelFormat format = stencil ? MTLPixelFormatDepth32Float_Stencil8 : half ? MTLPixelFormatDepth16Unorm : MTLPixelFormatDepth32Float;
    if (stencil && half) return nullptr;
    Image *image = find(depth.DepthAddress(), surface, format, true, false, WRITE).image;
    if (!image) return nullptr;
    if (stencil && image->format != MTLPixelFormatDepth32Float_Stencil8) {
        retire(image);
        image = find(depth.DepthAddress(), surface, format, true, false, WRITE).image;
    }
    image->used = frame_number;
    if (stencil) stencil_place(image, depth.StencilAddress());
    return image;
}

Image *image_screen(const Screen *screen) {
    Image *newest = nullptr;
    clean();
    auto range = images.equal_range(screen->address);
    for (auto at = range.first; at != range.second; ++at)
        if (at->second->surface.pitch == screen->pitch && (!newest || at->second->order > newest->order)) newest = at->second;
    return newest;
}

void image_touch(Image *image) {
    if (image->checked != frame_number) image->checked = frame_number, image->print = fingerprint(image->address, image->bytes);
    image->on_gpu = true;
    image->stale = false;
    image->order = ++work_order;
    image->fresh = false;
    image->twin = image->filled = 0;
    u64 first = image->address >> 16, count = ((image->address + image->bytes - 1) >> 16) - first + 1, before = std::min(count, PAGES - first % PAGES);
    std::fill_n(touched + first % PAGES, before, work_order);
    std::fill_n(touched, count - before, work_order);
}

void image_answer(Image *image) {
    const Surface &surface = image->surface;
    if (!option(SET_ANSWER_PICTURES) || !surface_is_point(&surface) || !can_store(image)) return;
    Span to = guest_span(image->address);
    if (!to.buffer) return;
    copy_out(image, 0, to.buffer, to.offset);
    guest_written(image->address, surface.bits / 8);
    image->stale = false;
    image->stored = image->order;
    image->answered = batch_number;
    ++answers;
}

void images_flush(u64 at, u64 size) {
    leaving.finish(at, size);
    if (!touched_last(at, size)) return;
    std::vector<Image *> dirty;
    overlapping(at, size, [&](Image *image) {
        if (image->on_gpu && image->stored != image->order) dirty.push_back(image);
    });
    std::sort(dirty.begin(), dirty.end(), [](Image *a, Image *b) { return a->order < b->order; });
    for (Image *image : dirty) reason("buffer reads", image, nullptr), store(image);
}

bool images_copy(u64 to, u64 from, u64 size) {
    if (stencil_copy(to, from)) return true;
    Image *source = nullptr;
    overlapping(from, size, [&](Image *image) {
        if (image->on_gpu && image->address == from && image->bytes <= size && (!source || image->order > source->order)) source = image;
    });
    if (!source || source->order < touched_last(from, source->bytes)) return false;
    Image *target = find(to, source->surface, source->format, source->is_depth, true, WRITE).image;
    if (!target || target->texture == source->texture || target->format != source->format) return false;
    for (u32 level = 0; level < source->surface.levels; ++level)
        [blit_encoder() copyFromTexture:source->texture sourceSlice:0 sourceLevel:level toTexture:target->texture destinationSlice:0 destinationLevel:level sliceCount:source->surface.volume ? 1 : source->surface.layers levelCount:1];
    target->used = frame_number;
    image_touch(target);
    target->twin = source->order;
    target->painted = source->painted;
    return true;
}

void meta_register(u64 at) { metas.try_emplace(at); }
bool meta_clear(u64 at, u64 size, u32 value) {
    bool found = false;
    for (auto &[start, meta] : metas)
        if (start >= at && start < at + size) meta = {value, ~0ull}, found = true;
    return found;
}
void meta_copy(u64 to, u64 from, u64 size) {
    for (auto &[start, meta] : metas) {
        if (start < to || start >= to + size) continue;
        auto source = metas.find(from + (start - to));
        meta = source == metas.end() ? Meta{} : source->second;
    }
}
bool meta_take(u64 at, u32 slice) {
    auto meta = metas.find(at);
    if (meta == metas.end() || !(meta->second.clean_slices >> (slice & 63) & 1)) return false;
    meta->second.clean_slices &= ~(1ull << (slice & 63));
    return true;
}
u64 meta_waiting(u64 at, u32 slices) {
    auto meta = metas.find(at);
    return meta == metas.end() ? 0 : meta->second.clean_slices & (slices < 64 ? (1ull << slices) - 1 : ~0ull);
}

id<MTLSamplerState> sampler_of(const u32 *words, bool compare, bool sharp) {
    static u64 asked = ~0ull;
    static u32 most;
    if (asked != frame_number) asked = frame_number, most = MAX((u32)option(SET_ANISOTROPY), 1u);
    u64 key = (((words[0] * 0x9E3779B97F4A7C15ull ^ words[1]) * 0x9E3779B97F4A7C15ull ^ words[2]) * 0x9E3779B97F4A7C15ull ^ words[3]) * 0x9E3779B97F4A7C15ull ^ (sharp ? most : 1) ^ (u64)compare << 63;
    __strong id<MTLSamplerState> &have = samplers[key];
    if (have) return have;
    gcn_sampler_desc about;
    gcn_decode_sampler(words, &about);
    static const MTLSamplerAddressMode modes[8] = {MTLSamplerAddressModeRepeat, MTLSamplerAddressModeMirrorRepeat, MTLSamplerAddressModeClampToEdge, MTLSamplerAddressModeMirrorClampToEdge,
                                                   MTLSamplerAddressModeClampToBorderColor, MTLSamplerAddressModeMirrorClampToEdge, MTLSamplerAddressModeClampToBorderColor, MTLSamplerAddressModeMirrorClampToEdge};
    MTLSamplerDescriptor *made = [MTLSamplerDescriptor new];
    made.sAddressMode = modes[about.clamp_x];
    made.tAddressMode = modes[about.clamp_y];
    made.rAddressMode = modes[about.clamp_z];
    made.magFilter = about.xy_mag_filter & 1 ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
    made.minFilter = about.xy_min_filter & 1 ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
    made.mipFilter = about.mip_filter == 2 ? MTLSamplerMipFilterLinear : about.mip_filter == 1 ? MTLSamplerMipFilterNearest : MTLSamplerMipFilterNotMipmapped;
    made.maxAnisotropy = sharp && about.xy_min_filter >= 2 ? MIN(most, 1u << MIN(about.max_aniso, 4)) : 1;
    made.lodMinClamp = about.min_lod;
    made.lodMaxClamp = MAX(about.max_lod, about.min_lod);
    made.borderColor = about.border_color_type == 2 ? MTLSamplerBorderColorOpaqueWhite : about.border_color_type == 1 ? MTLSamplerBorderColorOpaqueBlack : MTLSamplerBorderColorTransparentBlack;
    if (compare) made.compareFunction = (MTLCompareFunction)about.depth_compare_func;
    return have = [device newSamplerStateWithDescriptor:made];
}

void image_save(id<MTLTexture> texture, bool reversed, const char *path, bool panels) {
    static id<MTLComputePipelineState> convert[3];
    u32 width = (u32)texture.width, height = (u32)texture.height;
    bool depth = texture.pixelFormat == MTLPixelFormatDepth32Float || texture.pixelFormat == MTLPixelFormatDepth16Unorm || texture.pixelFormat == MTLPixelFormatDepth32Float_Stencil8;
    bool whole = false;
    for (MTLPixelFormat format : {MTLPixelFormatR8Uint, MTLPixelFormatR16Uint, MTLPixelFormatR32Uint, MTLPixelFormatRG8Uint, MTLPixelFormatRG16Uint, MTLPixelFormatRG32Uint, MTLPixelFormatRGBA8Uint, MTLPixelFormatRGBA16Uint, MTLPixelFormatRGBA32Uint, MTLPixelFormatRGB10A2Uint})
        whole |= texture.pixelFormat == format;
    u32 kind = whole ? 2 : depth ? 1 : 0;
    if (!convert[kind]) {
        std::string source = std::string("#include <metal_stdlib>\nusing namespace metal;\nkernel void main0(texture2d<") + (whole ? "uint" : "float") +
                             "> from [[texture(0)]], device uint *to [[buffer(0)]], uint2 at [[thread_position_in_grid]]) { float4 c = float4(from.read(at))" + (whole ? " / 255" : "") + ";" +
                             (depth ? " c = float4(c.r < 1 ? pow(1 - c.r, 0.4) : 0);" : "") + " c.a = 1; to[at.y * from.get_width() + at.x] = pack_float_to_unorm4x8(saturate(c)); }";
        convert[kind] = compute_pipeline(function_of(source.c_str(), MTLFunctionTypeKernel, "image conversion"), "image conversion");
    }
    if (texture.textureType != MTLTextureType2D) texture = [texture newTextureViewWithPixelFormat:texture.pixelFormat textureType:MTLTextureType2D levels:NSMakeRange(0, 1) slices:NSMakeRange(0, 1)];
    id<MTLBuffer> buffer = [device newBufferWithLength:(u64)width * height * 4 options:MTLResourceStorageModeShared];
    id<MTLComputeCommandEncoder> to = compute_encoder();
    [to memoryBarrierWithScope:MTLBarrierScopeBuffers | MTLBarrierScopeTextures];
    [to setComputePipelineState:convert[kind]];
    [to setTexture:texture atIndex:0];
    [to setBuffer:buffer offset:0 atIndex:0];
    [to dispatchThreads:MTLSizeMake(width, height, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
    render_drain();
    u32 *pixels = (u32 *)buffer.contents;
    for (u64 k = 0; reversed && k < (u64)width * height; ++k) pixels[k] = (pixels[k] & 0xFF) << 16 | (pixels[k] & 0xFF00FF00) | (pixels[k] >> 16 & 0xFF);
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate(pixels, width, height, 8, width * 4, space, kCGImageAlphaNoneSkipLast);
    CGImageRef picture = CGBitmapContextCreateImage(context);
    if (panels) picture = panels_over(picture, space);
    NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
    CGImageDestinationRef file = CGImageDestinationCreateWithURL((__bridge CFURLRef)url, CFSTR("public.png"), 1, NULL);
    CGImageDestinationAddImage(file, picture, NULL);
    CGImageDestinationFinalize(file);
    CFRelease(file);
    CGImageRelease(picture);
    CGContextRelease(context);
    CGColorSpaceRelease(space);
}

void render_reload(u64 at, u64 size) { images_written(at, size); }

void images_written(u64 at, u64 size) {
    leaving.written(at, size);
    overlapping(at, size, [&](Image *image) {
        image->filled = 0;
        u64 start = MAX(at, image->address), end = MIN(at + size, image->address + image->bytes);
        if (!image->on_gpu || (end - start) * 8 >= image->bytes) image->stale = true;
    });
}

void images_filled(u64 at, u64 size, u32 value) {
    overlapping(at, size, [&](Image *image) {
        u32 bits = image->surface.bits;
        bool even = bits >= 32 || (value >> 16 == (value & 0xFFFF) && (bits == 16 || (value >> 8 & 0xFF) == (value & 0xFF)));
        if (even && image->stale && !image->is_depth && at <= image->address && at + size >= image->address + image->bytes) image->filled = work_order, image->fill = value;
    });
}

void images_print(void) {
    layers_print();
    say("images: %zu alive of %llu made, %llu MB of game memory, %llu loads, %llu written back, %llu depths made again for their readers, %llu later, %llu of those in a hurry, %llu given up, %llu of one pixel given to the game", images.size(), made, bytes_total >> 20, loads, stores, depths_resized, leaving.laid, leaving.hurried, leaving.thrown, answers);
    if (cubes_torn) say("  a cube without six square faces was read as black %llu times, the last one at %llx", cubes_torn, cube_torn);
    u64 kinds[3] = {}, top = 0;
    for (auto &[at, image] : images) {
        kinds[image->on_gpu ? 0 : compressed(image->format) ? 1 : 2] += image->bytes;
        if (compressed(image->format) && image->surface.levels > 1 && MAX(image->surface.width, image->surface.height) >= 512) top += image->levels[1].offset;
    }
    say("  drawn %llu MB, packed textures %llu MB (top levels of the large ones %llu MB), plain textures %llu MB", kinds[0] >> 20, kinds[1] >> 20, top >> 20, kinds[2] >> 20);
    std::vector<std::pair<u32, std::string>> list;
    for (auto &[text, count] : reasons) list.push_back({count, text});
    std::sort(list.rbegin(), list.rend());
    for (size_t k = 0; k < list.size() && k < 14; ++k) say("  %u times: %s", list[k].first, list[k].second.c_str());
    reasons.clear();
}
