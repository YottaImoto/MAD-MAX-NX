#include "stand.h"

#include <atomic>
#include <deque>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

thread_local u32 registers[8][0x2000];

namespace {

constexpr u32 ROOM = 1 << 15, HANGS = 3, REPORT = 0x6C0, COUNTER = 2, SAMPLES_PASSED = 0x15, LAUNCH = 0x6C, DATA = 0x6D, SEND_JOB = 0xAD, COPY = 0xC0, COLUMNS = 0x106, ROWS = 0x107, MACROS = 0xE00;
constexpr u32 DRAW = 0xE06, DRAW_INDEXED = 0xE08, CLEAR_COLOR = 0xE00, CLEAR_DEPTH = 0xE02;
constexpr u32 OPERATION = 7, RELEASES = 2, ACQUIRES = 4, WAIT = 0x44, DROP_SHADERS = 0x369, DROP_PICTURES = 0x3DD, DROP_PICTURES_AT_ONCE = 0x4A2, REFERENCE = 0x14, REACH = 0xB2, PAYLOAD = 0x1C, AWAIT = 0x1D, REGION = 0x582;

struct Channel {
    Piece ring[ROOM];
    std::atomic<u64> sent, done;
};

Channel channels[CHANNELS];
std::mutex turn;
std::atomic<u32> stopped;
thread_local u32 channel, mode, subchannel, method, left;
thread_local bool first;
thread_local std::vector<u32> macro;
thread_local u8 *inline_to;
thread_local u64 inline_left;
u64 draws, jobs, copies, words_run, finished_jobs;

u64 now(void) {
    timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (u64)time.tv_sec * 1000000000 + (u64)time.tv_nsec;
}

u64 ticks(void) { return now() * 384 / 625; }

void rest(u64 ns) {
    timespec time = {(time_t)(ns / 1000000000), (long)(ns % 1000000000)};
    nanosleep(&time, nullptr);
}

void hang(const char *what) {
    static const u64 length = knob("STAND_HANG_MS", 0);
    say("STAND: %s hangs on purpose at draw %llu, job %llu", what, draws, jobs);
    for (u64 began = now(); !length || now() - began < length * 1000000;) rest(1000000);
    say("STAND: it goes on");
}

void report(u64 at, u64 value, bool one) {
    static const u64 hung = knob("STAND_HANG_FENCE", 0);
    static bool over;
    static const u64 late = knob("STAND_FENCE_MS", 0) * 1000000;
    if (one && hung && draws >= hung && !over) over = true, hang("the fence");
    if (one && late) rest(late);
    if (one && !channel) waits_fence();
    u8 *to = cpu_of(at, one ? 4 : 16);
    if (!to) return trouble("address", "a mark goes to %#llx, which the GPU was never given", at);
    if (!one) ((u64 *)to)[1] = ticks();
    if (one) __atomic_store_n((u32 *)to, (u32)value, __ATOMIC_RELEASE);
    else __atomic_store_n((u64 *)to, value, __ATOMIC_RELEASE);
}

void copy_run(void) {
    u64 from = address_of(TO_COPY, 0x100), to = address_of(TO_COPY, 0x102), size = registers[TO_COPY][COLUMNS];
    u8 *source = cpu_of(from, size), *target = cpu_of(to, size);
    ++copies;
    waits_range(from, size, false, 0, false), waits_range(to, size, true, 1, false);
    if (!source || !target) return trouble("address", "a copy of %llu bytes from %#llx (%s) to %#llx (%s) leaves its memory", size, from, place_name(from), to, place_name(to));
    memcpy(target, source, size);
}

void inline_begin(void) {
    inline_left = registers[subchannel][0x60];
    u64 at = address_of(subchannel, 0x62);
    inline_to = cpu_of(at, inline_left);
    if (!inline_to) trouble("address", "%llu bytes from the command list go to %#llx, which the GPU was never given", inline_left, at);
    if (reserved(at) && !channel) waits_call(CALL_UPLOAD, 0, jobs), waits_range(at, inline_left, true, 0, false);
}

void inline_word(u32 value) {
    if (!inline_to || !inline_left) return;
    u32 size = (u32)(inline_left < 4 ? inline_left : 4);
    memcpy(inline_to, &value, size);
    inline_to += size, inline_left -= size;
}

void job_begin(u32 value) {
    const u8 *job = cpu_of((u64)value << 8, 0x340);
    static const u64 broken = knob("STAND_BREAK_JOB", 0);
    ++jobs;
    if (!job) return trouble("address", "a job lies at %#llx, which the GPU was never given", (u64)value << 8);
    if (broken && jobs == broken) return channel_stop(13, "the job broken on purpose ran");
    waits_call(CALL_COMPUTE_JOB, program_at(address_of(TO_COMPUTE, REGION) + ((const u32 *)job)[8]).whole, jobs);
    static const u64 most = knob("STAND_HANG_JOBS", 0);
    static u32 times;
    if (most && jobs - finished_jobs == most && times++ < HANGS) hang("the job");
    check_job(job);
    job_run(job);
}

bool acquired(u64 at, u32 value) {
    const u32 *from = (const u32 *)cpu_of(at, 4);
    if (!from) return trouble("address", "the GPU waits for a mark at %#llx, which it was never given", at), true;
    return (s32)(__atomic_load_n(from, __ATOMIC_ACQUIRE) - value) >= 0;
}

void marks_run(u32 value) {
    if (subchannel == TO_3D && method == REACH && value >> 20 & 1) point_reach(value & 0xFFF);
    if (subchannel != TO_CHANNEL) return;
    turn.unlock();
    if (method == AWAIT && !(value & 1)) point_wait(value >> 8 & 0xFF, registers[TO_CHANNEL][PAYLOAD]);
    if (method == OPERATION && (value & 31) == ACQUIRES)
        while (!stopped && !acquired(address_of(TO_CHANNEL, 4), registers[TO_CHANNEL][6])) rest(20000);
    turn.lock();
    if (method == OPERATION && (value & 31) == RELEASES) report(address_of(TO_CHANNEL, 4), registers[TO_CHANNEL][6], false);
}

void method_other(u32 value) {
    if (subchannel == TO_3D && method == REPORT + 3) report(address_of(TO_3D, REPORT), registers[TO_3D][REPORT + 2], value >> 28 & 1);
    if (subchannel <= TO_INLINE && method == LAUNCH) inline_begin();
    if (subchannel <= TO_INLINE && method == DATA) inline_word(value);
}

void method_run(u32 value) {
    registers[subchannel][method] = value;
    marks_run(value);
    if (channel) return method_other(value);
    check_method(subchannel, method, value);
    if ((subchannel == TO_3D || subchannel == TO_COMPUTE) && method == WAIT) waits_wait(false);
    if (subchannel == TO_CHANNEL && method == REFERENCE) waits_wait(true);
    if (!channel && subchannel == TO_3D && (method == DROP_SHADERS || method == DROP_PICTURES || method == DROP_PICTURES_AT_ONCE)) waits_drop(method == DROP_SHADERS && value >> 4 & 1, method != DROP_SHADERS);
    if (subchannel == TO_3D && method == REACH && value >> 16 & 1) finished_jobs = jobs;
    bool pixels = (value & 3) == COUNTER && (value >> 23 & 31) == SAMPLES_PASSED;
    if (subchannel == TO_3D && method == REPORT + 3) report(address_of(TO_3D, REPORT), pixels ? samples_count(cpu_of(address_of(TO_3D, REPORT), 16), draws) : registers[TO_3D][REPORT + 2], value >> 28 & 1);
    if (subchannel <= TO_INLINE && method == LAUNCH) inline_begin();
    if (subchannel <= TO_INLINE && method == DATA) inline_word(value);
    if (subchannel == TO_COMPUTE && method == SEND_JOB) job_begin(value);
    if (subchannel == TO_COPY && method == COPY) waits_call(CALL_COPYING, 0, copies), check_copy(value, address_of(TO_COPY, 0x100), address_of(TO_COPY, 0x102), registers[TO_COPY][COLUMNS], registers[TO_COPY][ROWS]);
    if (subchannel == TO_COPY && method == COPY && (value >> 7 & 3) == 3) copy_run();
}

void macro_run(void) {
    if (channel) return macro.clear();
    static const u64 broken = knob("STAND_BREAK_DRAW", 0), hung = knob("STAND_HANG_DRAW", 0);
    u32 number = method;
    if (number == DRAW || number == DRAW_INDEXED) {
        ++draws;
        if (broken && draws == broken) channel_stop(13, "the draw broken on purpose ran");
        if (hung && draws == hung) hang("the draw");
    }
    if (number == DRAW || number == DRAW_INDEXED) waits_call(CALL_DRAWING, drawn_program(), draws);
    if (number == CLEAR_COLOR || number == CLEAR_DEPTH) waits_call(CALL_CLEAR, 0, draws);
    check_macro(number, macro);
    macro.clear();
}

void value_take(u32 value) {
    if (subchannel == TO_3D && method >= MACROS) macro.push_back(value);
    else method_run(value);
}

bool word_run(u32 word) {
    if (left) {
        u32 start = method;
        value_take(word);
        --left;
        bool is_macro = subchannel == TO_3D && start >= MACROS;
        if (!is_macro && (mode == 1 || (mode == 5 && first))) ++method;
        first = false;
        if (is_macro && !left) macro_run();
        return true;
    }
    if (!word) return true;
    mode = word >> 29, subchannel = word >> 13 & 7, method = word & 0x1FFF;
    u32 count = word >> 16 & 0x1FFF;
    first = true;
    if ((mode != 1 && mode != 3 && mode != 4 && mode != 5) || subchannel > TO_CHANNEL || subchannel == 5) return false;
    if (mode != 4) return left = count, true;
    value_take(count);
    if (subchannel == TO_3D && method >= MACROS) macro_run();
    return true;
}

void piece_run(const Piece &piece) {
    const u32 *words = (const u32 *)cpu_of(piece.at, piece.count * 4ull);
    if (!words) return trouble("lists", "the memory of %u words of commands at %#llx was taken away before they ran", piece.count, piece.at);
    if (!channel) check_words(piece);
    if (reserved(piece.at) && !channel) waits_call(CALL_COMMANDS, 0, jobs), waits_range(piece.at, piece.count * 4ull, false, 0, false);
    for (u32 k = 0; k < piece.count && !stopped; ++k) {
        if (word_run(words[k])) continue;
        trouble("lists", "word %u of %u at %#llx, %#x, is not a command", k, piece.count, piece.at, words[k]);
        channel_stop(32, "the command list was refused");
    }
    words_run += piece.count;
}

void *run(void *which) {
    static const double each = (double)knob("STAND_PIECE_US", 250) * 1000;
    channel = (u32)(uintptr_t)which;
    pthread_setname_np(channel ? "stand gpu 2" : "stand gpu");
    Channel &own = channels[channel];
    double debt = 0;
    for (;;) {
        if (own.done == own.sent) {
            rest(50000);
            continue;
        }
        debt += each;
        if (debt > 1e6) {
            u64 began = now();
            rest((u64)debt);
            debt -= (double)(now() - began);
        }
        if (std::lock_guard hold(turn); !stopped) piece_run(own.ring[own.done % ROOM]);
        ++own.done;
    }
}

}

