#include "runtime.h"

#include <string.h>

enum { CROWD_MOST = 0x1575E50, NO_LIMIT = -1 };
enum { INFO_SPAWNER = 0x58, SPAWNER_NAME = 0x20 };

GuestFn f_00edaf0_original;

static const char *name_of(u64 info) {
    u64 spawner = LS64(info + INFO_SPAWNER), name = spawner ? LS64(spawner + SPAWNER_NAME) : 0;
    return name ? (const char *)name : "";
}

static bool of_the_crowd(const char *name) {
    static const char *const names[] = {"hom-crowd-civ-start-", "crowd-civ-spawn-"};
    for (u32 k = 0; k < sizeof names / sizeof *names; ++k) {
        if (!strncmp(name, names[k], strlen(names[k]))) return true;
    }
    return false;
}

static void left_out(const char *name) {
    static u32 count;
    say("the street is full: %s is left out, %u so far", name, ++count);
}

GUEST Ret f_00edaf0(u64 rdi, u64 info, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    i32 *most = (i32 *)((u64)game_image() + CROWD_MOST);
    const char *name = name_of(info);
    bool limited = option(SET_CROWD) && of_the_crowd(name);
    *most = limited ? (i32)option(SET_CROWD) : NO_LIMIT;
    Ret done = f_00edaf0_original(rdi, info, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    *most = NO_LIMIT;
    if (limited && (u32)done.rax) left_out(name);
    return done;
}
