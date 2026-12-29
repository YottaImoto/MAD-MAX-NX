#pragma once

#include <stdbool.h>
#include <stdint.h>

void wait_was_late(bool lock, const uint64_t *frame);
void late_waits_print(void);
