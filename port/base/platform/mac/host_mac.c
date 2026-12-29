#include "frames.h"
#include "late.h"
#include "settings.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/mach_vm.h>
#include <os/os_sync_wait_on_address.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    void (*run)(void *);
    void *argument;
    char name[64];
} HostThread;

#define GAME_SPACE 0x7000000000ull
#define GAME_SPACE_END (1ull << 40)
#define GAME_ROOM (6ull << 30)

struct HostPool {
    mach_port_t entry;
    uint64_t size;
};

static _Thread_local void *local;
static mach_vm_address_t space = GAME_SPACE;
static void (*crash_report)(uint64_t, uint64_t, const uint64_t *);

void host_start(void) { settings_start(); }

uint64_t host_now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
uint64_t host_thread_time(void) { return clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID); }
uint64_t host_process_time(void) { return clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID); }
bool host_docked(void) { return false; }
void host_notes(HostNotes *out) { *out = (HostNotes){0}; }
bool host_clocks(HostClocks *out) {
    (void)out;
    return false;
}

bool host_refresh_wait(void) { return false; }
uint64_t host_refresh_length(void) { return 16683350; }
void host_sleep(uint64_t ns) {
    struct timespec left = {(time_t)(ns / 1000000000), (long)(ns % 1000000000)};
    while (nanosleep(&left, &left) && errno == EINTR) {
    }
}

static bool wait_for(uint32_t *at, uint32_t expected, uint64_t ns) {
    return os_sync_wait_on_address_with_timeout(at, expected, 4, OS_SYNC_WAIT_ON_ADDRESS_NONE, OS_CLOCK_MACH_ABSOLUTE_TIME, ns) >= 0 || errno != ETIMEDOUT;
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

void host_wake(uint32_t *at, bool all) {
    if (all)
        os_sync_wake_by_address_all(at, 4, OS_SYNC_WAKE_BY_ADDRESS_NONE);
    else
        os_sync_wake_by_address_any(at, 4, OS_SYNC_WAKE_BY_ADDRESS_NONE);
}

void host_yield(void) { sched_yield(); }

static void *thread_main(void *argument) {
    HostThread thread = *(HostThread *)argument;
    free(argument);
    pthread_setname_np(thread.name);
    thread.run(thread.argument);
    return NULL;
}

bool host_thread_start(void (*run)(void *), void *argument, size_t stack, const char *name, uint32_t priority, uint64_t cores) {
    (void)priority;
    (void)cores;
    HostThread *thread = calloc(1, sizeof *thread);
    thread->run = run;
    thread->argument = argument;
    strlcpy(thread->name, name, sizeof thread->name);
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, stack);
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    pthread_t made;
    int problem = pthread_create(&made, &attributes, thread_main, thread);
    pthread_attr_destroy(&attributes);
    if (problem) free(thread);
    return !problem;
}

_Noreturn void host_thread_exit(void) { pthread_exit(NULL); }

uint8_t *host_stack(uint64_t *size) {
    *size = pthread_get_stacksize_np(pthread_self());
    return (uint8_t *)pthread_get_stackaddr_np(pthread_self()) - *size;
}

void host_flush_denormals(bool on) {
    uint64_t control;
    __asm__("mrs %0, fpcr" : "=r"(control));
    control = on ? control | 1ull << 24 : control & ~(1ull << 24);
    __asm__("msr fpcr, %0" : : "r"(control));
}

void *host_thread_local(void) { return local; }
void host_set_thread_local(void *value) { local = value; }

HostPool *host_pool_create(uint64_t size) {
    HostPool *pool = calloc(1, sizeof *pool);
    memory_object_size_t bytes = size;
    kern_return_t problem = mach_make_memory_entry_64(mach_task_self(), &bytes, 0, MAP_MEM_NAMED_CREATE | VM_PROT_READ | VM_PROT_WRITE,
                                                      &pool->entry, MACH_PORT_NULL);
    if (problem) {
        free(pool);
        return NULL;
    }
    pool->size = bytes;
    for (; space < GAME_SPACE_END; space += GAME_ROOM)
        if (!mach_vm_map(mach_task_self(), &space, GAME_ROOM, 0, VM_FLAGS_FIXED, MACH_PORT_NULL, 0, FALSE, VM_PROT_NONE, VM_PROT_NONE, VM_INHERIT_NONE)) return pool;
    return NULL;
}

bool host_pool_map(HostPool *pool, void *at, uint64_t offset, uint64_t size) {
    mach_vm_address_t address = (mach_vm_address_t)at;
    if (address - space >= GAME_ROOM || address + size > space + GAME_ROOM) return false;
    return mach_vm_map(mach_task_self(), &address, size, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, pool->entry, offset, FALSE,
                       VM_PROT_READ | VM_PROT_WRITE, VM_PROT_READ | VM_PROT_WRITE, VM_INHERIT_NONE) == KERN_SUCCESS;
}

void *host_reserve(uint64_t size, uint64_t align) {
    mach_vm_address_t address = 0;
    if (mach_vm_map(mach_task_self(), &address, size, align - 1, VM_FLAGS_ANYWHERE, MACH_PORT_NULL, 0, FALSE, VM_PROT_READ | VM_PROT_WRITE,
                    VM_PROT_READ | VM_PROT_WRITE, VM_INHERIT_NONE))
        return NULL;
    return (void *)address;
}

