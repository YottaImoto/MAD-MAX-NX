#pragma once

#include <algorithm>
#include <string.h>
#include <unordered_map>
#include <vector>

#include "gcn_recompiler.h"
#include "render.h"
#include "ways.h"

struct LateRange {
    u64 at, size;
};

bool guest_present(u64 at, u64 size);
const void *guest_latest(u64 at, u64 size);

template <typename Stage>
class Late {
    static constexpr u32 ALONE = 8, ALONE_SOONER = 64, MOST_BUFFERS = 10, MOST_BONES = 32, BONE_SIZE = 48, BONE_SHIFT = 22, MANY = 65536;
    static constexpr u32 PAGE = 12, HITS = 256, ROLLS = 4, RECENT = 64, MOST_GONE = 32;
    static constexpr u64 KEEP = 60, KEEP_SOONER = 4, KEEP_CLOTH = 4, LIFE = 1, REST = 4;

    struct Table {
        u64 at, frame;
        u32 users;
        std::vector<u8> bytes;
    };

    struct Piece {
        Stage stage;
        u32 groups[4];
        LateRange counts, positions, weights, out;
        Table *moving[SKIN_MOVES];
        u64 key, frame, print, moving_at[SKIN_MOVES], moving_size[SKIN_MOVES], *drawn;
        u32 tables, moves;
        bool waits, called, dropped, placed;

        u64 end(void) const { return out.at + out.size; }
    };

    struct Copies {
        u64 frame;
        u32 count;
    };

    struct Cloth {
        Stage stage;
        u32 groups[4];
        LateRange out;
        u64 key, frame, phase;
        bool waits;

        bool meets(u64 at, u64 size) const { return at < out.at + out.size && at + size > out.at; }
    };

    struct Row {
        u64 at, end, body;
        Piece *piece;
    };

    struct Roll {
        u64 frame, low, high;
        u32 gone;
        std::vector<u64> starts;
        std::vector<u32> order;
        std::vector<Row> rows;

        Row &at(size_t place) { return rows[order[place]]; }
    };

    Roll rolls[ROLLS] = {};
    std::vector<Piece *> spare, called;
    std::vector<Table *> tables, spare_tables;
    Table *recent[RECENT] = {};
    std::vector<Cloth *> cloths, spare_cloths, called_cloths;
    std::unordered_map<u64, u64> worn;
    std::vector<LateRange> writing;
    std::unordered_map<u64, u64> drawn;
    std::unordered_map<u64, Copies> copies;
    std::vector<u8> numbers, loads;
    Piece *hits[HITS] = {};
    u64 low = ~0ull, high = 0, cloth_low = ~0ull, cloth_high = 0;
    u32 alone = 0, made = 0;

    static u64 ends(const void *bytes, u64 size) {
        u64 first, last;
        memcpy(&first, bytes, 8);
        memcpy(&last, (const u8 *)bytes + size - 8, 8);
        return first * 0x9E3779B97F4A7C15ull ^ last;
    }

    static u64 print_of(const void *numbers, const Piece &piece) { return ends(numbers, piece.counts.size) * 31 ^ ends((const void *)piece.positions.at, piece.positions.size); }

    static void copy(const LateRange &range, std::vector<u8> *out) { out->assign((const u8 *)range.at, (const u8 *)range.at + range.size); }

    void shelve(Piece *piece) {
        for (Table *&table : piece->moving) {
            if (table && !--table->users) spare_tables.push_back(table);
            table = nullptr;
        }
        spare.push_back(piece);
    }

    Piece *take(void) {
        if (spare.empty()) return ++made, new Piece();
        Piece *piece = spare.back();
        spare.pop_back();
        return piece;
    }

    Table *table_of(const LateRange &range, const u8 *latest) {
        Table *&last = recent[(range.at >> 6) % RECENT];
        if (last && last->users && last->at == range.at && last->frame == gpu_frame && last->bytes.size() == range.size && !memcmp(last->bytes.data(), latest, range.size)) return ++last->users, last;
        if (spare_tables.empty()) tables.push_back(new Table()), spare_tables.push_back(tables.back());
        last = spare_tables.back();
        spare_tables.pop_back();
        last->at = range.at;
        last->frame = gpu_frame;
        last->users = 1;
        last->bytes.assign(latest, latest + range.size);
        return last;
    }

