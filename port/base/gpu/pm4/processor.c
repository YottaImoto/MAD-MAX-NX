#include "pm4.h"
#include "../../menu/menu.h"
#include "../../runtime/long_frame.h"
#include "../../runtime/measure.h"
#include "../shader/edit.h"

#include <stdlib.h>
#include <string.h>

enum { JOBS = 1024, GRAPHICS = 0, EVENT_GRAPHICS = 0x40, WAITERS = 16, NEST = 4, PROMISES = 1 << 14, PLACES = 1 << 12, SMALL_WRITE = 2, SMALL_SET = 8, OMITTED = 32, THROUGH_CACHE = 3, AHEAD = 48 };
enum { EVENT_SAMPLES_CONTROL = 56, EVENT_SAMPLES_DUMP = 57, SAMPLE_COUNTERS = 8 };
enum { JOB_COMMANDS, JOB_FLIP, JOB_SCENE };
enum { SCENE_DRAWS = 300, SCENE_FRAMES = 30 };

typedef struct {
    const u32 *commands;
    u32 words, kind;
    u64 frame;
    i32 index;
    i64 argument;
} Job;

typedef struct {
    Job jobs[JOBS];
    u32 head, tail, id, pipe;
    GpuState state;
} Line;

typedef struct {
    u64 ring;
    u32 words, offset, line;
    u32 *read_pointer;
    bool closed;
} Ring;

static Line *lines[1 + COMPUTE_QUEUES];
static Ring rings[COMPUTE_QUEUES];
u64 gpu_frame = 1;
u32 gpu_scene;
static u64 frame_sent = 1;
static u32 ring_count, rings_open, work, done, done_waiters, guard;
static struct {
    Queue *queue;
    u64 id;
} waiters[WAITERS];
static u32 waiter_count;
static GpuCounters counters;
static struct {
    u32 operation, detail;
    u64 times;
} omitted[OMITTED];
static u8 *constant_memory;
static bool rendering, progressed;
static struct {
    u64 at, value;
    u32 kind, before;
} promises[PROMISES];
static u32 promised = 1, kept = 1, crossing, places[PLACES];
static u64 foreseen;

u64 gpu_clock(void) { return host_now() / 10; }

u64 gpu_draws(void) { return counters.draws; }

static void omit(u32 operation, u32 detail) {
    for (u32 k = 0; k < OMITTED; ++k) {
        if (!omitted[k].times) {
            omitted[k].operation = operation;
            omitted[k].detail = detail;
            say("GPU command %#x of kind %#x is not carried out", operation, detail);
        } else if (omitted[k].operation != operation || omitted[k].detail != detail) {
            continue;
        }
        ++omitted[k].times;
        return;
    }
}

void gpu_print(void) {
    say("GPU: %llu draws, %llu dispatches, %llu labels, %llu copies (%llu MB), %llu waits, %llu words, %llu unknown; %u/%u jobs, %llu waits foreseen, %u of %u compute queues open", counters.draws,
        counters.dispatches, counters.labels, counters.copies, counters.copied >> 20, counters.waits, counters.words, counters.unknown, done, work, foreseen, rings_open, ring_count);
    say("GPU: %llu counters carried, %llu counts of pixels, %llu found some", counters.counters, counters.samples, counters.samples_found);
    for (u32 k = 0; k < OMITTED && omitted[k].times; ++k) say("GPU: command %#x of kind %#x left out %llu times", omitted[k].operation, omitted[k].detail, omitted[k].times);
}

static u64 pair(const u32 *at) { return at[0] | (u64)at[1] << 32; }

void gpu_event(u64 id) {
    for (u32 k = 0; k < waiter_count; ++k)
        if (waiters[k].id == id) queue_trigger(waiters[k].queue, id, FILTER_GRAPHICS, (i64)id, NULL);
}

