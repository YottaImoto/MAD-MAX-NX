#include "menu.h"

#include <stdlib.h>
#include <string.h>

#include "canvas.h"
#include "trophies.h"

enum { LEFT_X = 36, WIDTH = 1040, RIGHT_X = WIDTH - LEFT_X };
enum { TAB_SIZE = 25, TAB_LINE = 40, TAB_GAP = 34, TAB_END = 54 };
enum { FEWEST_ROWS = 4, ROWS = 11, ROW_TOP = 64, ROW_HEIGHT = 34, ROW_SIZE = 21, ROW_LINE = 24 };
enum { ABOUT_LINE = 28, ABOUT_SIZE = 19, KEYS_LINE = 96, KEYS_SIZE = 17, ABOUT_HEIGHT = 114 };
enum { RULE = 0xFF363A3Cu, TEXT = 0xFFE0E8ECu, DIM = 0xFF8A9296u };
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

static const Words page_names[PAGES] = {{"Picture", "Картинка"}, {"Controls", "Управление"}, {"Trophies", "Трофеи"}, {"Menu", "Меню"}};
static const Words after_restart = {"Takes effect after a restart.", "Подействует после перезапуска игры."};
static const Words keys = {"A  change      B  close", "A  изменить      B  закрыть"}, page_keys = {"      L  R  page", "      L  R  страница"};
static const Words trophy_keys = {"Up/Down  scroll      B  close", "Вверх/Вниз  список      B  закрыть"};
static const Words mixed = {"Own", "Своё"};

#include "trophies_impl.h"

static u32 menu_accent(void) {
    const char *c = option_text(SET_MENU_COLOR);
    if (!c) return 0xFF5AB4E8u;
    if (!strcmp(c, "green"))  return 0xFF6BED33u;
    if (!strcmp(c, "blue"))   return 0xFFFF8F45u;
    if (!strcmp(c, "yellow")) return 0xFF33DCFAu;
    if (!strcmp(c, "red"))    return 0xFF4045F5u;
    if (!strcmp(c, "purple")) return 0xFFFF6BABu;
    if (!strcmp(c, "pink"))   return 0xFFC270FFu;
    if (!strcmp(c, "orange")) return 0xFF2B94FAu;
    if (!strcmp(c, "white"))  return 0xFFEDEDEDu;
    return 0xFF5AB4E8u;
}

static u32 menu_back(void) {
    u64 pct = option(SET_MENU_OPACITY);
    if (pct > 100) pct = 100;
    u32 a = (u32)((pct * 255 + 50) / 100);
    return (a << 24) | 0x00110E0Cu;
}

static u32 menu_band(void) {
    u64 pct = option(SET_MENU_OPACITY);
    if (pct > 100) pct = 100;
    u32 a = (u32)(((pct < 85 ? pct + 15 : 100) * 255 + 50) / 100);
    return (a << 24) | 0x00262A2Cu;
}

static const char *words(Words both) { return russian ? both.russian : both.english; }

static const MenuItem *item_at(Page from, u32 number) {
    for (u32 k = 0; k < game_item_count + base_item_count; ++k) {
        const MenuItem *item = k < game_item_count ? &game_items[k] : &base_items[k - game_item_count];
        if (item->page == from && !number--) return item;
    }
    return NULL;
}

