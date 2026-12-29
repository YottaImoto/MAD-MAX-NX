.macro part call, from
    mov w0, w21
    ldr x1, [x19]
    ldr x2, [x19, #\from]
    ldr x3, [x19, #24]
    svc \call
.endm
.macro access
    mov w0, w21
    ldr x1, [x19]
    ldp x2, x3, [x19, #24]
    svc 0x73
.endm

.section .rodata.switch_swap, "a", %progbits
.p2align 3
.globl switch_swap
.globl switch_swap_end
switch_swap:
    stp x19, x20, [sp, #-32]!
    stp x21, x22, [sp, #16]
    mov x19, x0
    mov x20, x1
    mov w21, w2
1:  mov w22, wzr
    cbz x20, 5f
    part 0x78, 8
    mov w22, w0
    cbnz w0, 5f
    part 0x77, 16
    mov w22, w0
    cbnz w0, 3f
    access
    mov w22, w0
    cbnz w0, 2f
    add x19, x19, #40
    sub x20, x20, #1
    b 1b
2:  part 0x78, 16
    cbnz w0, 4f
3:  part 0x77, 8
    cbnz w0, 4f
    access
    cbz w0, 5f
4:  brk 0
5:  mov w0, w22
    mov x1, x20
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #32
    ret
switch_swap_end:
