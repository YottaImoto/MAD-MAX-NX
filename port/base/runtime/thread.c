#include "long_frame.h"
#include "stacks.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { DEFAULT_STACK = 1 << 20, SMALLEST_STACK = 64 << 10, TLS_AFTER = 256, DEFAULT_PRIORITY = 700 };
enum { IDLE_LOOKS = 16, IDLE_NS = 1000000 };
enum { KIND_ERRORCHECK = 1, KIND_RECURSIVE = 2, KIND_NORMAL = 3, KIND_ADAPTIVE = 4 };

typedef struct {
    u32 detached, priority;
    u64 stack, affinity;
} Attributes;

typedef struct {
    u32 word, kind, owner, depth;
} Mutex;

typedef struct {
    u32 kind;
} MutexKind;

typedef struct {
    u32 sequence, waiters;
} Condition;

typedef struct {
    u32 state, waiters, writer;
} ReadWrite;

typedef struct {
    u32 count, waiters;
    i32 limit;
    char name[32];
} Semaphore;

extern const u32 guest_tls_size, guest_tls_align;
static GuestThread *threads;
static u32 threads_lock, next_id = 1;

void lock_take(u32 *word) {
    u32 seen = 0;
    if (__atomic_compare_exchange_n(word, &seen, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
    while (__atomic_exchange_n(word, 2, __ATOMIC_ACQUIRE)) host_wait(word, 2, HOST_FOREVER_LOCK);
}

void lock_give(u32 *word) {
    if (__atomic_exchange_n(word, 0, __ATOMIC_RELEASE) == 2) host_wake(word, false);
}

GuestThread *thread_current(void) { return host_thread_local(); }
i32 *guest_error(void) { return &thread_current()->error; }
i32 *IMPORT(__error)(void) { return guest_error(); }

static void enter_thread(GuestThread *thread) {
    u64 size = (guest_tls_size + guest_tls_align - 1) & ~(u64)(guest_tls_align - 1);
    thread->tls = aligned_alloc(64, (size + TLS_AFTER + 63) & ~63ull);
    memset(thread->tls, 0, size + TLS_AFTER);
    u64 *block = (u64 *)(thread->tls + size);
    block[0] = (u64)block;
    block[2] = (u64)thread;
    thread->main.fs = (u64)block;
    thread->main.mxcsr = 0x9FC0;
    thread->main.host = thread;
    host_set_thread_local(thread);
    host_flush_denormals(true);
    thread->own = calloc(1, sizeof *thread->own);
    stack_mark_own(thread->own);
    lock_take(&threads_lock);
    thread->id = next_id++;
    thread->next = threads;
    threads = thread;
    lock_give(&threads_lock);
}

static GuestThread *thread_new(const char *name, u64 stack) {
    GuestThread *thread = calloc(1, sizeof *thread);
    thread->stack_size = (stack + 0x3FFF) & ~0x3FFFull;
    thread->stack = host_reserve(thread->stack_size, 0x4000);
    thread->priority = DEFAULT_PRIORITY;
    thread->affinity = 0x7F;
    strlcpy(thread->name, name ? name : "unnamed", sizeof thread->name);
    return thread;
}

GuestThread *thread_adopt(const char *name, u64 stack) {
    GuestThread *thread = thread_new(name, stack);
    enter_thread(thread);
    return thread;
}

Ret guest_call_at(u64 rsp, Thread *context, GuestFn *function, u64 a, u64 b, u64 c, u64 d) {
    V none = {0};
    return function(a, b, c, d, 0, 0, ((rsp - 256) & ~63ull) - 8, context, none, none, none, none, none, none, none, none);
}

Ret guest_call(GuestFn *function, u64 a, u64 b, u64 c, u64 d) {
    GuestThread *thread = thread_current();
    return guest_call_at((u64)thread->stack + thread->stack_size, &thread->main, function, a, b, c, d);
}

static _Noreturn void finish(GuestThread *thread, u64 result) {
    thread->result = result;
    lock_take(&threads_lock);
    thread->own->depth = stack_depth(thread->own);
    thread->own->low = NULL;
    lock_give(&threads_lock);
    host_release(thread->stack, thread->stack_size);
    free(thread->tls);
    free(thread->fibers);
    __atomic_store_n(&thread->finished, 1, __ATOMIC_RELEASE);
    host_wake(&thread->finished, true);
    host_thread_exit();
}

static void thread_run(void *argument) {
    GuestThread *thread = argument;
    enter_thread(thread);
    finish(thread, guest_call(thread->entry, thread->argument, 0, 0, 0).rax);
}

void guest_int(Thread *c, u64 at, int number) {
    GuestThread *thread = c->host;
    say("int %#x at %#llx in %s", number, at, thread->name);
    if (option(SET_STOP_ON_INT)) stop("the game stopped itself at %#llx", at);
}

_Noreturn void guest_trap(Thread *c, u64 at) {
    GuestThread *thread = c->host;
    stop("trap at %#llx in %s", at, thread->name);
}

_Noreturn void guest_missing(Thread *c, u64 at, const char *what) { stop("untranslated %s at %#llx in %s", what, at, ((GuestThread *)c->host)->name); }

void guest_pause(Thread *c) {
    if (++c->pauses & 63) {
        __asm__ volatile("yield");
        return;
    }
    host_sleep(20000);
}

static u32 work, idlers, awake;

void guest_stay_awake(bool on) { __atomic_store_n(&awake, on, __ATOMIC_RELAXED); }

void guest_idle(Thread *c) {
    u32 now = __atomic_load_n(&work, __ATOMIC_SEQ_CST);
    if (!option(SET_IDLE_SLEEP) || __atomic_load_n(&awake, __ATOMIC_RELAXED)) return guest_pause(c);
    if (now != c->seen) c->seen = now, c->idle = 0;
    if (++c->idle < IDLE_LOOKS) {
        __asm__ volatile("yield");
        return;
    }
    __atomic_add_fetch(&idlers, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&work, __ATOMIC_SEQ_CST) == now) host_wait(&work, now, IDLE_NS);
    __atomic_sub_fetch(&idlers, 1, __ATOMIC_SEQ_CST);
}

void guest_work(bool one) {
    __atomic_add_fetch(&work, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&idlers, __ATOMIC_SEQ_CST)) host_wake(&work, !one);
}