static u32 item_count(Page from) {
    if (from == PAGE_TROPHIES) return game_trophy_count;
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
    u32 x = LEFT_X, accent = menu_accent();
    canvas_fill(&canvas, 0, TAB_END, WIDTH, 1, RULE);
    for (Page k = 0; k < PAGES; ++k) {
        if (!item_count(k)) continue;
        u32 width = canvas_text(&canvas, x, TAB_LINE, TAB_SIZE, k == page ? accent : DIM, words(page_names[k]));
        if (k == page) canvas_fill(&canvas, x, TAB_END - 2, width, 3, accent);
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
    u32 accent = menu_accent();
    u32 arrow = text_width(ROW_SIZE, "‹") + 10, x = RIGHT_X - arrow - text_width(ROW_SIZE, text);
    canvas_text(&canvas, x, baseline, ROW_SIZE, idle(item) ? DIM : chosen ? accent : TEXT, text);
    if (!chosen || idle(item)) return;
    canvas_text(&canvas, x - arrow, baseline, ROW_SIZE, accent, "‹");
    canvas_text(&canvas, RIGHT_X - arrow + 10, baseline, ROW_SIZE, accent, "›");
}

static void row_draw(const MenuItem *item, u32 y, bool chosen) {
    u32 accent = menu_accent();
    if (chosen) {
        canvas_fill(&canvas, 0, y, WIDTH, ROW_HEIGHT, menu_band());
        canvas_fill(&canvas, 0, y, 4, ROW_HEIGHT, accent);
    }
    u32 width = canvas_text(&canvas, LEFT_X, y + ROW_LINE, ROW_SIZE, idle(item) ? DIM : TEXT, words(item->name));
    if (waits_restart(item)) canvas_text(&canvas, LEFT_X + width + 8, y + ROW_LINE, ROW_SIZE, accent, "*");
    value_draw(item, y + ROW_LINE, chosen);
}

static void trophy_row_draw(u32 index, u32 y, bool chosen) {
    const TrophyDef *def = &game_trophies[index];
    bool unlocked = trophy_is_unlocked(def->id);
    u32 accent = menu_accent(), grade_col = trophy_grade_color(def->grade);
    if (chosen) {
        canvas_fill(&canvas, 0, y, WIDTH, ROW_HEIGHT, menu_band());
        canvas_fill(&canvas, 0, y, 4, ROW_HEIGHT, accent);
    }
    /* Colored tier badge box */
    u32 bsz = 14, by = y + (ROW_HEIGHT - bsz) / 2;
    canvas_fill(&canvas, LEFT_X, by, bsz, bsz, unlocked ? grade_col : 0xFF3A3E42u);
    if (!unlocked) {
        canvas_fill(&canvas, LEFT_X, by, bsz, 2, grade_col);
        canvas_fill(&canvas, LEFT_X, by + bsz - 2, bsz, 2, grade_col);
    }
    canvas_text(&canvas, LEFT_X + bsz + 12, y + ROW_LINE, ROW_SIZE, unlocked ? TEXT : DIM, words(def->name));
    const char *status = unlocked ? (russian ? "Получен" : "Unlocked") : "—";
    u32 sw = text_width(ROW_SIZE, status);
    canvas_text(&canvas, RIGHT_X - sw, y + ROW_LINE, ROW_SIZE, unlocked ? grade_col : DIM, status);
}

static void rows_draw(void) {
    u32 count = item_count(page), row = rows[page], first = row < ROWS ? 0 : row - ROWS + 1;
    if (page == PAGE_TROPHIES) {
        for (u32 k = first; k < count && k < first + ROWS; ++k) trophy_row_draw(k, ROW_TOP + (k - first) * ROW_HEIGHT, k == row);
    } else {
        for (u32 k = first; k < count && k < first + ROWS; ++k) row_draw(item_at(page, k), ROW_TOP + (k - first) * ROW_HEIGHT, k == row);
    }
    if (count > ROWS) canvas_fill(&canvas, WIDTH - 6, ROW_TOP + first * ROWS * ROW_HEIGHT / count, 3, ROWS * ROWS * ROW_HEIGHT / count, DIM);
}

static void about_draw(void) {
    canvas_fill(&canvas, 0, about_top, WIDTH, 1, RULE);
    if (page == PAGE_TROPHIES && game_trophy_count) {
        const TrophyDef *def = &game_trophies[rows[page]];
        Words gw = trophy_grade_words(def->grade);
        bool unlocked = trophy_is_unlocked(def->id);
        char desc[320];
        snprintf(desc, sizeof desc, "[%s] %s", words(gw), words(def->about));
        canvas_lines(&canvas, LEFT_X, about_top + ABOUT_LINE, RIGHT_X - LEFT_X, ABOUT_SIZE, unlocked ? TEXT : DIM, desc);
        u32 width = canvas_text(&canvas, LEFT_X, about_top + KEYS_LINE, KEYS_SIZE, DIM, words(trophy_keys));
        if (!one_page()) canvas_text(&canvas, LEFT_X + width, about_top + KEYS_LINE, KEYS_SIZE, DIM, words(page_keys));
        u32 got = trophies_unlocked_count();
        char prog[64];
        snprintf(prog, sizeof prog, russian ? "Открыто: %u / %u (%u%%)" : "Unlocked: %u / %u (%u%%)", got, game_trophy_count, game_trophy_count ? got * 100 / game_trophy_count : 0);
        canvas_text(&canvas, RIGHT_X - text_width(KEYS_SIZE, prog), about_top + KEYS_LINE, KEYS_SIZE, menu_accent(), prog);
        return;
    }
    const MenuItem *item = item_at(page, rows[page]);
    u32 y = canvas_lines(&canvas, LEFT_X, about_top + ABOUT_LINE, RIGHT_X - LEFT_X, ABOUT_SIZE, TEXT, words(item->about));
    if (item->restart) canvas_text(&canvas, LEFT_X, y, ABOUT_SIZE, menu_accent(), words(after_restart));
    u32 width = canvas_text(&canvas, LEFT_X, about_top + KEYS_LINE, KEYS_SIZE, DIM, words(keys));
    if (!one_page()) canvas_text(&canvas, LEFT_X + width, about_top + KEYS_LINE, KEYS_SIZE, DIM, words(page_keys));
    if (page == PAGE_PICTURE) canvas_text(&canvas, RIGHT_X - text_width(KEYS_SIZE, words(game_note)), about_top + KEYS_LINE, KEYS_SIZE, DIM, words(game_note));
}

void panel_drawn(Panel *drawn, u64 began) {
    if (!drawn->version++) say("panel %ux%u drawn in %.2f ms", drawn->width, drawn->height, (double)(host_now() - began) / 1e6);
}

static void menu_draw(void) {
    u64 began = host_now();
    canvas_fill(&canvas, 0, 0, canvas.width, canvas.height, menu_back());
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
    if (page != PAGE_TROPHIES) {
        if (fresh & LEFT) value_step(-1);
        if (fresh & (RIGHT | CIRCLE)) value_step(1);
    }
    menu_draw();
}

void menu_frame(void) {
    progress_frame();
    trophies_frame();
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
    if (which == PANEL_TROPHY) return trophy_panel();
    return panel.version && __atomic_load_n(&state, __ATOMIC_ACQUIRE) == OPEN ? &panel : NULL;
}
