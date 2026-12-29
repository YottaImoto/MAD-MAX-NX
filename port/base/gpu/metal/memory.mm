#include "metal.h"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string.h>
#include <unordered_map>

#include "../pm4/pending.h"

id<MTLDevice> device;
u64 watched_frame, shader_running, batch_number = 1, frame_number = 1, work_order = 1, waited_time, waited_count, flying_most;
Filled filled;

namespace {

constexpr u64 CHUNK = 64ull << 20, ARENA = 16ull << 20;
constexpr u32 SAMPLES = 64;

struct Label {
    u64 at, value, event;
    u32 kind;
    bool signal;
};

struct Chunk {
    id<MTLBuffer> buffer;
    u64 start, end;
};

id<MTLCommandQueue> queue;
id<MTLCommandBuffer> commands;
id<MTLRenderCommandEncoder> drawing;
id<MTLComputeCommandEncoder> computing;
id<MTLBlitCommandEncoder> copying;
id<MTLFence> fence;
std::vector<Label> labels;
std::vector<id<MTLBuffer>> arenas, spare;
id<MTLBuffer> arena;
u64 arena_used = ARENA, mappings_seen;
id<MTLBuffer> samples;
u32 sample_place;
bool sampling;
std::unordered_map<u64, Chunk> chunks;
id<MTLBuffer> pages;
std::mutex guard;
std::condition_variable finished;
std::atomic<u64> completed, busy;
Pending pending;

void begin(void) {
    if (commands) return;
    commands = [queue commandBuffer];
}

void completed_batch(id<MTLCommandBuffer> buffer, u64 number, const std::vector<Label> &list, const std::vector<id<MTLBuffer>> &used) {
    busy += (u64)((buffer.GPUEndTime - buffer.GPUStartTime) * 1e9);
    if (buffer.error) say("GPU batch %llu failed: %s", number, buffer.error.localizedDescription.UTF8String);
    for (const Label &label : list) {
        if (label.kind) gpu_label_write(label.at, label.kind, label.value);
        if (label.signal) gpu_event(label.event);
    }
    gpu_labels_done((u32)list.size());
    std::lock_guard<std::mutex> hold(guard);
    spare.insert(spare.end(), used.begin(), used.end());
    completed.store(number);
    finished.notify_all();
}

}

id<MTLRenderCommandEncoder> render_encoder(MTLRenderPassDescriptor *pass) {
    encoder_end();
    begin();
    if (sampling) pass.visibilityResultBuffer = samples;
    drawing = [commands renderCommandEncoderWithDescriptor:pass];
    if (sampling) [drawing setVisibilityResultMode:MTLVisibilityResultModeCounting offset:sample_place * sizeof(u64)];
    [drawing waitForFence:fence beforeStages:MTLRenderStageVertex];
    return drawing;
}

id<MTLRenderCommandEncoder> render_current(void) { return drawing; }

id<MTLComputeCommandEncoder> compute_encoder(void) {
    if (computing) return computing;
    encoder_end();
    begin();
    computing = [commands computeCommandEncoderWithDispatchType:MTLDispatchTypeSerial];
    [computing waitForFence:fence];
    return computing;
}

id<MTLBlitCommandEncoder> blit_encoder(void) {
    if (copying) return copying;
    encoder_end();
    begin();
    copying = [commands blitCommandEncoder];
    [copying waitForFence:fence];
    return copying;
}

void encoder_end(void) {
    if (drawing) [drawing updateFence:fence afterStages:MTLRenderStageFragment], [drawing endEncoding];
    if (computing) [computing updateFence:fence], [computing endEncoding];
    if (copying) [copying updateFence:fence], [copying endEncoding];
    drawing = nil;
    computing = nil;
    copying = nil;
}

u64 render_busy(void) { return busy.load(); }

void render_submit(void) {
    @autoreleasepool {
        if (!commands && labels.empty()) return;
        encoder_end();
        begin();
        std::vector<Label> list;
        list.swap(labels);
        std::vector<id<MTLBuffer>> used;
        used.swap(arenas);
        u64 number = batch_number++;
        pending.finished(completed.load());
        flying_most = std::max(flying_most, number - completed.load());
        [commands addCompletedHandler:^(id<MTLCommandBuffer> buffer) { completed_batch(buffer, number, list, used); }];
        [commands commit];
        commands = nil;
    }
}

static void wait_batch(u64 number) {
    std::unique_lock<std::mutex> hold(guard);
    finished.wait(hold, [number] { return completed.load() >= number; });
}

u64 batch_done(void) { return completed.load(); }
void batch_wait(u64 number) {
    if (number == batch_number) render_submit();
    wait_batch(number);
}

