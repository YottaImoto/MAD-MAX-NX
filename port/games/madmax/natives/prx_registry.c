#include "../../../base/runtime/runtime.h"
#include "../../../base/recomp/tables.h"

#include "eff_image_start.h"
#include "eff_regions.h"
#include "frag_image_start.h"
#include "frag_regions.h"
#include "guif_image_start.h"
#include "guif_regions.h"
#include "guix_image_start.h"
#include "guix_regions.h"
#include "io_image_start.h"
#include "io_regions.h"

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

#define DECL_PRX(p)                                                                                                    \
    extern u8 p##guest_image[];                                                                                        \
    extern const GuestCode p##guest_code[];                                                                            \
    extern const GuestData p##guest_data[];                                                                            \
    extern const GuestImport p##guest_imports[];                                                                       \
    extern const u32 p##guest_code_count, p##guest_data_count, p##guest_import_count;                                  \
    extern GuestFn *const p##guest_init, *const p##guest_start, *const p##guest_stop;

DECL_PRX(eff_)
DECL_PRX(frag_)
DECL_PRX(guif_)
DECL_PRX(guix_)
DECL_PRX(io_)

/* Real module_start(size_t args, void *argp) in each Fragments PRX: *(void**)argp = fragment_table; return 0; */
GuestFn eff_f_0000410, frag_f_0000590, guif_f_00003a0, guix_f_0000490, io_f_0000160;

#define ENTRY_PRX(fname, p, P)                                                                                         \
    {fname, "romfs:/" #p "image.bin", p##guest_image, P##GUEST_IMAGE_SIZE, P##GUEST_IMAGE_BYTES, p##guest_code,        \
     0, p##guest_data, 0, p##guest_imports, 0, NULL, NULL, NULL, false}

static StaticPrx modules[] = {
    ENTRY_PRX("EffectFragments_F.prx", eff_, EFF_),
    ENTRY_PRX("FragmentBundle_F.prx", frag_, FRAG_),
    ENTRY_PRX("GuiFragmentBundle_F.prx", guif_, GUIF_),
    ENTRY_PRX("GuiXvmFragments_F.prx", guix_, GUIX_),
    ENTRY_PRX("IOFragments_F.prx", io_, IO_),
};

StaticPrx *game_prx_modules(u32 *count) {
    static bool initialized;
    if (!initialized) {
        initialized = true;
#define FILL(i, p, startfn)                                                                                            \
    modules[i].code_count = p##guest_code_count;                                                                       \
    modules[i].data_count = p##guest_data_count;                                                                       \
    modules[i].import_count = p##guest_import_count;                                                                   \
    modules[i].init_fn = p##guest_init;                                                                                \
    modules[i].start_fn = startfn;                                                                                     \
    modules[i].stop_fn = NULL;
        FILL(0, eff_, eff_f_0000410)
        FILL(1, frag_, frag_f_0000590)
        FILL(2, guif_, guif_f_00003a0)
        FILL(3, guix_, guix_f_0000490)
        FILL(4, io_, io_f_0000160)
#undef FILL
    }
    *count = sizeof modules / sizeof *modules;
    return modules;
}