static void samples_write(u64 at, u64 passed) {
    static const u64 ready = 1ull << 63;
    static u64 before;
    if (at & 8 && passed != before) __atomic_add_fetch(&counters.samples_found, 1, __ATOMIC_RELAXED);
    before = passed;
    for (u32 k = 0; k < SAMPLE_COUNTERS; ++k) __atomic_store_n((u64 *)at + 2 * k, (k ? 0 : passed) | ready, __ATOMIC_RELEASE);
}

void gpu_label_write(u64 at, u32 select, u64 value) {
    if (select == LABEL_SAMPLES) samples_write(at, *(const u64 *)value);
    else if (select == 1) __atomic_store_n((u32 *)at, (u32)value, __ATOMIC_RELEASE);
    else if (select == 2) __atomic_store_n((u64 *)at, value, __ATOMIC_RELEASE);
    else if (select == 3 || select == 4) __atomic_store_n((u64 *)at, gpu_clock(), __ATOMIC_RELEASE);
}

void gpu_labels_done(u32 count) {
    if (!count) return;
    __atomic_add_fetch(&kept, count, __ATOMIC_SEQ_CST);
    host_wake(&kept, true);
}

static u32 *place_of(u64 at) { return &places[(at >> 3 ^ at >> 15) % PLACES]; }

static void promise(u64 at, u32 kind, u64 value) {
    for (u32 seen; promised - (seen = __atomic_load_n(&kept, __ATOMIC_SEQ_CST)) == PROMISES;) {
        render_submit();
        host_wait(&kept, seen, HOST_FOREVER);
    }
    promises[promised % PROMISES].at = at;
    promises[promised % PROMISES].value = value;
    promises[promised % PROMISES].kind = kind;
    promises[promised % PROMISES].before = *place_of(at);
    if (kind != LABEL_32 && at & 4) crossing = promised;
    *place_of(at) = promised++;
}

static bool promise_find(u64 at, u32 *value) {
    u32 end = __atomic_load_n(&kept, __ATOMIC_ACQUIRE), live = promised - end;
    bool every = crossing - end < live;
    for (u32 k = every ? promised - 1 : *place_of(at); k - end < live; k = every ? k - 1 : promises[k % PROMISES].before) {
        u32 kind = promises[k % PROMISES].kind;
        u64 start = promises[k % PROMISES].at;
        if (at != start && !(kind != LABEL_32 && at == start + 4)) continue;
        if (kind != LABEL_32 && kind != LABEL_64) return false;
        *value = (u32)(at == start ? promises[k % PROMISES].value : promises[k % PROMISES].value >> 32);
        return true;
    }
    return false;
}

static void label(u64 at, u32 select, u64 value, u64 event, bool signal) {
    ++counters.labels;
    if (rendering) {
        promise(select ? at : 0, select, value);
        render_label(at, select, value, event, signal);
        return;
    }
    if (select) gpu_label_write(at, select, value);
    if (signal) gpu_event(event);
}

static bool satisfied(u32 function, u32 value, u32 reference) {
    switch (function & 7) {
    case 1: return value < reference;
    case 2: return value <= reference;
    case 3: return value == reference;
    case 4: return value != reference;
    case 5: return value >= reference;
    case 6: return value > reference;
    default: return true;
    }
}

static bool store_copy(u32 source, u32 target, const u32 *body) {
    u32 place = body[target == 1 ? 3 : 1], size = body[5] & 0x1FFFFF;
    if (!rendering || size != 4 || place > GLOBAL_STORE - 4 || !option(SET_STORE_COUNTERS)) return false;
    if (target == 1 && source == 2) render_store_set(place, body[1]);
    else if (source == 1 && target == 0) render_store_get(pair(body + 3), place);
    else return false;
    return ++counters.counters;
}

static bool samples_count(u32 event, const u32 *body) {
    if (event == EVENT_SAMPLES_CONTROL) return true;
    if (event != EVENT_SAMPLES_DUMP || !rendering || !option(SET_COUNT_PIXELS)) return false;
    u64 at = pair(body + 1) & 0xFFFFFFFFFFF8;
    promise(at, LABEL_SAMPLES, 0);
    render_samples(at);
    return ++counters.samples;
}

