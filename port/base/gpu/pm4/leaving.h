#pragma once

#include <algorithm>
#include <deque>
#include <vector>

#include "filled.h"
#include "host.h"
#include "painted.h"
#include "render.h"
#include "tiling.h"

extern u64 batch_number;
extern Filled filled;

bool guest_present(u64 at, u64 size);
u64 batch_done(void);
void batch_wait(u64 number);

template <typename Lent, typename Image>
class Leaving {
    static constexpr u64 MOST = 8 << 20, PIECE = 64 << 10, ALIGN = 256, FRAME_NS = 1500000;
    static constexpr u32 ROWS = 8, TOGETHER = 8;

    struct Copy {
        Surface surface;
        Level levels[MAX_LEVELS];
        Painted painted;
        u64 address, bytes, order, print, batch, size;
        Lent lent;
        u32 level, slice, row;
        bool dropped;

        bool meets(u64 at, u64 room) const { return at < address + bytes && at + room > address; }
    };

    using Look = u64 (*)(u64 at, u64 size);
    using Around = std::vector<Image *> (*)(u64 at, u64 size);

    Look touched, fingerprint;
    Around unchanged;
    std::deque<Copy> copies;
    std::vector<u8> piece;
    u64 held = 0;

    bool is_newest(const Copy &copy) const {
        if (copy.dropped || touched(copy.address, copy.bytes) != copy.order || !guest_present(copy.address, copy.bytes)) return false;
        return fingerprint(copy.address, copy.bytes) == copy.print;
    }

    bool lay_out(Copy &copy, u64 until) {
        for (; copy.level < copy.surface.levels; ++copy.level, copy.slice = 0) {
            const Level &level = copy.levels[copy.level];
            u64 line = line_of(copy.surface, level);
            u32 most = std::max<u32>((u32)(PIECE / (line * ROWS)), 1) * ROWS;
            for (; copy.slice < level.slices; ++copy.slice, copy.row = 0) {
                if (!copy.painted.has(copy.level, copy.slice)) continue;
                const u8 *from = lent_data(copy.lent) + start_of(copy.surface, copy.levels, copy.level) + line * level.rows * copy.slice;
                for (u32 rows; copy.row < level.rows; copy.row += rows) {
                    if (host_now() >= until) return false;
                    rows = std::min(most, level.rows - copy.row);
                    piece.assign(from + line * copy.row, from + line * (copy.row + rows));
                    surface_write_rows(&copy.surface, &level, (u8 *)copy.address, copy.slice, piece.data(), line, copy.row, rows);
                }
            }
        }
        return true;
    }

    bool write(Copy &copy, u64 until) {
        std::vector<Image *> others = unchanged(copy.address, copy.bytes);
        bool whole = lay_out(copy, until);
        render_job();
        copy.print = fingerprint(copy.address, copy.bytes);
        for (Image *other : others) other->print = fingerprint(other->address, other->bytes);
        return whole;
    }

    bool advance(u64 until) {
        Copy &copy = copies.front();
        bool newest = is_newest(copy);
        if (newest && !write(copy, until)) return false;
        ++(newest ? laid : thrown);
        held -= copy.size;
        memory_return(copy.lent);
        copies.pop_front();
        return true;
    }

public:
    u64 laid = 0, thrown = 0, hurried = 0;

    Leaving(Look touched, Look fingerprint, Around unchanged) : touched(touched), fingerprint(fingerprint), unchanged(unchanged) {}

    static u64 line_of(const Surface &surface, const Level &level) { return (u64)level.columns * surface.bits / 8; }
    static u64 start_of(const Surface &surface, const Level *levels, u32 level) {
        u64 at = 0;
        for (u32 k = 0; k < level; ++k) at += (line_of(surface, levels[k]) * levels[k].rows * levels[k].slices + ALIGN - 1) & ~(ALIGN - 1);
        return at;
    }

    bool add(const Image *image, Lent *lent) {
        u64 size = start_of(image->surface, image->levels, image->surface.levels);
        if (copies.size() == TOGETHER || (held && held + size > MOST) || !memory_lend(size, lent)) return false;
        Copy copy = {.surface = image->surface, .painted = image->painted, .address = image->address, .bytes = image->bytes, .order = image->order, .print = fingerprint(image->address, image->bytes), .batch = batch_number, .size = size, .lent = *lent};
        std::copy(std::begin(image->levels), std::end(image->levels), copy.levels);
        copies.push_back(copy);
        held += size;
        filled.wrote(copy.address, copy.bytes);
        return true;
    }

    void step(void) {
        u64 until = host_now() + FRAME_NS;
        while (!copies.empty() && copies.front().batch <= batch_done() && host_now() < until)
            if (!advance(until)) return;
    }

    void finish(u64 at, u64 size) {
        u64 before = hurried;
        while (std::any_of(copies.begin(), copies.end(), [&](const Copy &copy) { return copy.meets(at, size); })) {
            batch_wait(copies.front().batch);
            advance(~0ull);
            ++hurried;
        }
        if (hurried != before) render_submit();
    }

    void written(u64 at, u64 size) {
        for (Copy &copy : copies) copy.dropped |= copy.meets(at, size);
    }
};
