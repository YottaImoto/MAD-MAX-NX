#pragma once

#ifdef __cplusplus
#include "common/types.h"
extern "C" {
#include "host.h"
}
#elif defined(__aarch64__)
#include "guest.h"
#include "host.h"
#else
#include <stdbool.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t i8;
typedef int16_t i16;
typedef int32_t i32;
typedef int64_t i64;
#include "host.h"
#endif