static void copy_data(u32 control, const u32 *body) {
    u64 size = body[5] & 0x1FFFFF, from = pair(body + 1), to = pair(body + 3);
    u32 source = control >> 29 & 3, target = control >> 20 & 3;
    bool registers = body[5] >> 26 & 3;
    if (registers && source == THROUGH_CACHE) return;
    if (registers || target == 1 || source == 1) {
        if (registers || !store_copy(source, target, body)) omit(OP_DMA_DATA, source | target << 4 | registers << 8);
        return;
    }
    ++counters.copies;
    counters.copied += size;
    if (rendering) {
        if (source == 2) render_fill(to, body[1], size);
        else render_copy(to, from, size);
        return;
    }
    if (source == 2)
        for (u64 k = 0; k + 4 <= size; k += 4) *(u32 *)(to + k) = body[1];
    else
        memmove((void *)to, (const void *)from, size);
}

static void set(GpuState *state, u32 base, const u32 *body, u32 count) {
    u32 first = base + (body[0] & 0xFFFF);
    if (first + count - 1 > REGISTERS) return;
    if (count - 1 > SMALL_SET) return (void)memcpy(state->registers + first, body + 1, (count - 1) * 4);
    for (u32 k = 0; k < count - 1; ++k) state->registers[first + k] = body[1 + k];
}

static void draw(GpuState *state, u32 operation, const u32 *body) {
    ++counters.draws;
    if (!rendering) return;
    Draw d = {.instances = state->instances ? state->instances : 1, .index_type = state->index_type & 1, .indices = state->index_base, .index_room = state->index_size, .draws = 1};
    switch (operation) {
    case OP_DRAW_INDEX_2:
        d.indexed = true;
        d.index_room = body[0];
        d.indices = pair(body + 1);
        d.count = body[3];
        break;
    case OP_DRAW_INDEX_OFFSET_2:
        d.indexed = true;
        d.first = body[1];
        d.count = body[2];
        break;
    case OP_DRAW_INDEX_AUTO: d.count = body[0]; break;
    default:
        d.indirect = true;
        d.indexed = operation == OP_DRAW_INDEX_INDIRECT || operation == OP_DRAW_INDEX_INDIRECT_MULTI;
        d.arguments = state->indirect_base + body[0];
        d.vertex_slot = body[1] & 0xFFFF;
        d.instance_slot = body[2] & 0xFFFF;
        if (operation == OP_DRAW_INDIRECT_MULTI || operation == OP_DRAW_INDEX_INDIRECT_MULTI) {
            d.draws = body[4];
            d.counter = body[3] >> 30 & 1 ? pair(body + 5) : 0;
            d.stride = body[7];
        }
    }
    render_draw(state, &d);
}

static void dispatch(GpuState *state, u32 operation, const u32 *body, bool compute) {
    ++counters.dispatches;
    if (!rendering) return;
    if (operation == OP_DISPATCH_DIRECT) render_dispatch(state, body, 0);
    else render_dispatch(state, NULL, compute ? pair(body) : state->indirect_base + body[0]);
}

static bool waits(const u32 *body) {
    if (!(body[0] & 0x10)) return false;
    u64 at = pair(body + 1) & ~3ull;
    u32 value;
    bool coming = promise_find(at, &value);
    if (!coming) value = __atomic_load_n((const u32 *)at, __ATOMIC_ACQUIRE);
    bool passed = satisfied(body[0], value & body[4], body[3]);
    foreseen += coming && passed;
    return !passed;
}

typedef struct {
    const u32 *at, *end;
} Span;

typedef struct {
    Span stack[NEST];
    u32 depth;
    u64 frame;
    bool busy;
} Cursor;

static Cursor cursors[1 + COMPUTE_QUEUES];

