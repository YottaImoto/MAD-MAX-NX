#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { AREAS = 256 };

typedef struct {
    uint64_t start, end;
} Area;

typedef struct {
    Area items[AREAS];
    uint32_t count;
} Areas;

static inline bool areas_add(Areas *areas, uint64_t start, uint64_t end) {
    for (uint32_t k = 0; k < areas->count; ++k) {
        Area *area = &areas->items[k];
        if (end < area->start || start > area->end) continue;
        if (start < area->start) __atomic_store_n(&area->start, start, __ATOMIC_RELEASE);
        if (end > area->end) __atomic_store_n(&area->end, end, __ATOMIC_RELEASE);
        return true;
    }
    if (areas->count == AREAS) return false;
    areas->items[areas->count] = (Area){start, end};
    __atomic_add_fetch(&areas->count, 1, __ATOMIC_RELEASE);
    return true;
}
