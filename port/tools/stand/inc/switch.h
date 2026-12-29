#pragma once
#include <malloc/malloc.h>
#include <stdint.h>
#include <time.h>
typedef uint32_t _LOCK_T;
typedef struct { uint32_t lock, thread_tag, counter; } _LOCK_RECURSIVE_T;
#ifdef __cplusplus
extern "C" {
#endif
#include "switch/types.h"
#include "switch/result.h"
#include "switch/arm/counter.h"
static inline u64 stand_tick(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 12 / 625; }
#define armGetSystemTick stand_tick
#include "switch/arm/cache.h"
#include "switch/kernel/svc.h"
#include "switch/kernel/mutex.h"
#include "switch/kernel/event.h"
#include "switch/nvidia/gpu.h"
#include "switch/nvidia/ioctl.h"
#include "switch/nvidia/map.h"
#include "switch/nvidia/fence.h"
#include "switch/nvidia/address_space.h"
#include "switch/nvidia/channel.h"
#include "switch/nvidia/gpu_channel.h"
#include "switch/nvidia/gpu.h"
#include "switch/nvidia/types.h"
#include "switch/nvidia/graphic_buffer.h"
#include "switch/display/native_window.h"
#include "switch/services/nv.h"
#ifdef __cplusplus
}
#endif
