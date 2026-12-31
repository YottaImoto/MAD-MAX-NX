#pragma once

#include "menu.h"

typedef enum {
    TROPHY_BRONZE = 0,
    TROPHY_SILVER = 1,
    TROPHY_GOLD = 2,
    TROPHY_PLATINUM = 3,
} TrophyGrade;

typedef struct {
    u32 id;
    TrophyGrade grade;
    Words name;
    Words about;
} TrophyDef;

extern const TrophyDef game_trophies[];
extern const u32 game_trophy_count;

void trophies_init(void);
i32 trophies_unlock(i32 id, i32 *platinum_out);
bool trophy_is_unlocked(u32 id);
u32 trophies_unlocked_count(void);
void trophies_frame(void);
const Panel *trophy_panel(void);
