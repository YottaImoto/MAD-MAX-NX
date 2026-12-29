#include "runtime.h"

#include <float.h>
#include <math.h>
#include <setjmp.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

char IMPORT(_Stdout)[512] __attribute__((aligned(16)));
char IMPORT(_Stderr)[512] __attribute__((aligned(16)));
u64 IMPORT(Need_sceLibc)[2];
u64 IMPORT(__stack_chk_guard)[2] = {0x5AFE57AC4B1D0000ull};

typedef struct {
    i32 digits, mantissa_digits, largest_ten, largest_two, smallest_ten, smallest_two;
    _Alignas(16) float epsilon;
    _Alignas(16) float largest;
    _Alignas(16) float smallest;
} FloatLimits;

_Static_assert(offsetof(FloatLimits, epsilon) == 0x20, "limits of a float as the library of the PS4 lays them out");

const FloatLimits IMPORT(_Flt) = {FLT_DIG, FLT_MANT_DIG, FLT_MAX_10_EXP, FLT_MAX_EXP, FLT_MIN_10_EXP, FLT_MIN_EXP, FLT_EPSILON, FLT_MAX, FLT_MIN};

void *IMPORT(malloc)(u64 size) { return malloc(size ? size : 1); }
void IMPORT(free)(void *at) { free(at); }
void *IMPORT(memalign)(u64 align, u64 size) {
    align = align < 16 ? 16 : align;
    return aligned_alloc(align, size ? (size + align - 1) & ~(align - 1) : align);
}
void *IMPORT(memcpy)(void *a, const void *b, u64 n) { return memcpy(a, b, n); }
void *IMPORT(memmove)(void *a, const void *b, u64 n) { return memmove(a, b, n); }
void *IMPORT(memset)(void *a, i32 b, u64 n) { return memset(a, b, n); }
i32 IMPORT(memcmp)(const void *a, const void *b, u64 n) { return memcmp(a, b, n); }
void *IMPORT(memchr)(const void *a, i32 b, u64 n) { return memchr(a, b, n); }

typedef struct {
    GuestFn *compare;
    Thread *context;
    u64 rsp;
} Order;

static int compared(const Order *order, const void *a, const void *b) {
    return (int)guest_call_at(order->rsp, order->context, order->compare, (u64)a, (u64)b, 0, 0).rax;
}
#if HOST_MAC
static int ordered(void *data, const void *a, const void *b) { return compared(data, a, b); }
#else
static int ordered(const void *a, const void *b, void *data) { return compared(data, a, b); }
#endif
void IMPORT(qsort)(void *base, u64 count, u64 size, GuestFn *compare, u64 e, u64 f, u64 rsp, Thread *c) {
    Order order = {compare, c, rsp};
#if HOST_MAC
    qsort_r(base, count, size, &order, ordered);
#else
    qsort_r(base, count, size, ordered, &order);
#endif
}
void *IMPORT(bsearch)(const void *key, const u8 *base, u64 count, u64 size, GuestFn *compare, u64 f, u64 rsp, Thread *c) {
    for (u64 low = 0, high = count; low < high;) {
        u64 middle = (low + high) / 2;
        i32 side = (i32)guest_call_at(rsp, c, compare, (u64)key, (u64)(base + middle * size), 0, 0).rax;
        if (!side) return (void *)(base + middle * size);
        if (side < 0) high = middle;
        else low = middle + 1;
    }
    return NULL;
}
i32 IMPORT(rand)(void) { return rand() & 0x7FFFFFFF; }

