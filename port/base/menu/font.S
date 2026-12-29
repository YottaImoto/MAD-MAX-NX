#ifdef __APPLE__
.const_data
.globl _menu_font, _sign_font
#else
.section .rodata.menu_font, "a"
.globl menu_font, sign_font
.hidden menu_font
.hidden sign_font
#define _menu_font menu_font
#define _sign_font sign_font
#endif
.p2align 4
_menu_font:
.incbin "roboto/Roboto-Medium.ttf"
.p2align 4
_sign_font:
.incbin "kenney/kenney_input_nintendo_switch.ttf"