    static bool is_calm(const LateRange &range) { return guest_latest(range.at, range.size) == (const void *)range.at; }

    bool bones_fit(const Piece &piece) const {
        const u32 *counted = (const u32 *)numbers.data(), *weighed = (const u32 *)loads.data();
        u64 bones = ~0ull;
        for (u32 k = 0; k < piece.tables; ++k) bones = bones < piece.moving_size[k] / BONE_SIZE ? bones : piece.moving_size[k] / BONE_SIZE;
        for (u64 k = 0; k < numbers.size() / 8; ++k) {
            u32 count = counted[2 * k], from = counted[2 * k + 1];
            if (count > MOST_BONES || from + 4ull * count > loads.size()) return false;
            for (u32 n = 0; n < count; ++n)
                if (weighed[from / 4 + n] >> BONE_SHIFT >= bones) return false;
        }
        return true;
    }

    bool hold(Piece &piece) {
        for (const LateRange &range : {piece.counts, piece.positions, piece.weights, piece.out})
            if (!guest_present(range.at, range.size)) return false;
        if (!is_calm(piece.counts) || !is_calm(piece.weights)) return false;
        copy(piece.counts, &numbers);
        copy(piece.weights, &loads);
        if (print_of(numbers.data(), piece) != piece.print || !bones_fit(piece)) return false;
        piece.stage.held[0] = {piece.counts.at, &numbers};
        piece.stage.held[1] = {piece.weights.at, &loads};
        for (u32 k = 0; k < SKIN_MOVES; ++k) piece.stage.held[2 + k] = {piece.moving_at[k], k < piece.moves && piece.moving[k] ? &piece.moving[k]->bytes : nullptr};
        return true;
    }

    static size_t from(const Roll &roll, u64 at) { return (size_t)(std::lower_bound(roll.starts.begin(), roll.starts.end(), at) - roll.starts.begin()); }

    static void tighten(Roll &roll) {
        size_t kept = 0;
        for (size_t place = 0; place < roll.starts.size(); ++place)
            if (roll.at(place).piece) roll.starts[kept] = roll.starts[place], roll.order[kept++] = roll.order[place];
        roll.starts.resize(kept);
        roll.order.resize(kept);
        roll.gone = 0;
        roll.low = kept ? roll.starts[0] : ~0ull;
        if (!kept) roll.high = 0;
    }

    template <typename Work>
    void each(u64 at, u64 size, Work work) {
        for (Roll &roll : rolls) {
            if (at >= roll.high || at + size <= roll.low) continue;
            if (roll.gone >= MOST_GONE) tighten(roll);
            size_t place = from(roll, at), count = roll.starts.size();
            if (place == count || roll.starts[place] != at || !roll.at(place).piece) {
                size_t before = place;
                while (before && !roll.at(before - 1).piece) --before;
                if (before && roll.at(before - 1).end > at) place = before - 1;
            }
            for (; place < count && roll.starts[place] < at + size; ++place)
                if (Row &row = roll.at(place); row.piece) work(roll, row);
        }
    }

    void drop(Roll &roll, Row &row) {
        Piece *piece = row.piece;
        ++roll.gone;
        row.piece = nullptr;
        piece->placed = false;
        if (piece->called) piece->dropped = true;
        else shelve(piece);
    }

    void empty(Roll &roll) {
        for (Row &row : roll.rows)
            if (row.piece) drop(roll, row);
        roll.starts.clear();
        roll.order.clear();
        roll.rows.clear();
        roll.low = ~0ull, roll.high = 0;
        roll.gone = 0;
    }

    Roll &roll_of(u64 frame) {
        Roll *oldest = rolls;
        for (Roll &roll : rolls) {
            if (roll.frame == frame) return roll;
            if (roll.frame < oldest->frame) oldest = &roll;
        }
        empty(*oldest);
        oldest->frame = frame;
        return *oldest;
    }