void guest_set_mxcsr(Thread *c, u32 value) {
    c->mxcsr = value;
    host_flush_denormals(value & 0x8000);
}

i32 IMPORT(scePthreadAttrInit)(Attributes **attributes) {
    *attributes = calloc(1, sizeof **attributes);
    **attributes = (Attributes){0, DEFAULT_PRIORITY, DEFAULT_STACK, 0x7F};
    return 0;
}
i32 IMPORT(pthread_attr_init)(Attributes **attributes) { return IMPORT(scePthreadAttrInit)(attributes); }
i32 IMPORT(scePthreadAttrDestroy)(Attributes **attributes) {
    free(*attributes);
    *attributes = NULL;
    return 0;
}
i32 IMPORT(scePthreadAttrSetstacksize)(Attributes **attributes, u64 size) { return (*attributes)->stack = size, 0; }
i32 IMPORT(scePthreadAttrSetdetachstate)(Attributes **attributes, i32 state) { return (*attributes)->detached = (u32)state, 0; }
i32 IMPORT(pthread_attr_setdetachstate)(Attributes **attributes, i32 state) { return (*attributes)->detached = (u32)state, 0; }
i32 IMPORT(scePthreadAttrGetdetachstate)(Attributes **attributes, i32 *state) { return *state = (i32)(*attributes)->detached, 0; }
i32 IMPORT(scePthreadAttrSetaffinity)(Attributes **attributes, u64 mask) { return (*attributes)->affinity = mask, 0; }
i32 IMPORT(scePthreadAttrSetinheritsched)(Attributes **attributes, i32 value) { return 0; }
i32 IMPORT(scePthreadAttrSetschedpolicy)(Attributes **attributes, i32 value) { return 0; }
i32 IMPORT(scePthreadAttrSetschedparam)(Attributes **attributes, const i32 *priority) { return (*attributes)->priority = (u32)*priority, 0; }
i32 IMPORT(scePthreadAttrGet)(GuestThread *thread, Attributes **attributes) {
    **attributes = (Attributes){thread->detached, thread->priority, thread->stack_size, thread->affinity};
    return 0;
}

