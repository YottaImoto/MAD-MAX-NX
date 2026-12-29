#pragma once

#include <vector>

#include "numbers.h"

struct Marks {
    u32 sampled, stored, drawn, changed;
};

enum class Use { Sample, Store, Draw };

struct Written {
    bool data, images;
};

class Hazards {
    static constexpr u32 PAGE = 16, PAGES = 1u << 20, MOST = 96;

    struct Range {
        u64 start, end;
    };

    std::vector<Range> writes, unfetched, fresh_writes, fresh_reads;
    std::vector<u32 *> fresh_marks, fresh_changes;
    std::vector<u32> reads = std::vector<u32>(PAGES);
    u32 epoch = 1, drops = 1;
    bool needed = false, loads = false, reads_all = false, writes_all = false, fresh_all = false, fresh_all_written = false, unfetched_all = false;
    Written written_now = {}, written_before = {};

    static bool meets(const std::vector<Range> &ranges, u64 start, u64 end) {
        for (const Range &range : ranges)
            if (start < range.end && end > range.start) return true;
        return false;
    }

    bool written(u64 start, u64 end) const { return writes_all || meets(writes, start, end); }

    bool read(u64 start, u64 end) const {
        if (reads_all) return true;
        for (u64 page = start >> PAGE; page <= (end - 1) >> PAGE; ++page)
            if (reads[page % PAGES] == epoch) return true;
        return false;
    }

public:
    u64 asked = 0, placed = 0;
    Written behind = {};

    void range(u64 at, u64 size, bool write) {
        if (!size) return;
        needed = needed || written(at, at + size) || (write && read(at, at + size));
        (write ? fresh_writes : fresh_reads).push_back({at, at + size});
        written_now.data |= write;
    }

    void arguments(u64 at, u64 size) {
        range(at, size, false);
        needed = needed || unfetched_all || meets(unfetched, at, at + size);
    }

    void everything(bool write) {
        needed = needed || write || writes_all || !writes.empty();
        fresh_all = true;
        fresh_all_written |= write;
        written_now.data |= write;
    }

    void image(Marks &marks, Use use) {
        needed = needed || marks.stored == epoch || (use != Use::Draw && marks.drawn == epoch) || (use != Use::Sample && marks.sampled == epoch);
        fresh_marks.push_back(use == Use::Sample ? &marks.sampled : use == Use::Store ? &marks.stored : &marks.drawn);
        if (use == Use::Sample) return;
        loads = loads || (use == Use::Store && marks.changed == drops);
        needed = needed || loads;
        fresh_changes.push_back(&marks.changed);
        written_now.images = true;
    }

    void forget(void) {
        fresh_reads.clear();
        fresh_writes.clear();
        fresh_marks.clear();
        fresh_changes.clear();
        needed = loads = fresh_all = fresh_all_written = false;
        written_now = {};
    }

    void passed(bool whole = true, bool dropped = true) {
        if (whole) unfetched.clear();
        else unfetched.insert(unfetched.end(), writes.begin(), writes.end());
        unfetched_all = !whole && (unfetched_all || writes_all);
        writes.clear();
        reads_all = writes_all = false;
        behind = {written_before.data || loads, written_before.images};
        written_before = {};
        drops += dropped || behind.data;
        ++epoch;
        ++placed;
    }

    bool take(bool force, bool whole = true, bool dropped = true) {
        ++asked;
        bool now = force || needed || writes.size() > MOST;
        if (now) passed(whole, dropped);
        for (const Range &range : fresh_reads)
            for (u64 page = range.start >> PAGE; page <= (range.end - 1) >> PAGE; ++page) reads[page % PAGES] = epoch;
        writes.insert(writes.end(), fresh_writes.begin(), fresh_writes.end());
        for (u32 *mark : fresh_marks) *mark = epoch;
        for (u32 *mark : fresh_changes) *mark = drops;
        reads_all |= fresh_all;
        writes_all |= fresh_all_written;
        written_before = {written_before.data || written_now.data, written_before.images || written_now.images};
        forget();
        return now;
    }
};