static void layer(const GpuState *state, const u32 *body) {
    LayerCall call = {.address = (u64)body[2] << 8, .key = pair(body + 4), .action = body[1], .slice = body[3]};
    if (call.action != LAYER_NOTHING) render_layer(state, &call);
}

static bool advance(Line *line, Cursor *cursor) {
    GpuState *state = &line->state;
    while (cursor->depth) {
        Span *span = &cursor->stack[cursor->depth - 1];
        if (span->at >= span->end) {
            --cursor->depth;
            continue;
        }
        __builtin_prefetch(span->at + AHEAD);
        u32 header = *span->at, type = header >> 30;
        if (type == 2 || !header) {
            ++span->at;
            continue;
        }
        if (type != 3) stop("GPU line %u: bad packet %08x at %p", line->id, header, (const void *)span->at);
        const u32 *body = span->at + 1;
        u32 count = (header >> 16 & 0x3FFF) + 1, operation = header >> 8 & 0xFF;
        if (operation == OP_WAIT_REG_MEM && waits(body)) return false;
        progressed = true;
        span->at += count + 1;
        counters.words += count + 1;
        switch (operation) {
        case OP_NOP:
            if (rendering && count == LAYER_WORDS && body[0] == LAYER_MARK) layer(state, body);
            break;
        case OP_CONTEXT_CONTROL: case OP_PFP_SYNC_ME: case OP_SURFACE_SYNC: case OP_ACQUIRE_MEM: case OP_REWIND:
        case OP_INCREMENT_CE: case OP_INCREMENT_DE: case OP_WAIT_CE: case OP_WAIT_DE_DIFF: case OP_CLEAR_STATE:
            break;
        case OP_SET_CONTEXT: set(state, CONTEXT_BASE, body, count); break;
        case OP_SET_SHADER: set(state, SHADER_BASE, body, count); break;
        case OP_SET_UCONFIG: set(state, UCONFIG_BASE, body, count); break;
        case OP_SET_CONFIG: break;
        case OP_SET_BASE: state->indirect_base = pair(body + 1); break;
        case OP_INDEX_BASE: state->index_base = pair(body); break;
        case OP_INDEX_BUFFER_SIZE: state->index_size = body[0]; break;
        case OP_INDEX_TYPE: state->index_type = body[0]; break;
        case OP_NUM_INSTANCES: state->instances = body[0]; break;
        case OP_DRAW_INDEX_2: case OP_DRAW_INDEX_AUTO: case OP_DRAW_INDEX_OFFSET_2: case OP_DRAW_INDIRECT: case OP_DRAW_INDEX_INDIRECT:
        case OP_DRAW_INDIRECT_MULTI: case OP_DRAW_INDEX_INDIRECT_MULTI:
            draw(state, operation, body);
            break;
        case OP_DISPATCH_DIRECT: case OP_DISPATCH_INDIRECT: dispatch(state, operation, body, line->id); break;
        case OP_EVENT_WRITE:
            if (count > 1 && !samples_count(body[0] & 0x3F, body)) omit(operation, body[0] & 0xF3F);
            break;
        case OP_EVENT_WRITE_EOP:
            label(body[1] | (u64)(body[2] & 0xFFFF) << 32, body[2] >> 29, pair(body + 3), EVENT_GRAPHICS, body[2] >> 24 & 3);
            break;
        case OP_EVENT_WRITE_EOS:
            if (body[2] >> 29 == 2) label(body[1] | (u64)(body[2] & 0xFFFF) << 32, LABEL_32, body[3], 0, false);
            else omit(operation, body[2] >> 29);
            break;
        case OP_RELEASE_MEM:
            label(pair(body + 2), body[1] >> 29, pair(body + 4), line->id ? line->pipe : EVENT_GRAPHICS, body[1] >> 24 & 7);
            break;
        case OP_WRITE_DATA: {
            u32 *to = (u32 *)pair(body + 1), target = body[0] >> 8 & 0xF;
            bool same = body[0] >> 16 & 1;
            if (target == 0 || target == 3) {
                omit(operation, target);
                break;
            }
            if (rendering) {
                render_write(pair(body + 1), body + 3, count - 3, same);
                for (u32 k = 3; count - 3 <= SMALL_WRITE && k < count; ++k) {
                    u64 at = pair(body + 1) + (same ? 0 : 4 * (k - 3));
                    promise(at, LABEL_32, body[k]);
                    render_label(at, LABEL_32, body[k], 0, false);
                }
                ++counters.labels;
                break;
            }
            for (u32 k = 3; k < count; ++k) __atomic_store_n(same ? to : to + k - 3, body[k], __ATOMIC_RELEASE);
            ++counters.labels;
            break;
        }
        case OP_DMA_DATA: copy_data(body[0], body); break;
        case OP_WAIT_REG_MEM: ++counters.waits; break;
        case OP_LOAD_CONST_RAM: memcpy(constant_memory + (body[3] & 0xFFFF), (const void *)pair(body), (body[2] & 0x7FFF) * 4); break;
        case OP_WRITE_CONST_RAM: memcpy(constant_memory + (body[0] & 0xFFFF), body + 1, (count - 1) * 4); break;
        case OP_DUMP_CONST_RAM: memcpy((void *)pair(body + 2), constant_memory + (body[0] & 0xFFFF), (body[1] & 0x7FFF) * 4); break;
        case OP_INDIRECT: case OP_INDIRECT_CONSTANTS:
            if (cursor->depth == NEST) stop("GPU line %u: command buffers nest too deep", line->id);
            cursor->stack[cursor->depth++] = (Span){(const u32 *)pair(body), (const u32 *)pair(body) + (body[2] & 0xFFFFF)};
            break;
        default:
            ++counters.unknown;
            omit(operation, count);
        }
    }
    return true;
}

