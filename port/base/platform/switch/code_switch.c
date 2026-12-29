#include "host.h"
#include "memory_switch.h"
#include "settings.h"

#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>
#include <unistd.h>

#define UNFINISHED "sdmc:/switch/" GAME_NAME "/pages-unfinished"

enum { PAGE = 0x1000, PARTS = 8, PASSES = 3, LINES = 63 };

typedef struct {
    uint64_t at, from, to, size, access;
} Part;

typedef struct {
    uint64_t result, left;
} Swapped;

typedef Swapped Swap(const Part *parts, uint64_t count, Handle process);

extern char _start[];
extern const char switch_swap[], switch_swap_end[];

static void tell(const char *format, ...) {
    char text[256];
    va_list list;
    va_start(list, format);
    int length = vsnprintf(text, sizeof text, format, list);
    va_end(list);
    host_log(text, (size_t)length);
}

static uint64_t program_size(void) {
    const NroHeader *header = (const NroHeader *)(_start + sizeof(NroStart));
    const NroSegment *data = &header->segments[2];
    return data->file_off + (((uint64_t)data->size + header->bss_size + PAGE - 1) & ~(uint64_t)(PAGE - 1));
}

static uint32_t parts_find(Part *parts, uint64_t from, uint64_t to, uint64_t size) {
    uint64_t start = (uint64_t)_start, end = start + size;
    uint32_t count = 0, page;
    for (uint64_t at = start; at < end; ++count) {
        MemoryInfo about;
        if (count == PARTS || R_FAILED(svcQueryMemory(&about, &page, at)) || (about.type != MemType_ModuleCodeStatic && about.type != MemType_ModuleCodeMutable)) return 0;
        uint64_t next = about.addr + about.size < end ? about.addr + about.size : end;
        parts[count] = (Part){at, from + (at - start), to + (at - start), next - at, about.perm};
        at = next;
    }
    return count;
}

static uint32_t far_read(uint64_t from, uint64_t size) {
    uint64_t pages = 1ull << (63 - __builtin_clzll(size / PAGE)), best = UINT64_MAX;
    for (uint32_t pass = 0; pass < PASSES; ++pass) {
        uint64_t began = armGetSystemTick(), page = 1;
        for (uint64_t k = 0; k < pages; ++k) {
            uint64_t word = *(const volatile uint64_t *)(from + page * PAGE + page % LINES * 64);
            __asm__ volatile("eor %0, %0, %0" : "+r"(word));
            page = (page * 0x2C9D + 0x3619 + word) & (pages - 1);
        }
        uint64_t spent = armGetSystemTick() - began;
        best = spent < best ? spent : best;
    }
    return (uint32_t)(armTicksToNs(best) / pages);
}

static Swapped parts_swap(const Part *parts, uint32_t count, uint64_t page, Handle process) {
    memcpy((void *)page, switch_swap, (size_t)(switch_swap_end - switch_swap));
    armDCacheFlush((void *)page, PAGE);
    virtmemLock();
    void *at = virtmemFindCodeMemory(PAGE, PAGE);
    Result result = svcMapProcessCodeMemory(process, (uint64_t)at, page, PAGE);
    virtmemUnlock();
    if (R_FAILED(result)) return (Swapped){result, count};
    Swapped swapped = {svcSetProcessMemoryPermission(process, (uint64_t)at, PAGE, Perm_Rx), count};
    if (R_SUCCEEDED(swapped.result)) {
        for (uint32_t k = 0; k < count; ++k) {
            memcpy((void *)parts[k].to, (const void *)parts[k].at, parts[k].size);
            if (parts[k].access == Perm_Rx) armDCacheFlush((void *)parts[k].to, parts[k].size);
        }
        swapped = ((Swap *)at)(parts, count, process);
    }
    svcUnmapProcessCodeMemory(process, (uint64_t)at, page, PAGE);
    return swapped;
}

static void NX_NORETURN leave(int result) {
    svcExitProcess();
    __builtin_unreachable();
}

void switch_code_move(void) {
    Handle process = envGetOwnProcessHandle();
    if (!option(SET_LARGE_PAGES) || process == INVALID_HANDLE) return tell("pages of 2 MB for the program: off\n");
    if (!access(UNFINISHED, F_OK)) return tell("pages of 2 MB for the program: off, a start before did not get over it. Remove " UNFINISHED " to try again\n");
    uint64_t start = (uint64_t)_start, began = armGetSystemTick(), size = program_size(), from = 0, sizes[2] = {0}, moved = 0;
    svcGetInfo(&from, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0);
    uint64_t area = switch_memory_borrow((start & (SWITCH_CHUNK - 1)) + size + PAGE);
    if (!area) return tell("pages of 2 MB for the program: no memory for %llu MB\n", (unsigned long long)size >> 20);
    tell("pages of 2 MB for the program: moving %llu MB\n", (unsigned long long)size >> 20);
    Part parts[PARTS];
    uint64_t to = area + (start & (SWITCH_CHUNK - 1));
    uint32_t count = parts_find(parts, from, to, size), before = far_read(start, size), heap = far_read(area, size);
    close(open(UNFINISHED, O_CREAT | O_WRONLY, 0644));
    Swapped swapped = count ? parts_swap(parts, count, to + size, process) : (Swapped){0, 0};
    uint32_t done = count - (uint32_t)swapped.left;
    for (uint32_t k = 0; k < done; ++k) {
        sizes[parts[k].access == Perm_Rx] += parts[k].size;
        moved += parts[k].size;
    }
    switch_memory_borrowed(moved ? from : 0, moved);
    if (moved) envSetExitFuncPtr(leave);
    remove(UNFINISHED);
    tell("pages of 2 MB for the program: %llu KB of code and %llu KB of data moved, %u of %u parts, result %#llx; a read from another page took %u ns, now %u, in the heap %u; %llu ms\n", (unsigned long long)sizes[1] >> 10, (unsigned long long)sizes[0] >> 10, done, count,
         (unsigned long long)swapped.result, before, far_read(start, size), heap, (unsigned long long)armTicksToNs(armGetSystemTick() - began) / 1000000);
}
