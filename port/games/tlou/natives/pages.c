#include "runtime.h"

#include <string.h>

enum { ALL_PAGES = 0x74FFCEEB, PAGE_BYTES = 0xA0, PAGE_ID = 0x08, PAGE_ROWS = 0x48, LIST_AT = 0x08 };
enum { ROW_BYTES = 0x70, ROW_ID = 0x08, ROW_KIND = 0x10, ROW_TEXT = 0x28, EMPTY = 1, ROWS_MOST = 24 };
enum : u32 { VIDEO_PAGE = 0x4CDF9353, MAIN_PAGE = 0x966F9777 };
enum : u32 { ENHANCEMENTS = 0x3E64088A, LOCK_30 = 0x7A73188D, MULTIPLAYER = 0xED9D8AE1, BUY_LEFT_BEHIND = 0x99EFBAA0, HDR_TEXT = 0x9AD3FCC9, STORE_TEXT = 0x36403BFC };

typedef struct {
    u64 count, rows;
} List;

typedef struct {
    u32 page;
    List list;
    u8 rows[ROWS_MOST][ROW_BYTES] __attribute__((aligned(16)));
} Change;

GuestFn f_03089b0_original, f_0bc4c30;

static bool does_nothing(u64 row) {
    u32 id = LS32(row + ROW_ID), text = LS32(row + ROW_TEXT);
    return id == ENHANCEMENTS || id == LOCK_30 || id == MULTIPLAYER || id == BUY_LEFT_BEHIND || text == HDR_TEXT || text == STORE_TEXT;
}

static bool empty(u64 row) { return LS32(row + ROW_KIND) == EMPTY; }

static void row_add(Change *to, u64 row) {
    if (to->list.count == ROWS_MOST) stop("more than %d rows on a page of the menu", ROWS_MOST);
    memcpy(to->rows[to->list.count++], (const void *)row, ROW_BYTES);
}

static bool after_empty(const Change *to) { return to->list.count && empty((u64)to->rows[to->list.count - 1]); }

static void page_change(Change *to, u64 page) {
    u64 own = LS64(page + PAGE_ROWS), row = LS64(own + LIST_AT);
    bool gone = false;
    if (own == (u64)&to->list) return;
    to->list = (List){0, (u64)to->rows};
    for (u64 last = row + LS32(own) * ROW_BYTES; row < last; row += ROW_BYTES) {
        bool leaves = does_nothing(row) || (gone && empty(row) && after_empty(to));
        gone = does_nothing(row);
        if (!leaves) row_add(to, row);
    }
    SS64(page + PAGE_ROWS, (u64)&to->list);
}

static void pages_change(u64 pages) {
    static Change changes[] = {{.page = VIDEO_PAGE}, {.page = MAIN_PAGE}};
    for (u64 page = LS64(pages + LIST_AT), last = page + LS32(pages) * PAGE_BYTES; page < last; page += PAGE_BYTES)
        for (Change *change = changes; change < changes + sizeof changes / sizeof *changes; ++change)
            if (LS32(page + PAGE_ID) == change->page) page_change(change, page);
}

GUEST Ret f_03089b0(u64 menu, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    V none = {0};
    if (option(SET_SHORT_MENU)) pages_change(f_0bc4c30(ALL_PAGES, 0, 0, 0, 0, 0, rsp, c, none, none, none, none, none, none, none, none).rax);
    return f_03089b0_original(menu, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
