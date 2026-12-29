#pragma once

#include "heard.h"

typedef struct Ready Ready;

Heard *ready_find(Ready **own, const HeardKey *key);
void ready_leave(Ready **own);
void ready_print(void);