static i32 create(GuestThread **out, Attributes **attributes, GuestFn *entry, u64 argument, const char *name) {
    Attributes values = attributes && *attributes ? **attributes : (Attributes){0, DEFAULT_PRIORITY, DEFAULT_STACK, 0x7F};
    GuestThread *thread = thread_new(name, values.stack < SMALLEST_STACK ? SMALLEST_STACK : values.stack);
    thread->entry = entry;
    thread->argument = argument;
    thread->detached = values.detached;
    thread->priority = values.priority;
    thread->affinity = values.affinity;
    *out = thread;
    if (!host_thread_start(thread_run, thread, option(SET_THREAD_STACK_KB) << 10, thread->name, thread->priority, thread->affinity)) return GUEST_EAGAIN;
    beside(BESIDE_THREADS, 1);
    say("thread %s: stack %llu KB, priority %u, cores %#llx", thread->name, thread->stack_size >> 10, thread->priority, thread->affinity);
    return 0;
}

i32 IMPORT(scePthreadCreate)(GuestThread **out, Attributes **attributes, GuestFn *entry, u64 argument, const char *name) {
    i32 problem = create(out, attributes, entry, argument, name);
    return problem ? SCE_ERROR(problem) : 0;
}
i32 IMPORT(pthread_create)(GuestThread **out, Attributes **attributes, GuestFn *entry, u64 argument) {
    return create(out, attributes, entry, argument, "posix");
}
i32 IMPORT(pthread_create_name_np)(GuestThread **out, Attributes **attributes, GuestFn *entry, u64 argument, const char *name) {
    return create(out, attributes, entry, argument, name ? name : "posix");
}
i32 IMPORT(scePthreadDetach)(GuestThread *thread) { return thread ? (thread->detached = 1, 0) : SCE_ERROR(GUEST_ESRCH); }
i32 IMPORT(scePthreadRename)(GuestThread *thread, const char *name) {
    if (thread && name) strlcpy(thread->name, name, sizeof thread->name);
    return 0;
}
i32 IMPORT(scePthreadSetschedparam)(GuestThread *thread, i32 policy, const i32 *param) {
    if (thread && param) thread->priority = (u32)*param;
    return 0;
}
i32 IMPORT(scePthreadGetschedparam)(GuestThread *thread, i32 *policy, i32 *param) {
    if (policy) *policy = 0;
    if (param) *param = thread ? (i32)thread->priority : DEFAULT_PRIORITY;
    return 0;
}
i32 IMPORT(pthread_setschedparam)(GuestThread *thread, i32 policy, const i32 *param) {
    if (thread && param) thread->priority = (u32)*param;
    return 0;
}

static void join(GuestThread *thread, u64 *result) {
    while (!__atomic_load_n(&thread->finished, __ATOMIC_ACQUIRE)) host_wait(&thread->finished, 0, HOST_FOREVER);
    if (result) *result = thread->result;
}
i32 IMPORT(scePthreadJoin)(GuestThread *thread, u64 *result) { return join(thread, result), 0; }
i32 IMPORT(pthread_join)(GuestThread *thread, u64 *result) { return join(thread, result), 0; }
_Noreturn void IMPORT(scePthreadExit)(u64 result) { finish(thread_current(), result); }
GuestThread *IMPORT(scePthreadSelf)(void) { return thread_current(); }
GuestThread *IMPORT(pthread_self)(void) { return thread_current(); }
i32 IMPORT(scePthreadEqual)(GuestThread *a, GuestThread *b) { return a == b; }
void IMPORT(scePthreadYield)(void) { host_yield(); }
i32 IMPORT(scePthreadSetaffinity)(GuestThread *thread, u64 mask) { return thread->affinity = mask, 0; }
i32 IMPORT(scePthreadGetaffinity)(GuestThread *thread, u64 *mask) { return *mask = thread->affinity, 0; }
i32 IMPORT(scePthreadSetprio)(GuestThread *thread, i32 priority) { return thread->priority = (u32)priority, 0; }
i32 IMPORT(scePthreadGetprio)(GuestThread *thread, i32 *priority) { return *priority = (i32)thread->priority, 0; }

static u64 depth_of(const GuestThread *thread) { return thread->own->low ? stack_depth(thread->own) : thread->own->depth; }