    void put(Piece *piece, u64 body) {
        u64 at = piece->out.at, end = piece->end();
        for (Roll &roll : rolls) {
            if (at >= roll.high || at < roll.low) continue;
            size_t old = from(roll, at);
            if (old < roll.starts.size() && roll.starts[old] == at && roll.at(old).piece) drop(roll, roll.at(old));
        }
        Roll &roll = roll_of(piece->frame);
        size_t place = from(roll, at), next = place + 1, last = next;
        if (place == roll.starts.size() || roll.starts[place] != at) roll.starts.insert(roll.starts.begin() + (ptrdiff_t)place, at), roll.order.insert(roll.order.begin() + (ptrdiff_t)place, 0);
        else --roll.gone;
        roll.order[place] = (u32)roll.rows.size();
        roll.rows.push_back({at, end, body, piece});
        while (last < roll.starts.size() && roll.starts[last] < end && !roll.at(last).piece) ++last;
        roll.gone -= (u32)(last - next);
        roll.starts.erase(roll.starts.begin() + (ptrdiff_t)next, roll.starts.begin() + (ptrdiff_t)last);
        roll.order.erase(roll.order.begin() + (ptrdiff_t)next, roll.order.begin() + (ptrdiff_t)last);
        roll.low = std::min(roll.low, at);
        roll.high = std::max(roll.high, end);
        piece->placed = true;
    }


    void seen_drawn(Piece *piece) {
        *piece->drawn = gpu_frame;
        if (!piece->waits) return;
        if (piece->frame < gpu_frame) return void(++closed);
        if (alone == (ways.sooner ? ALONE_SOONER : ALONE)) call_all(piece->frame);
        else if (ways.sooner) ++alone, call_body(*piece);
        else ++alone, ++made_alone, call(piece);
    }

    bool is_made(const LateRange &range) const {
        return range.at < cloth_high && range.at + range.size > cloth_low && first_of(range);
    }

    const Cloth *first_of(const LateRange &out) const {
        for (const Cloth *cloth : cloths)
            if (cloth->frame == gpu_frame && cloth->meets(out.at, out.size)) return cloth;
        return nullptr;
    }

    void wear(u64 at, u64 size) {
        if (at >= cloth_high || at + size <= cloth_low) return;
        for (Cloth *cloth : cloths) {
            if (!cloth->meets(at, size)) continue;
            worn[cloth->key] = gpu_frame;
            if (!cloth->waits || cloth->frame < gpu_frame) continue;
            cloth->waits = false;
            ++cloth_worn;
            called_cloths.push_back(cloth);
        }
    }

    void call(Piece *piece) {
        for (u32 k = 0; k < piece->moves; ++k)
            if (!piece->moving[k]) wear(piece->moving_at[k], piece->moving_size[k]);
        piece->waits = false;
        piece->called = true;
        called.push_back(piece);
    }

    void call_body(const Piece &body) {
        Roll &roll = roll_of(body.frame);
        for (size_t place = 0; place < roll.order.size(); ++place)
            if (Row &row = roll.at(place); row.piece && row.body == body.moving_at[0] && row.piece->waits) ++made_alone, call(row.piece);
    }

    void call_all(u64 frame) {
        ++together;
        Roll &roll = roll_of(frame);
        for (size_t place = 0; place < roll.order.size(); ++place)
            if (Row &row = roll.at(place); row.piece && row.piece->waits) ++made_together, call(row.piece);
    }

    bool add(const Stage &stage, const u32 *groups, const SkinShader &skin, const LateRange *ranges) {
        LateRange out = ranges[skin.out], counts = ranges[skin.counts], positions = ranges[skin.positions], weights = ranges[skin.weights];
        const u8 *latest[SKIN_MOVES];
        bool readable = true;
        for (u32 k = 0; k < skin.moves; ++k) {
            const LateRange &range = ranges[skin.moving[k]];
            latest[k] = (const u8 *)guest_latest(range.at, range.size);
            if (is_made(range)) latest[k] = nullptr;
            else readable = readable && latest[k];
        }
        ++seen;
        Copies &copy = copies[positions.at];
        if (copy.frame != gpu_frame) copy = {gpu_frame, 0};
        u64 key = positions.at * 0x9E3779B97F4A7C15ull ^ copy.count++, *last = &drawn.try_emplace(key, gpu_frame).first->second;
        bool waits = *last + (ways.sooner ? KEEP_SOONER : KEEP) < gpu_frame && readable && is_calm(counts) && is_calm(positions) && is_calm(weights);
        Piece *piece = take();
        piece->out = out;
        piece->key = key;
        piece->frame = gpu_frame;
        piece->drawn = last;
        piece->waits = waits;
        put(piece, ranges[skin.moving[0]].at);
        low = low < out.at ? low : out.at;
        high = high > piece->end() ? high : piece->end();
        for (u32 k = 0; k < skin.moves && !waits; ++k) wear(ranges[skin.moving[k]].at, ranges[skin.moving[k]].size);
        if (!waits) return false;
        ++left;
        piece->stage = stage;
        memcpy(piece->groups, groups, sizeof piece->groups);
        piece->counts = counts;
        piece->positions = positions;
        piece->weights = weights;
        piece->tables = skin.tables;
        piece->moves = skin.moves;
        for (u32 k = 0; k < skin.moves; ++k) {
            const LateRange &range = ranges[skin.moving[k]];
            piece->moving[k] = latest[k] ? table_of(range, latest[k]) : nullptr;
            piece->moving_at[k] = range.at;
            piece->moving_size[k] = range.size;
        }
        piece->print = print_of((const void *)counts.at, *piece);
        return true;
    }

