#include "stand.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <pthread.h>
#include <random>

namespace {

constexpr u32 POINTS = 256, SCREEN_POINT = 2, SLOTS = 3, LEAST_MS = 30;
constexpr u64 REFRESH_NS = 16683350, LOOK_NS = 50000, MILLION = 1000000;

struct Coming {
    s32 slot;
    NvMultiFence fence;
};

struct Waited {
    std::atomic<u64> times, longest;

    void add(u64 began) {
        u64 spent = host_now() - began;
        ++times;
        if (spent > longest) longest = spent;
    }
};

std::atomic<u32> points[POINTS];
std::mutex &guard = *new std::mutex;
std::condition_variable &freed = *new std::condition_variable;
std::deque<Coming> &coming = *new std::deque<Coming>;
std::deque<s32> &free_slots = *new std::deque<s32>{0, 1, 2};
NvFence released[SLOTS];
Waited port_waited, gpu_waited;
std::mt19937 dice(9);

bool passed(const NvFence &fence) { return (s32)(points[fence.id % POINTS] - fence.value) >= 0; }

u64 late(void) {
    static const u32 most = (u32)knob("STAND_SCREEN_MS", 0);
    return most > LEAST_MS && dice() % 2 ? (LEAST_MS + dice() % (most - LEAST_MS)) * MILLION : 0;
}

bool ready(const NvMultiFence &fence) {
    for (u32 k = 0; k < fence.num_fences; ++k)
        if (!passed(fence.fences[k])) return false;
    return true;
}

[[noreturn]] void stay(const char *what, u64 frames) {
    say("STAND: after %llu pictures %s on purpose", frames, what);
    for (;;) host_sleep(1000 * MILLION);
}

void *run(void *) {
    pthread_setname_np("stand screen");
    static const u64 keeps = knob("STAND_KEEP_PICTURES", 0), silent = knob("STAND_KEEP_MARKS", 0);
    u64 frames = 0;
    s32 shown = -1;
    u32 value = 0;
    for (;;) {
        host_sleep(REFRESH_NS + late());
        std::unique_lock hold(guard);
        if (coming.empty() || !ready(coming.front().fence)) continue;
        s32 before = shown;
        shown = coming.front().slot;
        coming.pop_front();
        ++frames;
        if (before < 0) continue;
        if (keeps && frames >= keeps) hold.unlock(), stay("the screen keeps every picture", frames);
        released[before] = {SCREEN_POINT, ++value};
        dice() % 4 ? free_slots.push_back(before) : free_slots.push_front(before);
        freed.notify_all();
        hold.unlock();
        host_sleep(late() + LOOK_NS);
        if (silent && frames >= silent) stay("the screen gives pictures back and never marks them free", frames);
        points[SCREEN_POINT] = value;
    }
}

void start(void) {
    static const bool started = [] {
        pthread_t thread;
        return !pthread_create(&thread, nullptr, run, nullptr);
    }();
    if (!started) trouble("stand", "the screen did not start");
}

}

void point_reach(u32 id) { ++points[id % POINTS]; }

void point_wait(u32 id, u32 value) {
    NvFence fence = {id, value};
    if (passed(fence)) return;
    u64 began = host_now();
    while (!passed(fence)) host_sleep(LOOK_NS);
    gpu_waited.add(began);
}

void screen_print(void) {
    say("STAND: the port waited for a picture of the screen %llu times, at most %.1f ms; the GPU waited for one %llu times, at most %.1f ms", port_waited.times.load(), (double)port_waited.longest / 1e6, gpu_waited.times.load(), (double)gpu_waited.longest / 1e6);
}

extern "C" {

Result nvFenceWait(NvFence *fence, s32 timeout) {
    static const bool patient = knob("STAND_NO_WATCH", 0);
    u64 began = host_now() - time_computed();
    while (!passed(*fence)) {
        if (timeout >= 0 && !patient && (s64)(host_now() - time_computed() - began) >= (s64)timeout * 1000) return MAKERESULT(Module_LibnxNvidia, LibnxNvidiaError_Timeout);
        host_sleep(LOOK_NS);
    }
    return 0;
}

Result nvMultiFenceWait(NvMultiFence *fence, s32 timeout) {
    for (u32 k = 0; k < fence->num_fences; ++k)
        if (Result result = nvFenceWait(&fence->fences[k], timeout)) return result;
    return 0;
}

NWindow *nwindowGetDefault(void) {
    static NWindow window;
    return &window;
}

Result nwindowConfigureBuffer(NWindow *window, s32 slot, NvGraphicBuffer *buffer) { return start(), 0; }

Result nwindowDequeueBuffer(NWindow *window, s32 *slot, NvMultiFence *fence) {
    std::unique_lock hold(guard);
    if (free_slots.empty()) {
        u64 began = host_now();
        freed.wait(hold, [] { return !free_slots.empty(); });
        port_waited.add(began);
    }
    *slot = free_slots.front();
    free_slots.pop_front();
    nvMultiFenceCreate(fence, &released[*slot]);
    return 0;
}

Result nwindowQueueBuffer(NWindow *window, s32 slot, const NvMultiFence *fence) {
    std::lock_guard hold(guard);
    coming.push_back({slot, *fence});
    return 0;
}

Result nwindowReleaseBuffers(NWindow *window) { return 0; }
Result nwindowSetCrop(NWindow *window, s32 left, s32 top, s32 right, s32 bottom) { return 0; }
Result nwindowSetDimensions(NWindow *window, u32 width, u32 height) { return 0; }
Result nwindowSetSwapInterval(NWindow *window, u32 interval) { return 0; }
Result nwindowSetTransform(NWindow *window, u32 transform) { return 0; }

}
