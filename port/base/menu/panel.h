#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SCREEN_WIDTH = 1280, SCREEN_HEIGHT = 720 };
enum { PANEL_MENU, PANEL_PROGRESS, PANEL_TROPHY, PANELS };

typedef struct {
    uint32_t x, y, width, height, version;
    const uint32_t *pixels;
} Panel;

const Panel *panel_shown(uint32_t which);
void picture_loaded(uint64_t address, uint32_t level, uint32_t width, uint32_t height, uint32_t bits, uint8_t *pixels, uint64_t row);

#ifdef __cplusplus
}
#endif
