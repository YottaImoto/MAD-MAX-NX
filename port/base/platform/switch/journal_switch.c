#include "host.h"
#include "memory_switch.h"

#include <stdio.h>
#include <string.h>
#include <switch.h>

#define FOLDER "sdmc:/switch/" GAME_NAME

enum { ROOM = 256 << 10, CRASHES_KEPT = 3 };

static char ring[ROOM];
static uint64_t put, written;
static uint32_t bell;
static RMutex ring_lock, card_lock;
static FsFile journal;
static s64 journal_end;
static bool journal_open, direct = true;

static uint64_t least(uint64_t a, uint64_t b) { return a < b ? a : b; }

static void drain(void) {
    rmutexLock(&card_lock);
    for (uint64_t end; written != (end = __atomic_load_n(&put, __ATOMIC_ACQUIRE));) {
        uint64_t start = written % ROOM, size = least(end - written, ROOM - start);
        if (R_SUCCEEDED(fsFileWrite(&journal, journal_end, ring + start, size, FsWriteOption_Flush))) journal_end += (s64)size;
        __atomic_store_n(&written, written + size, __ATOMIC_RELEASE);
    }
    rmutexUnlock(&card_lock);
}

static void writer(void *unused) {
    for (;;) {
        uint32_t seen = __atomic_load_n(&bell, __ATOMIC_ACQUIRE);
        drain();
        host_wait(&bell, seen, HOST_FOREVER);
    }
}

static bool ended_badly(void) {
    FILE *file = fopen(FOLDER "/log.txt", "rb");
    if (!file) return false;
    if (fseek(file, -ROOM, SEEK_END)) rewind(file);
    size_t size = fread(ring, 1, ROOM, file);
    fclose(file);
    return memmem(ring, size, "] CRASH: ", 9) || memmem(ring, size, "] STOP: ", 8);
}

static void crashes_shift(const char *ending) {
    char from[128], to[128];
    snprintf(to, sizeof to, FOLDER "/crash-%d.%s", CRASHES_KEPT, ending);
    remove(to);
    for (int k = CRASHES_KEPT; k > 1; --k) {
        snprintf(from, sizeof from, FOLDER "/crash-%d.%s", k - 1, ending);
        snprintf(to, sizeof to, FOLDER "/crash-%d.%s", k, ending);
        rename(from, to);
    }
}

static void crash_keep(void) {
    if (!ended_badly()) return;
    crashes_shift("txt");
    crashes_shift("bin");
    rename(FOLDER "/log.txt", FOLDER "/crash-1.txt");
    rename(FOLDER "/profile.bin", FOLDER "/crash-1.bin");
}

static void profile_keep(void) {
    remove(FOLDER "/profile-before.bin");
    rename(FOLDER "/profile.bin", FOLDER "/profile-before.bin");
}

void switch_journal_start(void) {
    crash_keep();
    profile_keep();
    FsFileSystem *card = fsdevGetDeviceFileSystem("sdmc");
    fsFsRenameFile(card, "/switch/" GAME_NAME "/log.txt", "/switch/" GAME_NAME "/log-before.txt");
    fsFsCreateFile(card, "/switch/" GAME_NAME "/log.txt", 0, 0);
    journal_open = R_SUCCEEDED(fsFsOpenFile(card, "/switch/" GAME_NAME "/log.txt", FsOpenMode_Write | FsOpenMode_Append, &journal));
}

void switch_journal_background(void) {
    if (journal_open && host_thread_start(writer, NULL, 0, "journal", HOST_PRIORITY_NORMAL, HOST_ANY_CORE)) __atomic_store_n(&direct, false, __ATOMIC_RELEASE);
}

uint64_t switch_journal_size(void) { return __atomic_load_n(&put, __ATOMIC_RELAXED); }

void switch_journal_write(void) {
    if (journal_open) drain();
}

void switch_journal_finish(void) {
    __atomic_store_n(&direct, true, __ATOMIC_RELEASE);
    switch_journal_write();
}

void host_log(const char *text, size_t size) {
    if (!journal_open) return;
    rmutexLock(&ring_lock);
    while (size) {
        uint64_t start = put % ROOM, part = least(least(size, ROOM - start), ROOM - (put - __atomic_load_n(&written, __ATOMIC_ACQUIRE)));
        if (!part) {
            drain();
            continue;
        }
        memcpy(ring + start, text, part);
        __atomic_store_n(&put, put + part, __ATOMIC_RELEASE);
        text += part;
        size -= part;
    }
    rmutexUnlock(&ring_lock);
    if (__atomic_load_n(&direct, __ATOMIC_ACQUIRE)) return drain();
    __atomic_add_fetch(&bell, 1, __ATOMIC_RELEASE);
    host_wake(&bell, false);
}

void userAppExit(void) { switch_journal_finish(); }

Result __real_svcBreak(u32 reason, uintptr_t address, uintptr_t size);
Result __wrap_svcBreak(u32 reason, uintptr_t address, uintptr_t size) {
    switch_journal_finish();
    return __real_svcBreak(reason, address, size);
}

_Noreturn void stop(const char *format, ...);
_Noreturn void __wrap_abort(void) { stop("a library gave up: abort"); }
