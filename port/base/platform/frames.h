#pragma once

#include "host.h"

static void frames_walk(HostPlace *place, uint64_t pc, uint64_t link, uint64_t frame) {
    place->at[0] = pc;
    place->at[1] = link;
    place->count = 2;
    while (place->count < HOST_FRAMES && frame && !(frame & 15) && host_readable(frame)) {
        uint64_t next = ((const uint64_t *)frame)[0], back = ((const uint64_t *)frame)[1];
        if (!back) return;
        place->at[place->count++] = back;
        if (next <= frame) return;
        frame = next;
    }
}
