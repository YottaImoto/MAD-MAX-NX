#include "menu.h"

#include <stdlib.h>
#include <string.h>

#include "canvas.h"

enum { LEFT_X = 40, WIDTH = 896, RIGHT_X = WIDTH - LEFT_X };
enum { TAB_SIZE = 30, TAB_LINE = 50, TAB_GAP = 36, TAB_END = 66 };
enum { FEWEST_ROWS = 3, ROWS = 9, ROW_TOP = 84, ROW_HEIGHT = 46, ROW_SIZE = 26, ROW_LINE = 32 };
enum { ABOUT_LINE = 34, ABOUT_SIZE = 22, KEYS_LINE = 118, KEYS_SIZE = 20, ABOUT_HEIGHT = 140 };
enum { BACK = 0xEB110E0Cu, BAND = 0xF2262A2Cu, RULE = 0xFF363A3Cu, ACCENT = 0xFF5AB4E8u, TEXT = 0xFFE0E8ECu, DIM = 0xFF8A9296u };
enum { UP = 0x10, RIGHT = 0x20, DOWN = 0x40, LEFT = 0x80, L1 = 0x400, R1 = 0x800, CIRCLE = 0x2000, CROSS = 0x4000, OPTIONS = 8, TOUCH = 0x100000 };
enum { COMBINATION = L1 | R1 | TOUCH, CLOSE = CROSS | OPTIONS | TOUCH, RUSSIAN = 8 };

typedef enum { CLOSED, OPEN, CLOSING } State;

static u32 state, held, seen, before;
static Page page;
static u32 rows[PAGES];
static const char *waiting[SETTING_COUNT];
static u32 about_top;
static bool russian;
static Canvas canvas = {NULL, WIDTH, 0};
static Panel panel = {(SCREEN_WIDTH - WIDTH) / 2, 0, WIDTH, 0, 0, NULL};

static const Words page_names[PAGES] = {{"Picture", "Картинка"}, {"Controls", "Управление"}};
static const Words after_restart = {"Takes effect after a restart.", "Подействует после перезапуска игры."};
static const Words keys = {"A  change      B  close", "A  изменить      B  закрыть"}, page_keys = {"      L  R  page", "      L  R  страница"};
static const Words mixed = {"Own", "Своё"};

static const char *words(Words both) { return russian ? both.russian : both.english; }

static const MenuItem *item_at(Page from, u32 number) {
    for (u32 k = 0; k < game_item_count + base_item_count; ++k) {
        const MenuItem *item = k < game_item_count ? &game_items[k] : &base_items[k - game_item_count];
        if (item->page == from && !number--) return item;
    }
    return NULL;
}

static u32 item_count(Page from) {
    u32 count = 0;
    while (item_at(from, count)) ++count;
    return count;
}

static u32 most_rows(void) {
    u32 most = FEWEST_ROWS;
    for (Page k = 0; k < PAGES; ++k)
        if (item_count(k) > most) most = item_count(k);
    return most < ROWS ? most : ROWS;
}

static bool one_page(void) {
    u32 full = 0;
    for (Page k = 0; k < PAGES; ++k) full += item_count(k) > 0;
    return full == 1;
}

static const char *value_of(const MenuItem *item) { return waiting[item->setting] ?: option_text(item->setting) ?: ""; }

static bool is_mixed(const MenuItem *item) { return !waiting[item->setting] && setting_mixed(item->setting); }

static bool idle(const MenuItem *item) { return item->idle && item->idle(); }

static const Choice *choice_of(const MenuItem *item) {
    if (is_mixed(item)) return NULL;
    for (const Choice *choice = item->choices; choice->value; ++choice)
        if (!strcmp(choice->value, value_of(item))) return choice;
    return NULL;
}

static bool waits_restart(const MenuItem *item) { return waiting[item->setting] && (setting_mixed(item->setting) || strcmp(waiting[item->setting], option_text(item->setting))); }

static void tabs_draw(void) {
    u32 x = LEFT_X;
    canvas_fill(&canvas, 0, TAB_END, WIDTH, 1, RULE);
    for (Page k = 0; k < PAGES; ++k) {
        if (!item_count(k)) continue;
        u32 width = canvas_text(&canvas, x, TAB_LINE, TAB_SIZE, k == page ? ACCENT : DIM, words(page_names[k]));
        if (k == page) canvas_fill(&canvas, x, TAB_END - 2, width, 3, ACCENT);
        x += width + TAB_GAP;
    }
}

static const char *value_text(const MenuItem *item) {
    const Choice *choice = choice_of(item);
    if (choice && choice->name.english) return words(choice->name);
    return is_mixed(item) ? words(mixed) : value_of(item);
}

static void value_draw(const MenuItem *item, u32 baseline, bool chosen) {
    const char *text = value_text(item);
    u32 arrow = text_width(ROW_SIZE, "‹") + 12, x = RIGHT_X - arrow - text_width(ROW_SIZE, text);
    canvas_text(&canvas, x, baseline, ROW_SIZE, idle(item) ? DIM : chosen ? ACCENT : TEXT, text);
    if (!chosen || idle(item)) return;
    canvas_text(&canvas, x - arrow, baseline, ROW_SIZE, ACCENT, "‹");
    canvas_text(&canvas, RIGHT_X - arrow + 12, baseline, ROW_SIZE, ACCENT, "›");
}

static void row_draw(const MenuItem *item, u32 y, bool chosen) {
    if (chosen) {
        canvas_fill(&canvas, 0, y, WIDTH, ROW_HEIGHT, BAND);
        canvas_fill(&canvas, 0, y, 4, ROW_HEIGHT, ACCENT);
    }
    u32 width = canvas_text(&canvas, LEFT_X, y + ROW_LINE, ROW_SIZE, idle(item) ? DIM : TEXT, words(item->name));
    if (waits_restart(item)) canvas_text(&canvas, LEFT_X + width + 10, y + ROW_LINE, ROW_SIZE, ACCENT, "*");
    value_draw(item, y + ROW_LINE, chosen);
}

