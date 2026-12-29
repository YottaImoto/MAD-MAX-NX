#pragma once

#include "runtime.h"

typedef struct Stack {
    u8 *low;
    u64 size, marked, depth;
} Stack;

void stack_mark(Stack *stack);
void stack_mark_own(Stack *stack);
bool stack_whole(const Stack *stack);
u64 stack_depth(const Stack *stack);
Stack fibers_deepest(void);
void stacks_print(void);