    bool put_off_cloth(const Stage &stage, const u32 *groups, const ClothShader &shader) {
        LateRange out, state;
        if (!range_of(stage, shader.out, &out) || !range_of(stage, shader.state, &state)) return false;
        if (spare_cloths.empty()) spare_cloths.push_back(new Cloth());
        Cloth *cloth = spare_cloths.back();
        spare_cloths.pop_back();
        cloth->out = out;
        cloth->key = state.at;
        cloth->frame = gpu_frame;
        const Cloth *first = first_of(out);
        bool idle = worn.try_emplace(state.at, gpu_frame).first->second + KEEP_CLOTH < gpu_frame;
        cloth->phase = first ? first->phase : state.at >> 8;
        cloth->waits = first ? first->waits : idle && (gpu_frame + cloth->phase) % REST;
        cloth_kept += idle && !cloth->waits;
        cloths.push_back(cloth);
        cloth_low = cloth_low < out.at ? cloth_low : out.at;
        cloth_high = cloth_high > out.at + out.size ? cloth_high : out.at + out.size;
        ++cloth_seen;
        if (!cloth->waits) return false;
        cloth->stage = stage;
        memcpy(cloth->groups, groups, sizeof cloth->groups);
        return true;
    }

    static bool range_of(const Stage &stage, u32 number, LateRange *range) {
        u32 words[4];
        gcn_buffer_desc about;
        if (number >= stage.shader->buffers.size() || !gcn_shader_fetch_buffer_sharp(stage.shader->shader, number, stage.flat.data(), stage.code, words)) return false;
        gcn_decode_buffer(words, &about);
        *range = {about.base_address, about.size_bytes};
        return about.size_bytes && guest_present(about.base_address, about.size_bytes);
    }

public:
    u64 cloth_seen = 0, cloth_worn = 0, cloth_kept = 0, cloth_rested = 0;
    u64 seen = 0, left = 0, made_alone = 0, made_together = 0, made_before = 0, together = 0, thrown = 0, closed = 0, cut = 0;

    bool put_off(const Stage &stage, const u32 *groups) {
        const SkinShader *skin = ways.skins && groups ? gpu_shader_skin(stage.shader->info.pgm_hash) : nullptr;
        const ClothShader *cloth = ways.skins && ways.cloth && groups && !skin ? gpu_shader_cloth(stage.shader->info.pgm_hash) : nullptr;
        if (cloth) return put_off_cloth(stage, groups, *cloth);
        if (!skin) return false;
        LateRange ranges[MOST_BUFFERS];
        u32 count = 0;
        for (size_t k = 0; k < stage.shader->buffers.size(); ++k) {
            if (stage.shader->buffers[k].type != GCN_BUFFER_GUEST) continue;
            u32 words[4];
            gcn_buffer_desc about;
            if (count == MOST_BUFFERS || !gcn_shader_fetch_buffer_sharp(stage.shader->shader, (u32)k, stage.flat.data(), stage.code, words)) return false;
            gcn_decode_buffer(words, &about);
            if (about.size_bytes < 8 || !guest_present(about.base_address, about.size_bytes)) return false;
            ranges[count++] = {about.base_address, about.size_bytes};
        }
        return count == skin->out + 1 && add(stage, groups, *skin, ranges);
    }

    void read(u64 at, u64 size, bool wears = true) {
        if (wears) wear(at, size);
        if (!size || at >= high || at + size <= low) return;
        Piece *&hit = hits[(at >> PAGE) % HITS];
        if (hit && hit->placed && at >= hit->out.at && at + size <= hit->end()) return seen_drawn(hit);
        each(at, size, [&](Roll &, Row &row) { seen_drawn(hit = row.piece); });
    }