void render_job(void) {}
void render_pace(void) { render_submit(); }
void screen_refreshed(void) {}
bool render_makes_frames(void) { return false; }
void render_cut(void) {}

void render_stuck(void) {}

void render_drain(void) {
    @autoreleasepool {
        render_submit();
        if (batch_number > 1) wait_batch(batch_number - 1);
    }
}

void render_label(u64 at, u32 kind, u64 value, u64 event, bool signal) { labels.push_back({at, value, event, kind, signal}); }

void render_samples(u64 to) {
    @autoreleasepool {
        if (!samples) samples = [device newBufferWithLength:(SAMPLES + 1) * sizeof(u64) options:MTLResourceStorageModeShared];
        encoder_end();
        sampling = !(to & sizeof(u64));
        u64 *values = (u64 *)samples.contents;
        if (sampling) sample_place = (sample_place + 1) % SAMPLES, values[sample_place] = 0;
        render_label(to, LABEL_SAMPLES, (u64)&values[sampling ? SAMPLES : sample_place], 0, false);
    }
}

Span upload_room(u64 size, u8 **data) {
    size = (size + 255) & ~255ull;
    if (size > ARENA) {
        id<MTLBuffer> big = [device newBufferWithLength:size options:MTLResourceStorageModeShared];
        *data = (u8 *)big.contents;
        return {big, 0, size};
    }
    if (arena_used + size > ARENA) {
        std::lock_guard<std::mutex> hold(guard);
        if (spare.empty()) spare.push_back([device newBufferWithLength:ARENA options:MTLResourceStorageModeShared]);
        if (arena) arenas.push_back(arena);
        arena = spare.back();
        spare.pop_back();
        arena_used = 0;
    }
    Span span = {arena, arena_used, size};
    *data = (u8 *)span.buffer.contents + span.offset;
    arena_used += size;
    return span;
}

bool memory_lend(u64 size, Span *lent) {
    *lent = {[device newBufferWithLength:size options:MTLResourceStorageModeShared], 0, size};
    return lent->buffer;
}

Span upload(const void *data, u64 size) {
    u8 *to;
    Span span = upload_room(size, &to);
    memcpy(to, data, size);
    return span;
}

Span guest_span(u64 at) {
    if (u64 version = guest_mappings_version(); version != mappings_seen) {
        chunks.clear();
        pages = nil;
        mappings_seen = version;
    }
    Chunk &chunk = chunks[at / CHUNK];
    if (!chunk.buffer) {
        u64 start, end, low = at / CHUNK * CHUNK;
        if (!guest_mapping(at, &start, &end)) {
            chunks.erase(at / CHUNK);
            return {};
        }
        chunk.start = start > low ? start : low;
        chunk.end = end < low + 2 * CHUNK ? end : low + 2 * CHUNK;
        chunk.buffer = [device newBufferWithBytesNoCopy:(void *)chunk.start length:chunk.end - chunk.start options:MTLResourceStorageModeShared | MTLResourceHazardTrackingModeUntracked deallocator:nil];
        if (!chunk.buffer) stop("Metal refused game memory %#llx-%#llx", chunk.start, chunk.end);
    }
    if (at < chunk.start || at >= chunk.end) return {};
    return {chunk.buffer, at - chunk.start, chunk.end - at};
}

bool guest_present(u64 at, u64 size) {
    u64 start, end;
    return at >= 0x10000 && guest_mapping(at, &start, &end) && at + size <= end;
}

bool guest_read(void *context, u64 at, void *out, u64 size) {
    if (!guest_present(at, size)) return false;
    memcpy(out, (const void *)at, size);
    return true;
}

Span guest_pages(void) {
    if (!pages) {
        pages = [device newBufferWithLength:GCN_GUEST_PAGES * 8 options:MTLResourceStorageModeShared];
        for (u64 page = 0; page < GCN_GUEST_PAGES; ++page) {
            u64 start, end, at = page << GCN_GUEST_PAGE_SHIFT;
            if (!guest_mapping(at, &start, &end)) continue;
            Span span = guest_span(at);
            ((u64 *)pages.contents)[page] = span.buffer.gpuAddress + span.offset;
        }
    }
    return {pages, 0, GCN_GUEST_PAGES * 8};
}

void use_guest_memory(id<MTLCommandEncoder> encoder, bool write) {
    guest_pages();
    MTLResourceUsage usage = write ? MTLResourceUsageRead | MTLResourceUsageWrite : MTLResourceUsageRead;
    for (auto &[at, chunk] : chunks) {
        if ([encoder conformsToProtocol:@protocol(MTLComputeCommandEncoder)]) [(id<MTLComputeCommandEncoder>)encoder useResource:chunk.buffer usage:usage];
        else [(id<MTLRenderCommandEncoder>)encoder useResource:chunk.buffer usage:usage stages:MTLRenderStageVertex | MTLRenderStageFragment];
    }
}