static void watch_scene(void) {
    static u64 before;
    static u32 frames;
    frames = counters.draws - before > SCENE_DRAWS ? frames + 1 : 0;
    before = counters.draws;
    if (frames == SCENE_FRAMES) input_event("scene");
}

static void change_scene(u32 scene) {
    if (scene == gpu_scene) return;
    __atomic_store_n(&gpu_scene, scene, __ATOMIC_RELEASE);
    say("scene: %ux%u", scene >> 16, scene & 0xFFFF);
    if (rendering) render_scene();
}

static void extra_work(void) {
    u64 end = host_now() + option(SET_EXTRA_WORK) * 1000;
    while (host_now() < end) {
    }
}

static bool step(Line *line) {
    Cursor *cursor = &cursors[line->id];
    if (!cursor->busy) {
        if (__atomic_load_n(&line->tail, __ATOMIC_ACQUIRE) == line->head) return false;
        Job job = line->jobs[line->head % JOBS];
        cursor->frame = gpu_frame = job.frame;
        if (job.kind == JOB_FLIP) {
            Screen screen;
            extra_work();
            measure_frame();
            long_frame_look();
            menu_frame();
            if (rendering && video_screen(job.index, &screen)) render_present(&screen);
            video_submit(job.index, job.argument);
            watch_scene();
        } else if (job.kind == JOB_SCENE) {
            change_scene((u32)job.index);
        } else {
            cursor->stack[0] = (Span){job.commands, job.commands + job.words};
            cursor->depth = 1;
            cursor->busy = true;
            if (rendering) render_job();
        }
    }
    gpu_frame = cursor->frame;
    if (cursor->busy && !advance(line, cursor)) return false;
    if (cursor->busy && rendering) render_pace();
    cursor->busy = false;
    __atomic_add_fetch(&line->head, 1, __ATOMIC_RELEASE);
    __atomic_add_fetch(&done, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&done_waiters, __ATOMIC_SEQ_CST)) host_wake(&done, true);
    return true;
}

