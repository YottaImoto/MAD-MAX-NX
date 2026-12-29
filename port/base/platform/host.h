#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct HostPool HostPool;

#define HOST_FOREVER UINT64_MAX
#define HOST_FOREVER_LOCK (UINT64_MAX - 1)
#define HOST_LOOK_AGAIN 50000000ull
#define HOST_ANY_CORE UINT64_MAX

typedef struct {
    uint32_t buttons, pressed;
    uint8_t left[2], right[2], triggers[2];
} HostPad;

typedef struct {
    float acceleration[3], rotation[3];
} HostMotion;

typedef struct {
    float low, low_hz, high, high_hz;
} HostRumble;

enum { HOST_PRIORITY_GPU = 256, HOST_PRIORITY_NORMAL = 700, HOST_PRIORITY_WORKER = 767, HOST_FRAMES = 20 };

typedef struct {
    char name[32];
    uint32_t count;
    uint64_t at[HOST_FRAMES];
} HostPlace;

typedef struct {
    uint32_t processor, video, memory;
} HostClocks;

typedef struct {
    uint64_t journal, profile;
    uint32_t part, sample;
} HostNotes;

void host_start(void);
void host_notes(HostNotes *out);
uint64_t host_now(void);
uint64_t host_thread_time(void);
uint64_t host_process_time(void);
bool host_docked(void);
bool host_clocks(HostClocks *out);
void host_sleep(uint64_t ns);
bool host_refresh_wait(void);
uint64_t host_refresh_length(void);
bool host_wait(uint32_t *at, uint32_t expected, uint64_t ns);
void host_wake(uint32_t *at, bool all);
void host_yield(void);

bool host_thread_start(void (*run)(void *), void *argument, size_t stack, const char *name, uint32_t priority, uint64_t cores);
_Noreturn void host_thread_exit(void);
uint32_t host_threads_where(HostPlace *out, uint32_t room);
uint8_t *host_stack(uint64_t *size);
void host_flush_denormals(bool on);
void *host_thread_local(void);
void host_set_thread_local(void *value);

HostPool *host_pool_create(uint64_t size);
bool host_pool_map(HostPool *pool, void *at, uint64_t offset, uint64_t size);
void *host_reserve(uint64_t size, uint64_t align);
uint64_t host_game_space(void);
void host_memory_ready(const void *at, uint64_t size);
void host_release(void *at, uint64_t size);
void host_memory_describe(char *out, size_t size);

int64_t host_read_at(int file, void *out, uint64_t size, int64_t at);
int64_t host_write_at(int file, const void *data, uint64_t size, int64_t at);
int64_t host_aside_open(const char *path);
int64_t host_aside_read(void *out, uint64_t size, int64_t at);
void host_aside_last(void);
bool host_pad(HostPad *out);
bool host_motion(HostMotion *out);
bool host_turning(float *left, float *up);
void host_rumble(const HostRumble *left, const HostRumble *right);
bool host_focused(void);
uint32_t host_stops(void);
int32_t host_language(void);
bool host_sound(const void *samples, uint32_t count, uint32_t channels, bool real);
const char *host_data_folder(void);
const char *host_user_folder(void);
const char *host_settings_file(void);
void host_log(const char *text, size_t size);
_Noreturn void host_abort(void);
bool host_readable(uint64_t at);
uint64_t host_symbol(uint64_t pc, const char **name);
void host_install_crash_report(void (*report)(uint64_t pc, uint64_t address, const uint64_t *registers));