void guest_written(u64 at, u64 size) {
    static u64 low = option(SET_TRACE_WRITE), high = low + option(SET_TRACE_WRITE_SIZE);
    static u32 told;
    if (low && at < high && at + size > low && told++ < 200) say("frame %llu: GPU writes %#llx+%#llx, shader %llu", frame_number, at, size, shader_running);
    pending.write(at, size, batch_number);
    images_written(at, size);
    filled.wrote(at, size);
}

void guest_wait(u64 at, u64 size) {
    u64 last = pending.batch(at, size, completed.load());
    if (!last) return;
    u64 began = host_now();
    batch_wait(last);
    waited_time += host_now() - began;
    ++waited_count;
}

const void *guest_latest(u64 at, u64 size) { return pending.latest(at, size, completed.load()); }
void guest_copying(u64 to, u64 from, u64 size) { pending.copying(to, from, size, completed.load()); }

static u64 words_read, words_checked, words_wrong;

static void read_check(u64 at, const void *out, u64 size) {
    ++words_read;
    if (!pending.is_near(at, size, completed.load())) return;
    ++words_checked;
    render_drain();
    if (memcmp(out, (const void *)at, size) && words_wrong++ < 20) say("wrong read at %#llx, %llu bytes", at, size);
}

void reads_print(void) {
    if (words_read) say("reads: %llu, checked beside unfinished writes %llu, wrong %llu", words_read, words_checked, words_wrong);
}

void guest_reads_begin(void) { pending.mapped(guest_mappings_version()); }

bool guest_read_ready(void *context, u64 at, void *out, u64 size) {
    static const bool check = option(SET_CHECK_READS);
    if (!guest_present(at, size)) return false;
    const void *from = guest_latest(at, size);
    if (!from && size > 4) {
        for (u64 k = 0; k < size; k += 4)
            if (!guest_read_ready(context, at + k, (u8 *)out + k, std::min<u64>(size - k, 4))) return false;
        return true;
    }
    if (!from) guest_wait(at, size), from = (const void *)at;
    memcpy(out, from, size);
    if (check) read_check(at, out, size);
    return true;
}

void render_write(u64 at, const u32 *values, u32 count, bool same) {
    @autoreleasepool {
        late_wrote(at, (u64)count * 4);
        if (same) values += count - 1, count = 1;
        Span to = guest_span(at), from = upload(values, count * 4);
        if (!to.buffer) return;
        [blit_encoder() copyFromBuffer:from.buffer sourceOffset:from.offset toBuffer:to.buffer destinationOffset:to.offset size:count * 4];
        guest_written(at, count * 4);
    }
}

void render_copy(u64 to, u64 from, u64 size) {
    @autoreleasepool {
        late_read(from, size);
        late_wrote(to, size);
        while (size) {
            Span a = guest_span(to), b = guest_span(from);
            if (!a.buffer || !b.buffer) return;
            u64 piece = size < a.room ? size : a.room;
            piece = piece < b.room ? piece : b.room;
            [blit_encoder() copyFromBuffer:b.buffer sourceOffset:b.offset toBuffer:a.buffer destinationOffset:a.offset size:piece];
            guest_written(to, piece);
            to += piece;
            from += piece;
            size -= piece;
        }
    }
}

void render_fill(u64 to, u32 value, u64 size) {
    @autoreleasepool {
        if (meta_clear(to, size, value)) return;
        late_wrote(to, size);
        bool bytes = value == (value & 0xFF) * 0x01010101u;
        while (size) {
            Span a = guest_span(to);
            if (!a.buffer) return;
            u64 piece = size < a.room ? size : a.room;
            if (bytes) {
                [blit_encoder() fillBuffer:a.buffer range:NSMakeRange(a.offset, piece) value:(u8)value];
            } else {
                u8 *data;
                piece = piece < ARENA ? piece : ARENA;
                Span from = upload_room(piece, &data);
                for (u64 k = 0; k + 4 <= piece; k += 4) memcpy(data + k, &value, 4);
                [blit_encoder() copyFromBuffer:from.buffer sourceOffset:from.offset toBuffer:a.buffer destinationOffset:a.offset size:piece];
            }
            guest_written(to, piece);
            to += piece;
            size -= piece;
        }
    }
}

bool render_start(void) {
    device = MTLCreateSystemDefaultDevice();
    if (!device) return false;
    queue = [device newCommandQueueWithMaxCommandBufferCount:256];
    fence = [device newFence];
    ways_read();
    images_start();
    say("Metal: %s, buffers up to %llu MB", device.name.UTF8String, (u64)device.maxBufferLength >> 20);
    return true;
}
