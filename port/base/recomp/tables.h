#pragma once

#include "guest.h"

typedef struct {
    u32 at;
    GuestFn *function;
} GuestCode;

typedef struct {
    u32 at;
    u32 value;
} GuestData;

typedef struct {
    u32 at;
    char *value;
    const char *name;
} GuestImport;

extern const GuestCode guest_code[];
extern const GuestData guest_data[];
extern const GuestImport guest_imports[];
extern const u32 guest_code_count, guest_data_count, guest_import_count;
extern GuestFn *const guest_entry;
extern GuestFn *const guest_init;
