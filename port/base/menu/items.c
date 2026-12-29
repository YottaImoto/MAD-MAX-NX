#include "../gpu/pm4/render.h"
#include "menu.h"

static bool gyro_off(void) { return !option(SET_GYRO); }
static bool frames_missing(void) { return !render_makes_frames(); }

const MenuItem base_items[] = {
    {PAGE_PICTURE, SET_FRAME_LIMIT, {"Frame rate", "Частота кадров"},
     {"30 is steady. 60 is smoother when the console keeps up.", "30 — ровно и стабильно. 60 — плавнее, если консоль успевает."},
     CHOICES({"30", {0}}, {"60", {0}}), false, NULL, NULL},
    {PAGE_PICTURE, SET_FRAME_GENERATION, {"Frame generation", "Генерация кадров"},
     {"Adds a frame between every two. Quality is heavier for the GPU. Needs Lossless Scaling files in config/lsfg.", "Вставляет кадр между каждыми двумя. «Качество» тяжелее для видеочипа. Нужны файлы Lossless Scaling в config/lsfg."},
     CHOICES({"0", {"Off", "Выкл"}}, {"1", {"Performance", "Производительность"}}, {"2", {"Quality", "Качество"}}), true, frames_missing, NULL},
    {PAGE_CONTROLS, SET_RUMBLE, {"Vibration", "Вибрация"},
     {"Strength of the controller rumble.", "Сила отдачи контроллера."},
     CHOICES({"0", {"Off", "Выкл"}}, {"1", {"Weak", "Слабая"}}, {"2", {"Medium", "Средняя"}}, {"3", {"Strong", "Сильная"}}), false, NULL, NULL},
    {PAGE_CONTROLS, SET_GYRO, {"Gyro aiming", "Гироскоп"},
     {"Fine-tune your aim by moving the console while holding ZL.", "Доводите прицел движением консоли, удерживая ZL."},
     OFF_ON, false, NULL, NULL},
    {PAGE_CONTROLS, SET_GYRO_SPEED, {"Gyro sensitivity", "Чувствительность гироскопа"},
     {"How fast the aim follows the movement.", "Насколько быстро прицел следует за движением."},
     CHOICES({"1", {"Low", "Низкая"}}, {"2", {"Medium", "Средняя"}}, {"3", {"High", "Высокая"}}), false, gyro_off, NULL},
    {PAGE_CONTROLS, SET_BUTTONS, {"Buttons", "Кнопки"},
     {"Button layout and icons in hints.", "Расположение кнопок и значки в подсказках."},
     CHOICES({"nintendo", {"Nintendo", "Nintendo"}}, {"ps4", {"PS4", "PS4"}}), false, NULL, icons_changed},
};
const u32 base_item_count = sizeof base_items / sizeof *base_items;
