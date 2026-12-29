#include "stand.h"

#include <deque>
#include <unordered_map>

extern "C" {
void gpu_label_write(u64 at, u32 kind, u64 value);
void dk_render_samples(u64 to);
void stand_label_write(u64 at, u32 kind, u64 value);
void render_samples(u64 to);
}

namespace {

constexpr u32 LABEL = 8;
constexpr u64 READY = 1ull << 63, WAITING_MOST = 4096;

std::mutex guard;
std::deque<u64> asked;
std::unordered_map<u64, u64> counted;
u64 checked;

}

u64 samples_count(const void *at, u64 draws) {
    std::lock_guard hold(guard);
    counted[(u64)at] = draws;
    return draws;
}

u64 samples_checked(void) {
    std::lock_guard hold(guard);
    return checked;
}

void render_samples(u64 to) {
    {
        std::lock_guard hold(guard);
        asked.push_back(to);
        if (asked.size() == WAITING_MOST) trouble("samples", "%llu counts of pixels were asked for and never came", WAITING_MOST);
    }
    dk_render_samples(to);
}

void stand_label_write(u64 at, u32 kind, u64 value) {
    gpu_label_write(at, kind, value);
    if (kind != LABEL) return;
    std::lock_guard hold(guard);
    auto count = counted.find(value);
    if (asked.empty() || count == counted.end()) return trouble("samples", "a count of pixels came to %#llx before the GPU counted", at);
    u64 to = asked.front(), number = count->second, found = *(const u64 *)to;
    asked.pop_front(), counted.erase(count), ++checked;
    if (found != (number | READY)) trouble("samples", "the game waits for the count of pixels %llu at %#llx and finds %#llx there, the port wrote to %#llx", number, to, found, at);
}