static void line_stuck(u32 id) {
    const Line *line = lines[id];
    const Cursor *cursor = &cursors[id];
    u32 jobs = __atomic_load_n(&line->tail, __ATOMIC_ACQUIRE) - __atomic_load_n(&line->head, __ATOMIC_ACQUIRE);
    if (!jobs) return;
    Span span = cursor->busy && cursor->depth ? cursor->stack[cursor->depth - 1] : (Span){0};
    u32 packet = span.at < span.end ? *span.at : 0;
    if (packet >> 30 != 3 || (packet >> 8 & 0xFF) != OP_WAIT_REG_MEM) return say("stuck: GPU line %u has %u jobs left and is at packet %08x", id, jobs, packet);
    const u32 *body = span.at + 1;
    u64 at = pair(body + 1) & ~3ull;
    say("stuck: GPU line %u has %u jobs left and waits by rule %u for %#x under %#x at %#llx, there is %#x", id, jobs, body[0] & 7, body[3], body[4], at, *(const volatile u32 *)at);
}

void gpu_stuck(void) {
    if (rendering) render_stuck();
    u32 count = __atomic_load_n(&ring_count, __ATOMIC_ACQUIRE);
    for (u32 id = 0; id <= count; ++id) line_stuck(id);
}

static u32 work_waiters;

static void gpu_main(void *unused) {
    u32 idle = 0;
    for (;;) {
        u32 seen = __atomic_load_n(&work, __ATOMIC_SEQ_CST), before = __atomic_load_n(&kept, __ATOMIC_SEQ_CST);
        progressed = false;
        bool moved = step(lines[GRAPHICS]);
        u32 count = __atomic_load_n(&ring_count, __ATOMIC_ACQUIRE);
        for (u32 k = 0; k < count; ++k) moved |= step(lines[1 + k]);
        if (moved || progressed) {
            idle = 0;
            continue;
        }
        if (rendering) render_submit();
        if (seen == __atomic_load_n(&done, __ATOMIC_SEQ_CST)) {
            __atomic_add_fetch(&work_waiters, 1, __ATOMIC_SEQ_CST);
            if (__atomic_load_n(&work, __ATOMIC_SEQ_CST) == seen) host_wait(&work, seen, HOST_FOREVER);
            __atomic_sub_fetch(&work_waiters, 1, __ATOMIC_SEQ_CST);
        } else {
            host_wait(&kept, before, ++idle < 50 ? 20000 : 200000);
        }
    }
}

static void line_add(u32 id) {
    lines[id] = calloc(1, sizeof *lines[id]);
    lines[id]->id = id;
}

void graphics_start(void) {
    constant_memory = calloc(1, 256 << 10);
    gpu_scene = scene_sizes[0];
    rendering = option(SET_RENDER) && render_start();
    say("renderer: %s", rendering ? "on" : "off, commands are only counted");
    line_add(GRAPHICS);
    if (!host_thread_start(gpu_main, NULL, 1 << 20, "gpu commands", HOST_PRIORITY_GPU, HOST_ANY_CORE)) stop("cannot start the GPU thread");
}

static void push_held(Line *line, Job job) {
    while (line->tail - __atomic_load_n(&line->head, __ATOMIC_ACQUIRE) == JOBS) host_sleep(100000);
    job.frame = frame_sent;
    if (job.kind == JOB_FLIP) ++frame_sent;
    line->jobs[line->tail % JOBS] = job;
    __atomic_add_fetch(&line->tail, 1, __ATOMIC_RELEASE);
    __atomic_add_fetch(&work, 1, __ATOMIC_SEQ_CST);
}

static void push(Line *line, Job job) {
    lock_take(&guard);
    push_held(line, job);
    lock_give(&guard);
    if (__atomic_load_n(&work_waiters, __ATOMIC_SEQ_CST)) host_wake(&work, false);
}