float IMPORT(acosf)(float a) { return acosf(a); }
float IMPORT(asinf)(float a) { return asinf(a); }
float IMPORT(atanf)(float a) { return atanf(a); }
float IMPORT(atan2f)(float a, float b) { return atan2f(a, b); }
double IMPORT(atan2)(double a, double b) { return atan2(a, b); }
float IMPORT(tanf)(float a) { return tanf(a); }
float IMPORT(expf)(float a) { return expf(a); }
float IMPORT(exp2f)(float a) { return exp2f(a); }
float IMPORT(powf)(float a, float b) { return powf(a, b); }
double IMPORT(pow)(double a, double b) { return pow(a, b); }
double IMPORT(fmod)(double a, double b) { return fmod(a, b); }
float IMPORT(fmodf)(float a, float b) { return fmodf(a, b); }
float IMPORT(modff)(float a, float *whole) { return modff(a, whole); }
i64 IMPORT(lroundf)(float a) { return lroundf(a); }
i32 IMPORT(__isinff)(float a) { return isinf(a) != 0; }
float IMPORT(_FSin)(float a, u32 quarter) {
    float value = quarter & 1 ? cosf(a) : sinf(a);
    return quarter & 2 ? -value : value;
}
double IMPORT(_Sin)(double a, u32 quarter) {
    double value = quarter & 1 ? cos(a) : sin(a);
    return quarter & 2 ? -value : value;
}
float IMPORT(_FSinh)(float a, float scale) { return scale * sinhf(a); }
float IMPORT(_FLog)(float a, i32 decimal) { return decimal > 0 ? log10f(a) : decimal < 0 ? log2f(a) : logf(a); }

static u32 once_lock, once_sequence;
i32 IMPORT(__cxa_guard_acquire)(u8 *guard) {
    if (__atomic_load_n(guard, __ATOMIC_ACQUIRE)) return 0;
    for (;;) {
        u32 seen = __atomic_load_n(&once_sequence, __ATOMIC_SEQ_CST);
        lock_take(&once_lock);
        bool done = guard[0], busy = guard[1];
        if (!done && !busy) guard[1] = 1;
        lock_give(&once_lock);
        if (done) return 0;
        if (!busy) return 1;
        host_wait(&once_sequence, seen, HOST_FOREVER);
    }
}
void IMPORT(__cxa_guard_release)(u8 *guard) {
    lock_take(&once_lock);
    guard[1] = 0;
    __atomic_store_n(guard, 1, __ATOMIC_RELEASE);
    lock_give(&once_lock);
    __atomic_add_fetch(&once_sequence, 1, __ATOMIC_SEQ_CST);
    host_wake(&once_sequence, true);
}
i32 IMPORT(__cxa_atexit)(u64 function, u64 argument, u64 module) { return 0; }
i32 IMPORT(atexit)(u64 function) { return 0; }
void IMPORT(_init_env)(void) {}
void IMPORT(catchReturnFromMain)(i32 code) { say("main returned %d", code); }
_Noreturn void IMPORT(exit)(i32 code) { stop("the game exited with code %d", code); }
_Noreturn void IMPORT(__stack_chk_fail)(void) { stop("the game's stack is damaged"); }
_Noreturn void IMPORT(__cxa_pure_virtual)(void) { stop("pure virtual call"); }
u64 IMPORT(_ZSt15set_new_handlerPFvvE)(u64 handler) { return 0; }
_Noreturn void IMPORT(_ZSt11_Xbad_allocv)(void) { stop("bad_alloc"); }
_Noreturn void IMPORT(_ZSt14_Xlength_errorPKc)(const char *what) { stop("length_error %s", what); }
_Noreturn void IMPORT(_ZSt14_Xout_of_rangePKc)(const char *what) { stop("out_of_range %s", what); }
const char *IMPORT(_ZSt13_Syserror_mapi)(i32 code) { return "system error"; }

FILE *IMPORT(fopen)(const char *path, const char *mode) {
    char real[1024];
    if (!guest_path(path, real, sizeof real)) return NULL;
    if (option(SET_TRACE_FILES)) say("fopen %s", path);
    return fopen(real, mode);
}
i32 IMPORT(fclose)(FILE *file) { return fclose(file); }
u64 IMPORT(fread)(void *out, u64 size, u64 count, FILE *file) { return host_memory_ready(out, size * count), fread(out, size, count, file); }
u64 IMPORT(fwrite)(const void *in, u64 size, u64 count, FILE *file) {
    if ((char *)file != IMPORT(_Stdout) && (char *)file != IMPORT(_Stderr)) return fwrite(in, size, count, file);
    host_log(in, size * count);
    return count;
}
i32 IMPORT(fputs)(const char *text, FILE *file) { return (i32)IMPORT(fwrite)(text, 1, strlen(text), file); }
i32 IMPORT(fflush)(FILE *file) { return (char *)file == IMPORT(_Stdout) || (char *)file == IMPORT(_Stderr) ? 0 : fflush(file); }
i32 IMPORT(fseek)(FILE *file, i64 at, i32 from) { return fseek(file, at, from); }
i64 IMPORT(ftell)(FILE *file) { return ftell(file); }
i32 IMPORT(remove)(const char *path) {
    char real[1024];
    return guest_path(path, real, sizeof real) ? remove(real) : -1;
}