void channel_stop(u32 notice, const char *why) {
    u32 none = 0;
    if (stopped.compare_exchange_strong(none, notice)) say("STAND: %s at draw %llu, job %llu", why, draws, jobs);
}

u64 pieces_left(u32 channel) { return channels[channel].sent - channels[channel].done; }
u64 jobs_ran(void) { return __atomic_load_n(&jobs, __ATOMIC_RELAXED); }

bool channel_stopped(u32 *notice) {
    *notice = stopped;
    return stopped;
}

void piece_send(u32 number, u64 at, u32 count, u32 flags) {
    static std::once_flag started[CHANNELS];
    std::call_once(started[number], [=] {
        pthread_t thread;
        if (pthread_create(&thread, nullptr, run, (void *)(uintptr_t)number)) trouble("stand", "channel %u did not start", number);
    });
    Channel &to = channels[number];
    while (to.sent - to.done >= ROOM) rest(100000);
    Piece &piece = to.ring[to.sent % ROOM];
    Mapping where;
    const u32 *words = mapping_of(at, &where) ? (const u32 *)cpu_of(at, count * 4ull) : nullptr;
    piece.at = at, piece.count = count, piece.flags = flags;
    bool lasting = words && strcmp(place_name(at), "game memory");
    piece.sent.assign(words, lasting ? words + count : words);
    ++to.sent;
}

extern "C" void stand_print(void) {
    say("STAND: %llu draws, %llu jobs, %llu copies, %llu words of commands, %llu pieces wait, %llu troubles, %llu counts of pixels checked", draws, jobs, copies, words_run, pieces_left(0), troubles(), samples_checked());
    say("STAND: the ring of commands was full %llu times, the ring of its fences %llu, the channel %llu, the places of jobs went round %llu times", ring_fills(RING_COMMANDS), ring_fills(RING_FENCES), ring_fills(RING_CHANNEL), ring_fills(RING_JOBS));
    queue_print();
    screen_print();
    if (wakes_gone()) say("STAND: %llu wakes are lost on purpose", wakes_gone());
    jobs_print();
}
