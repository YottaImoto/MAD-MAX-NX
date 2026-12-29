#include "../runtime/measure.h"
#include "canvas.h"
#include "menu.h"

#include <stdio.h>
#include <string.h>

enum { WIDTH = 96, HEIGHT = 40, MARGIN = 16, SIZE = 28 };

static u32 pixels[WIDTH * HEIGHT];
static Panel panel = {MARGIN, MARGIN, WIDTH, HEIGHT, 0, pixels};

const Panel *progress_panel(void) { return panel.version ? &panel : NULL; }

static void progress_draw(const char *text) {
    const Canvas canvas = {pixels, WIDTH, HEIGHT};
    u64 began = host_now();
    canvas_fill(&canvas, 0, 0, WIDTH, HEIGHT, 0xA0000000);
    canvas_text(&canvas, (WIDTH - text_width(SIZE, text)) / 2, 30, SIZE, 0xFFFFFFFF, text);
    panel_drawn(&panel, began);
}

void progress_frame(void) {
    static char drawn[16];
    if (!measure_chosen()) return;
    const char *text = measure_progress();
    if (panel.version && !strcmp(drawn, text)) return;
    snprintf(drawn, sizeof drawn, "%s", text);
    progress_draw(drawn);
}
