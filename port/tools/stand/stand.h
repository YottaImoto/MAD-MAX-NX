#pragma once

#include <deko3d.h>
#include <switch.h>

#include <mutex>
#include <vector>

extern "C" {
#include "host.h"
void say(const char *format, ...);
}
#include "memory_switch.h"
#include "programs.h"
#include "settings.h"

enum CallEngine { CALL_COMPUTE_JOB, CALL_DRAWING, CALL_COPYING, CALL_UPLOAD, CALL_CLEAR, CALL_COMMANDS };
enum Subchannel { TO_3D, TO_COMPUTE, TO_INLINE, TO_2D, TO_COPY, TO_CHANNEL = 6 };

struct Mapping {
    u64 gpu;
    u8 *cpu;
    u64 size;
    bool cached, fixed;
    u32 kind;
};

struct Piece {
    u64 at;
    u32 count, flags;
    std::vector<u32> sent;
};

extern thread_local u32 registers[8][0x2000];
extern u64 frames_shown;

enum Ring { RING_COMMANDS, RING_FENCES, RING_CHANNEL, RING_JOBS, RING_PLACES, RINGS };
void ring_filled(Ring ring);
u64 ring_fills(Ring ring);
u64 wakes_gone(void);
u64 pieces_left(u32 channel);
void queue_print(void);
u64 jobs_ran(void);

constexpr u32 CHANNEL_POINTS[] = {1, 3}, CHANNELS = 2;
void point_reach(u32 id);
void point_wait(u32 id, u32 value);
void screen_print(void);

u64 knob(const char *name, u64 usual);
u64 chunks_touched(void);
void memory_left(const u8 *from, u64 size);
void memory_watch(void);
void trouble(const char *kind, const char *format, ...) __attribute__((format(printf, 2, 3)));
u64 troubles(void);

bool mapping_of(u64 at, Mapping *out);
u8 *cpu_of(u64 at, u64 size);
u64 address_of(u32 subchannel, u32 first);
bool reserved(u64 at);
u32 kind_of(u64 at);
bool rereads(const Found &found);
const char *place_name(u64 at);

void piece_send(u32 channel, u64 at, u32 count, u32 flags);
void channel_stop(u32 notice, const char *why);
bool channel_stopped(u32 *notice);

void check_words(const Piece &piece);
void check_method(u32 subchannel, u32 method, u32 value);
void check_macro(u32 macro, const std::vector<u32> &values);
void check_range(const char *what, u64 at, u64 size);
u64 drawn_program(void);
void check_job(const u8 *job);
void check_copy(u32 how, u64 from, u64 to, u32 columns, u32 rows);
u64 samples_count(const void *at, u64 draws);
u64 samples_checked(void);

void job_run(const u8 *job);
u64 time_computed(void);
void jobs_print(void);

bool waits_watched(void);
void waits_call(CallEngine engine, u64 hash, u64 number);
void waits_wait(bool whole);
void waits_drop(bool data, bool pictures);
void waits_fence(void);
void waits_touch(const u8 *at, u32 size, bool write, u32 buffer);
void waits_range(u64 at, u64 size, bool write, u32 buffer, bool rough);
void waits_picture(u64 at, bool write, bool loaded = false);