/* Additional C / C++ / Sony mspace imports for Mad Max */
void *IMPORT(realloc)(void *at, u64 size) { return realloc(at, size ? size : 1); }
char *IMPORT(strdup)(const char *s) { return s ? strdup(s) : NULL; }
void IMPORT(srand)(u32 seed) { srand(seed); }
_Noreturn void IMPORT(abort)(void) { stop("guest called abort()"); }
_Noreturn void IMPORT(_Exit)(i32 code) { stop("guest called _Exit(%d)", code); }
_Noreturn void IMPORT(_ZSt19_Xbad_function_callv)(void) { stop("bad_function_call"); }

void *IMPORT(_Znwm)(u64 size) { return malloc(size ? size : 1); }
void *IMPORT(_Znam)(u64 size) { return malloc(size ? size : 1); }
void IMPORT(_ZdlPv)(void *p) { free(p); }
void IMPORT(_ZdaPv)(void *p) { free(p); }

/* Segregated free-list coalescing allocator backed by guest Direct Memory [base, base + cap) */
enum { MSPACE_BINS = 32, MSPACE_HDR = 16, MSPACE_MIN = 32 };

typedef struct MBlk {
    u64 size;      /* bit 0 = IN_USE, upper bits = total block size (multiple of 16) */
    u64 prev_size; /* total size of previous physical block (0 for first block) */
} MBlk;

typedef struct MFreeNode {
    struct MBlk *prev_free;
    struct MBlk *next_free;
} MFreeNode;

typedef struct {
    u8 *base;
    u64 cap;
    u64 brk;
    u64 used;
    u64 peak;
    u32 lock;
    u32 non_empty;
    MBlk *bins[MSPACE_BINS];
    char name[32];
} SimpleMspace;

static inline MFreeNode *mblk_node(MBlk *b) { return (MFreeNode *)((u8 *)b + MSPACE_HDR); }
static inline u64 mblk_size(const MBlk *b) { return b->size & ~15ull; }
static inline bool mblk_used(const MBlk *b) { return (b->size & 1ull) != 0; }
static inline MBlk *mblk_next(MBlk *b) { return (MBlk *)((u8 *)b + mblk_size(b)); }

static inline u32 mspace_bin(u64 sz) {
    if (sz <= 32) return 0;
    u32 b = (u32)(63 - __builtin_clzll(sz)) - 4;
    return b < MSPACE_BINS ? b : MSPACE_BINS - 1;
}

static void mspace_link(SimpleMspace *ms, MBlk *b) {
    u32 bin = mspace_bin(mblk_size(b));
    MFreeNode *n = mblk_node(b);
    MBlk *head = ms->bins[bin];
    n->prev_free = NULL;
    n->next_free = head;
    if (head) mblk_node(head)->prev_free = b;
    ms->bins[bin] = b;
    ms->non_empty |= 1u << bin;
}

static void mspace_unlink(SimpleMspace *ms, MBlk *b) {
    u32 bin = mspace_bin(mblk_size(b));
    MFreeNode *n = mblk_node(b);
    if (n->prev_free) mblk_node(n->prev_free)->next_free = n->next_free;
    else ms->bins[bin] = n->next_free;
    if (n->next_free) mblk_node(n->next_free)->prev_free = n->prev_free;
    if (!ms->bins[bin]) ms->non_empty &= ~(1u << bin);
}

