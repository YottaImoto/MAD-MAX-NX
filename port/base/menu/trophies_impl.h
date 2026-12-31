#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "canvas.h"
#include "trophies.h"

enum {
    TROPHY_MAX = 64,
    TROPHY_QUEUE = 16,
    TOAST_W = 460,
    TOAST_H = 84,
    TOAST_MARGIN_X = 24,
    TOAST_MARGIN_Y = 24,
    TOAST_SECONDS = 5,
    TROPHY_MAGIC = 0x52544D4Du, /* "MMTR" */
    TROPHY_VER = 1,
};

typedef struct {
    u32 magic;
    u32 version;
    u64 mask;
    u64 timestamps[TROPHY_MAX];
} TrophySave;

static u32 trophy_lock;
static bool trophy_loaded;
static TrophySave trophy_save;

static u32 toast_queue[TROPHY_QUEUE];
static u32 toast_head, toast_tail;
static bool toast_active;
static u64 toast_until;
static Canvas toast_canvas = {NULL, TOAST_W, TOAST_H};
static Panel toast_panel = {SCREEN_WIDTH - TOAST_W - TOAST_MARGIN_X, TOAST_MARGIN_Y, TOAST_W, TOAST_H, 0, NULL};

static u32 trophy_grade_color(TrophyGrade g) {
    /* RGBA8 little-endian (0xAABBGGRR) */
    switch (g) {
        case TROPHY_PLATINUM: return 0xFFFFE8B8u; /* ice cyan-white */
        case TROPHY_GOLD:     return 0xFF4CD2FFu; /* warm gold */
        case TROPHY_SILVER:   return 0xFFDFD6CEu; /* bright silver */
        default:              return 0xFF4C8ADCu; /* bronze */
    }
}

static const char *trophy_grade_tag(TrophyGrade g) {
    switch (g) {
        case TROPHY_PLATINUM: return "P";
        case TROPHY_GOLD:     return "G";
        case TROPHY_SILVER:   return "S";
        default:              return "B";
    }
}

static Words trophy_grade_words(TrophyGrade g) {
    switch (g) {
        case TROPHY_PLATINUM: return (Words){"Platinum", "Платина"};
        case TROPHY_GOLD:     return (Words){"Gold", "Золото"};
        case TROPHY_SILVER:   return (Words){"Silver", "Серебро"};
        default:              return (Words){"Bronze", "Бронза"};
    }
}

static const TrophyDef *trophy_find(u32 id) {
    for (u32 k = 0; k < game_trophy_count; ++k)
        if (game_trophies[k].id == id) return &game_trophies[k];
    return NULL;
}

static void trophy_file_path(char *out, size_t size) {
    snprintf(out, size, "%s/trophies.dat", host_user_folder());
}