static void rows_draw(void) {
    u32 count = item_count(page), row = rows[page], first = row < ROWS ? 0 : row - ROWS + 1;
    for (u32 k = first; k < count && k < first + ROWS; ++k) row_draw(item_at(page, k), ROW_TOP + (k - first) * ROW_HEIGHT, k == row);
    if (count > ROWS) canvas_fill(&canvas, WIDTH - 6, ROW_TOP + first * ROWS * ROW_HEIGHT / count, 3, ROWS * ROWS * ROW_HEIGHT / count, DIM);
}

static void about_draw(void) {
    const MenuItem *item = item_at(page, rows[page]);
    canvas_fill(&canvas, 0, about_top, WIDTH, 1, RULE);
    u32 y = canvas_lines(&canvas, LEFT_X, about_top + ABOUT_LINE, RIGHT_X - LEFT_X, ABOUT_SIZE, TEXT, words(item->about));
    if (item->restart) canvas_text(&canvas, LEFT_X, y, ABOUT_SIZE, ACCENT, words(after_restart));
    u32 width = canvas_text(&canvas, LEFT_X, about_top + KEYS_LINE, KEYS_SIZE, DIM, words(keys));
    if (!one_page()) canvas_text(&canvas, LEFT_X + width, about_top + KEYS_LINE, KEYS_SIZE, DIM, words(page_keys));
    if (page == PAGE_PICTURE) canvas_text(&canvas, RIGHT_X - text_width(KEYS_SIZE, words(game_note)), about_top + KEYS_LINE, KEYS_SIZE, DIM, words(game_note));
}

void panel_drawn(Panel *drawn, u64 began) {
    if (!drawn->version++) say("panel %ux%u drawn in %.2f ms", drawn->width, drawn->height, (double)(host_now() - began) / 1e6);
}

static void menu_draw(void) {
    u64 began = host_now();
    canvas_fill(&canvas, 0, 0, canvas.width, canvas.height, BACK);
    tabs_draw();
    rows_draw();
    about_draw();
    panel_drawn(&panel, began);
}

static void page_turn(u32 by) {
    do page = (page + by) % PAGES;
    while (!item_count(page));
}

static void row_move(u32 by) { rows[page] = (rows[page] + by) % item_count(page); }

static void value_step(i32 by) {
    const MenuItem *item = item_at(page, rows[page]);
    if (idle(item)) return;
    const Choice *now = choice_of(item);
    i32 count = 0;
    while (item->choices[count].value) ++count;
    i32 next = now ? ((i32)(now - item->choices) + by + count) % count : 0;
    const char *value = item->choices[next].value;
    if (item->restart) setting_save(item->setting, waiting[item->setting] = value);
    else setting_set(item->setting, value);
    if (item->changed) item->changed();
}

static void first_open(void) {
    russian = system_language() == RUSSIAN;
    about_top = ROW_TOP + most_rows() * ROW_HEIGHT + 14;
    panel.height = canvas.height = about_top + ABOUT_HEIGHT;
    panel.y = (SCREEN_HEIGHT - panel.height) / 2;
    panel.pixels = canvas.pixels = malloc(canvas.width * canvas.height * sizeof *canvas.pixels);
    if (!item_count(page)) page_turn(1);
    menu_draw();
}

static void pressed(u32 fresh) {
    if (fresh & CLOSE) return __atomic_store_n(&state, CLOSING, __ATOMIC_RELEASE);
    if (fresh & L1) page_turn(PAGES - 1);
    if (fresh & R1) page_turn(1);
    if (fresh & UP) row_move(item_count(page) - 1);
    if (fresh & DOWN) row_move(1);
    if (fresh & LEFT) value_step(-1);
    if (fresh & (RIGHT | CIRCLE)) value_step(1);
    menu_draw();
}

void menu_frame(void) {
    progress_frame();
    if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != OPEN) return (void)(before = ~0u);
    if (!panel.version) first_open();
    u32 now = __atomic_load_n(&held, __ATOMIC_RELAXED), fresh = (__atomic_exchange_n(&seen, 0, __ATOMIC_RELAXED) | now) & ~before;
    before = now;
    if (fresh) pressed(fresh);
}

static u32 stick_buttons(const u8 *stick) {
    return (stick[0] < 64 ? LEFT : stick[0] > 192 ? RIGHT : 0) | (stick[1] < 64 ? UP : stick[1] > 192 ? DOWN : 0);
}

bool menu_takes(u32 buttons, const u8 *stick) {
    u32 now = __atomic_load_n(&state, __ATOMIC_ACQUIRE);
    if (now == CLOSED && ((buttons & COMBINATION) != COMBINATION || !option(SET_MENU))) return false;
    buttons |= stick_buttons(stick);
    __atomic_store_n(&held, buttons, __ATOMIC_RELAXED);
    __atomic_fetch_or(&seen, buttons, __ATOMIC_RELAXED);
    if (now == CLOSED) __atomic_store_n(&state, OPEN, __ATOMIC_RELEASE);
    if (now == CLOSING && !buttons) __atomic_store_n(&state, CLOSED, __ATOMIC_RELEASE);
    return true;
}

const Panel *panel_shown(uint32_t which) {
    if (which == PANEL_PROGRESS) return progress_panel();
    return panel.version && __atomic_load_n(&state, __ATOMIC_ACQUIRE) == OPEN ? &panel : NULL;
}
