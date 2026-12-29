#include "runtime.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum { SHOWN = 0x2A784, WANTED = 0x2A788, RATE = 0x2A438, FILE_PATH = 0x2A550 };
enum { STEPS = 5, RUNS = 40, PRINTED = 150, LINE = 512, NAME = 48, REFRESH_RATE = 60, SPARE = 2 };

typedef struct {
    i32 least, middle, most;
} Lag;

static const Lag lags[] = {{0}, {0, 1, 1}, {2, 3, 4}, {5, 6, 7}};

GuestFn f_083dfd0_original;

static struct {
    u32 back, steps[STEPS], pictures, uneven, runs;
    i32 least, most;
    struct {
        float second;
        u32 length;
    } run[RUNS];
    char name[NAME];
    float rate;
} told;
static i32 latest, earliest;

static void steps_print(void) {
    char text[LINE] = " none";
    int at = 0;
    for (u32 k = 0; k < told.runs; ++k) {
        at += snprintf(text + at, sizeof text - (size_t)at, " %.1f", (double)told.run[k].second);
        if (told.run[k].length > 1) at += snprintf(text + at, sizeof text - (size_t)at, "x%u", told.run[k].length);
    }
    say("movie %s, %g a second: %u pictures; steps back %u, 0: %u, 1: %u, 2: %u, 3: %u, more: %u; behind the sound by %d to %d; %u uneven, seconds of the movie:%s; since its start %.0f ms late at most, %.0f early", told.name, (double)told.rate, told.pictures, told.back, told.steps[0], told.steps[1], told.steps[2], told.steps[3], told.steps[4],
        told.least, told.most, told.uneven, text, (double)latest * 1000 / (double)told.rate, (double)earliest * 1000 / (double)told.rate);
    memset(&told, 0, sizeof told);
}

static void movie_named(const char *path, float rate) {
    const char *slash = strrchr(path, '/');
    snprintf(told.name, sizeof told.name, "%s", slash ? slash + 1 : path);
    told.rate = rate;
}

static void step_count(i32 step, i32 behind, float second) {
    static bool even = true;
    i32 late = behind - step - 1;
    latest = late > latest ? late : latest;
    earliest = -late > earliest ? -late : earliest;
    told.least = told.pictures && told.least < behind ? told.least : behind;
    told.most = told.pictures && told.most > behind ? told.most : behind;
    ++*(step < 0 ? &told.back : &told.steps[step < STEPS ? step : STEPS - 1]);
    bool usual = step == (told.steps[1] > told.steps[2] ? 1 : 2);
    if (!usual && ++told.uneven && told.runs && !even) ++told.run[told.runs - 1].length;
    else if (!usual && told.runs < RUNS) told.run[told.runs].second = second, told.run[told.runs++].length = 1;
    even = usual;
    if (++told.pictures == PRINTED) steps_print();
}

static u32 even_step(float rate) {
    u32 limit = (u32)option(SET_FRAME_LIMIT), refreshes = limit ? REFRESH_RATE / limit : 1;
    float step = rate * (float)refreshes / REFRESH_RATE;
    return step == truncf(step) && step >= 1 && step < sizeof lags / sizeof *lags ? (u32)step : 0;
}

static void step_hold(i32 shown, u32p *wanted, float rate) {
    const Lag *lag = &lags[even_step(rate)];
    i32 now = (i32)*wanted - shown;
    if (lag->most && now >= lag->least - SPARE && now <= lag->most + SPARE && !movie_still((u64)shown)) *wanted = (u32)(shown + lag->middle);
}

GUEST Ret f_083dfd0(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u32p *wanted = (u32p *)(rdi + WANTED);
    i32 shown = (i32)*(const u32p *)(rdi + SHOWN), behind = (i32)*wanted - shown;
    float rate = *(const float *)(rdi + RATE);
    if (shown && option(SET_SMOOTH_MOVIES)) step_hold(shown, wanted, rate);
    Ret done = f_083dfd0_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    if (!shown && told.pictures) steps_print();
    if (!shown) return latest = earliest = 0, done;
    if (!told.pictures) movie_named((const char *)(rdi + FILE_PATH), rate);
    step_count((i32)*(const u32p *)(rdi + SHOWN) - shown, behind, (float)shown / rate);
    return done;
}
