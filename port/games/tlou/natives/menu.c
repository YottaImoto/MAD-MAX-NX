#include "../../../base/menu/menu.h"
#include "cloth.h"

enum { SCREEN_LINES = 720 };

static bool as_large_as_the_screen(void) { return option(SET_SCENE_HEIGHT) >= SCREEN_LINES; }

const MenuItem game_items[] = {
    {PAGE_PICTURE, SET_SCENE_HEIGHT, {"Resolution", "Разрешение"},
     {"Picture sharpness. Lower is smoother.", "Чёткость изображения. Чем ниже, тем плавнее игра."},
     CHOICES({"432", {"432p", "432p"}}, {"504", {"504p", "504p"}}, {"540", {"540p", "540p"}}, {"576", {"576p", "576p"}}, {"648", {"648p", "648p"}}, {"720", {"720p", "720p"}}), true, NULL, NULL},
    {PAGE_PICTURE, SET_UPSCALER, {"Upscaling", "Масштабирование"},
     {"Sharpens the picture when the resolution is below the screen.", "Делает картинку чётче, когда разрешение ниже экрана."},
     CHOICES({"0", {"Off", "Выкл"}}, {"1", {"FSR Lite", "FSR Lite"}}, {"2", {"FSR Full", "FSR Full"}}, {"3", {"MAKO", "MAKO"}}), false, as_large_as_the_screen, NULL},
    {PAGE_PICTURE, SET_ANTIALIASING, {"Anti-aliasing", "Сглаживание"},
     {"Removes jagged edges.", "Убирает «лесенки» на краях предметов."},
     CHOICES({"0", {"Off", "Выкл"}}, {"1", {"FXAA", "FXAA"}}, {"2", {"SMAA", "SMAA"}}), false, NULL, NULL},
    {PAGE_PICTURE, SET_SHADOWS, {"Shadow quality", "Качество теней"},
     {"Sharpness and distance of shadows. Affects smoothness a lot.", "Чёткость и дальность теней. Сильно влияет на плавность."},
     CHOICES({"1", {"Low", "Низкое"}}, {"2", {"Medium", "Среднее"}}, {"3", {"High", "Высокое"}}), true, NULL, NULL},
    {PAGE_PICTURE, SET_DENSITY, {"World density", "Плотность мира"},
     {"How many small things you see far away and passers-by in the city. Low is smoother.", "Сколько мелочей видно вдали и прохожих в городе. Низкая — плавнее."},
     CHOICES({"1", {"Low", "Низкая"}}, {"2", {"High", "Высокая"}}), false, NULL, NULL},
    {PAGE_PICTURE, SET_DETAILS, {"Detail", "Детализация"},
     {"Movement of hair and clothes, sharpness of distant surfaces.", "Движение волос и одежды, чёткость поверхностей вдали."},
     CHOICES({"1", {"Low", "Низкая"}}, {"2", {"Medium", "Средняя"}}, {"3", {"High", "Высокая"}}), false, NULL, cloth_changed},
    {PAGE_PICTURE, SET_MOTION_BLUR, {"Motion blur", "Размытие в движении"},
     {"Smears the picture in fast motion.", "Смазывает картинку при быстрых движениях."},
     OFF_ON, true, NULL, NULL},
};
const u32 game_item_count = sizeof game_items / sizeof *game_items;
const Words game_note = {"High is as on the PS4", "Высокое — как на PS4"};
