#include "host.h"
#include "late.h"
#include "memory_switch.h"
#include "settings.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <sys/stat.h>
#include <unistd.h>

#define FOLDER "sdmc:/switch/" GAME_NAME

enum { SMALLEST_STACK = 256 << 10, OWN_CORES = 3, PRIORITY_HIGH = 0x2C, PRIORITY_READY = 0x3A, PRIORITY_GAME = 0x3B, LINKS = 48, THREADS_SEEN = 96, REFRESH_LATEST = 50000000, REFRESH_AHEAD = 16600000, REFRESHES_MISSED = 3 };

typedef struct Started {
    Thread thread;
    void (*run)(void *);
    void *argument;
    char name[32];
    uint32_t over;
    struct Started *next;
} Started;

extern char _start[];

static Started *running;
static uint32_t threads_lock, read_lock, pad_lock, core_count = OWN_CORES;
static s32 slot = -1;
static PadState pad;
static void (*crash_report)(uint64_t, uint64_t, const uint64_t *);

static void take(uint32_t *lock) {
    uint32_t seen = 0;
    if (__atomic_compare_exchange_n(lock, &seen, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
    while (__atomic_exchange_n(lock, 2, __ATOMIC_ACQUIRE)) svcWaitForAddress(lock, ArbitrationType_WaitIfEqual, 2, -1);
}
static void give(uint32_t *lock) {
    if (__atomic_exchange_n(lock, 0, __ATOMIC_RELEASE) == 2) svcSignalToAddress(lock, SignalType_Signal, 0, 1);
}

void host_start(void) {
    slot = threadTlsAlloc(NULL);
    mkdir(FOLDER, 0777);
    mkdir(FOLDER "/user", 0777);
    remove(FOLDER "/log-before.txt");
    switch_journal_start();
    settings_start();
    static const char old_file[] = "settings.txt is not read any more, the settings are in " GAME_NAME ".toml\n";
    if (!access(FOLDER "/settings.txt", F_OK)) host_log(old_file, sizeof old_file - 1);
    switch_code_move();
    switch_memory_start();
    u64 total = 0, used = 0, mask = 0, program = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&program, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);
    core_count = (uint32_t)__builtin_popcountll(mask);
    if (option(SET_CORES)) core_count = (uint32_t)option(SET_CORES);
    char text[640];
    int length = snprintf(text, sizeof text, "process memory %llu MB, used %llu MB, cores %#llx, %u for the game, program %016llx\n", (unsigned long long)total >> 20, (unsigned long long)used >> 20, (unsigned long long)mask, core_count, (unsigned long long)program);
    switch_memory_describe(text + length, sizeof text - (size_t)length - 1);
    strcat(text, "\n");
    host_log(text, strlen(text));
    Result files = romfsInit();
    if (R_FAILED(files)) host_log(text, (size_t)snprintf(text, sizeof text, "the files inside the NRO did not open: %#x\n", files));
    if (!option(SET_JOURNAL_DIRECT)) switch_journal_background();
    if (option(SET_PROFILE_SECONDS)) switch_profile_start((uint32_t)option(SET_PROFILE_SECONDS));
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    appletSetAutoSleepDisabled(true);
    switch_applet_start();
}

uint64_t host_now(void) { return armTicksToNs(armGetSystemTick()); }
static uint64_t ticks_of(Handle thread) {
    u64 ticks = 0;
    svcGetInfo(&ticks, InfoType_ThreadTickCount, thread, TickCountInfo_Total);
    return ticks;
}
uint64_t host_thread_time(void) { return armTicksToNs(ticks_of(threadGetCurHandle())); }
static ViDisplay window_display;

Result __real_viOpenDisplay(const char *name, ViDisplay *out);
Result __wrap_viOpenDisplay(const char *name, ViDisplay *out) {
    Result opened = __real_viOpenDisplay(name, out);
    if (R_SUCCEEDED(opened)) window_display = *out;
    return opened;
}

static bool refresh_open(Event *out) {
    Result asked = viGetDisplayVsyncEvent(&window_display, out);
    char text[80];
    host_log(text, (size_t)snprintf(text, sizeof text, "screen: its own refresh %s, display %llu, %#x\n", R_SUCCEEDED(asked) ? "leads" : "is not given", (unsigned long long)window_display.display_id, asked));
    return R_SUCCEEDED(asked);
}

bool host_refresh_wait(void) {
    static Event refresh;
    static bool asked, given;
    static uint32_t missed;
    if (!asked) asked = true, given = refresh_open(&refresh);
    if (!given) return false;
    if (R_SUCCEEDED(eventWait(&refresh, REFRESH_LATEST))) return missed = 0, true;
    static const char silent[] = "screen: its own refresh went silent, the clock of the port leads\n";
    if (++missed == REFRESHES_MISSED) given = false, host_log(silent, sizeof silent - 1);
    return false;
}

uint64_t host_refresh_length(void) { return REFRESH_AHEAD; }

static uint32_t clock_of(PcvModuleId module) {
    ClkrstSession session;
    u32 hz = 0;
    if (R_FAILED(clkrstOpenSession(&session, module, 3))) return 0;
    clkrstGetClockRate(&session, &hz);
    clkrstCloseSession(&session);
    return (hz + 500000) / 1000000;
}

bool host_clocks(HostClocks *out) {
    if (R_FAILED(clkrstInitialize())) return false;
    *out = (HostClocks){clock_of(PcvModuleId_CpuBus), clock_of(PcvModuleId_GPU), clock_of(PcvModuleId_EMC)};
    clkrstExit();
    return out->processor;
}
void host_sleep(uint64_t ns) { svcSleepThread((s64)(ns ? ns : 1)); }

static bool wait_for(uint32_t *at, uint32_t expected, uint64_t ns) {
    return svcWaitForAddress(at, ArbitrationType_WaitIfEqual, (s32)expected, (s64)ns) != KERNELRESULT(TimedOut);
}

bool host_wait(uint32_t *at, uint32_t expected, uint64_t ns) {
    if (!ns) return false;
    if (ns < HOST_FOREVER_LOCK) return wait_for(at, expected, ns);
    while (!wait_for(at, expected, HOST_LOOK_AGAIN)) {
        if (__atomic_load_n(at, __ATOMIC_SEQ_CST) == expected) continue;
        wait_was_late(ns == HOST_FOREVER_LOCK, __builtin_frame_address(0));
        break;
    }
    return true;
}
void host_wake(uint32_t *at, bool all) { svcSignalToAddress(at, SignalType_Signal, 0, all ? -1 : 1); }
void host_yield(void) { svcSleepThread(YieldType_WithCoreMigration); }

static void thread_main(void *argument) {
    Started *started = argument;
    switch_memory_thread();
    started->run(started->argument);
    host_thread_exit();
}

static void threads_collect(void) {
    for (Started **link = &running; *link;) {
        Started *started = *link;
        if (!__atomic_load_n(&started->over, __ATOMIC_ACQUIRE) || R_FAILED(waitSingle(waiterForThread(&started->thread), 0))) {
            link = &started->next;
            continue;
        }
        *link = started->next;
        threadClose(&started->thread);
        free(started);
    }
}

uint32_t switch_threads(SwitchThread *out, uint32_t room) {
    uint32_t count = 0;
    take(&threads_lock);
    for (Started *started = running; started && count < room; started = started->next) {
        if (__atomic_load_n(&started->over, __ATOMIC_ACQUIRE)) continue;
        out[count].handle = started->thread.handle;
        memcpy(out[count++].name, started->name, sizeof started->name);
    }
    give(&threads_lock);
    return count;
}

uint64_t host_process_time(void) {
    static SwitchThread now[THREADS_SEEN];
    static struct {
        uint32_t handle;
        uint64_t ticks;
    } before[THREADS_SEEN];
    static uint32_t before_count;
    static uint64_t total;
    uint64_t ticks[THREADS_SEEN];
    uint32_t count = switch_threads(now, THREADS_SEEN);
    for (uint32_t k = 0; k < count; ++k) {
        ticks[k] = ticks_of(now[k].handle);
        for (uint32_t n = 0; n < before_count; ++n)
            if (before[n].handle == now[k].handle && ticks[k] >= before[n].ticks) total += ticks[k] - before[n].ticks;
    }
    for (uint32_t k = 0; k < count; ++k) before[k].handle = now[k].handle, before[k].ticks = ticks[k];
    before_count = count;
    return armTicksToNs(total);
}

bool host_thread_start(void (*run)(void *), void *argument, size_t stack, const char *name, uint32_t priority, uint64_t cores) {
    static uint32_t turn;
    bool urgent = priority < HOST_PRIORITY_NORMAL - 1;
    uint32_t allowed = urgent ? OWN_CORES : core_count;
    Started *started = calloc(1, sizeof *started);
    started->run = run;
    started->argument = argument;
    snprintf(started->name, sizeof started->name, "%s", name);
    bool pinned = cores && !(cores & (cores - 1));
    int core = pinned ? __builtin_ctzll(cores) % allowed : (int)(__atomic_fetch_add(&turn, 1, __ATOMIC_RELAXED) % allowed);
    stack = stack < SMALLEST_STACK ? SMALLEST_STACK : stack;
    take(&threads_lock);
    threads_collect();
    Result result = threadCreate(&started->thread, thread_main, started, NULL, stack, urgent ? PRIORITY_HIGH : priority <= HOST_PRIORITY_NORMAL ? PRIORITY_READY : PRIORITY_GAME, core);
    if (R_SUCCEEDED(result)) {
        svcSetThreadCoreMask(started->thread.handle, core, (1u << allowed) - 1);
        started->next = running;
        running = started;
        result = threadStart(&started->thread);
    }
    give(&threads_lock);
    if (R_SUCCEEDED(result)) return true;
    char text[128];
    host_log(text, (size_t)snprintf(text, sizeof text, "thread %s was not started: %#x\n", name, result));
    return false;
}

_Noreturn void host_thread_exit(void) {
    Handle self = threadGetCurHandle();
    take(&threads_lock);
    for (Started *started = running; started; started = started->next)
        if (started->thread.handle == self) __atomic_store_n(&started->over, 1, __ATOMIC_RELEASE);
    give(&threads_lock);
    threadExit();
    __builtin_unreachable();
}

uint8_t *host_stack(uint64_t *size) {
    const Thread *self = threadGetSelf();
    *size = self->stack_sz;
    return self->stack_mirror;
}

void host_flush_denormals(bool on) {
    uint64_t control;
    __asm__("mrs %0, fpcr" : "=r"(control));
    control = on ? control | 1ull << 24 : control & ~(1ull << 24);
    __asm__("msr fpcr, %0" : : "r"(control));
}

void *host_thread_local(void) { return threadTlsGet(slot); }
void host_set_thread_local(void *value) { threadTlsSet(slot, value); }

static uint8_t axis(s32 value) { return (uint8_t)((value + 32768) >> 8); }

bool host_pad(HostPad *out) {
    static const struct {
        u64 from;
        uint32_t to;
    } buttons[] = {
        {HidNpadButton_StickL, 0x2}, {HidNpadButton_StickR, 0x4}, {HidNpadButton_Plus, 0x8}, {HidNpadButton_Up, 0x10}, {HidNpadButton_Right, 0x20}, {HidNpadButton_Down, 0x40},
        {HidNpadButton_Left, 0x80}, {HidNpadButton_ZL, 0x100}, {HidNpadButton_ZR, 0x200}, {HidNpadButton_L, 0x400}, {HidNpadButton_R, 0x800}, {HidNpadButton_X, 0x1000},
        {HidNpadButton_A, 0x2000}, {HidNpadButton_B, 0x4000}, {HidNpadButton_Y, 0x8000}, {HidNpadButton_Minus, 0x100000},
    };
    take(&pad_lock);
    padUpdate(&pad);
    u64 held = padGetButtons(&pad), pressed = switch_pad_pressed();
    HidAnalogStickState left = padGetStickPos(&pad, 0), right = padGetStickPos(&pad, 1);
    give(&pad_lock);
    *out = (HostPad){0, 0, {axis(left.x), axis(-left.y)}, {axis(right.x), axis(-right.y)}, {held & HidNpadButton_ZL ? 255 : 0, held & HidNpadButton_ZR ? 255 : 0}};
    for (size_t k = 0; k < sizeof buttons / sizeof *buttons; ++k) {
        if (held & buttons[k].from) out->buttons |= buttons[k].to;
        if (pressed & buttons[k].from) out->pressed |= buttons[k].to;
    }
    return true;
}

int32_t host_language(void) {
    static const int32_t numbers[] = {
        [SetLanguage_JA] = 0, [SetLanguage_ENUS] = 1, [SetLanguage_FR] = 2, [SetLanguage_DE] = 4, [SetLanguage_IT] = 5, [SetLanguage_ES] = 3, [SetLanguage_ZHCN] = 11, [SetLanguage_KO] = 9, [SetLanguage_NL] = 6,
        [SetLanguage_PT] = 7, [SetLanguage_RU] = 8, [SetLanguage_ZHTW] = 10, [SetLanguage_ENGB] = 18, [SetLanguage_FRCA] = 22, [SetLanguage_ES419] = 20, [SetLanguage_ZHHANS] = 11, [SetLanguage_ZHHANT] = 10,
        [SetLanguage_PTBR] = 17,
    };
    u64 code = 0;
    SetLanguage language = SetLanguage_ENUS;
    Result result = setInitialize();
    if (R_SUCCEEDED(result)) {
        result = setGetSystemLanguage(&code);
        if (R_SUCCEEDED(result)) result = setMakeLanguage(code, &language);
        setExit();
    }
    if (R_SUCCEEDED(result) && (uint32_t)language < sizeof numbers / sizeof *numbers) return numbers[language];
    char text[80];
    host_log(text, (size_t)snprintf(text, sizeof text, "the console did not tell its language: %#x\n", result));
    return 1;
}

const char *switch_shader_file(void) { return "romfs:/shaders.bin"; }
const char *switch_frames_folder(void) { return "sdmc:/config/lsfg/Cache/Deko3D"; }
const char *switch_library_file(void) { return FOLDER "/" GAME_NAME "-shaders.bin"; }
const char *switch_trace_file(void) { return FOLDER "/gpu-stop.txt"; }
const char *switch_record_file(bool before) { return before ? FOLDER "/gpu-stop-before.bin" : FOLDER "/gpu-stop.bin"; }
const char *host_data_folder(void) { return option_text(SET_GAME_DATA) ?: FOLDER "/game"; }
const char *host_user_folder(void) { return option_text(SET_GAME_USER) ?: FOLDER "/user"; }
const char *host_settings_file(void) { return FOLDER "/" GAME_NAME ".toml"; }

int64_t host_read_at(int file, void *out, uint64_t size, int64_t at) {
    host_memory_ready(out, size);
    take(&read_lock);
    int64_t done = lseek(file, at, SEEK_SET) < 0 ? -1 : read(file, out, size);
    give(&read_lock);
    return done;
}

int64_t host_write_at(int file, const void *data, uint64_t size, int64_t at) {
    host_memory_ready(data, size);
    take(&read_lock);
    int64_t done = lseek(file, at, SEEK_SET) < 0 ? -1 : write(file, data, size);
    give(&read_lock);
    return done;
}

static FsFile aside;

int64_t host_aside_open(const char *path) {
    FsFileSystem *card;
    char inside[FS_MAX_PATH];
    s64 size;
    if (fsdevTranslatePath(path, &card, inside) < 0 || R_FAILED(fsFsOpenFile(card, inside, FsOpenMode_Read, &aside))) return -1;
    return R_SUCCEEDED(fsFileGetSize(&aside, &size)) ? size : -1;
}

int64_t host_aside_read(void *out, uint64_t size, int64_t at) {
    u64 done = 0;
    return R_SUCCEEDED(fsFileRead(&aside, at, out, size, FsReadOption_None, &done)) ? (int64_t)done : -1;
}

void host_aside_last(void) { fsSetPriority(FsPriority_Low); }

_Noreturn void host_abort(void) {
    char text[512];
    host_rumble(&(HostRumble){0}, &(HostRumble){0});
    switch_memory_describe(text, sizeof text - 1);
    strcat(text, "\n");
    host_log(text, strlen(text));
    switch_profile_finish();
    switch_journal_finish();
    svcExitProcess();
    __builtin_unreachable();
}

bool host_readable(uint64_t at) {
    MemoryInfo about;
    u32 page;
    return R_SUCCEEDED(svcQueryMemory(&about, &page, at)) && about.perm & Perm_R;
}

uint64_t host_symbol(uint64_t pc, const char **name) {
    *name = "nro";
    return pc - (uint64_t)_start;
}

void host_install_crash_report(void (*report)(uint64_t, uint64_t, const uint64_t *)) { crash_report = report; }

alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof __nx_exception_stack;

void __libnx_exception_handler(ThreadExceptionDump *dump) {
    static u32 crashing;
    if (__atomic_exchange_n(&crashing, 1, __ATOMIC_ACQ_REL)) {
        for (;;) svcSleepThread(1000000000);
    }
    switch_journal_finish();
    uint64_t registers[33];
    for (int k = 0; k < 29; ++k) registers[k] = dump->cpu_gprs[k].x;
    registers[29] = dump->fp.x;
    registers[30] = dump->lr.x;
    registers[31] = dump->sp.x;
    registers[32] = dump->error_desc;
    if (crash_report) crash_report(dump->pc.x, dump->far.x, registers);
    host_abort();
}