static void *mspace_alloc_aligned(SimpleMspace *ms, u64 align, u64 size) {
    if (!ms || !ms->base) return IMPORT(memalign)(align, size);
    if (align < 16) align = 16;
    if (align & (align - 1)) {
        u64 p = 16;
        while (p < align && p < (1ull << 30)) p <<= 1;
        align = p;
    }
    u64 req = ((size ? size : 1) + 15ull) & ~15ull;
    u64 need = req + MSPACE_HDR;
    if (need < MSPACE_MIN) need = MSPACE_MIN;

    lock_take(&ms->lock);
    MBlk *chosen = NULL;
    u64 chosen_pay = 0;

    u32 start_bin = mspace_bin(need);
    u32 mask = ms->non_empty & (~0u << start_bin);
    while (mask && !chosen) {
        u32 bin = (u32)__builtin_ctz(mask);
        mask &= mask - 1;
        for (MBlk *b = ms->bins[bin]; b; b = mblk_node(b)->next_free) {
            u64 bsz = mblk_size(b);
            if (bsz < need) continue;
            u64 baddr = (u64)b;
            u64 pay = (baddr + MSPACE_HDR + align - 1) & ~(align - 1);
            u64 pref = (pay - MSPACE_HDR) - baddr;
            if (pref && pref < MSPACE_MIN) {
                pay += align;
                pref = (pay - MSPACE_HDR) - baddr;
            }
            if (pref + need <= bsz) {
                chosen = b;
                chosen_pay = pay;
                break;
            }
        }
    }

    if (chosen) {
        mspace_unlink(ms, chosen);
        u64 bsz = mblk_size(chosen);
        u64 baddr = (u64)chosen;
        u64 pref = (chosen_pay - MSPACE_HDR) - baddr;
        MBlk *cur = chosen;
        if (pref) {
            cur = (MBlk *)(baddr + pref);
            cur->prev_size = pref;
            chosen->size = pref; /* free */
            mspace_link(ms, chosen);
            bsz -= pref;
        }
        u64 rem = bsz - need;
        if (rem >= MSPACE_MIN) {
            cur->size = need | 1ull;
            MBlk *tail = (MBlk *)((u8 *)cur + need);
            tail->size = rem; /* free */
            tail->prev_size = need;
            mblk_next(tail)->prev_size = rem;
            mspace_link(ms, tail);
        } else {
            cur->size = bsz | 1ull;
            mblk_next(cur)->prev_size = bsz;
        }
        ms->used += mblk_size(cur);
        if (ms->used > ms->peak) ms->peak = ms->used;
        lock_give(&ms->lock);
        return (void *)((u8 *)cur + MSPACE_HDR);
    }

    /* Extend bump pointer (always keeping 16-byte sentinel at ms->base + ms->brk) */
    u64 sent_off = ms->brk;
    MBlk *sent = (MBlk *)(ms->base + sent_off);
    u64 prev_sz = sent_off ? sent->prev_size : 0;
    u64 baddr = (u64)ms->base + sent_off;
    u64 pay = (baddr + MSPACE_HDR + align - 1) & ~(align - 1);
    u64 pref = (pay - MSPACE_HDR) - baddr;
    if (pref && pref < MSPACE_MIN) {
        pay += align;
        pref = (pay - MSPACE_HDR) - baddr;
    }
    u64 new_brk = sent_off + pref + need;
    if (new_brk + MSPACE_HDR > ms->cap) {
        lock_give(&ms->lock);
        say("mspace %s OOM: req %llu KB align %llu (used %llu / %llu MB, brk %llu MB)",
            ms->name, need >> 10, align, ms->used >> 20, ms->cap >> 20, ms->brk >> 20);
        return NULL;
    }
    MBlk *cur = (MBlk *)baddr;
    if (pref) {
        cur->size = pref; /* free */
        cur->prev_size = prev_sz;
        mspace_link(ms, cur);
        cur = (MBlk *)(baddr + pref);
        cur->prev_size = pref;
    } else {
        cur->prev_size = prev_sz;
    }
    cur->size = need | 1ull;
    MBlk *new_sent = (MBlk *)(ms->base + new_brk);
    new_sent->size = 1ull; /* IN_USE sentinel */
    new_sent->prev_size = need;
    ms->brk = new_brk;
    ms->used += need;
    if (ms->used > ms->peak) ms->peak = ms->used;
    lock_give(&ms->lock);
    return (void *)((u8 *)cur + MSPACE_HDR);
}

