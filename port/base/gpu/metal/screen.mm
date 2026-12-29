#include "metal.h"

#include "../../menu/panel.h"

CGImageRef panels_over(CGImageRef picture, CGColorSpaceRef space) {
    if (!panel_shown(PANEL_MENU) && !panel_shown(PANEL_PROGRESS)) return picture;
    CGContextRef screen = CGBitmapContextCreate(NULL, SCREEN_WIDTH, SCREEN_HEIGHT, 8, SCREEN_WIDTH * 4, space, kCGImageAlphaNoneSkipLast);
    CGContextDrawImage(screen, CGRectMake(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT), picture);
    CGImageRelease(picture);
    for (u32 k = 0; k < PANELS; ++k) {
        const Panel *panel = panel_shown(k);
        if (!panel) continue;
        CGContextRef from = CGBitmapContextCreate((void *)panel->pixels, panel->width, panel->height, 8, panel->width * 4, space, kCGImageAlphaPremultipliedLast);
        CGImageRef over = CGBitmapContextCreateImage(from);
        CGContextDrawImage(screen, CGRectMake(panel->x, SCREEN_HEIGHT - panel->y - panel->height, panel->width, panel->height), over);
        CGImageRelease(over);
        CGContextRelease(from);
    }
    picture = CGBitmapContextCreateImage(screen);
    CGContextRelease(screen);
    return picture;
}
