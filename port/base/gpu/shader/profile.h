#pragma once

#include "gcn_recompiler.h"

static inline gcn_profile profile_switch(void) {
    gcn_profile profile;
    gcn_profile_default_metal(&profile);
    profile.support_int8 = profile.support_int16 = profile.support_int64 = profile.support_float16 = false;
    profile.supports_shader_stencil_export = false;
    profile.needs_unorm_fixup = false;
    profile.deko3d = true;
    profile.emulate_absent_lanes = true;
    profile.lower_lane_pointers = true;
    profile.open_table_entries = 16;
    return profile;
}