    void wrote(u64 at, u64 size, bool whole) {
        if (!size || at >= high || at + size <= low) return;
        each(at, size, [&](Roll &roll, Row &row) {
            Piece *piece = row.piece;
            bool covered = whole && at <= row.at && at + size >= row.end;
            if (piece->waits && !covered && piece->frame >= gpu_frame) ++made_before, call(piece);
            drop(roll, row);
        });
    }

    void uses(const Stage &stage, bool whole) {
        if (!stage.shader || !(high || cloth_high)) return;
        bool skin = gpu_shader_skin(stage.shader->info.pgm_hash), cloth = gpu_shader_cloth(stage.shader->info.pgm_hash);
        writing.clear();
        for (size_t k = 0; k < stage.shader->buffers.size(); ++k) {
            const gcn_buffer_binding &binding = stage.shader->buffers[k];
            u32 words[4];
            gcn_buffer_desc about;
            if (binding.type != GCN_BUFFER_GUEST || !gcn_shader_fetch_buffer_sharp(stage.shader->shader, (u32)k, stage.flat.data(), stage.code, words)) continue;
            gcn_decode_buffer(words, &about);
            if (binding.is_written) writing.push_back({about.base_address, about.size_bytes});
            if (skin && is_made({about.base_address, about.size_bytes})) continue;
            if (binding.is_read || !binding.is_written) read(about.base_address, about.size_bytes, !cloth);
        }
        for (const LateRange &range : writing) wrote(range.at, range.size, whole);
    }

    bool wanted(void) const { return !called.empty() || !called_cloths.empty(); }

    template <typename Send>
    void launch(Send send) {
        std::vector<Cloth *> first;
        first.swap(called_cloths);
        for (Cloth *cloth : first) send(cloth->stage, cloth->groups);
        std::vector<Piece *> list;
        list.swap(called);
        for (Piece *piece : list) {
            if (hold(*piece)) send(piece->stage, piece->groups);
            else ++thrown;
            piece->called = false;
            if (piece->dropped) shelve(piece);
            piece->dropped = false;
        }
    }

    u64 room(void) const {
        u64 bytes = numbers.capacity() + loads.capacity();
        for (const Table *table : tables) bytes += table->bytes.capacity();
        return bytes;
    }

    void print(void) const {
        if (cloth_seen) say("late cloth: %llu runs asked, %llu left out, %llu run just before a reader, %llu run to keep up", cloth_seen, cloth_rested, cloth_worn, cloth_kept);
        if (seen) say("late skinning: %llu of %llu pieces left for later, %llu made one by one, %llu more in %llu goes at once, %llu before a write over them, %llu thrown away, %llu asked after their frame, %llu passes cut; %llu KB kept in %u pieces and %zu tables of bones", left, seen, made_alone, made_together, together, made_before, thrown, closed, cut, room() >> 10, made, tables.size());
    }

    void frame(void) {
        alone = 0;
        if (copies.size() > MANY) copies.clear();
        cloth_low = ~0ull, cloth_high = 0;
        for (size_t k = 0; k < cloths.size();) {
            Cloth *cloth = cloths[k];
            if (cloth->frame + LIFE < gpu_frame) {
                cloth_rested += cloth->waits;
                spare_cloths.push_back(cloth);
                cloths.erase(cloths.begin() + (ptrdiff_t)k);
                continue;
            }
            cloth_low = cloth_low < cloth->out.at ? cloth_low : cloth->out.at;
            cloth_high = cloth_high > cloth->out.at + cloth->out.size ? cloth_high : cloth->out.at + cloth->out.size;
            ++k;
        }
        bool forgets = drawn.size() > MANY;
        if (forgets) drawn.clear();
        low = ~0ull, high = 0;
        for (Roll &roll : rolls) {
            if (roll.frame + LIFE < gpu_frame) empty(roll);
            if (roll.rows.empty()) continue;
            low = std::min(low, roll.low), high = std::max(high, roll.high);
            for (Row &row : roll.rows)
                if (forgets && row.piece) row.piece->drawn = &drawn.try_emplace(row.piece->key, gpu_frame).first->second;
        }
    }
};