void stacks_print(void) {
    static u64 before;
    const GuestThread *deepest = NULL;
    u64 depth = 0;
    lock_take(&threads_lock);
    for (const GuestThread *thread = threads; thread; thread = thread->next) {
        u64 now = depth_of(thread);
        if (deepest && now * deepest->own->size <= depth * thread->own->size) continue;
        deepest = thread;
        depth = now;
    }
    lock_give(&threads_lock);
    Stack fibers = fibers_deepest();
    if (!deepest || depth + fibers.depth == before) return;
    before = depth + fibers.depth;
    say("stacks: the fullest thread is %s with %llu of %llu KB, the deepest fiber took %llu of %llu KB", deepest->name, depth >> 10, deepest->own->size >> 10, fibers.depth >> 10, fibers.size >> 10);
}

void threads_print(void) {
    for (GuestThread *thread = threads; thread; thread = thread->next)
        say("  %3u %-31s priority %u cores %#llx%s", thread->id, thread->name, thread->priority, thread->affinity, thread->finished ? " finished" : "");
}

i32 IMPORT(scePthreadMutexattrInit)(MutexKind **kind) {
    *kind = calloc(1, sizeof **kind);
    (*kind)->kind = KIND_ERRORCHECK;
    return 0;
}
i32 IMPORT(pthread_mutexattr_init)(MutexKind **kind) { return IMPORT(scePthreadMutexattrInit)(kind); }
i32 IMPORT(scePthreadMutexattrSettype)(MutexKind **kind, i32 value) { return (*kind)->kind = (u32)value, 0; }
i32 IMPORT(pthread_mutexattr_settype)(MutexKind **kind, i32 value) { return (*kind)->kind = (u32)value, 0; }
i32 IMPORT(scePthreadMutexattrSetprotocol)(MutexKind **kind, i32 value) { return 0; }
i32 IMPORT(scePthreadMutexattrDestroy)(MutexKind **kind) {
    free(*kind);
    *kind = NULL;
    return 0;
}
i32 IMPORT(pthread_mutexattr_destroy)(MutexKind **kind) { return IMPORT(scePthreadMutexattrDestroy)(kind); }

static Mutex *mutex_new(u32 kind) {
    Mutex *mutex = calloc(1, sizeof *mutex);
    mutex->kind = kind;
    return mutex;
}

static u32 slot_lock;

