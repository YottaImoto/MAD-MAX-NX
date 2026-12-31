#pragma once
#include "../../../base/menu/icons.h"

#define MM_COUNT(list) (sizeof list / sizeof *list)

/* All 22 PS4 button prompts in Mad Max's 1536x56 DXT5 font atlas
 * (archives_orbis/game0 #0002 6de8f22d, linear mip-0 FNV-1a = 0x96eee4e4ff0c2c7d).
 * Exact cell positions come directly from the .font UV footer; OPTIONS and SHARE
 * cells are centered so Switch '+' and Capture icons sit cleanly with zero residue. */
static const IconCell madmax_button_strip[] = {
    {ICON_CROSS,        1, 1, 53, 54},
    {ICON_CIRCLE,      55, 1, 54, 54},
    {ICON_TRIANGLE,   110, 1, 54, 54},
    {ICON_SQUARE,     165, 1, 54, 54},
    {ICON_LEFT_STICK, 220, 1, 54, 54},
    {ICON_RIGHT_STICK,275, 1, 54, 54},
    {ICON_PAD,        330, 1, 54, 54},
    {ICON_PAD_ALONG,  385, 1, 54, 54},
    {ICON_PAD_ACROSS, 440, 1, 54, 54},
    {ICON_PAD_UP,     495, 1, 54, 54},
    {ICON_PAD_DOWN,   550, 1, 54, 54},
    {ICON_PAD_RIGHT,  605, 1, 54, 54},
    {ICON_PAD_LEFT,   660, 1, 54, 54},
    {ICON_L1,         715, 1, 61, 54},
    {ICON_R1,         777, 1, 61, 54},
    {ICON_L2,         839, 1, 54, 54},
    {ICON_R2,         894, 1, 54, 54},
    {ICON_L3,         949, 1, 54, 54},
    {ICON_R3,        1004, 1, 54, 54},
    {ICON_TOUCHPAD,  1059, 1, 62, 54},
    {ICON_OPTIONS,   1165, 1, 64, 54},
    {ICON_CONSOLE,   1305, 1, 58, 54},
};

#define JOYCON_LAYER(h) {h, NULL, 0, 360, 224, PAINT_BC3_PACK, 1.0f, false}

const IconPicture game_icons[] = {
    /* Inline PS4 button prompts strip (1536x56 DXT5 -> Switch Kenney glyphs) */
    {0x96eee4e4ff0c2c7dull, madmax_button_strip, MM_COUNT(madmax_button_strip), 1536, 56, PAINT_BC3, 0.62f, false},
    /* HUD D-Pad (68x68 DXT5 -> Switch 4-button Joy-Con D-Pad from romfs:/joycon_pack.bin) */
    {0x31d0e6ccd23b62d6ull, NULL, 0, 68, 68, PAINT_BC3_PACK, 1.0f, false},
    /* DualShock 4 tutorial controller diagram + glow + 18 button highlights (360x224 DXT5 -> Joy-Con Grip) */
    JOYCON_LAYER(0xb314143020227013ull), /* controller silhouette */
    JOYCON_LAYER(0x73422e1ba77ae562ull), /* controller ink lines */
    JOYCON_LAYER(0xf4d8abd28d09352full), /* outer glow */
    JOYCON_LAYER(0x0c136c059b745f00ull), /* cross -> A */
    JOYCON_LAYER(0xdd3cae288e51fd63ull), /* circle -> B */
    JOYCON_LAYER(0xdc0e00a4345be8bfull), /* triangle -> X */
    JOYCON_LAYER(0xbf2cdd49e8429b07ull), /* square -> Y */
    JOYCON_LAYER(0xc7b6df243966280eull), /* l1 -> L */
    JOYCON_LAYER(0xcdd332268ba772bfull), /* r1 -> R */
    JOYCON_LAYER(0x4e78263accd2e2ceull), /* l2 -> ZL */
    JOYCON_LAYER(0x507df97d8c983480ull), /* r2 -> ZR */
    JOYCON_LAYER(0xd576f6396a7d3de0ull), /* lstick */
    JOYCON_LAYER(0x5264140a4ffebc6bull), /* rstick */
    JOYCON_LAYER(0xd1a4aee22c5bf02bull), /* dpad_up */
    JOYCON_LAYER(0xd02a2874b0a4b132ull), /* dpad_down */
    JOYCON_LAYER(0x163bab884d560a66ull), /* dpad_left */
    JOYCON_LAYER(0x3f323c2cb4c7edf0ull), /* dpad_right */
    JOYCON_LAYER(0xf0999e19bbfd6940ull), /* option -> + */
    JOYCON_LAYER(0x0d674817d930476cull), /* touchpad -> - */
    JOYCON_LAYER(0x1df71d23ffb7327dull), /* share -> Capture */
    JOYCON_LAYER(0xdc4433b23d0ec3aaull), /* home */
};
const uint32_t game_icon_count = MM_COUNT(game_icons);
