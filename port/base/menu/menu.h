#pragma once

#include "panel.h"
#include "runtime.h"

typedef struct {
    const char *english, *russian;
} Words;

typedef struct {
    const char *value;
    Words name;
} Choice;

typedef enum { PAGE_PICTURE, PAGE_CONTROLS, PAGE_TROPHIES, PAGE_MENU, PAGES } Page;

typedef struct {
    Page page;
    Setting setting;
    Words name, about;
    const Choice *choices;
    bool restart;
    bool (*idle)(void);
    void (*changed)(void);
} MenuItem;

#define CHOICES(...) (const Choice[]) { __VA_ARGS__, {0} }
#define OFF_ON CHOICES({"0", {"Off", "Выкл"}}, {"1", {"On", "Вкл"}})

extern const MenuItem base_items[], game_items[];
extern const u32 base_item_count, game_item_count;
extern const Words game_note;

void menu_frame(void);
void icons_changed(void);
bool menu_takes(u32 buttons, const u8 *stick);
void panel_drawn(Panel *panel, u64 began);
const Panel *progress_panel(void);
void progress_frame(void);
