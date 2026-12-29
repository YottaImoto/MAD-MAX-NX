#pragma once

#include "runtime.h"

enum { MEASURED_LEVELS = 5 };
enum { NO_PICTURE = 1 << 30, WHOLE_STREET = 1 << 29 };

typedef struct {
    const char *name, *arguments, *input, *event;
    u32 settle_seconds, mark, rounds;
    const char *next;
} MeasurePlace;

typedef struct {
    Setting setting;
    const char *usual, *levels[MEASURED_LEVELS];
    void (*changed)(void);
    u32 places;
    const char *group;
    u32 warm_seconds;
} MeasuredSetting;

extern const MeasurePlace measure_places[];
extern const MeasuredSetting measured_settings[];
extern const u32 measure_place_count, measured_setting_count;

u32 measure_people(void);

bool measuring(void);
bool measure_chosen(void);
bool measure_pictures(void);
const char *measure_own(Setting setting);
void measure_start(void);
bool measure_event(const char *name);
void measure_frame(void);
void measure_turn(void);
const char *measure_progress(void);
