#include "host.h"
#include "memory_switch.h"
#include "movie_unit_switch.h"

#include <switch.h>

#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_nvtegra.h>
#include <string.h>

enum { SYNCPOINTS = 192, FINISH_US = 1000000, STAND_TRIES = 1000, LOOK_NS = 1000000, CLOCK_MOST = -1000 };

static RwLock work;
static Mutex list;
static MovieUnit *units;
static uint32_t promised[SYNCPOINTS];
static bool standing;

static void tell(const char *what) { host_log(what, strlen(what)); }

Result __real_nvioctlChannel_Submit(u32 channel, const nvioctl_cmdbuf *commands, u32 command_count, const nvioctl_reloc *relocs, const nvioctl_reloc_shift *shifts, u32 reloc_count, const nvioctl_syncpt_incr *steps, u32 step_count, nvioctl_fence *fences,
    u32 fence_count);
Result __wrap_nvioctlChannel_Submit(u32 channel, const nvioctl_cmdbuf *commands, u32 command_count, const nvioctl_reloc *relocs, const nvioctl_reloc_shift *shifts, u32 reloc_count, const nvioctl_syncpt_incr *steps, u32 step_count, nvioctl_fence *fences,
    u32 fence_count) {
    Result result = __real_nvioctlChannel_Submit(channel, commands, command_count, relocs, shifts, reloc_count, steps, step_count, fences, fence_count);
    for (u32 k = 0; R_SUCCEEDED(result) && k < fence_count; ++k) __atomic_store_n(&promised[fences[k].id % SYNCPOINTS], fences[k].value, __ATOMIC_RELEASE);
    return result;
}

static void finish(void) {
    for (uint32_t id = 0; id < SYNCPOINTS; ++id) {
        NvFence last = {id, __atomic_exchange_n(&promised[id], 0, __ATOMIC_ACQ_REL)};
        if (last.value && R_FAILED(nvFenceWait(&last, FINISH_US))) tell("movies: the video unit did not finish in a second\n");
    }
}

static AVNVTegraDeviceContext *parts_of(const MovieUnit *unit) { return ((AVHWDeviceContext *)unit->device->data)->hwctx; }

static void clock_ask(AVNVTegraChannel *channel, int32_t rate) {
    if (R_FAILED(mmuRequestSetAndWait(&channel->mmu_request, (u32)rate, -1))) tell("movies: a clock of the video unit was not changed\n");
}

static void clocks_ask(int32_t rate) {
    mutexLock(&list);
    for (const MovieUnit *unit = units; unit; unit = unit->next) {
        clock_ask(&parts_of(unit)->nvdec_channel, rate);
        clock_ask(&parts_of(unit)->vic_channel, rate);
    }
    mutexUnlock(&list);
}

static void driver_keep(void) {
    static AVBufferRef *driver;
    mutexLock(&list);
    if (!driver) driver = av_nvtegra_driver_init();
    mutexUnlock(&list);
}

int movie_unit_open(MovieUnit *unit) {
    driver_keep();
    int problem = av_hwdevice_ctx_create(&unit->device, AV_HWDEVICE_TYPE_NVTEGRA, NULL, NULL, 0);
    if (problem < 0) return problem;
    clock_ask(&parts_of(unit)->vic_channel, CLOCK_MOST);
    mutexLock(&list);
    unit->next = units;
    units = unit;
    mutexUnlock(&list);
    return 0;
}

void movie_unit_close(MovieUnit *unit) {
    if (!unit->device) return;
    finish();
    mutexLock(&list);
    MovieUnit **at = &units;
    while (*at != unit) at = &(*at)->next;
    *at = unit->next;
    mutexUnlock(&list);
    av_buffer_unref(&unit->device);
}

int movie_unit_copy(AVFrame *to, const AVFrame *from) {
    int problem = av_hwframe_transfer_data(to, from, 0);
    armDCacheFlush(to->data[0], to->buf[0]->size);
    return problem;
}

void movie_unit_enter(void) {
    switch_movies_wait();
    rwlockReadLock(&work);
}

void movie_unit_leave(void) { rwlockReadUnlock(&work); }

bool switch_movies_hold(void) {
    for (uint32_t k = 0; k < STAND_TRIES && !(standing = rwlockTryWriteLock(&work)); ++k) host_sleep(LOOK_NS);
    if (!standing) return false;
    finish();
    tell("movies: the video unit is free\n");
    clocks_ask(0);
    tell("movies: its clocks are given back\n");
    return true;
}

void switch_movies_go(void) {
    if (!standing) return;
    clocks_ask(CLOCK_MOST);
    standing = false;
    rwlockWriteUnlock(&work);
}
