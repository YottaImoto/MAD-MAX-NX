#include "runtime.h"
#include "tables.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    const char *name;
    const char *bin_path;
    u8 *image;
    u32 image_size;
    u32 image_bytes;
    const GuestCode *code;
    u32 code_count;
    const GuestData *data;
    u32 data_count;
    const GuestImport *imports;
    u32 import_count;
    GuestFn *init_fn;
    GuestFn *start_fn;
    GuestFn *stop_fn;
    bool loaded;
} StaticPrx;

__attribute__((weak)) StaticPrx *game_prx_modules(u32 *count) {
    *count = 0;
    return NULL;
}

static const char *base_name(const char *path) {
    const char *s = strrchr(path, '/');
    const char *b = strrchr(path, '\\');
    if (b && (!s || b > s)) s = b;
    return s ? s + 1 : path;
}

static bool load_prx(StaticPrx *m) {
    if (m->loaded) return true;
    FILE *f = fopen(m->bin_path, "rb");
    if (!f) {
        say("prx: cannot open %s", m->bin_path);
        return false;
    }
    size_t got = fread(m->image, 1, m->image_bytes, f);
    fclose(f);
    if (got != m->image_bytes) {
        say("prx: short read %s (%zu of %u)", m->bin_path, got, m->image_bytes);
        return false;
    }
    for (u32 k = 0; k < m->data_count; ++k) *(u64p *)(m->image + m->data[k].at) = (u64)m->image + m->data[k].value;
    for (u32 k = 0; k < m->code_count; ++k) *(u64p *)(m->image + m->code[k].at) = (u64)m->code[k].function;
    for (u32 k = 0; k < m->import_count; ++k) *(u64p *)(m->image + m->imports[k].at) = (u64)m->imports[k].value;
    m->loaded = true;
    say("prx: loaded %s (%u KB, %u code, %u imports)", m->name, m->image_size >> 10, m->code_count, m->import_count);
    if (m->init_fn) guest_call(m->init_fn, 0, 0, 0, 0);
    return true;
}

i32 IMPORT(sceKernelLoadStartModule)(const char *path, u64 args, const void *argp, u32 flags, const void *opt, i32 *res) {
    (void)flags;
    (void)opt;
    u32 count = 0;
    StaticPrx *list = game_prx_modules(&count);
    const char *bn = path ? base_name(path) : "";
    for (u32 k = 0; k < count; ++k) {
        if (!strcasecmp(list[k].name, bn)) {
            if (!load_prx(&list[k])) return SCE_ERROR(GUEST_ENOENT);
            i32 start_res = 0;
            if (list[k].start_fn) start_res = (i32)guest_call(list[k].start_fn, args, (u64)argp, 0, 0).rax;
            if (res) *res = start_res;
            say("prx: started %s -> handle %u, res %d", list[k].name, k + 1, start_res);
            return (i32)(k + 1);
        }
    }
    say("module %s refused", path ? path : "(null)");
    return SCE_ERROR(GUEST_ENOENT);
}

i32 IMPORT(sceKernelStopUnloadModule)(i32 handle, u64 args, const void *argp, u32 flags, const void *opt, i32 *res) {
    (void)flags;
    (void)opt;
    u32 count = 0;
    StaticPrx *list = game_prx_modules(&count);
    if (handle >= 1 && (u32)handle <= count) {
        StaticPrx *m = &list[handle - 1];
        i32 stop_res = 0;
        if (m->loaded && m->stop_fn) stop_res = (i32)guest_call(m->stop_fn, args, (u64)argp, 0, 0).rax;
        if (res) *res = stop_res;
        return 0;
    }
    if (res) *res = 0;
    return 0;
}

i32 IMPORT(nid_module_stop)(void) { return 0; }