static inline void *slot_load(void *slot) {
    if (__builtin_expect(((uintptr_t)slot & 7) == 0, 1)) return __atomic_load_n((void **)slot, __ATOMIC_ACQUIRE);
    lock_take(&slot_lock);
    void *v;
    memcpy(&v, slot, sizeof v);
    lock_give(&slot_lock);
    return v;
}
static inline void slot_store(void *slot, void *v) {
    if (__builtin_expect(((uintptr_t)slot & 7) == 0, 1)) {
        __atomic_store_n((void **)slot, v, __ATOMIC_RELEASE);
        return;
    }
    lock_take(&slot_lock);
    memcpy(slot, &v, sizeof v);
    lock_give(&slot_lock);
}
static inline bool slot_cas(void *slot, void **expected, void *desired) {
    if (__builtin_expect(((uintptr_t)slot & 7) == 0, 1))
        return __atomic_compare_exchange_n((void **)slot, expected, desired, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    lock_take(&slot_lock);
    void *cur;
    memcpy(&cur, slot, sizeof cur);
    bool ok = cur == *expected;
    if (ok) memcpy(slot, &desired, sizeof desired);
    else *expected = cur;
    lock_give(&slot_lock);
    return ok;
}

static inline Mutex *mutex_of(Mutex **slot) {
    void *raw = slot_load(slot);
    if (__builtin_expect((u64)raw > 1, 1)) return (Mutex *)raw;
    Mutex *made = mutex_new(raw ? KIND_ADAPTIVE : KIND_ERRORCHECK);
    if (slot_cas(slot, &raw, made)) return made;
    free(made);
    return (Mutex *)raw;
}

i32 IMPORT(scePthreadMutexInit)(Mutex **slot, MutexKind **kind, const char *name) {
    slot_store(slot, mutex_new(kind && *kind ? (*kind)->kind : KIND_ERRORCHECK));
    return 0;
}
i32 IMPORT(pthread_mutex_init)(Mutex **slot, MutexKind **kind) { return IMPORT(scePthreadMutexInit)(slot, kind, NULL); }
i32 IMPORT(scePthreadMutexDestroy)(Mutex **slot) {
    void *old = slot_load(slot);
    if ((u64)old > 1) free(old);
    slot_store(slot, (void *)2);
    return 0;
}
i32 IMPORT(pthread_mutex_destroy)(Mutex **slot) { return IMPORT(scePthreadMutexDestroy)(slot); }

static bool take_for(u32 *word, u64 ns) {
    u32 seen = 0;
    if (__atomic_compare_exchange_n(word, &seen, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return true;
    u64 end = host_now() + ns;
    while (__atomic_exchange_n(word, 2, __ATOMIC_ACQUIRE)) {
        u64 now = host_now();
        if (now >= end) return false;
        host_wait(word, 2, end - now);
    }
    return true;
}

static bool taken_while_looking(u32 *word, u64 ns) {
    if (!ns) return false;
    for (u64 end = host_now() + ns; host_now() < end;) {
        u32 seen = 0;
        if (!__atomic_load_n(word, __ATOMIC_RELAXED) && __atomic_compare_exchange_n(word, &seen, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return true;
        __asm__ volatile("yield");
    }
    return false;
}

static void lock_take_looking(u32 *word) {
    u32 seen = 0;
    if (__atomic_compare_exchange_n(word, &seen, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
    if (!taken_while_looking(word, option(SET_LOCK_LOOKS_NS))) lock_take(word);
}

static i32 mutex_lock(Mutex **slot, u64 ns, bool try) {
    Mutex *mutex = mutex_of(slot);
    u32 self = thread_current()->id;
    if (mutex->owner == self) {
        if (mutex->kind == KIND_RECURSIVE) return ++mutex->depth, 0;
        if (try) return GUEST_EBUSY;
        if (mutex->kind == KIND_ERRORCHECK) return GUEST_EDEADLK;
    }
    if (try) {
        u32 seen = 0;
        if (!__atomic_compare_exchange_n(&mutex->word, &seen, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return GUEST_EBUSY;
    } else if (ns == HOST_FOREVER && mutex->kind == KIND_ADAPTIVE) {
        lock_take_looking(&mutex->word);
    } else if (ns == HOST_FOREVER) {
        lock_take(&mutex->word);
    } else if (!take_for(&mutex->word, ns)) {
        return GUEST_ETIMEDOUT;
    }
    __atomic_store_n(&mutex->owner, self, __ATOMIC_RELAXED);
    return 0;
}

static i32 mutex_unlock(Mutex **slot) {
    Mutex *mutex = mutex_of(slot);
    if (mutex->owner != thread_current()->id) return GUEST_EPERM;
    if (mutex->depth) return --mutex->depth, 0;
    __atomic_store_n(&mutex->owner, 0, __ATOMIC_RELAXED);
    lock_give(&mutex->word);
    return 0;
}

static i32 sce(i32 problem) { return problem ? SCE_ERROR((u32)problem) : 0; }

i32 IMPORT(scePthreadMutexLock)(Mutex **slot) { return sce(mutex_lock(slot, HOST_FOREVER, false)); }
i32 IMPORT(scePthreadMutexTrylock)(Mutex **slot) { return sce(mutex_lock(slot, 0, true)); }
i32 IMPORT(scePthreadMutexTimedlock)(Mutex **slot, u32 us) { return sce(mutex_lock(slot, us * 1000ull, false)); }
i32 IMPORT(scePthreadMutexUnlock)(Mutex **slot) { return sce(mutex_unlock(slot)); }
i32 IMPORT(pthread_mutex_lock)(Mutex **slot) { return mutex_lock(slot, HOST_FOREVER, false); }
i32 IMPORT(pthread_mutex_trylock)(Mutex **slot) { return mutex_lock(slot, 0, true); }
i32 IMPORT(pthread_mutex_unlock)(Mutex **slot) { return mutex_unlock(slot); }

i32 IMPORT(scePthreadCondattrInit)(u64 *attributes) { return *attributes = 0x10, 0; }
i32 IMPORT(scePthreadCondattrDestroy)(u64 *attributes) { return *attributes = 0, 0; }
i32 IMPORT(pthread_condattr_init)(u64 *attributes) { return *attributes = 0x10, 0; }
i32 IMPORT(pthread_condattr_destroy)(u64 *attributes) { return *attributes = 0, 0; }

static inline Condition *condition_of(Condition **slot) {
    void *raw = slot_load(slot);
    if (raw) return (Condition *)raw;
    Condition *made = calloc(1, sizeof *made);
    if (slot_cas(slot, &raw, made)) return made;
    free(made);
    return (Condition *)raw;
}

i32 IMPORT(scePthreadCondInit)(Condition **slot, u64 *attributes, const char *name) { return slot_store(slot, calloc(1, sizeof **slot)), 0; }
i32 IMPORT(pthread_cond_init)(Condition **slot, u64 *attributes) { return slot_store(slot, calloc(1, sizeof **slot)), 0; }
i32 IMPORT(scePthreadCondDestroy)(Condition **slot) {
    free(slot_load(slot));
    slot_store(slot, NULL);
    return 0;
}
i32 IMPORT(pthread_cond_destroy)(Condition **slot) { return IMPORT(scePthreadCondDestroy)(slot); }

static i32 condition_wait(Condition **slot, Mutex **mutex, u64 ns) {
    Condition *condition = condition_of(slot);
    __atomic_add_fetch(&condition->waiters, 1, __ATOMIC_SEQ_CST);
    u32 sequence = __atomic_load_n(&condition->sequence, __ATOMIC_SEQ_CST);
    i32 problem = mutex_unlock(mutex);
    bool woken = true;
    if (!problem) woken = host_wait(&condition->sequence, sequence, ns);
    __atomic_sub_fetch(&condition->waiters, 1, __ATOMIC_SEQ_CST);
    if (problem) return problem;
    mutex_lock(mutex, HOST_FOREVER, false);
    return woken || __atomic_load_n(&condition->sequence, __ATOMIC_SEQ_CST) != sequence ? 0 : GUEST_ETIMEDOUT;
}

static i32 condition_signal(Condition **slot, bool all) {
    Condition *condition = condition_of(slot);
    __atomic_add_fetch(&condition->sequence, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&condition->waiters, __ATOMIC_SEQ_CST)) host_wake(&condition->sequence, all);
    return 0;
}

i32 IMPORT(scePthreadCondWait)(Condition **slot, Mutex **mutex) { return sce(condition_wait(slot, mutex, HOST_FOREVER)); }
i32 IMPORT(pthread_cond_wait)(Condition **slot, Mutex **mutex) { return condition_wait(slot, mutex, HOST_FOREVER); }
i32 IMPORT(scePthreadCondTimedwait)(Condition **slot, Mutex **mutex, u32 us) { return sce(condition_wait(slot, mutex, us * 1000ull)); }
i32 IMPORT(scePthreadCondSignal)(Condition **slot) { return condition_signal(slot, false); }
i32 IMPORT(pthread_cond_signal)(Condition **slot) { return condition_signal(slot, false); }
i32 IMPORT(scePthreadCondBroadcast)(Condition **slot) { return condition_signal(slot, true); }
i32 IMPORT(pthread_cond_broadcast)(Condition **slot) { return condition_signal(slot, true); }

static inline ReadWrite *read_write_of(ReadWrite **slot) {
    void *raw = slot_load(slot);
    if (raw) return (ReadWrite *)raw;
    ReadWrite *made = calloc(1, sizeof *made);
    if (slot_cas(slot, &raw, made)) return made;
    free(made);
    return (ReadWrite *)raw;
}

enum { WRITER = 1u << 31 };

static bool read_try(ReadWrite *lock) {
    u32 seen = __atomic_load_n(&lock->state, __ATOMIC_RELAXED);
    while (!(seen & WRITER))
        if (__atomic_compare_exchange_n(&lock->state, &seen, seen + 1, true, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return true;
    return false;
}
static bool write_try(ReadWrite *lock) {
    u32 seen = 0;
    if (!__atomic_compare_exchange_n(&lock->state, &seen, WRITER, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return false;
    lock->writer = thread_current()->id;
    return true;
}
static void read_write_wait(ReadWrite *lock, bool (*try)(ReadWrite *)) {
    while (!try(lock)) {
        __atomic_add_fetch(&lock->waiters, 1, __ATOMIC_SEQ_CST);
        u32 seen = __atomic_load_n(&lock->state, __ATOMIC_SEQ_CST);
        bool blocked = try == read_try ? (seen & WRITER) != 0 : seen != 0;
        if (blocked) host_wait(&lock->state, seen, HOST_FOREVER);
        __atomic_sub_fetch(&lock->waiters, 1, __ATOMIC_SEQ_CST);
    }
}

i32 IMPORT(scePthreadRwlockInit)(ReadWrite **slot, u64 *attributes, const char *name) { return slot_store(slot, calloc(1, sizeof **slot)), 0; }
i32 IMPORT(scePthreadRwlockDestroy)(ReadWrite **slot) {
    free(slot_load(slot));
    slot_store(slot, NULL);
    return 0;
}
i32 IMPORT(scePthreadRwlockRdlock)(ReadWrite **slot) { return read_write_wait(read_write_of(slot), read_try), 0; }
i32 IMPORT(scePthreadRwlockWrlock)(ReadWrite **slot) { return read_write_wait(read_write_of(slot), write_try), 0; }
i32 IMPORT(scePthreadRwlockTryrdlock)(ReadWrite **slot) { return read_try(read_write_of(slot)) ? 0 : SCE_ERROR(GUEST_EBUSY); }
i32 IMPORT(scePthreadRwlockTrywrlock)(ReadWrite **slot) { return write_try(read_write_of(slot)) ? 0 : SCE_ERROR(GUEST_EBUSY); }
i32 IMPORT(scePthreadRwlockUnlock)(ReadWrite **slot) {
    ReadWrite *lock = read_write_of(slot);
    u32 left = 0;
    if (__atomic_load_n(&lock->state, __ATOMIC_RELAXED) & WRITER) {
        lock->writer = 0;
        __atomic_store_n(&lock->state, 0, __ATOMIC_SEQ_CST);
    } else {
        left = __atomic_sub_fetch(&lock->state, 1, __ATOMIC_SEQ_CST);
    }
    if (!left && __atomic_load_n(&lock->waiters, __ATOMIC_SEQ_CST)) host_wake(&lock->state, true);
    return 0;
}

i32 IMPORT(sceKernelCreateSema)(Semaphore **out, const char *name, u32 attributes, i32 count, i32 limit, void *options) {
    Semaphore *semaphore = calloc(1, sizeof *semaphore);
    semaphore->count = (u32)count;
    semaphore->limit = limit;
    strlcpy(semaphore->name, name ? name : "", sizeof semaphore->name);
    *out = semaphore;
    return 0;
}
i32 IMPORT(sceKernelDeleteSema)(Semaphore *semaphore) { return free(semaphore), 0; }

static bool semaphore_take(Semaphore *semaphore, u32 need) {
    u32 seen = __atomic_load_n(&semaphore->count, __ATOMIC_SEQ_CST);
    while (seen >= need)
        if (__atomic_compare_exchange_n(&semaphore->count, &seen, seen - need, true, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return true;
    return false;
}

i32 IMPORT(sceKernelPollSema)(Semaphore *semaphore, i32 need) { return semaphore_take(semaphore, (u32)need) ? 0 : SCE_ERROR(GUEST_EBUSY); }
i32 IMPORT(sceKernelWaitSema)(Semaphore *semaphore, i32 need, u32 *us) {
    u64 start = host_now(), limit = us ? *us * 1000ull : HOST_FOREVER;
    while (!semaphore_take(semaphore, (u32)need)) {
        u64 spent = host_now() - start;
        if (us && spent >= limit) {
            *us = 0;
            return SCE_ERROR(GUEST_ETIMEDOUT);
        }
        __atomic_add_fetch(&semaphore->waiters, 1, __ATOMIC_SEQ_CST);
        u32 seen = __atomic_load_n(&semaphore->count, __ATOMIC_SEQ_CST);
        if (seen < (u32)need) host_wait(&semaphore->count, seen, us ? limit - spent : HOST_FOREVER);
        __atomic_sub_fetch(&semaphore->waiters, 1, __ATOMIC_SEQ_CST);
    }
    if (us) {
        u64 spent = host_now() - start;
        *us = spent >= limit ? 0 : (u32)((limit - spent) / 1000);
    }
    return 0;
}
i32 IMPORT(sceKernelSignalSema)(Semaphore *semaphore, i32 count) {
    u32 seen = __atomic_load_n(&semaphore->count, __ATOMIC_SEQ_CST);
    do {
        if (seen + (u32)count > (u32)semaphore->limit) return SCE_ERROR(GUEST_EINVAL);
    } while (!__atomic_compare_exchange_n(&semaphore->count, &seen, seen + (u32)count, true, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
    if (__atomic_load_n(&semaphore->waiters, __ATOMIC_SEQ_CST)) host_wake(&semaphore->count, true);
    return 0;
}

/* POSIX semaphores + pthread TLS keys */
i32 IMPORT(sem_init)(Semaphore **slot, i32 shared, u32 value) {
    (void)shared;
    Semaphore *s = calloc(1, sizeof *s);
    s->count = value;
    s->limit = 0x7FFFFFFF;
    slot_store(slot, s);
    return 0;
}
i32 IMPORT(sem_destroy)(Semaphore **slot) {
    void *s = slot ? slot_load(slot) : NULL;
    if (s) free(s), slot_store(slot, NULL);
    return 0;
}
i32 IMPORT(sem_wait)(Semaphore **slot) {
    return IMPORT(sceKernelWaitSema)((Semaphore *)slot_load(slot), 1, NULL) == 0 ? 0 : (*guest_error() = GUEST_EINVAL, -1);
}
i32 IMPORT(sem_trywait)(Semaphore **slot) {
    if (semaphore_take((Semaphore *)slot_load(slot), 1)) return 0;
    *guest_error() = GUEST_EAGAIN;
    return -1;
}
i32 IMPORT(sem_timedwait)(Semaphore **slot, const i64 *abs_ts) {
    u64 now_ns = host_now();
    (void)now_ns;
    u32 us = 10000;
    if (abs_ts) {
        struct timespec cur;
        clock_gettime(CLOCK_REALTIME, &cur);
        i64 diff_ns = (abs_ts[0] - (i64)cur.tv_sec) * 1000000000ll + (abs_ts[1] - (i64)cur.tv_nsec);
        us = diff_ns > 0 ? (u32)((u64)diff_ns / 1000ull) : 0;
    }
    if (IMPORT(sceKernelWaitSema)((Semaphore *)slot_load(slot), 1, &us) == 0) return 0;
    *guest_error() = GUEST_ETIMEDOUT;
    return -1;
}
i32 IMPORT(sem_post)(Semaphore **slot) {
    return IMPORT(sceKernelSignalSema)((Semaphore *)slot_load(slot), 1) == 0 ? 0 : (*guest_error() = GUEST_EINVAL, -1);
}

enum { PTHREAD_KEYS = 256 };
static u32 keys_used[PTHREAD_KEYS];
static u32 keys_lock;

i32 IMPORT(pthread_key_create)(u32 *key, GuestFn *dtor) {
    (void)dtor;
    lock_take(&keys_lock);
    i32 found = -1;
    for (u32 k = 1; k < PTHREAD_KEYS; ++k) {
        if (!keys_used[k]) {
            keys_used[k] = 1;
            found = (i32)k;
            break;
        }
    }
    lock_give(&keys_lock);
    if (found < 0) return GUEST_EAGAIN;
    *key = (u32)found;
    return 0;
}
i32 IMPORT(pthread_key_delete)(u32 key) {
    if (key < PTHREAD_KEYS) {
        lock_take(&keys_lock);
        keys_used[key] = 0;
        lock_give(&keys_lock);
    }
    return 0;
}
i32 IMPORT(scePthreadKeyCreate)(u32 *key, GuestFn *dtor) { return sce(IMPORT(pthread_key_create)(key, dtor)); }
u64 IMPORT(scePthreadGetspecific)(u32 key) {
    GuestThread *t = thread_current();
    return (t && key < PTHREAD_KEYS) ? t->pthread_keys[key] : 0;
}
i32 IMPORT(scePthreadSetspecific)(u32 key, u64 value) {
    GuestThread *t = thread_current();
    if (!t || key >= PTHREAD_KEYS) return SCE_ERROR(GUEST_EINVAL);
    t->pthread_keys[key] = value;
    return 0;
}