void *IMPORT(sceLibcMspaceCreate)(const char *name, void *base, u64 capacity, u32 flags) {
    (void)flags;
    SimpleMspace *ms = calloc(1, sizeof *ms);
    if (base) {
        u64 raw = (u64)base;
        u64 aligned = (raw + 15ull) & ~15ull;
        u64 diff = aligned - raw;
        ms->base = (u8 *)aligned;
        ms->cap = capacity > diff ? (capacity - diff) & ~15ull : 0;
        if (ms->cap >= MSPACE_HDR) {
            MBlk *sent = (MBlk *)ms->base;
            sent->size = 1ull;
            sent->prev_size = 0;
        }
    }
    strlcpy(ms->name, name ? name : "mspace", sizeof ms->name);
    say("mspace %s: %llu MB at %p", ms->name, ms->cap >> 20, (void *)ms->base);
    return ms;
}
void *IMPORT(sceLibcMspaceMalloc)(void *ms, u64 size) {
    return mspace_alloc_aligned((SimpleMspace *)ms, 16, size);
}
void *IMPORT(sceLibcMspaceMemalign)(void *ms, u64 align, u64 size) {
    return mspace_alloc_aligned((SimpleMspace *)ms, align, size);
}
i32 IMPORT(sceLibcMspaceFree)(void *msp, void *ptr) {
    if (!ptr) return 0;
    SimpleMspace *ms = (SimpleMspace *)msp;
    if (!ms || !ms->base) {
        free(ptr);
        return 0;
    }
    u64 p = (u64)ptr;
    u64 bstart = (u64)ms->base;
    if (p < bstart + MSPACE_HDR || p >= bstart + ms->brk) return 0;
    lock_take(&ms->lock);
    MBlk *b = (MBlk *)(p - MSPACE_HDR);
    if (!mblk_used(b)) {
        lock_give(&ms->lock);
        return 0;
    }
    u64 sz = mblk_size(b);
    b->size = sz; /* mark free */
    ms->used -= sz;

    MBlk *next = mblk_next(b);
    if (!mblk_used(next)) {
        mspace_unlink(ms, next);
        sz += mblk_size(next);
        b->size = sz;
    }
    if (b->prev_size) {
        MBlk *prev = (MBlk *)((u8 *)b - b->prev_size);
        if (!mblk_used(prev)) {
            mspace_unlink(ms, prev);
            sz += mblk_size(prev);
            prev->size = sz;
            b = prev;
        }
    }
    MBlk *after = mblk_next(b);
    if ((u8 *)after == ms->base + ms->brk) {
        /* Reclaim tail back to brk */
        u64 prev_sz = b->prev_size;
        ms->brk = (u64)((u8 *)b - ms->base);
        MBlk *sent = (MBlk *)(ms->base + ms->brk);
        sent->size = 1ull;
        sent->prev_size = prev_sz;
    } else {
        after->prev_size = sz;
        mspace_link(ms, b);
    }
    lock_give(&ms->lock);
    return 0;
}
i32 IMPORT(sceLibcMspaceMallocStatsFast)(void *ms, u64 *out) {
    SimpleMspace *m = (SimpleMspace *)ms;
    if (out) {
        out[0] = m ? m->cap : (64ull << 20);
        out[1] = out[0];
        out[2] = m ? m->used : 0;
        out[3] = m ? m->peak : 0;
    }
    return 0;
}

