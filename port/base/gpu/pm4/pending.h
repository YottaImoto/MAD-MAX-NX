#pragma once

#include <algorithm>
#include <deque>
#include <iterator>
#include <vector>

#include "numbers.h"

class Pending {
    static constexpr u32 PAGE = 16, PAGES = 1u << 20, PIECE = 14, SLOTS = 32, KEEP = 4096;

    struct Write {
        u64 at, end, batch;
        std::vector<u8> known;
    };
    struct Span {
        u64 start, end;
    };

    std::deque<Write> writes;
    Write coming = {};
    std::vector<u32> pages = std::vector<u32>(PAGES);
    Span calm[SLOTS] = {};
    u64 mappings = 0;

    const Write *find(u64 at, u64 size, u64 done) {
        if (is_calm(at, size)) return nullptr;
        u64 end = at + size, low = at >> PIECE << PIECE, high = low + (1ull << PIECE);
        if (is_near(at, size, done))
            for (auto write = writes.rbegin(); write != writes.rend() && write->batch > done; ++write) {
                if (at < write->end && end > write->at) return &*write;
                if (write->end <= at) low = std::max(low, write->end);
                else high = std::min(high, write->at);
            }
        if (end <= high) calm[(at >> PIECE) % SLOTS] = {low, high};
        return nullptr;
    }

public:
    void mapped(u64 version) {
        if (version == mappings) return;
        std::fill(std::begin(calm), std::end(calm), Span{});
        mappings = version;
    }

    bool is_calm(u64 at, u64 size) const {
        const Span &span = calm[(at >> PIECE) % SLOTS];
        return at >= span.start && at < span.end && size <= span.end - at;
    }

    bool is_near(u64 at, u64 size, u64 done) const {
        for (u64 page = at >> PAGE; page <= (at + size - 1) >> PAGE; ++page)
            if (pages[page % PAGES] > done) return true;
        return false;
    }

    void write(u64 at, u64 size, u64 batch) {
        for (u64 page = at >> PAGE; page <= (at + size - 1) >> PAGE; ++page) pages[page % PAGES] = (u32)batch;
        for (Span &span : calm)
            if (at < span.end && at + size > span.start) span = {};
        bool expected = coming.at == at && coming.end == at + size;
        writes.push_back({at, at + size, batch, expected ? std::move(coming.known) : std::vector<u8>()});
        coming = {};
    }

    void finished(u64 done) {
        while (!writes.empty() && writes.front().batch <= done) writes.pop_front();
    }

    u64 batch(u64 at, u64 size, u64 done) {
        const Write *write = find(at, size, done);
        return write ? write->batch : 0;
    }

    const void *latest(u64 at, u64 size, u64 done) {
        const Write *write = find(at, size, done);
        if (!write) return (const void *)at;
        return !write->known.empty() && at >= write->at && at + size <= write->end ? write->known.data() + (at - write->at) : nullptr;
    }

    void copying(u64 to, u64 from, u64 size, u64 done) {
        const u8 *data = size <= KEEP ? (const u8 *)latest(from, size, done) : nullptr;
        if (data) coming = {to, to + size, 0, std::vector<u8>(data, data + size)};
    }
};
