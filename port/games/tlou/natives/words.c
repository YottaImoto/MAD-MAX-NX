#include "runtime.h"

#include <ctype.h>
#include <string.h>

enum { TEXTS_KEPT = 0x1A894C8, KEPT = 32, FIRST_KEPT = 0x08, KEPT_SIZE = 8, LONGEST = 256 };

typedef struct {
    const char *from, *to;
} Swap;

GuestFn f_0be4d80_original, f_0be4ed0_original;

static const u32 texts_with_buttons[] = {0x28D4CFF0, 0x45E05B47, 0x50082B44, 0xAE8A5800, 0xB067BCE8, 0xC3BECCB7};
static const Swap texts[] = {{"L3", "Left stick press"}, {"R3", "Right stick press"}, {"L3 button", "Left stick press"}, {"R3 button", "Right stick press"}, {"Кнопка L3", "Нажатие левого стика"}, {"Кнопка R3", "Нажатие правого стика"}};
static const Swap words[] = {{"L1", "L"}, {"R1", "R"}, {"L2", "ZL"}, {"R2", "ZR"}};

static bool names_buttons(u32 number) {
    for (u32 k = 0; k < sizeof texts_with_buttons / sizeof *texts_with_buttons; ++k)
        if (texts_with_buttons[k] == number) return true;
    return false;
}

static const Swap *swap_of(const char *text) {
    for (u32 k = 0; k < sizeof words / sizeof *words; ++k)
        if (!strncmp(text, words[k].from, 2) && !isalnum((u8)text[2])) return &words[k];
    return NULL;
}

static void words_swap(char *text) {
    char out[LONGEST];
    u32 at = 0;
    for (const char *from = text; *from;) {
        const Swap *swap = from == text || !isalnum((u8)from[-1]) ? swap_of(from) : NULL;
        if (at + 2 >= sizeof out) return;
        for (const char *to = swap ? swap->to : (const char[]){*from, 0}; *to; ++to) out[at++] = *to;
        from += swap ? 2 : 1;
    }
    out[at] = 0;
    strcpy(text, out);
}

static void buttons_name(char *text) {
    for (u32 k = 0; k < sizeof texts / sizeof *texts; ++k)
        if (!strcmp(text, texts[k].from)) return (void)strcpy(text, texts[k].to);
    words_swap(text);
}

static void kept_forget(void) {
    for (u32 k = 0; k < KEPT; ++k) SS32((u64)game_image() + TEXTS_KEPT + FIRST_KEPT + k * KEPT_SIZE, 0);
}

GUEST Ret f_0be4d80(u64 table, u64 number, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    static bool by_letter;
    if (buttons_by_letter() != by_letter) by_letter = !by_letter, kept_forget();
    return f_0be4d80_original(table, number, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

GUEST Ret f_0be4ed0(u64 kept, u64 number, u64 text, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (text && buttons_by_letter() && names_buttons((u32)number)) buttons_name((char *)text);
    return f_0be4ed0_original(kept, number, text, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
