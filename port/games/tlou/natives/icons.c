#include "../../../base/menu/icons.h"

#define COUNT(list) (sizeof list / sizeof *list)
#define WHOLE(icon) (const IconCell[]){{icon, 0, 0, 128, 128}}
#define HINT(icon, colour, cover) \
    {colour, WHOLE(icon), 1, 128, 128, PAINT_COLOUR, 1.75f, true}, {cover, WHOLE(icon), 1, 128, 128, PAINT_COVER, 1.75f, true}
#define SHEET(cells, width, height, scale, colour, cover) \
    {colour, cells, COUNT(cells), width, height, PAINT_COLOUR, scale, true}, {cover, cells, COUNT(cells), width, height, PAINT_COVER, scale, true}

static const IconCell menu[] = {
    {ICON_PAD, 0, 0, 75, 75},          {ICON_PAD_ACROSS, 75, 0, 75, 75},  {ICON_PAD_ALONG, 150, 0, 75, 75},    {ICON_PAD_UP, 0, 75, 75, 75},       {ICON_PAD_DOWN, 75, 75, 75, 75},
    {ICON_CIRCLE, 150, 75, 64, 64},    {ICON_SQUARE, 0, 150, 64, 64},     {ICON_TRIANGLE, 64, 150, 64, 64},    {ICON_CROSS, 128, 150, 64, 64},     {ICON_OPTIONS, 192, 139, 64, 64},
    {ICON_LEFT_STICK, 0, 214, 74, 58}, {ICON_RIGHT_STICK, 74, 214, 74, 58}, {ICON_L3, 148, 214, 58, 58},       {ICON_R3, 0, 272, 58, 58},          {ICON_R2, 170, 272, 56, 55},
    {ICON_L2, 0, 330, 56, 55},         {ICON_TOUCHPAD, 56, 385, 84, 53},  {ICON_R1, 0, 440, 55, 43},           {ICON_L1, 55, 440, 55, 43},
};
static const IconCell pad[] = {
    {ICON_PAD, 0, 0, 128, 128}, {ICON_PAD_ALONG, 128, 0, 128, 128}, {ICON_PAD_ACROSS, 256, 0, 128, 128}, {ICON_PAD_UP, 384, 0, 128, 128},
    {ICON_PAD_DOWN, 0, 128, 128, 128}, {ICON_PAD_LEFT, 128, 128, 128, 128}, {ICON_PAD_RIGHT, 256, 128, 128, 128},
};
static const IconCell shake[] = {{ICON_CONSOLE, 0, 0, 128, 64}}, shaken[] = {{ICON_CONSOLE, 16, 8, 112, 56}};

const IconPicture game_icons[] = {
    {0x7a48e34c672644eaull, menu, COUNT(menu), 256, 512, PAINT_PLAIN, 1, false},
    HINT(ICON_TRIANGLE, 0xb94f4a8d250484b5ull, 0x7e89f40b007e770dull),
    HINT(ICON_SQUARE, 0x2144a7e5723595fbull, 0x44793a7126e299eaull),
    HINT(ICON_CIRCLE, 0xba058d48b948ef9eull, 0xdbb43284a5d0e779ull),
    HINT(ICON_CROSS, 0xeda39adfd1fc0e9eull, 0x2d3e6e75e367b0baull),
    HINT(ICON_L1, 0xd0474c5e7e5533feull, 0x5fa0d240b1e7d415ull),
    HINT(ICON_R1, 0x76a9655981d6e025ull, 0x4e132e9bb4409e4aull),
    HINT(ICON_L2, 0xeae0a3ad34d9c00full, 0x9d00219fce6003ddull),
    HINT(ICON_R2, 0x5a0a44878dfee135ull, 0xfb4d0cc42c29fbb0ull),
    HINT(ICON_L3, 0xa01a6b7c7d387ee4ull, 0x2cea6529647e402aull),
    HINT(ICON_LEFT_STICK, 0xbbde1074de955ba7ull, 0x5f24d5b6d48235fdull),
    SHEET(pad, 512, 256, 1.75f, 0x60cf28e5c3b7ca19ull, 0x66da04e8df75c87bull),
    SHEET(shake, 128, 64, 1.75f, 0x50b5750e0798f665ull, 0x5c430e1bdef9f3f2ull),
    SHEET(shaken, 128, 64, 1.75f, 0x281c634e35a1e044ull, 0x306abbf77887a28cull),
};
const uint32_t game_icon_count = COUNT(game_icons);
