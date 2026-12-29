#include "host.h"
#include "memory_switch.h"

#include <stdio.h>
#include <string.h>
#include <switch.h>

#pragma clang diagnostic ignored "-Wc23-extensions"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"

enum { BOARD_MARK = 0x465053, PAGE = 0x1000, TIMES = 10, API_VULKAN = 3, TRIES = 60, SESSIONS_MORE = 4 };

typedef struct {
    uint16_t width, height, calls;
} __attribute__((packed)) Size;

typedef struct {
    uint32_t mark;
    uint8_t rate;
    float average;
    bool alive;
    uint8_t limit, limit_kind, zero_sync, patched, api;
    uint32_t ticks[TIMES];
    uint8_t buffers[4], display_sync;
    Size render[8], viewport[8];
    bool original, unforced, suspended;
    uint8_t refresh;
    float reads;
    uint8_t limit_docked;
    uint64_t frames;
    int8_t buffers_expected;
} __attribute__((packed)) Board;

_Static_assert(sizeof(Board) == 174, "the layout the overlay reads");

static SharedMemory page;
static bool mapped;
static volatile Board *board;

static void sessions_raise(void) {
    u64 raw = 0;
    s64 used = 0, most = 0;
    if (R_FAILED(svcGetInfo(&raw, InfoType_ResourceLimit, INVALID_HANDLE, 0))) return;
    Handle limit = (Handle)raw;
    svcGetResourceLimitCurrentValue(&used, limit, LimitableResource_Sessions);
    svcGetResourceLimitLimitValue(&most, limit, LimitableResource_Sessions);
    if (used >= most && envIsSyscallHinted(0x7E)) svcSetResourceLimitLimitValue(limit, LimitableResource_Sessions, (u64)(most + SESSIONS_MORE));
    svcCloseHandle(limit);
}

static uint8_t *board_find(uint8_t *memory) {
    for (size_t at = 0; at + sizeof(Board) <= PAGE; at += 4) {
        uint32_t mark;
        memcpy(&mark, memory + at, 4);
        if (mark == BOARD_MARK) return memory + at;
    }
    return NULL;
}

static bool page_map(Service *service) {
    if (mapped) return true;
    Handle handle = INVALID_HANDLE;
    if (R_FAILED(serviceDispatch(service, 7, .in_send_pid = true, .out_handle_attrs = {SfOutHandleAttr_HipcCopy}, .out_handles = &handle))) return false;
    shmemLoadRemote(&page, handle, PAGE, Perm_Rw);
    return mapped = R_SUCCEEDED(shmemMap(&page));
}

static void connect(void) {
    Handle port = INVALID_HANDLE;
    sessions_raise();
    if (R_FAILED(svcConnectToNamedPort(&port, "SaltySD"))) return;
    Service service = {.session = port};
    uint8_t *place = NULL;
    if (page_map(&service)) {
        uint8_t *memory = shmemGetAddr(&page);
        place = board_find(memory);
        uint64_t size = sizeof(Board), at = 0;
        if (!place && R_SUCCEEDED(serviceDispatchInOut(&service, 6, size, at, .in_send_pid = true)) && at + sizeof(Board) <= PAGE) {
            place = memory + at;
            memset(place, 0, PAGE - at);
        }
    }
    uint64_t zero = 0;
    serviceDispatchIn(&service, 0, zero, .in_send_pid = true);
    svcCloseHandle(port);
    if (!place) return;
    memset(place, 0, sizeof(Board));
    board = (volatile Board *)place;
    board->mark = BOARD_MARK;
    char text[80];
    host_log(text, (size_t)snprintf(text, sizeof text, "the frame rate goes to the overlay\n"));
}

void switch_monitor_frame(uint32_t width, uint32_t height) {
    static u64 before, second;
    static u32 frames, shown, at, tries;
    u64 now = armGetSystemTick(), frequency = armGetSystemTickFreq();
    ++frames;
    if (now - second >= frequency) {
        shown = second ? (u32)((u64)frames * frequency / (now - second)) : 0;
        frames = 0;
        second = now;
        if (!board && tries++ < TRIES) connect();
    }
    u64 spent = now - before;
    before = now;
    if (!board) return;
    board->mark = BOARD_MARK;
    board->alive = true;
    board->api = API_VULKAN;
    board->rate = (uint8_t)shown;
    board->average = (float)shown;
    board->ticks[at++ % TIMES] = (uint32_t)spent;
    ++board->frames;
    Size size = {(uint16_t)width, (uint16_t)height, (uint16_t)(shown ? shown : 1)};
    board->render[0] = size;
    board->viewport[0] = size;
}