void gpu_submit_graphics(const u32 *commands, u32 words, const u32 *constants, u32 constant_words) {
    if (constants && constant_words) push(lines[GRAPHICS], (Job){.commands = constants, .words = constant_words});
    push(lines[GRAPHICS], (Job){.commands = commands, .words = words});
}
void gpu_submit_flip(i32 index, i64 argument) { push(lines[GRAPHICS], (Job){.kind = JOB_FLIP, .index = index, .argument = argument}); }

void gpu_submit_scene(u32 width, u32 height) { push(lines[GRAPHICS], (Job){.kind = JOB_SCENE, .index = (i32)(width << 16 | height)}); }

void gpu_wait_idle(void) {
    u32 target = __atomic_load_n(&work, __ATOMIC_SEQ_CST);
    __atomic_add_fetch(&done_waiters, 1, __ATOMIC_SEQ_CST);
    for (u32 seen; (i32)((seen = __atomic_load_n(&done, __ATOMIC_SEQ_CST)) - target) < 0;) host_wait(&done, seen, HOST_FOREVER);
    __atomic_sub_fetch(&done_waiters, 1, __ATOMIC_SEQ_CST);
}

static u32 ring_find(void) {
    for (;;) {
        for (u32 k = 0; k < ring_count; ++k)
            if (rings[k].closed && __atomic_load_n(&lines[k + 1]->head, __ATOMIC_ACQUIRE) == lines[k + 1]->tail) return k;
        if (ring_count < COMPUTE_QUEUES) return line_add(ring_count + 1), ring_count;
        if (rings_open == COMPUTE_QUEUES) stop("too many compute queues");
        lock_give(&guard);
        host_sleep(100000);
        lock_take(&guard);
    }
}

u32 gpu_map_compute(u32 pipe, u64 ring, u32 words, u32 *read_pointer) {
    lock_take(&guard);
    u32 id = ring_find();
    memset(&lines[id + 1]->state, 0, sizeof lines[id + 1]->state);
    lines[id + 1]->pipe = pipe;
    rings[id] = (Ring){ring, words, 0, id + 1, read_pointer, false};
    *read_pointer = 0;
    ++rings_open;
    if (id == ring_count) __atomic_store_n(&ring_count, id + 1, __ATOMIC_RELEASE);
    lock_give(&guard);
    return id + 1;
}

void gpu_unmap_compute(u32 queue) {
    lock_take(&guard);
    if (queue && queue <= ring_count && !rings[queue - 1].closed) rings[queue - 1].closed = true, --rings_open;
    lock_give(&guard);
}

static bool ring_push(Ring *ring, u32 offset) {
    if (ring->closed || offset == ring->offset) return false;
    const u32 *base = (const u32 *)ring->ring;
    if (offset < ring->offset && offset) {
        push_held(lines[ring->line], (Job){.commands = base + ring->offset, .words = ring->words - ring->offset});
        ring->offset = 0;
    }
    push_held(lines[ring->line], (Job){.commands = base + ring->offset, .words = (offset ? offset : ring->words) - ring->offset});
    ring->offset = offset;
    return true;
}

void gpu_ring(u32 queue, u32 offset) {
    lock_take(&guard);
    bool rung = queue && queue <= ring_count && ring_push(&rings[queue - 1], offset);
    lock_give(&guard);
    if (rung && __atomic_load_n(&work_waiters, __ATOMIC_SEQ_CST)) host_wake(&work, false);
}

i32 IMPORT(sceGnmAddEqEvent)(Queue *queue, u64 id, u64 user) {
    queue_add(queue, id, FILTER_GRAPHICS, user);
    waiters[waiter_count].queue = queue;
    waiters[waiter_count++].id = id;
    return 0;
}
i32 IMPORT(sceGnmDeleteEqEvent)(Queue *queue, u64 id) { return queue_remove(queue, id, FILTER_GRAPHICS), 0; }
i32 IMPORT(sceGnmGetEqEventType)(const GuestEvent *event) { return (i32)event->data; }
