#include "stopped.h"

#include <algorithm>
#include <deque>
#include <exception>
#include <map>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <tuple>

#include "../pm4/pending.h"
#include "../shader/walk.h"
#include "memory_switch.h"
#include "sent.h"
#include "system.h"

DkDevice device;
u64 batch_number = 1, frame_number = 1, work_order = 1, waited_time, waited_count, waits_full, cleaned_bytes, copies_put;
Hazards hazards;
Filled filled;

namespace {

constexpr u32 COMMAND_ROOM = 512 << 10, ARENA = 4 << 20, IMAGE_BLOCK = 32 << 20, EMPTY_BLOCKS = 2, DESCRIPTORS = 1 << 16, SAMPLERS = 2048;
constexpr u32 PUT_WORDS = 36, PAUSE = 7, QUEUE_ROOM = 2 << 20, QUEUE_JOBS = 2048;
constexpr u64 WINDOW = 8ull << 30, REACH = 8ull << 30, CACHE_PAGE = 4096, STILL = 1u << 31, LEAST_ROOM = 16, AGAIN_AREA = 64 << 20, AGAIN_SHOWN = 6, BOUNDLESS = 1 << 20;

struct Label {
    u64 at, value, event;
    u32 kind;
    bool signal;
};

struct Range {
    u64 at, size;
};

struct Stamp {
    u64 value, time;
};

struct Batch {
    DkCmdBuf commands;
    Block own, stamps;
    std::vector<Block> arenas, big, extra;
    std::vector<Label> labels;
    std::vector<Range> written;
    std::vector<Room> rooms;
    std::vector<u32> descriptors;
    std::vector<DkImage *> images;
    DkFence fence;
    u64 number;
    u32 first_call, last_call;
    DkCmdList list;
    u64 first_sent, end_sent, before_sent, looked;
    u32 samples;
    DkCmdBuf look;
    Block look_room, seen;
};

struct ListChunk {
    ListChunk *next;
    size_t size;
};

struct ListChunks {
    u8 before[32];
    ListChunk *used, *free;
};

struct ImageBlock {
    DkMemBlock memory;
    void *place;
    u32 size;
    std::vector<Range> free;
    bool fresh;
};

DkQueue queue;
Batch *current, *submitting;
std::vector<Batch *> idle;
std::vector<Block> spare, outlived;
Block arena, queue_commands;
std::deque<Batch *> sent;
Pending pending;
u32 guard, sent_count, wants_barrier = 1;
u64 gpu_busy, gpu_last;
u64 completed, arena_used = ARENA, space_base, space_gpu, space_seen;
u32 finished_word;
std::vector<ImageBlock> image_blocks;
Block image_descriptors, sampler_descriptors;
std::vector<u32> descriptors_free, descriptors_new;
u32 descriptor_next = 1, sampler_next;
u32 *flushed, flush_round, frame_round;
u64 cleaned_small;
struct Again {
    u32 pages, again;
} again[WINDOW / AGAIN_AREA];
u64 batch_began;
constexpr u64 FLYING = 64;
u8 *mapped;
SystemMap *maps;
u64 mapped_chunks, image_bytes, arena_count, short_times, blocks_made, blocks_given, inside_found, inside_none;
bool lists_known;
constexpr u32 PASSED = 2 * sizeof(Stamp), LOOKED = 3 * sizeof(Stamp), SAMPLES = 4 * sizeof(Stamp), MOST_SAMPLES = 4096 / sizeof(Stamp) - 4;
constexpr u32 UNCACHED = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached;
constexpr u64 RAISE_NS = 2000000000, STOPPING_NS = 10000000000, HUNG_NS = 4000000000;

void take(u32 *lock) {
    u32 seen = 0;
    if (__atomic_compare_exchange_n(lock, &seen, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
    while (__atomic_exchange_n(lock, 2, __ATOMIC_ACQUIRE)) host_wait(lock, 2, HOST_FOREVER_LOCK);
}
void give(u32 *lock) {
    if (__atomic_exchange_n(lock, 0, __ATOMIC_RELEASE) == 2) host_wake(lock, false);
}

Block block_make(u32 size, u32 flags, MemoryKind kind, void *storage = nullptr) {
    DkMemBlockMaker about;
    dkMemBlockMakerDefaults(&about, device, (size + 0xFFF) & ~0xFFFu);
    about.flags = flags;
    about.storage = storage;
    DkMemBlock memory = dkMemBlockCreate(&about);
    if (!memory) stop("no memory for a GPU block of %u KB", size >> 10);
    memory_add(memory, about.size, kind);
    return {memory, dkMemBlockGetGpuAddr(memory), (u8 *)dkMemBlockGetCpuAddr(memory)};
}

constexpr u32 SHARED = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;

void command_room(void *data, DkCmdBuf commands, size_t least) {
    Batch *batch = (Batch *)data;
    u32 size = std::max<u32>((u32)least, 256 << 10);
    batch->extra.push_back(block_make(size, SHARED, MEMORY_COMMANDS));
    dkCmdBufAddMemory(commands, batch->extra.back().memory, 0, (size + 0xFFF) & ~0xFFFu);
}

bool lists_check(void) {
    DkCmdBufMaker about;
    dkCmdBufMakerDefaults(&about, device);
    DkCmdBuf commands = dkCmdBufCreate(&about);
    Block room = block_make(4096, SHARED, MEMORY_COMMANDS);
    const ListChunks *chunks = (const ListChunks *)commands;
    bool fresh = !chunks->used && !chunks->free;
    dkCmdBufAddMemory(commands, room.memory, 0, 4096);
    dkCmdBufBarrier(commands, DkBarrier_Full, 0);
    dkCmdBufFinishList(commands);
    const ListChunk *first = chunks->used;
    bool taken = first && !chunks->free;
    dkCmdBufClear(commands);
    bool given = !chunks->used && chunks->free == first;
    dkCmdBufDestroy(commands);
    dkMemBlockDestroy(room.memory);
    return fresh && taken && given;
}

void commands_clear(DkCmdBuf commands) {
    ListChunks *chunks = (ListChunks *)commands;
    while (lists_known && chunks->used && chunks->used->next) {
        ListChunk *chunk = chunks->used->next;
        chunks->used->next = chunk->next;
        chunk->next = chunks->free;
        chunks->free = chunk;
    }
    dkCmdBufClear(commands);
}

Batch *batch_make(void) {
    Batch *batch = new Batch();
    DkCmdBufMaker about;
    dkCmdBufMakerDefaults(&about, device);
    about.userData = batch;
    about.cbAddMem = command_room;
    batch->commands = dkCmdBufCreate(&about);
    batch->own = block_make(COMMAND_ROOM, SHARED, MEMORY_COMMANDS);
    batch->stamps = block_make(4096, UNCACHED, MEMORY_OTHER);
    return batch;
}

void wait_batch(u64 number) {
    if (batch_done() >= number) return;
    u64 began = host_now();
    for (;;) {
        u32 seen = __atomic_load_n(&finished_word, __ATOMIC_SEQ_CST);
        if (batch_done() >= number) break;
        host_wait(&finished_word, seen, HOST_FOREVER);
    }
    beside(BESIDE_GPU_WAIT, host_now() - began);
}

void batch_begin(void) {
    if (batch_number > FLYING) wait_batch(batch_number - FLYING);
    take(&guard);
    if (!idle.empty()) current = idle.back(), idle.pop_back();
    std::vector<Block> read;
    read.swap(outlived);
    give(&guard);
    for (const Block &block : read) dkMemBlockDestroy(block.memory);
    if (!current) current = batch_make();
    current->number = batch_number;
    current->samples = 0;
    pending.finished(batch_done());
    current->first_call = calls_begin(current->stamps.gpu + PASSED);
    batch_began = host_now();
    ++flush_round;
    put([batch = current](DkCmdBuf) {
        DkCmdBuf to = batch->commands;
        stream_target(to);
        commands_clear(to);
        dkCmdBufAddMemory(to, batch->own.memory, 0, COMMAND_ROOM);
        ((volatile Stamp *)(batch->stamps.cpu + PASSED))->value = batch->first_call;
        dkCmdBufReportCounter(to, DkCounter_TimestampPipelineTop, batch->stamps.gpu);
        dkCmdBufBarrier(to, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_L2Cache);
        dkCmdBufBindImageDescriptorSet(to, image_descriptors.gpu, DESCRIPTORS);
        dkCmdBufBindSamplerDescriptorSet(to, sampler_descriptors.gpu, SAMPLERS);
    });
    wants_barrier = 0;
    hazards.passed();
}

Seen seen_of(const Batch *batch) {
    bool looked = batch->looked && (u32)((const volatile Stamp *)(batch->stamps.cpu + LOOKED))->value == (u32)batch->number;
    return {batch->own.gpu, (const u32 *)batch->seen.cpu, looked ? batch->looked : 0};
}

void commands_look(Batch *batch) {
    if (!batch->look) {
        DkCmdBufMaker about;
        dkCmdBufMakerDefaults(&about, device);
        batch->look = dkCmdBufCreate(&about);
        batch->look_room = block_make(4096, UNCACHED, MEMORY_COMMANDS);
        batch->seen = block_make(COMMAND_ROOM, UNCACHED, MEMORY_OTHER);
    }
    batch->looked = list_reach(batch->list, batch->own.gpu, COMMAND_ROOM);
    if (!batch->looked) return;
    dkCmdBufClear(batch->look);
    dkCmdBufAddMemory(batch->look, batch->look_room.memory, 0, 4096);
    dkCmdBufCopyBuffer(batch->look, batch->own.gpu, batch->seen.gpu, (u32)batch->looked);
    dkCmdBufBarrier(batch->look, DkBarrier_Full, 0);
    dkCmdBufReportValue(batch->look, (u32)batch->number, batch->stamps.gpu + LOOKED);
    dkQueueSubmitCommands(queue, dkCmdBufFinishList(batch->look));
}

void game_memory_list(std::vector<Memory> &out) {
    for (u64 slot = 0, run = 0; slot < WINDOW / SWITCH_CHUNK; slot += run ? run : 1) {
        for (run = 0; slot + run < WINDOW / SWITCH_CHUNK && mapped[slot + run];) ++run;
        if (run) out.push_back({space_gpu + slot * SWITCH_CHUNK, (const u8 *)space_base + slot * SWITCH_CHUNK, run * SWITCH_CHUNK, MEMORY_GAME});
    }
}

void batch_check(const Batch *batch) {
    u32 passed = (u32)((const volatile Stamp *)(batch->stamps.cpu + PASSED))->value;
    if (passed == batch->last_call) return;
    Stopped stopped = {.range = {batch->number, batch->first_call, passed, batch->last_call}, .list = batch->list, .first_sent = batch->first_sent, .before_sent = batch->before_sent, .seen = seen_of(batch), .mark = batch->stamps.gpu + PASSED};
    game_memory_list(stopped.memory);
    calls_stopped(stopped);
}

void batch_wait(Batch *batch) {
    u32 before = 0, waited = 0;
    DkResult result;
    while ((result = dkFenceWait(&batch->fence, HUNG_NS)) == DkResult_Timeout) {
        u32 passed = ((const volatile Stamp *)(batch->stamps.cpu + PASSED))->value;
        waited = passed == before ? waited + 1 : 1;
        before = passed;
        say("GPU batch %llu: %u of %u calls after %llu more seconds", batch->number, passed - batch->first_call, batch->last_call - batch->first_call, HUNG_NS / 1000000000);
        if (waited > 1) batch_check(batch);
    }
    if (result != DkResult_Success) say("GPU batch %llu did not finish", batch->number);
}

void written_drop(std::vector<Range> &written) {
    std::sort(written.begin(), written.end(), [](const Range &a, const Range &b) { return a.at < b.at; });
    for (size_t k = 0; k < written.size();) {
        u64 at = written[k].at, end = at;
        for (; k < written.size() && written[k].at <= end; ++k) end = std::max(end, written[k].at + written[k].size);
        system_cache_flush((const void *)at, end - at);
    }
}

void image_blocks_drop(u32 kept) {
    std::vector<ImageBlock> empty;
    take(&guard);
    for (ImageBlock &block : image_blocks) {
        if (!block.memory || block.fresh || block.free.size() != 1 || block.free[0].size != block.size) continue;
        if (block.size == IMAGE_BLOCK && kept) {
            --kept;
            continue;
        }
        empty.push_back(block);
        block = {};
    }
    blocks_given += empty.size();
    give(&guard);
    for (const ImageBlock &block : empty) dkMemBlockDestroy(block.memory), free(block.place);
}

void batch_finish(Batch *batch) {
    batch_wait(batch);
    if (dkQueueIsInErrorState(queue)) batch_check(batch);
    const volatile Stamp *stamps = (const volatile Stamp *)batch->stamps.cpu;
    u64 from = std::max((u64)stamps[0].time, gpu_last), to = stamps[1].time;
    if (to > from) __atomic_add_fetch(&gpu_busy, dkTimestampToNs(to - from), __ATOMIC_RELAXED), gpu_last = to;
    written_drop(batch->written);
    for (const Label &label : batch->labels) {
        if (label.kind) gpu_label_write(label.at, label.kind, label.value);
        if (label.signal) gpu_event(label.event);
    }
    gpu_labels_done((u32)batch->labels.size());
    sent_taken(batch->end_sent);
    sent_check(batch->number, batch->first_sent, batch->end_sent);
    if (Seen seen = seen_of(batch); seen.size) sent_seen(batch->number, batch->first_sent, batch->end_sent, seen);
    for (const Block &block : batch->extra) dkMemBlockDestroy(block.memory);
    batch->extra.clear();
    batch->labels.clear();
    batch->written.clear();
    take(&guard);
    spare.insert(spare.end(), batch->arenas.begin(), batch->arenas.end());
    batch->arenas.clear();
    outlived.insert(outlived.end(), batch->big.begin(), batch->big.end());
    batch->big.clear();
    for (const Room &room : batch->rooms) {
        std::vector<Range> &free = image_blocks[room.block].free;
        auto at = std::lower_bound(free.begin(), free.end(), room.offset, [](const Range &range, u32 offset) { return range.at < offset; });
        at = free.insert(at, {room.offset, room.size});
        if (at + 1 != free.end() && at->at + at->size == (at + 1)->at) at->size += (at + 1)->size, free.erase(at + 1);
        if (at != free.begin() && (at - 1)->at + (at - 1)->size == at->at) (at - 1)->size += at->size, free.erase(at);
        image_bytes -= room.size;
    }
    batch->rooms.clear();
    descriptors_free.insert(descriptors_free.end(), batch->descriptors.begin(), batch->descriptors.end());
    batch->descriptors.clear();
    for (DkImage *image : batch->images) delete image;
    batch->images.clear();
    u64 number = batch->number;
    idle.push_back(batch);
    give(&guard);
    image_blocks_drop(switch_memory_spare((u64)EMPTY_BLOCKS * IMAGE_BLOCK) ? EMPTY_BLOCKS : 0);
    __atomic_store_n(&completed, number, __ATOMIC_RELEASE);
    __atomic_add_fetch(&finished_word, 1, __ATOMIC_SEQ_CST);
    host_wake(&finished_word, true);
}

void finisher(void *unused) {
    for (u32 done = 0;; ++done) {
        while (__atomic_load_n(&sent_count, __ATOMIC_ACQUIRE) == done) host_wait(&sent_count, done, HOST_FOREVER);
        take(&guard);
        Batch *batch = sent.front();
        sent.pop_front();
        give(&guard);
        batch_finish(batch);
    }
}

bool chunk_ready(u64 at, bool write) {
    u64 slot = (at - space_base) / SWITCH_CHUNK;
    if (mapped[slot]) return true;
    if (write) switch_memory_commit(at);
    if (!switch_memory_committed(at)) return false;
    u64 offset = slot * SWITCH_CHUNK;
    u32 problem = system_chunk_map(device, &maps[slot], (void *)(space_base + offset), SWITCH_CHUNK, space_gpu + offset);
    if (problem) stop("the GPU refused game memory at %#llx: %#x", space_base + offset, problem);
    mapped[slot] = 1;
    ++mapped_chunks;
    beside(BESIDE_CHUNKS, 1);
    return true;
}

u32 still_mark(void) { return (u32)(STILL | gpu_frame); }

void cache_ready(u64 at, u64 size) {
    static u64 frame;
    if (size <= CACHE_PAGE) return cleaned_small += size, cache_clean_now(at, size);
    if (frame != frame_number) frame = frame_number, frame_round = flush_round - 1;
    u32 still = still_mark(), mark = option(SET_CLEAN_ONCE) && gpu_memory_still(at) ? still : flush_round;
    for (u64 page = at / CACHE_PAGE, last = (at + size - 1) / CACHE_PAGE; page <= last;) {
        u64 slot = page - space_base / CACHE_PAGE, run = 0;
        while (page + run <= last && flushed[slot + run] != flush_round && flushed[slot + run] != still) {
            Again &area = again[(slot + run) * CACHE_PAGE / AGAIN_AREA];
            ++area.pages, area.again += flushed[slot + run] > frame_round && flushed[slot + run] < STILL;
            flushed[slot + run++] = mark;
        }
        if (run) cache_clean_now(page * CACHE_PAGE, run * CACHE_PAGE);
        page += run ? run : 1;
    }
}

}

void cache_clean_now(u64 at, u64 size) {
    batch_open();
    cleaned_bytes += size;
    bool light = ways.cache;
    put([=](DkCmdBuf) { light ? system_cache_clean((const void *)at, size) : system_cache_flush((const void *)at, size); });
}

void batch_open(void) {
    if (!current) batch_begin();
}

void image_drop(DkImage *image) {
    batch_open();
    current->images.push_back(image);
}

static void barrier_emit(bool full) {
    constexpr u32 ONE_VALUE = 4u << 29, SHADER_CACHES = 0x369, DATA = 1 << 4, CONSTANTS = 1 << 12;
    waits_full += full;
    calls_wait(full ? WAIT_FULL : WAIT_LIGHT);
    u32 narrow = full ? 0 : ways.narrow;
    Written dropped = narrow < 2 ? Written{true, true} : hazards.behind;
    put([=](DkCmdBuf to) {
        dkCmdBufBarrier(to, full ? DkBarrier_Full : DkBarrier_Primitives, (dropped.images ? DkInvalidateFlags_Image : 0) | (narrow ? 0 : DkInvalidateFlags_Shader) | (full ? DkInvalidateFlags_L2Cache : 0));
        u32 word = ONE_VALUE | (DATA | CONSTANTS) << 16 | SHADER_CACHES;
        if (narrow && dropped.data) dkCmdBufReplayCmds(to, &word, 1);
    });
}

static void descriptors_ready(void) {
    if (descriptors_new.empty()) return;
    put([](DkCmdBuf to) { dkCmdBufBarrier(to, DkBarrier_None, DkInvalidateFlags_Descriptors); });
    descriptors_new.clear();
}

void barrier_wanted(void) { wants_barrier = 1; }

void barrier_place(void) {
    batch_open();
    descriptors_ready();
    if (!wants_barrier) return;
    barrier_emit(true);
    wants_barrier = 0;
    hazards.passed();
}

void hazards_place(bool commands_read) {
    batch_open();
    descriptors_ready();
    bool full = wants_barrier || commands_read;
    if (hazards.take(wants_barrier, full, full || ways.narrow < 2)) barrier_emit(full);
    wants_barrier = 0;
}

DkQueue queue_main(void) { return queue; }

const u32 *commands_cpu(DkGpuAddr at, u64 size, bool *lasting) {
    auto inside = [=](const Block &block) { return at >= block.gpu && at + size <= block.gpu + dkMemBlockGetSize(block.memory) ? (const u32 *)(block.cpu + (at - block.gpu)) : nullptr; };
    *lasting = false;
    if (const u32 *found = queue_commands.memory ? inside(queue_commands) : nullptr) return found;
    if (!submitting) return nullptr;
    *lasting = true;
    if (const u32 *found = inside(submitting->own)) return found;
    for (const Block &block : submitting->extra)
        if (const u32 *found = inside(block)) return found;
    return nullptr;
}
u64 batch_done(void) { return __atomic_load_n(&completed, __ATOMIC_ACQUIRE); }

void render_submit(void) {
    if (!current) return;
    gpu_stamp(0, PAUSE, 0, 0);
    Batch *batch = current;
    batch->last_call = calls_end();
    current = nullptr;
    ++batch_number;
    put([=](DkCmdBuf to) {
        dkCmdBufReportValue(to, batch->last_call, batch->stamps.gpu + PASSED);
        dkCmdBufReportCounter(to, DkCounter_Timestamp, batch->stamps.gpu + sizeof(Stamp));
        submitting = batch;
        blocks_batch(batch->number);
        batch->list = dkCmdBufFinishList(to);
        static u64 before;
        batch->before_sent = before;
        before = batch->first_sent = sent_now();
        if (sent_kept()) commands_look(batch);
        dkQueueSubmitCommands(queue, batch->list);
        dkQueueSignalFence(queue, &batch->fence, true);
        dkQueueFlush(queue);
        batch->end_sent = sent_now();
        submitting = nullptr;
        take(&guard);
        sent.push_back(batch);
        give(&guard);
        __atomic_add_fetch(&sent_count, 1, __ATOMIC_RELEASE);
        host_wake(&sent_count, true);
    });
    stream_flush();
    if (calls_alone() && batch_number > 2) wait_batch(batch_number - 2);
}

void render_job(void) { ++flush_round; }
void render_pace(void) {
    static const u64 ahead = option(SET_BATCHES_AHEAD);
    if (!current || host_now() - batch_began <= option(SET_BATCH_MS) * 1000000) return;
    if (!ahead || batch_number - 1 - batch_done() < ahead) render_submit();
}

void render_drain(void) {
    render_submit();
    if (batch_number > 1) wait_batch(batch_number - 1);
}

void render_label(u64 at, u32 kind, u64 value, u64 event, bool signal) {
    batch_open();
    current->labels.push_back({at, value, event, kind, signal});
}

void render_samples(u64 to) {
    batch_open();
    if (current->samples == MOST_SAMPLES) render_submit(), batch_open();
    u32 at = SAMPLES + current->samples++ * sizeof(Stamp);
    put([from = current->stamps.gpu + at](DkCmdBuf list) { dkCmdBufReportCounter(list, DkCounter_SamplesPassed, from); });
    render_label(to, LABEL_SAMPLES, (u64)(current->stamps.cpu + at), 0, false);
}

Span upload_room(u64 size, u8 **data) {
    batch_open();
    size = (size + 255) & ~255ull;
    if (size > ARENA) {
        current->big.push_back(block_make((u32)size, SHARED, MEMORY_UPLOAD));
        const Block &big = current->big.back();
        *data = big.cpu;
        return {big.gpu, big.cpu, size};
    }
    if (arena_used + size > ARENA) {
        Block next = {};
        take(&guard);
        if (!spare.empty()) next = spare.back(), spare.pop_back();
        give(&guard);
        if (!next.memory) next = block_make(ARENA, SHARED, MEMORY_UPLOAD), ++arena_count;
        if (arena.memory) current->arenas.push_back(arena);
        arena = next;
        arena_used = 0;
    }
    Span span = {arena.gpu + arena_used, arena.cpu + arena_used, size};
    *data = span.cpu;
    arena_used += size;
    return span;
}

Span upload(const void *data, u64 size) {
    u8 *to;
    Span span = upload_room(size, &to);
    memcpy(to, data, size);
    return span;
}

void batch_wait(u64 number) {
    if (number == batch_number) render_submit();
    wait_batch(number);
}

bool memory_lend(u64 size, Block *lent) {
    if (!switch_memory_spare(size)) return false;
    *lent = block_make((u32)size, SHARED, MEMORY_UPLOAD);
    return true;
}
void memory_return(const Block &lent) { dkMemBlockDestroy(lent.memory); }

bool guest_piece(u64 at, u64 *start, u64 *end) {
    static GuestMapping last;
    return guest_mapping_known(&last, at, start, end);
}

bool guest_present(u64 at, u64 size) {
    u64 start, end;
    return at - space_base < WINDOW && guest_mapping(at, &start, &end) && at + size <= end;
}

bool guest_read(void *context, u64 at, void *out, u64 size) {
    if (!guest_present(at, size)) return false;
    memcpy(out, (const void *)at, size);
    return true;
}

DkGpuAddr guest_gpu(u64 at, u64 size, bool write) {
    u64 start, end;
    return guest_piece(at, &start, &end) ? guest_gpu(at, size, write, end) : DK_GPU_ADDR_INVALID;
}

DkGpuAddr guest_gpu(u64 at, u64 size, bool write, u64 end) {
    if (at - space_base >= WINDOW) return DK_GPU_ADDR_INVALID;
    u64 clean_end = !write && size > end - at && ways.cache ? at + BOUNDLESS : end;
    size = size ? std::min(size, end - at) : 1;
    for (u64 chunk = at & ~(u64)(SWITCH_CHUNK - 1); chunk < at + size; chunk += SWITCH_CHUNK) {
        if (!chunk_ready(chunk, write)) continue;
        u64 low = std::max(chunk, at), high = std::min({chunk + SWITCH_CHUNK, at + size, clean_end});
        if (low < high) cache_ready(low, high - low);
    }
    return space_gpu + (at - space_base);
}

DkGpuAddr guest_window(u32 index) { return space_gpu + ((u64)index << 32); }

void guest_window_ready(void) {
    if (u32 now = switch_memory_changes(); now != space_seen) {
        for (u64 at = space_base; at < space_base + switch_game_space().size; at += SWITCH_CHUNK) chunk_ready(at, false);
        space_seen = now;
    }
}

void guest_written(u64 at, u64 size) {
    batch_open();
    current->written.push_back({at, size});
    pending.write(at, size, batch_number);
    images_written(at, size);
    filled.wrote(at, size);
}

static Range bent_join(u64 at, u64 end) {
    static std::map<u64, u64> bent;
    static u64 frame;
    if (frame != gpu_frame) frame = gpu_frame, bent.clear();
    auto next = bent.lower_bound(at);
    if (next != bent.begin() && at < std::prev(next)->second + LEAST_ROOM) --next;
    while (next != bent.end() && next->first < end + LEAST_ROOM) at = std::min(at, next->first), end = std::max(end, next->second), next = bent.erase(next);
    bent.emplace(at, end);
    return {at, end - at};
}

void guest_bent(u64 at, u64 size) {
    guest_written(at, size);
    if (!option(SET_CLEAN_ONCE)) return;
    Range whole = bent_join(at, at + size);
    u64 first = std::max(whole.at, at - std::min<u64>(at, CACHE_PAGE)), last = std::min(whole.at + whole.size, at + size + CACHE_PAGE);
    for (u64 slot = (first - space_base + CACHE_PAGE - 1) / CACHE_PAGE, end = (last - space_base) / CACHE_PAGE; slot < end; ++slot) flushed[slot] = still_mark();
}

const void *guest_latest(u64 at, u64 size) { return pending.latest(at, size, batch_done()); }
void guest_copying(u64 to, u64 from, u64 size) { pending.copying(to, from, size, batch_done()); }

void guest_reads_begin(void) { pending.mapped(guest_mappings_version()); }

bool guest_read_ready(void *context, u64 at, void *out, u64 size) {
    if (pending.is_calm(at, size)) {
        if (size == 4) memcpy(out, (const void *)at, 4);
        else memcpy(out, (const void *)at, size);
        return true;
    }
    if (!guest_present(at, size)) return false;
    const void *from = guest_latest(at, size);
    if (!from && size > 4) {
        for (u64 k = 0; k < size; k += 4)
            if (!guest_read_ready(context, at + k, (u8 *)out + k, std::min<u64>(size - k, 4))) return false;
        return true;
    }
    if (!from) {
        u64 wc = waited_count;
        guest_wait(at, size), from = (const void *)at;
        if (waited_count != wc) {
            static u32 ww_log;
            if (ww_log++ < 6) say("walk_wait#%u: at=%#llx size=%llu", ww_log, at, size);
        }
    }
    memcpy(out, from, size);
    return true;
}

void guest_walk(const gcn_walk_step *steps, size_t count, const u32 *user, u32 *flat) {
    walk(steps, count, user, flat, [](u64 at, u64 size) { return pending.is_calm(at, size); }, [](u64 at, void *out, u64 size) { return guest_read_ready(nullptr, at, out, size); });
}

void guest_wait(u64 at, u64 size) {
    u64 last = pending.batch(at, size, batch_done());
    if (!last) return;
    u64 began = host_now();
    batch_wait(last);
    waited_time += host_now() - began;
    ++waited_count;
}

void render_write(u64 at, const u32 *values, u32 count, bool same) {
    late_wrote(at, (u64)count * 4);
    if (same) values += count - 1, count = 1;
    DkGpuAddr to = guest_gpu(at, count * 4, true);
    if (to == DK_GPU_ADDR_INVALID) return;
    barrier_place();
    Span from = upload(values, count * 4);
    put([=](DkCmdBuf list) { dkCmdBufCopyBuffer(list, from.gpu, to, count * 4); }, call_add({.kind = CALL_COPY, .count = count * 4, .hash = to, .other = from.gpu}));
    barrier_wanted();
    guest_written(at, count * 4);
}

bool copy_put(u64 to, u64 from, u64 size) {
    static u32 last_call;
    struct Words {
        u32 list[PUT_WORDS];
    } words;
    if (!option(SET_SHORT_COPIES) || !size || size > sizeof words || (to | size) & 3) return false;
    const void *data = guest_present(from, size) ? guest_latest(from, size) : nullptr;
    if (!data) return false;
    late_read(from, size);
    late_wrote(to, size);
    DkGpuAddr target = guest_gpu(to, size, true);
    if (target == DK_GPU_ADDR_INVALID) return false;
    if (last_call != calls_end()) barrier_wanted(), barrier_place();
    memcpy(words.list, data, size);
    guest_copying(to, from, size);
    last_call = call_add({.kind = CALL_COPY, .count = (u32)size, .hash = target, .other = from});
    put([=](DkCmdBuf list) { dkCmdBufPushData(list, target, words.list, (u32)size); }, last_call);
    barrier_wanted();
    guest_written(to, size);
    ++copies_put;
    return true;
}

void render_copy(u64 to, u64 from, u64 size) {
    late_read(from, size);
    late_wrote(to, size);
    if (images_copy(to, from, size)) return;
    if (size >= 1000000) {
        static u32 rc_log;
        if (rc_log++ < 8) say("rcopy_miss#%u: to=%#llx from=%#llx size=%llu", rc_log, to, from, size);
    }
    DkGpuAddr source = guest_gpu(from, size, false), target = guest_gpu(to, size, true);
    if (source == DK_GPU_ADDR_INVALID || target == DK_GPU_ADDR_INVALID) return;
    barrier_wanted();
    barrier_place();
    put([=](DkCmdBuf list) { dkCmdBufCopyBuffer(list, source, target, (u32)size); }, call_add({.kind = CALL_COPY, .count = (u32)size, .hash = target, .other = source}));
    barrier_wanted();
    guest_written(to, size);
}

void render_fill(u64 to, u32 value, u64 size) {
    if (meta_clear(to, size, value)) return;
    late_wrote(to, size);
    if (size >= 1000000) {
        static u32 rf_log;
        if (rf_log++ < 8) say("rfill_big#%u: to=%#llx val=%#x size=%llu", rf_log, to, value, size);
    }
    DkGpuAddr target = guest_gpu(to, size, true);
    if (target == DK_GPU_ADDR_INVALID || !size) return;
    u64 piece = std::min<u64>(size, 256 << 10);
    u8 *data;
    Span from = upload_room(piece, &data);
    for (u64 k = 0; k + 4 <= piece; k += 4) memcpy(data + k, &value, 4);
    barrier_wanted();
    barrier_place();
    for (u64 done = 0; done < size; done += piece) {
        u32 now = (u32)std::min(piece, size - done);
        put([=](DkCmdBuf list) { dkCmdBufCopyBuffer(list, from.gpu, target + done, now); }, call_add({.kind = CALL_COPY, .count = now, .hash = target + done, .other = from.gpu}));
    }
    barrier_wanted();
    guest_written(to, size);
    images_filled(to, size, value);
}

static bool room_find(u32 size, u32 align, Room *out) {
    take(&guard);
    bool found = false;
    for (u32 k = 0; k < image_blocks.size() && !found; ++k) {
        std::vector<Range> &free = image_blocks[k].free;
        for (size_t n = 0; n < free.size() && !found; ++n) {
            u64 start = (free[n].at + align - 1) / align * align, end = free[n].at + free[n].size;
            if (start + size > end) continue;
            Range before = {free[n].at, start - free[n].at}, after = {start + size, end - start - size};
            free.erase(free.begin() + (std::ptrdiff_t)n);
            if (after.size) free.insert(free.begin() + (std::ptrdiff_t)n, after);
            if (before.size) free.insert(free.begin() + (std::ptrdiff_t)n, before);
            image_bytes += size;
            *out = {k, (u32)start, size};
            found = true;
        }
    }
    if (found)
        for (ImageBlock &block : image_blocks) block.fresh = false;
    give(&guard);
    return found;
}

static void image_block_add(u32 size, void *place) {
    void *storage = (void *)(((uintptr_t)place + DK_MEMBLOCK_ALIGNMENT - 1) & ~(uintptr_t)(DK_MEMBLOCK_ALIGNMENT - 1));
    DkMemBlock memory = block_make(size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, MEMORY_PICTURES, storage).memory;
    take(&guard);
    auto at = std::find_if(image_blocks.begin(), image_blocks.end(), [](const ImageBlock &block) { return !block.memory; });
    if (at == image_blocks.end()) at = image_blocks.insert(at, ImageBlock{});
    *at = {memory, place, size, {{0, size}}, true};
    ++blocks_made;
    beside(BESIDE_BLOCKS, 1);
    give(&guard);
}

Room room_take(u32 size, u32 align) {
    size = (size + 0xFFF) & ~0xFFFu;
    align = std::max(align, 0x1000u);
    u32 block = std::max(size, IMAGE_BLOCK), asked = block + DK_MEMBLOCK_ALIGNMENT;
    Room room;
    for (u32 tries = 0; !room_find(size, align, &room); ++tries) {
        if (switch_memory_spare(block)) {
            image_block_add(block, switch_memory_place(asked, true));
        } else if (void *inside = switch_memory_place(asked, false)) {
            ++inside_found;
            image_block_add(block, inside);
        } else if (tries < 2) {
            ++inside_none;
            if (tries) images_spare();
            render_drain();
            ++short_times;
        } else {
            image_blocks_drop(0);
            image_block_add(block, switch_memory_place(asked, true));
        }
    }
    return room;
}

void room_give(Room room) {
    batch_open();
    current->rooms.push_back(room);
}
DkMemBlock room_block(const Room &room) { return image_blocks[room.block].memory; }

u32 descriptor_image(const DkImageView &view, bool storage) {
    batch_open();
    u32 id;
    take(&guard);
    if (!descriptors_free.empty()) id = descriptors_free.back(), descriptors_free.pop_back();
    else id = descriptor_next++;
    give(&guard);
    if (id >= DESCRIPTORS) stop("too many image views");
    dkImageDescriptorInitialize((DkImageDescriptor *)image_descriptors.cpu + id, &view, storage, false);
    descriptors_new.push_back(id);
    return id;
}
void descriptor_release(u32 id) {
    batch_open();
    current->descriptors.push_back(id);
}
u32 descriptor_sampler(const DkSampler &sampler) {
    batch_open();
    if (sampler_next == SAMPLERS) stop("too many samplers");
    dkSamplerDescriptorInitialize((DkSamplerDescriptor *)sampler_descriptors.cpu + sampler_next, &sampler);
    descriptors_new.push_back(sampler_next);
    return sampler_next++;
}

static void device_problem(void *data, const char *context, DkResult result, const char *message) {
    say("deko3d: %s: %d %s", context, (int)result, message);
    if (result != DkResult_Success) stop("deko3d stopped");
}

static void error_told(void) {
    try {
        if (std::current_exception()) throw;
    } catch (const std::exception &error) {
        stop("an error of C++ nobody caught: %s", error.what());
    } catch (...) {
        stop("an error of C++ nobody caught, without a text");
    }
    stop("C++ gave up without an error");
}

bool render_start(void) {
    std::set_terminate(error_told);
    DkDeviceMaker about;
    dkDeviceMakerDefaults(&about);
    about.cbDebug = device_problem;
    device = dkDeviceCreate(&about);
    if (!device) return false;
    DkQueueMaker way;
    dkQueueMakerDefaults(&way, device);
    way.commandMemorySize = QUEUE_ROOM;
    way.flushThreshold = 1 << 17;
    way.perWarpScratchMemorySize = PACK_SCRATCH;
    way.maxConcurrentComputeJobs = QUEUE_JOBS;
    queue = dkQueueCreate(&way);
    if (!queue) return false;
    if (DkMemBlock block = (DkMemBlock)system_queue_commands(queue, QUEUE_ROOM)) {
        queue_commands = {block, dkMemBlockGetGpuAddr(block), (u8 *)dkMemBlockGetCpuAddr(block)};
        memory_add(block, QUEUE_ROOM, MEMORY_COMMANDS);
    }
    ways_read();
    lists_known = lists_check();
    say(lists_known ? "deko3d: command lists reuse their memory" : "deko3d: command lists have another layout and lose their memory");
    stream_start(option(SET_RENDER_THREADS) > 1, calls_start());
    SwitchSpace space = switch_game_space();
    space_base = space.base;
    if (u32 problem = system_window_reserve(device, WINDOW + REACH, &space_gpu)) stop("no GPU addresses for the game's memory: %#x", problem);
    flushed = (u32 *)calloc(WINDOW / CACHE_PAGE, 4);
    mapped = (u8 *)calloc(WINDOW / SWITCH_CHUNK, 1);
    maps = (SystemMap *)calloc(space.size / SWITCH_CHUNK, sizeof *maps);
    image_descriptors = block_make(DESCRIPTORS * sizeof(DkImageDescriptor), SHARED | DkMemBlockFlags_ZeroFillInit, MEMORY_PICTURE_LIST);
    sampler_descriptors = block_make(SAMPLERS * sizeof(DkSamplerDescriptor), SHARED | DkMemBlockFlags_ZeroFillInit, MEMORY_SAMPLER_LIST);
    if (!host_thread_start(finisher, NULL, 256 << 10, "gpu finisher", HOST_PRIORITY_GPU, HOST_ANY_CORE)) stop("cannot start the GPU finisher");
    images_start();
    shaders_start();
    say("deko3d: game memory at %#llx, for the GPU at %#llx", space_base, space_gpu);
    return true;
}

namespace {

constexpr u32 WATCHED = 8192, SHOWN = 256;
struct Mark {
    u64 hash;
    u32 stage, width, height, calls;
};
struct Spent {
    u64 time;
    u32 calls, runs;
};
Block watch_block;
std::vector<Mark> marks;
u64 watch_last, watch_placed;
bool watching, watching_together;

void watch_report(void) {
    if (marks.size() < 3) return;
    std::map<std::tuple<u64, u32, u32, u32>, Spent> spent;
    const volatile Stamp *stamps = (const volatile Stamp *)watch_block.cpu;
    u64 whole = 0, calls = 0, runs = 0, pause = 0;
    for (size_t k = 1; k + 1 < marks.size(); ++k) {
        u64 now = stamps[k + 1].time, before = stamps[k].time, time = now > before ? now - before : 0;
        const Mark &mark = marks[k];
        if (mark.stage == PAUSE) {
            pause += time;
            continue;
        }
        Spent &sum = spent[{mark.hash, mark.stage, mark.stage == 6 ? 0 : mark.width, mark.stage == 6 ? 0 : mark.height}];
        sum.time += time, sum.calls += mark.calls, ++sum.runs;
        whole += time, calls += mark.calls, ++runs;
    }
    std::vector<std::pair<u64, std::string>> lines;
    char text[160];
    for (const auto &[key, value] : spent) {
        snprintf(text, sizeof text, "%7.3f ms %5u times in %4u runs, shader %016llx stage %u %ux%u", (double)dkTimestampToNs(value.time) / 1e6, value.calls, value.runs, std::get<0>(key), std::get<1>(key), std::get<2>(key), std::get<3>(key));
        lines.push_back({value.time, text});
    }
    std::sort(lines.rbegin(), lines.rend());
    say("GPU frame: %.2f ms in %llu calls and %llu runs, %.2f ms between batches, %s", (double)dkTimestampToNs(whole) / 1e6, calls, runs, (double)dkTimestampToNs(pause) / 1e6, watching_together ? "compute that ran together under its first shader" : "every shader apart");
    std::string all;
    for (size_t k = 0; k < lines.size() && k < SHOWN; ++k) all += "  " + lines[k].second + "\n";
    host_log(all.data(), all.size());
}

}

void gpu_stamp(u64 hash, u32 stage, u32 width, u32 height) {
    if (!watching) return;
    bool waited = hazards.placed != watch_placed;
    watch_placed = hazards.placed;
    if (!marks.empty()) {
        Mark &last = marks.back();
        bool same = last.hash == hash && last.stage == stage && last.width == width && last.height == height;
        if (same || (watching_together && !waited && stage == 6 && last.stage == 6)) return void(++last.calls);
    }
    if (marks.size() == WATCHED) return;
    batch_open();
    DkGpuAddr at = watch_block.gpu + marks.size() * sizeof(Stamp);
    marks.push_back({hash, stage, width, height, 1});
    put([=](DkCmdBuf to) { dkCmdBufReportCounter(to, DkCounter_Timestamp, at); });
}

extern "C" _Noreturn void __wrap__ZN2dk6detail10RaiseErrorE8DkResult(DkResult result) {
    host_sleep(RAISE_NS);
    if (calls_stopping()) host_sleep(STOPPING_NS);
    char text[256];
    if (system_gpu_problem(text, sizeof text) && submitting) batch_check(submitting);
    stop("deko3d gave up with %d: %s", (int)result, text);
}

void gpu_watch(void) {
    static const u64 every = option(SET_GPU_WATCH);
    if (watching) {
        gpu_stamp(0, 0, 0, 0);
        watching = false;
        watch_last = batch_number;
        return;
    }
    if (watch_last) {
        if (batch_done() < watch_last) return;
        watch_last = 0;
        return watch_report();
    }
    if (!every || frame_number % every) return;
    if (!watch_block.memory) watch_block = block_make(WATCHED * sizeof(Stamp), SHARED, MEMORY_OTHER);
    marks.clear();
    watching = true;
    watching_together = !watching_together;
    gpu_stamp(0, 0, 0, 0);
}

void render_stuck(void) {
    const Batch *batch = submitting;
    say("stuck: GPU batches made %llu, sent %u, done %llu%s", batch_number - 1, __atomic_load_n(&sent_count, __ATOMIC_ACQUIRE), batch_done(), batch ? ", one is on its way to the GPU" : "");
}

u64 render_busy(void) { return __atomic_load_n(&gpu_busy, __ATOMIC_RELAXED); }

void cache_print(double frames) {
    static u64 small;
    std::vector<std::pair<u32, u32>> areas;
    u64 pages = 0, twice = 0;
    for (u32 k = 0; k < WINDOW / AGAIN_AREA; ++k) {
        pages += again[k].pages, twice += again[k].again;
        if (again[k].again) areas.push_back({again[k].again, k});
    }
    std::sort(areas.rbegin(), areas.rend());
    double share = CACHE_PAGE / 1048576.0 / frames;
    std::string where;
    char text[64];
    for (size_t k = 0; k < areas.size() && k < AGAIN_SHOWN; ++k) snprintf(text, sizeof text, "; %llx %.1f of %.1f", space_base + areas[k].second * AGAIN_AREA, areas[k].first * share, again[areas[k].second].pages * share), where += text;
    say("cache a frame, MB: %.1f by pages, %.1f of it again in the same frame, %.1f in small pieces%s", (double)pages * share, (double)twice * share, (double)(cleaned_small - small) / 1048576 / frames, where.c_str());
    memset(again, 0, sizeof again);
    small = cleaned_small;
}

void render_print(void) {
    static u64 before_busy, before_time, before_batch, before_frame;
    u64 busy = render_busy(), now = host_now(), frames = std::max<u64>(frame_number - before_frame, 1);
    if (before_time) say("frame time %.1f ms, GPU busy %.1f ms, %llu batches a frame", (double)(now - before_time) / 1e6 / (double)frames, (double)(busy - before_busy) / 1e6 / (double)frames, (batch_number - before_batch) / frames);
    before_busy = busy, before_time = now, before_batch = batch_number, before_frame = frame_number;
    say("GPU queue: at most %llu pieces of commands on their way at once, %u waits of a millisecond for a place", sent_most(), system_full_waits());
    u64 blocks = 0, room = 0;
    take(&guard);
    for (const ImageBlock &block : image_blocks) blocks += block.size != 0, room += block.size;
    u64 made = blocks_made, given = blocks_given;
    give(&guard);
    say("GPU memory: %llu MB of images in %llu blocks of %llu MB, %llu blocks made and %llu given back, room inside the heap found %llu times and missed %llu, short %llu times, %llu arenas, %llu game chunks mapped, %u image views, %u samplers, batch %llu, done %llu", image_bytes >> 20, blocks, room >> 20, made, given, inside_found, inside_none, short_times, arena_count, mapped_chunks,
        descriptor_next, sampler_next, batch_number, batch_done());
    shaders_print();
    images_print();
}
