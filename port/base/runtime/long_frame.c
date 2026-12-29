#include "long_frame.h"

#include <stdio.h>

#include "../gpu/pm4/render.h"
#include "runtime.h"

enum { MOMENTS = 16, LATER = 6, LINES = 6, TEXT = 512 };

static const u64 LONG_NS = 100000000, MINUTE_NS = 60000000000, MS = 1000000;

typedef struct {
    u64 frame, at, work, gpu, besides[BESIDES];
    u32 part, sample;
} Moment;

static const struct {
    u64 unit;
    const char *words;
} about[BESIDES] = {
    [BESIDE_READ] = {1024, "KB read from the card"},
    [BESIDE_READ_TIME] = {1000000, "ms of reading"},
    [BESIDE_THREADS] = {1, "threads started"},
    [BESIDE_SHADERS] = {1, "shaders made"},
    [BESIDE_SHADER_TIME] = {1000000, "ms of making them"},
    [BESIDE_IMAGES] = {1, "images loaded"},
    [BESIDE_CHUNKS] = {1, "chunks of memory given to the GPU"},
    [BESIDE_BLOCKS] = {1, "blocks made for images"},
    [BESIDE_JOURNAL] = {1024, "KB of the journal"},
    [BESIDE_PROFILE] = {1024, "KB of the profile"},
};

static u64 besides[BESIDES], looks, told = 1;
static u32 held;
static Moment moments[MOMENTS];

void beside(Beside what, u64 more) { __atomic_fetch_add(&besides[what], more, __ATOMIC_RELAXED); }

void picture_held(u32 refreshes) { __atomic_fetch_max(&held, refreshes, __ATOMIC_RELAXED); }

static const Moment *moment_of(u64 look) { return &moments[look % MOMENTS]; }

static u64 length_of(u64 look) { return moment_of(look)->at - moment_of(look - 1)->at; }

static void moment_keep(void) {
    HostNotes notes;
    host_notes(&notes);
    beside(BESIDE_JOURNAL, notes.journal - besides[BESIDE_JOURNAL]);
    beside(BESIDE_PROFILE, notes.profile - besides[BESIDE_PROFILE]);
    Moment *now = &moments[++looks % MOMENTS];
    *now = (Moment){.frame = gpu_frame, .at = host_now(), .work = host_thread_time(), .gpu = render_busy(), .part = notes.part, .sample = notes.sample};
    for (u32 k = 0; k < BESIDES; ++k) now->besides[k] = __atomic_load_n(&besides[k], __ATOMIC_RELAXED);
}

static u64 longest(void) {
    u64 found = looks, from = looks - told < MOMENTS - 1 ? told + 1 : looks - MOMENTS + 2;
    for (u64 look = from; look < looks; ++look)
        if (length_of(look) > length_of(found)) found = look;
    return found;
}

static const char *holder(u64 length, u64 gpu, u64 work) {
    if (gpu * 4 >= length * 3) return "the GPU";
    return work * 2 >= length ? "the thread of commands" : "the game";
}

static void besides_write(char *text, const Moment *from, const Moment *to) {
    size_t used = 0;
    text[0] = 0;
    for (u32 k = 0; k < BESIDES; ++k) {
        u64 more = to->besides[k] - from->besides[k];
        if (about[k].unit && more >= about[k].unit) used += (size_t)snprintf(text + used, TEXT - used, "%s%llu %s", used ? ", " : "; beside it: ", more / about[k].unit, about[k].words);
    }
}

static bool may_tell(u64 now, u32 *missed) {
    static u64 minute;
    static u32 lines, untold;
    if (now - minute >= MINUTE_NS) minute = now, lines = 0;
    if (lines == LINES) return ++untold, false;
    ++lines;
    *missed = untold;
    untold = 0;
    return true;
}

static void tell(u32 refreshes) {
    u64 look = longest();
    const Moment *to = moment_of(look), *from = moment_of(look - 1);
    u64 length = to->at - from->at, gpu = to->gpu - from->gpu, work = to->work - from->work, wait = to->besides[BESIDE_GPU_WAIT] - from->besides[BESIDE_GPU_WAIT];
    u32 missed;
    told = looks;
    if (!may_tell(to->at, &missed)) return;
    char text[TEXT], stayed[48] = "", place[48] = "", more[48] = "";
    besides_write(text, from, to);
    if (refreshes) snprintf(stayed, sizeof stayed, ", a picture stayed for %u refreshes", refreshes);
    if (from->part) snprintf(place, sizeof place, "; profile %u from sample %u", from->part, from->sample);
    if (missed) snprintf(more, sizeof more, "; %u more were not told", missed);
    say("long frame %llu: %llu ms%s, %s held it: GPU busy %llu ms, commands %llu ms at work and %llu ms waiting for the GPU, %llu ms without work from the game%s%s%s", to->frame, length / MS, stayed, holder(length, gpu, work), gpu / MS, work / MS,
        wait / MS, length > work + wait ? (length - work - wait) / MS : 0, text, place, more);
}

void long_frame_look(void) {
    static u32 later;
    moment_keep();
    u32 refreshes = __atomic_exchange_n(&held, 0, __ATOMIC_RELAXED);
    if (looks <= LATER) return;
    if (!later && length_of(looks) >= LONG_NS) later = LATER;
    if (!refreshes && (!later || --later)) return;
    later = 0;
    tell(refreshes);
}
