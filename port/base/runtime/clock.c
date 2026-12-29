#include "runtime.h"

#include <string.h>
#include <time.h>

#if HOST_MAC
#define COUNTER "cntvct_el0"
enum { TSC_SCALE = 66 };
#else
#define COUNTER "cntpct_el0"
enum { TSC_SCALE = 83 };
#endif

typedef struct {
    i64 seconds, rest;
} Pair;

typedef struct {
    u16 year, month, day, hour, minute, second;
    u32 microsecond;
} DateTime;

static u64 started;
static const u64 RTC_EPOCH = 62135596800ull;

void clock_start(void) { started = host_now(); }

static u64 counter(void) {
    u64 value;
    __asm__ volatile("isb\n\tmrs %0, " COUNTER : "=r"(value));
    return value;
}

u64 guest_tsc(void) { return counter() * TSC_SCALE; }
u64 IMPORT(sceKernelReadTsc)(void) { return guest_tsc(); }
u64 IMPORT(sceKernelGetTscFrequency)(void) {
    u64 value;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(value));
    return value * TSC_SCALE;
}
u64 IMPORT(sceKernelGetProcessTime)(void) { return (host_now() - started) / 1000; }

static u64 wall(void) {
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return (u64)now.tv_sec * 1000000000ull + (u64)now.tv_nsec;
}

static void read_clock(i32 id, Pair *out) {
    u64 now = id == 0 || id == 9 || id == 10 || id == 13 ? wall() : host_now() - started + 1000000000ull;
    *out = (Pair){(i64)(now / 1000000000), (i64)(now % 1000000000)};
}
i32 IMPORT(sceKernelClockGettime)(i32 id, Pair *out) { return read_clock(id, out), 0; }
i32 IMPORT(clock_gettime)(i32 id, Pair *out) { return read_clock(id, out), 0; }
i32 IMPORT(sceKernelGettimeofday)(Pair *out) {
    u64 now = wall();
    *out = (Pair){(i64)(now / 1000000000), (i64)(now % 1000000000 / 1000)};
    return 0;
}
i64 IMPORT(time)(i64 *out) {
    i64 now = (i64)(wall() / 1000000000);
    if (out) *out = now;
    return now;
}
double IMPORT(difftime)(i64 a, i64 b) { return (double)(a - b); }
i32 IMPORT(sceKernelUsleep)(u32 us) { return host_sleep(us * 1000ull), 0; }
i32 IMPORT(sceKernelSleep)(u32 s) { return host_sleep(s * 1000000000ull), 0; }
i32 IMPORT(usleep)(u32 us) { return host_sleep(us * 1000ull), 0; }
i64 IMPORT(clock)(void) { return (i64)((host_now() - started) / 1000); }

struct tm *IMPORT(gmtime)(const i64 *at) { return gmtime((const time_t *)at); }
struct tm *IMPORT(localtime)(const i64 *at) { return localtime((const time_t *)at); }
struct tm *IMPORT(gmtime_s)(const i64 *at, struct tm *out) { return gmtime_r((const time_t *)at, out); }
struct tm *IMPORT(localtime_s)(const i64 *at, struct tm *out) { return localtime_r((const time_t *)at, out); }
i64 IMPORT(mktime)(struct tm *at) { return mktime(at); }
u64 IMPORT(strftime)(char *out, u64 size, const char *format, const struct tm *at) { return strftime(out, size, format, at); }

static void split(u64 tick, DateTime *out) {
    time_t seconds = (time_t)(tick / 1000000 - RTC_EPOCH);
    struct tm parts;
    gmtime_r(&seconds, &parts);
    *out = (DateTime){(u16)(parts.tm_year + 1900), (u16)(parts.tm_mon + 1), (u16)parts.tm_mday, (u16)parts.tm_hour, (u16)parts.tm_min, (u16)parts.tm_sec, (u32)(tick % 1000000)};
}
static u64 tick_now(void) { return wall() / 1000 + RTC_EPOCH * 1000000; }

i32 IMPORT(sceRtcGetCurrentTick)(u64 *out) { return *out = tick_now(), 0; }
i32 IMPORT(sceRtcGetCurrentNetworkTick)(u64 *out) { return *out = tick_now(), 0; }
i32 IMPORT(sceRtcGetCurrentClockLocalTime)(DateTime *out) {
    time_t now = (time_t)(wall() / 1000000000);
    struct tm parts;
    localtime_r(&now, &parts);
    *out = (DateTime){(u16)(parts.tm_year + 1900), (u16)(parts.tm_mon + 1), (u16)parts.tm_mday, (u16)parts.tm_hour, (u16)parts.tm_min, (u16)parts.tm_sec, (u32)(tick_now() % 1000000)};
    return 0;
}
i32 IMPORT(sceRtcSetTick)(DateTime *out, const u64 *tick) { return split(*tick, out), 0; }
i32 IMPORT(sceRtcTickAddSeconds)(u64 *out, const u64 *tick, i64 seconds) { return *out = *tick + (u64)(seconds * 1000000), 0; }
i32 IMPORT(sceRtcGetTime_t)(const DateTime *in, i64 *out) {
    i64 year = in->year - (in->month < 3), month = (in->month + 9) % 12, days = year * 365 + year / 4 - year / 100 + year / 400 + (month * 306 + 5) / 10 + in->day - 719469;
    return *out = ((days * 24 + in->hour) * 60 + in->minute) * 60 + in->second, 0;
}