static void trophies_load_locked(void) {
    if (trophy_loaded) return;
    trophy_loaded = true;
    memset(&trophy_save, 0, sizeof trophy_save);
    trophy_save.magic = TROPHY_MAGIC;
    trophy_save.version = TROPHY_VER;
    char path[512];
    trophy_file_path(path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    TrophySave tmp = {};
    if (fread(&tmp, 1, sizeof tmp, f) == sizeof tmp && tmp.magic == TROPHY_MAGIC && tmp.version == TROPHY_VER)
        trophy_save = tmp;
    fclose(f);
    say("trophies: loaded %u unlocked from %s", (u32)__builtin_popcountll(trophy_save.mask), path);
}

static void trophies_save_locked(void) {
    char path[512];
    trophy_file_path(path, sizeof path);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(&trophy_save, 1, sizeof trophy_save, f);
    fclose(f);
}

static void toast_push_locked(u32 id) {
    u32 next = (toast_tail + 1) % TROPHY_QUEUE;
    if (next == toast_head) return;
    toast_queue[toast_tail] = id;
    toast_tail = next;
}

void trophies_init(void) {
    lock_take(&trophy_lock);
    trophies_load_locked();
    lock_give(&trophy_lock);
}

bool trophy_is_unlocked(u32 id) {
    if (id >= TROPHY_MAX) return false;
    lock_take(&trophy_lock);
    trophies_load_locked();
    bool has = (trophy_save.mask >> id & 1ull) != 0;
    lock_give(&trophy_lock);
    return has;
}

u32 trophies_unlocked_count(void) {
    lock_take(&trophy_lock);
    trophies_load_locked();
    u32 count = 0;
    for (u32 k = 0; k < game_trophy_count; ++k) {
        u32 id = game_trophies[k].id;
        if (id < TROPHY_MAX && (trophy_save.mask >> id & 1ull)) ++count;
    }
    lock_give(&trophy_lock);
    return count;
}

i32 trophies_unlock(i32 id, i32 *platinum_out) {
    if (platinum_out) *platinum_out = -1;
    if (id < 0 || id >= TROPHY_MAX) return 0;
    lock_take(&trophy_lock);
    trophies_load_locked();
    u64 bit = 1ull << (u32)id;
    if (!(trophy_save.mask & bit)) {
        trophy_save.mask |= bit;
        trophy_save.timestamps[id] = host_now();
        toast_push_locked((u32)id);
        const TrophyDef *def = trophy_find((u32)id);
        say("trophy unlocked: #%d (%s)", id, def ? def->name.english : "Unknown");

        /* Check automatic Platinum unlock (id == 0 when all other trophies are earned) */
        const TrophyDef *plat = trophy_find(0);
        if (plat && plat->grade == TROPHY_PLATINUM && !(trophy_save.mask & 1ull) && game_trophy_count > 1) {
            bool all = true;
            for (u32 k = 0; k < game_trophy_count; ++k) {
                u32 tid = game_trophies[k].id;
                if (tid == 0 || tid >= TROPHY_MAX) continue;
                if (!(trophy_save.mask >> tid & 1ull)) {
                    all = false;
                    break;
                }
            }
            if (all) {
                trophy_save.mask |= 1ull;
                trophy_save.timestamps[0] = host_now();
                toast_push_locked(0);
                if (platinum_out) *platinum_out = 0;
                say("trophy unlocked: #0 (%s) [PLATINUM]", plat->name.english);
            }
        }
        trophies_save_locked();
    }
    lock_give(&trophy_lock);
    return 0;
}

static void toast_draw(u32 id) {
    if (!toast_canvas.pixels)
        toast_panel.pixels = toast_canvas.pixels = malloc(TOAST_W * TOAST_H * sizeof *toast_canvas.pixels);
    const TrophyDef *def = trophy_find(id);
    TrophyGrade grade = def ? def->grade : TROPHY_BRONZE;
    u32 color = trophy_grade_color(grade);
    bool ru = system_language() == RUSSIAN;
    u64 began = host_now();

    /* Dark translucent card with top/bottom hairline and colored left tier bar */
    canvas_fill(&toast_canvas, 0, 0, TOAST_W, TOAST_H, 0xEE141210u);
    canvas_fill(&toast_canvas, 0, 0, TOAST_W, 1, RULE);
    canvas_fill(&toast_canvas, 0, TOAST_H - 1, TOAST_W, 1, RULE);
    canvas_fill(&toast_canvas, TOAST_W - 1, 0, 1, TOAST_H, RULE);
    canvas_fill(&toast_canvas, 0, 0, 6, TOAST_H, color);

    /* Tier badge square */
    u32 bx = 20, by = 18, bsz = 48;
    canvas_fill(&toast_canvas, bx, by, bsz, bsz, 0xFF222426u);
    canvas_fill(&toast_canvas, bx, by, bsz, 2, color);
    canvas_fill(&toast_canvas, bx, by + bsz - 2, bsz, 2, color);
    canvas_fill(&toast_canvas, bx, by, 2, bsz, color);
    canvas_fill(&toast_canvas, bx + bsz - 2, by, 2, bsz, color);
    const char *tag = trophy_grade_tag(grade);
    u32 tw = text_width(28, tag);
    canvas_text(&toast_canvas, bx + (bsz - tw) / 2, by + 34, 28, color, tag);

    /* Text: header + trophy name */
    u32 tx = bx + bsz + 16;
    Words gw = trophy_grade_words(grade);
    char hdr[96];
    snprintf(hdr, sizeof hdr, "%s  ·  %s", ru ? "Трофей получен!" : "Trophy Unlocked!", ru ? gw.russian : gw.english);
    canvas_text(&toast_canvas, tx, 32, 18, color, hdr);

    char fallback[32];
    const char *title = def ? (ru ? def->name.russian : def->name.english) : (snprintf(fallback, sizeof fallback, "Trophy #%u", id), fallback);
    canvas_text(&toast_canvas, tx, 62, 23, TEXT, title);
    panel_drawn(&toast_panel, began);
}

void trophies_frame(void) {
    u64 now = host_now();
    if (toast_active && now >= toast_until) toast_active = false;
    if (toast_active) return;
    u32 next_id = ~0u;
    lock_take(&trophy_lock);
    if (toast_head != toast_tail) {
        next_id = toast_queue[toast_head];
        toast_head = (toast_head + 1) % TROPHY_QUEUE;
    }
    lock_give(&trophy_lock);
    if (next_id != ~0u) {
        toast_draw(next_id);
        toast_until = now + (u64)TOAST_SECONDS * 1000000000ull;
        toast_active = true;
    }
}

const Panel *trophy_panel(void) { return toast_active && toast_panel.version ? &toast_panel : NULL; }
