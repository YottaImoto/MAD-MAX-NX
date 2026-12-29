#include "late.h"
#include "runtime.h"

#include <stdio.h>

#include "frames.h"

enum { KINDS = 2, KEPT = 24 };

static struct {
    u32 count, printed, ready[KEPT];
    HostPlace places[KEPT];
} waits[KINDS];
static const char *const titles[KINDS] = {"a call at the end of a look, ", "a lock slept through, "};

static u32 count_of(bool lock) { return __atomic_load_n(&waits[lock].count, __ATOMIC_RELAXED); }

void wait_was_late(bool lock, const u64 *frame) {
    u32 k = __atomic_fetch_add(&waits[lock].count, 1, __ATOMIC_RELAXED);
    const u64 *above = (const u64 *)frame[0];
    if (k >= KEPT || !above || !host_readable(frame[0])) return;
    HostPlace *place = &waits[lock].places[k];
    const GuestThread *thread = thread_current();
    snprintf(place->name, sizeof place->name, "%s", thread ? thread->name : "a thread of the port");
    frames_walk(place, frame[1], above[1], above[0]);
    __atomic_store_n(&waits[lock].ready[k], 1, __ATOMIC_RELEASE);
}

static void places_print(bool lock) {
    for (u32 *k = &waits[lock].printed; *k < KEPT && *k < count_of(lock); ++*k)
        if (__atomic_load_n(&waits[lock].ready[*k], __ATOMIC_ACQUIRE)) place_print(titles[lock], &waits[lock].places[*k]);
}

void late_waits_print(void) {
    static u32 before[KINDS];
    u32 locks = count_of(true), others = count_of(false);
    if (locks != before[true] || others != before[false]) say("wakes that came late or never: %u, calls that came at the end of a look: %u", locks, others);
    before[true] = locks;
    before[false] = others;
    places_print(true);
    places_print(false);
}
