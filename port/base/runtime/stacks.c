#include "stacks.h"

enum { STEP = 4 << 10, ROOM = 1 << 10, WORDS = 8 };
#define MARK 0x57AC4E4D57AC4E4Dull

static bool mark_whole(const u8 *at) {
    const volatile u64 *words = (const volatile u64 *)at;
    u64 changed = 0;
    for (u32 k = 0; k < WORDS; ++k) changed |= words[k] ^ MARK;
    return !changed;
}

void stack_mark(Stack *stack) {
    for (u64 at = 0; at + WORDS * sizeof(u64) <= stack->marked; at += STEP)
        for (u32 k = 0; k < WORDS; ++k) ((volatile u64 *)(stack->low + at))[k] = MARK;
}

__attribute__((noinline)) void stack_mark_own(Stack *stack) {
    stack->low = host_stack(&stack->size);
    stack->marked = (u64)__builtin_frame_address(0) - ROOM - (u64)stack->low;
    stack_mark(stack);
}

bool stack_whole(const Stack *stack) { return mark_whole(stack->low); }

u64 stack_depth(const Stack *stack) {
    for (u64 at = 0; at + WORDS * sizeof(u64) <= stack->marked; at += STEP)
        if (!mark_whole(stack->low + at)) return stack->size - at;
    return 0;
}