uint64_t host_game_space(void) { return space; }
void host_memory_ready(const void *at, uint64_t size) {
    (void)at;
    (void)size;
}

int64_t host_read_at(int file, void *out, uint64_t size, int64_t at) { return pread(file, out, size, at); }
int64_t host_write_at(int file, const void *data, uint64_t size, int64_t at) { return pwrite(file, data, size, at); }

static int aside = -1;

int64_t host_aside_open(const char *path) {
    struct stat about;
    aside = open(path, O_RDONLY);
    return aside < 0 || fstat(aside, &about) ? -1 : about.st_size;
}
int64_t host_aside_read(void *out, uint64_t size, int64_t at) { return pread(aside, out, size, at); }
void host_aside_last(void) {}

void host_release(void *at, uint64_t size) { mach_vm_deallocate(mach_task_self(), (mach_vm_address_t)at, size); }

void host_memory_describe(char *out, size_t size) {
    task_vm_info_data_t info = {0};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count);
    snprintf(out, size, "host footprint %llu MB", info.phys_footprint >> 20);
}

bool host_pad(HostPad *out) {
    (void)out;
    return false;
}
bool host_motion(HostMotion *out) {
    (void)out;
    return false;
}
bool host_turning(float *left, float *up) {
    (void)left;
    (void)up;
    return false;
}
void host_rumble(const HostRumble *left, const HostRumble *right) {
    (void)left;
    (void)right;
}
bool host_focused(void) { return true; }
uint32_t host_stops(void) { return 0; }
int32_t host_language(void) { return 1; }
bool host_sound(const void *samples, uint32_t count, uint32_t channels, bool real) {
    static FILE *file;
    const char *path = option_text(SET_SOUND_FILE);
    if (path && !file) file = fopen(path, "wb");
    if (file) fwrite(samples, real ? 4 : 2, (size_t)count * channels, file);
    return false;
}

const char *host_data_folder(void) { return option_text(SET_GAME_DATA) ?: "data"; }
const char *host_user_folder(void) { return option_text(SET_GAME_USER) ?: "user"; }
const char *host_settings_file(void) {
    static char path[1024];
    snprintf(path, sizeof path, "%s/" GAME_NAME ".toml", host_user_folder());
    return path;
}

void host_log(const char *text, size_t size) {
    while (size) {
        ssize_t written = write(STDOUT_FILENO, text, size);
        if (written <= 0) return;
        text += written;
        size -= (size_t)written;
    }
}

_Noreturn void host_abort(void) { _exit(3); }

bool host_readable(uint64_t at) { return !msync((void *)(at & ~(uint64_t)0x3FFF), 1, MS_ASYNC); }

static bool thread_place(thread_t thread, HostPlace *out) {
    arm_thread_state64_t state;
    mach_msg_type_number_t size = ARM_THREAD_STATE64_COUNT;
    if (thread_suspend(thread) != KERN_SUCCESS) return false;
    bool known = thread_get_state(thread, ARM_THREAD_STATE64, (thread_state_t)&state, &size) == KERN_SUCCESS;
    if (known) frames_walk(out, arm_thread_state64_get_pc(state), arm_thread_state64_get_lr(state), arm_thread_state64_get_fp(state));
    thread_resume(thread);
    pthread_t owner = pthread_from_mach_thread_np(thread);
    out->name[0] = 0;
    if (owner) pthread_getname_np(owner, out->name, sizeof out->name);
    return known;
}

uint32_t host_threads_where(HostPlace *out, uint32_t room) {
    thread_act_array_t list;
    mach_msg_type_number_t count;
    uint32_t found = 0;
    if (task_threads(mach_task_self(), &list, &count) != KERN_SUCCESS) return 0;
    for (uint32_t k = 0; k < count; ++k) {
        if (found < room && list[k] != pthread_mach_thread_np(pthread_self())) found += thread_place(list[k], &out[found]);
        mach_port_deallocate(mach_task_self(), list[k]);
    }
    vm_deallocate(mach_task_self(), (vm_address_t)list, count * sizeof *list);
    return found;
}

uint64_t host_symbol(uint64_t pc, const char **name) {
    Dl_info info;
    *name = "?";
    if (!dladdr((void *)pc, &info) || !info.dli_sname) return 0;
    *name = info.dli_sname;
    return pc - (uint64_t)info.dli_saddr;
}

static void on_signal(int number, siginfo_t *info, void *context) {
    const ucontext_t *state = context;
    const _STRUCT_ARM_THREAD_STATE64 *thread = &state->uc_mcontext->__ss;
    uint64_t registers[33];
    memcpy(registers, thread->__x, sizeof thread->__x);
    registers[29] = thread->__fp;
    registers[30] = thread->__lr;
    registers[31] = thread->__sp;
    registers[32] = (uint64_t)number;
    crash_report(thread->__pc, (uint64_t)info->si_addr, registers);
    _exit(4);
}

void host_install_crash_report(void (*report)(uint64_t, uint64_t, const uint64_t *)) {
    crash_report = report;
    stack_t stack = {.ss_sp = malloc(256 << 10), .ss_size = 256 << 10};
    sigaltstack(&stack, NULL);
    struct sigaction action = {.sa_sigaction = on_signal, .sa_flags = SA_SIGINFO | SA_ONSTACK};
    for (int k = 0; k < 5; ++k) sigaction((int[]){SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE}[k], &action, NULL);
}
