#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t storage[8];
} SystemMap;

uint32_t system_window_reserve(void *device, uint64_t size, uint64_t *gpu);
uint32_t system_chunk_map(void *device, SystemMap *map, void *cpu, uint32_t size, uint64_t gpu);
void system_cache_flush(const void *at, uint64_t size);
void system_cache_clean(const void *at, uint64_t size);
void *system_window(void);
uint32_t system_gpu_notice(void);
void *system_queue_commands(void *queue, uint32_t size);
uint32_t system_full_waits(void);
void commands_sent(uint64_t at, uint32_t count, uint32_t flags);
bool system_gpu_problem(char *text, size_t size);
uint64_t system_build(void);

void block_known(uint32_t handle, const void *cpu, uint32_t size);
void block_forgotten(uint32_t handle);
void block_mapped(uint32_t handle, uint64_t gpu);
void block_unmapped(uint64_t gpu);

#ifdef __cplusplus
}
#endif
