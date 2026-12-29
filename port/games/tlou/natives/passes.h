#pragma once

#include "runtime.h"

enum { DEPTH_PASS = 0, NORMAL_PASS = 1, COLOR_PASS = 3, SUN_PASS = 6, LAMP_PASS = 7, EMPTY_PASS = 26, SUN_VIEW = 1, MAIN_VIEW = 3, DEPTH_VIEW = 12 };
enum { FIGURE_FLAGS = 0x198, HIDDEN = 0x40, FIGURE_MESH = 0x1A0, DRAW_MESH = 0x1A0, PART_VIEWS = 0x240, PART_LIVE = 0x256, ARGUMENT_SHOT = 0x08, ARGUMENT_FIGURES = 0x18, ARGUMENT_PLACES = 0x20 };

void early_depth_frame(void);
void early_depth_pass(u32 pass, u32 view, bool scene);
bool early_depth_people(void);
float passer_by_away(u64 owner);
bool unseen_away(V place);
bool unseen_ready(u64 part, u32 view, u32 pass, u64 mesh);
bool unseen_shown(u64 mesh);
void lamp_maps_frame(void);
bool lamp_part_waits(u64 part, u64 mesh, u32 fade, bool known);
void sun_maps_frame(void);
bool sun_part_aside(u64 part, u64 mesh);
void sun_steps(u64 settings, float part);
Ret sun_draw(u64 camera, u64 commands, u64 rdx, u64 view, u64 lens, u64 rsp, Thread *c, V x1);
Ret lamp_draw(u64 commands, u64 rdx, u64 lens, u64 rsp, Thread *c, V x1);

static inline bool main_camera(u32 view) { return view == MAIN_VIEW || view == DEPTH_VIEW; }
static inline bool figure_hidden(u64 figure) { return LS32(figure + FIGURE_FLAGS) & HIDDEN; }
static inline bool part_in_view(u64 part, u32 view) { return LS8(part + PART_LIVE) && LS64(part + PART_VIEWS + (view >> 6) * 8) >> (view & 63) & 1; }
