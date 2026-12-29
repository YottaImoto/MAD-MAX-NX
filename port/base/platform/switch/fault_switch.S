#define VECTORS 512
#define SAVED 144
#define SLOW 40
#define TRIES 8
#define LINES_OF_64 4

.macro vectors operation
    \operation q8, q9, [x4, #256]
    \operation q10, q11, [x4, #288]
    \operation q12, q13, [x4, #320]
    \operation q14, q15, [x4, #352]
.endm

.macro lost_vectors operation
    \operation q0, q1, [x4, #0]
    \operation q2, q3, [x4, #32]
    \operation q4, q5, [x4, #64]
    \operation q6, q7, [x4, #96]
    \operation q16, q17, [x4, #128]
    \operation q18, q19, [x4, #160]
    \operation q20, q21, [x4, #192]
    \operation q22, q23, [x4, #224]
    \operation q24, q25, [x4, #384]
    \operation q26, q27, [x4, #416]
    \operation q28, q29, [x4, #448]
    \operation q30, q31, [x4, #480]
.endm

.section .text.__wrap___libnx_exception_entry, "ax", %progbits
.p2align 2
.globl __wrap___libnx_exception_entry
.type __wrap___libnx_exception_entry, %function
__wrap___libnx_exception_entry:
    mrs x5, cntpct_el0
    adrp x4, fault_vectors
    add x4, x4, :lo12:fault_vectors
    lost_vectors stp
    mrs x2, cntpct_el0
    vectors stp
    sub x2, x2, x5
    mov x3, sp
    mov sp, x4
    sub sp, sp, #SAVED
    stp x0, x1, [sp, #0]
    stp x3, x30, [sp, #16]
    stp x9, x10, [sp, #32]
    stp x11, x12, [sp, #48]
    stp x13, x14, [sp, #64]
    stp x15, x16, [sp, #80]
    stp x17, x18, [sp, #96]
    str x29, [sp, #112]
    mrs x10, fpcr
    mrs x11, fpsr
    stp x10, x11, [sp, #128]
    bl switch_fault
    mov w2, w0
    ldp x10, x11, [sp, #128]
    msr fpcr, x10
    msr fpsr, x11
    ldp x0, x1, [sp, #0]
    ldp x3, x30, [sp, #16]
    ldp x9, x10, [sp, #32]
    ldp x11, x12, [sp, #48]
    ldp x13, x14, [sp, #64]
    ldp x15, x16, [sp, #80]
    ldp x17, x18, [sp, #96]
    ldr x29, [sp, #112]
    add x4, sp, #SAVED
    mov sp, x3
    mov w7, #TRIES
    vectors ldp
1:
    mrs x5, cntpct_el0
    lost_vectors ldp
    mrs x6, cntpct_el0
    sub x6, x6, x5
    sub w7, w7, #1
    cmp x6, #SLOW
    ccmp w7, #0, #4, hi
    b.ne 1b
    cbz w2, 2f
    mov w0, wzr
    svc 0x28
2:
    b __real___libnx_exception_entry
.size __wrap___libnx_exception_entry, . - __wrap___libnx_exception_entry

.section .text.switch_memory_clear, "ax", %progbits
.p2align 4
.globl switch_memory_clear
.type switch_memory_clear, %function
switch_memory_clear:
    mrs x2, cntpct_el0
    fmov d16, x2
    mrs x3, dczid_el0
    cmp x3, #LINES_OF_64
    b.ne 2f
1:
    dc zva, x0
    add x0, x0, #64
    subs x1, x1, #64
    b.ne 1b
    b 3f
2:
    stp xzr, xzr, [x0]
    stp xzr, xzr, [x0, #16]
    stp xzr, xzr, [x0, #32]
    stp xzr, xzr, [x0, #48]
    add x0, x0, #64
    subs x1, x1, #64
    b.ne 2b
3:
    fmov x3, d16
    cmp x2, x3
    cset w0, eq
    ret
.size switch_memory_clear, . - switch_memory_clear

.section .bss.fault_stack, "aw", %nobits
.p2align 6
.space 0x10000
fault_vectors:
.space VECTORS