float IMPORT(sqrtf)(float a) { return sqrtf(a); }
float IMPORT(fabsf)(float a) { return fabsf(a); }
float IMPORT(floorf)(float a) { return floorf(a); }
double IMPORT(exp)(double a) { return exp(a); }
double IMPORT(fmax)(double a, double b) { return fmax(a, b); }
double IMPORT(fmin)(double a, double b) { return fmin(a, b); }
double IMPORT(ldexp)(double a, i32 e) { return ldexp(a, e); }
float IMPORT(ldexpf)(float a, i32 e) { return ldexpf(a, e); }
double IMPORT(_Log)(double a, i32 decimal) { return decimal > 0 ? log10(a) : decimal < 0 ? log2(a) : log(a); }
i16 IMPORT(_FDtest)(float *px) {
    float x = *px;
    if (isnan(x)) return 2;
    if (isinf(x)) return 1;
    return x == 0.0f ? 0 : -1;
}

u32 IMPORT(_Atomic_load_4)(const u32 *p, i32 order) { (void)order; return __atomic_load_n(p, __ATOMIC_SEQ_CST); }
u32 IMPORT(_Atomic_exchange_4)(u32 *p, u32 v, i32 order) { (void)order; return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
u32 IMPORT(_Atomic_fetch_add_4)(u32 *p, u32 v, i32 order) { (void)order; return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST); }
u32 IMPORT(_Atomic_fetch_sub_4)(u32 *p, u32 v, i32 order) { (void)order; return __atomic_fetch_sub(p, v, __ATOMIC_SEQ_CST); }

u64 IMPORT(strcspn)(const char *s, const char *rej) { return strcspn(s, rej); }
char *IMPORT(strpbrk)(const char *s, const char *acc) { return strpbrk(s, acc); }
i32 IMPORT(feof)(FILE *f) { return ((char *)f == IMPORT(_Stdout) || (char *)f == IMPORT(_Stderr)) ? 0 : feof(f); }
i32 IMPORT(ferror)(FILE *f) { return ((char *)f == IMPORT(_Stdout) || (char *)f == IMPORT(_Stderr)) ? 0 : ferror(f); }
i32 IMPORT(fputc)(i32 ch, FILE *f) {
    char c = (char)ch;
    if ((char *)f == IMPORT(_Stdout) || (char *)f == IMPORT(_Stderr)) return host_log(&c, 1), ch;
    return fputc(ch, f);
}
i32 IMPORT(vfprintf)(FILE *f, const char *format, u64 list) {
    char buf[2048];
    size_t n = text_format(buf, sizeof buf, format, list);
    IMPORT(fwrite)(buf, 1, n, f);
    return (i32)n;
}

/* PS4 wchar_t is 16-bit (u16), whereas AArch64 wchar_t is 32-bit! Implement u16 helpers explicitly. */
u64 IMPORT(wcslen)(const u16 *s) {
    u64 n = 0;
    while (s[n]) ++n;
    return n;
}
i32 IMPORT(wcscmp)(const u16 *a, const u16 *b) {
    while (*a && *a == *b) ++a, ++b;
    return (i32)*a - (i32)*b;
}
u16 *IMPORT(wcsncpy)(u16 *dst, const u16 *src, u64 n) {
    u64 i = 0;
    for (; i < n && src[i]; ++i) dst[i] = src[i];
    for (; i < n; ++i) dst[i] = 0;
    return dst;
}
u16 *IMPORT(wmemcpy)(u16 *dst, const u16 *src, u64 n) { return memcpy(dst, src, n * 2); }
u16 *IMPORT(wmemmove)(u16 *dst, const u16 *src, u64 n) { return memmove(dst, src, n * 2); }
u64 IMPORT(wcstombs)(char *dst, const u16 *src, u64 n) {
    u64 i = 0;
    while (src[i] && (!dst || i < n)) {
        if (dst) dst[i] = src[i] < 128 ? (char)src[i] : '?';
        ++i;
    }
    if (dst && i < n) dst[i] = 0;
    return i;
}

_Static_assert(sizeof(jmp_buf) <= sizeof(((GuestThread *)0)->jmp_bufs[0]), "jmp_buf slot too small");

__attribute__((used)) void *guest_jmpbuf_alloc(void *guest_env) {
    GuestThread *t = thread_current();
    u64 key = (u64)guest_env;
    u32 slot = 8;
    for (u32 i = 0; i < 8; ++i) {
        if (t->jmp_env[i] == key) {
            slot = i;
            break;
        }
    }
    if (slot == 8) {
        for (u32 i = 0; i < 8; ++i) {
            if (!t->jmp_env[i]) {
                slot = i;
                break;
            }
        }
    }
    if (slot == 8) slot = t->jmp_next++ & 7u;
    t->jmp_env[slot] = key;
    return &t->jmp_bufs[slot][0];
}

__asm__(
    ".text\n"
    ".align 2\n"
    ".global imp_setjmp\n"
    ".type imp_setjmp, %function\n"
    "imp_setjmp:\n"
    "  stp x29, x30, [sp, #-16]!\n"
    "  bl guest_jmpbuf_alloc\n"
    "  ldp x29, x30, [sp], #16\n"
    "  b setjmp\n"
);

_Noreturn void IMPORT(longjmp)(void *env, i32 val) {
    GuestThread *t = thread_current();
    u64 key = (u64)env;
    if (t) {
        for (u32 i = 0; i < 8; ++i) {
            if (t->jmp_env[i] == key) {
                longjmp(*(jmp_buf *)&t->jmp_bufs[i][0], val ? val : 1);
            }
        }
    }
    stop("guest longjmp(%p, %d): unknown env", env, val);
}

static u32 syslocks[16];
void IMPORT(_Locksyslock)(i32 which) { lock_take(&syslocks[which & 15]); }
void IMPORT(_Unlocksyslock)(i32 which) { lock_give(&syslocks[which & 15]); }
void *IMPORT(_Getpmbstate)(void) { static u64 s; return &s; }
void *IMPORT(_Getpwcstate)(void) { static u64 s; return &s; }
i32 IMPORT(__cxa_finalize)(void *dso) { (void)dso; return 0; }

/* C++ ABI data objects / vtables imported as data pointers by eboot.bin */
u64 IMPORT(_ZSt7nothrow)[2];
u64 IMPORT(_ZSt4_Fpz)[2];
u64 IMPORT(_ZSt7_BADOFF)[2] = {(u64)-1, 0};
u64 IMPORT(_ZSt21_sceLibcClassicLocale)[16];
u64 IMPORT(_ZTVN10__cxxabiv117__class_type_infoE)[16];
u64 IMPORT(_ZTVN10__cxxabiv120__si_class_type_infoE)[16];
u64 IMPORT(_ZTVN10__cxxabiv121__vmi_class_type_infoE)[16];
u64 IMPORT(_ZTVNSt8ios_base7failureE)[16];
u64 IMPORT(_ZTVSt12system_error)[16];
u64 IMPORT(_ZTVSt13runtime_error)[16];
void *IMPORT(_ZNSt6locale7classicEv)(void) { return IMPORT(_ZSt21_sceLibcClassicLocale); }
void IMPORT(_ZNSt8ios_base4InitC1Ev)(void *p) { (void)p; }
void IMPORT(_ZNSt8ios_base4InitD1Ev)(void *p) { (void)p; }
void IMPORT(_ZNSt6_WinitC1Ev)(void *p) { (void)p; }
void IMPORT(_ZNSt6_WinitD1Ev)(void *p) { (void)p; }
void IMPORT(_ZNSt8_LocinfoC1EPKc)(void *p, const char *s) { (void)p; (void)s; }
void IMPORT(_ZNSt8_LocinfoD1Ev)(void *p) { (void)p; }
void IMPORT(_ZNSt8ios_base7_AddstdEPS_)(void *p) { (void)p; }
void IMPORT(_ZNSt8ios_baseD2Ev)(void *p) { (void)p; }
void IMPORT(_ZNSt8ios_base7failureD1Ev)(void *p) { (void)p; }
void IMPORT(_ZNSt13runtime_errorD2Ev)(void *p) { (void)p; }
_Noreturn void IMPORT(_ZSt6_ThrowRKSt9exception)(void *e) { stop("C++ exception thrown (%p)", e); }
_Noreturn void IMPORT(_ZNKSt9exception6_RaiseEv)(void *e) { stop("C++ exception raised (%p)", e); }
