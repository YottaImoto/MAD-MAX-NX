#include "settings.h"

const GameSetting game_settings[] = {{SET_LOADING_MS, "100"}, {SET_SHAKE_BUTTON, "r3"}, {SET_SHADOWS, "1"}, {SET_DENSITY, "1"}, {SET_DETAILS, "1"}, {SET_MOTION_BLUR, "0"}, {SET_FRAME_LIMIT, "30"}};
const uint32_t game_setting_count = sizeof game_settings / sizeof *game_settings;

const SettingGroup setting_groups[] = {
    {SET_SHADOWS, 3, {SET_SHADOW_SIZE, SET_SHADOW_DISTANCE, SET_CORNER_SHADE}, {{"1", {"50", "25", "0"}}, {"2", {"75", "50", "2"}}, {"3", {"100", "100", "3"}}}},
    {SET_DENSITY, 2, {SET_FAR_DETAILS, SET_CROWD}, {{"1", {"50", "40"}}, {"2", {"100", "0"}}}},
    {SET_DETAILS, 3, {SET_CLOTH, SET_FOOT_RAYS, SET_ANISOTROPY}, {{"1", {"1", "0", "1"}}, {"2", {"2", "0", "4"}}, {"3", {"3", "1", "8"}}}},
};
const uint32_t setting_group_count = sizeof setting_groups / sizeof *setting_groups;
