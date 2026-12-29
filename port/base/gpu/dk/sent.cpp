#include "sent.h"

#include <algorithm>
#include <map>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#include "calls.h"
#include "stopped.h"

namespace {

constexpr u32 PIECES = 8192, WORDS = 2 << 20, TOLD = 8, AROUND = 8, NEAR = 64;

struct Damage {
    DkGpuAddr from, to;
    u64 count, index;
    u32 word;
};

Sent pieces[PIECES];
u64 made, taken, most, words;
u32 *copies, told;

void keep(Sent &piece) {
    piece.cpu = piece.count < WORDS / 4 ? commands_cpu(piece.at, piece.count * 4ull, &piece.lasting) : nullptr;
    if (!piece.cpu) return;
    u64 left = WORDS - words % WORDS, from = left < piece.count ? words + left : words;
    piece.copy = from;
    __atomic_store_n(&words, from + piece.count, __ATOMIC_RELEASE);
    memcpy(copies + from % WORDS, piece.cpu, piece.count * 4ull);
}

void damage_find(u64 index, std::vector<Damage> &out) {
    const Sent &piece = *sent_piece(index);
    const u32 *copy = sent_copy(piece);
    for (u32 k = 0; copy && k < piece.count; ++k) {
        if (piece.cpu[k] == copy[k]) continue;
        DkGpuAddr at = piece.at + k * 4ull;
        if (out.empty() || at < out.back().from || at > out.back().to + NEAR) out.push_back({at, at, 0, index, k});
        out.back().to = at + 4;
        ++out.back().count;
    }
}

void around_print(const char *title, const u32 *list, u32 count, u32 wanted) {
    std::string line;
    char text[16];
    for (u32 k = wanted > AROUND ? wanted - AROUND : 0; k < std::min(wanted + AROUND, count); ++k) {
        snprintf(text, sizeof text, k == wanted ? " [%08x]" : " %08x", list[k]);
        line += text;
    }
    say("    %s%s", title, line.c_str());
}

void numbers_print(const u32 *list, u32 count, u32 from) {
    std::string line;
    char text[32];
    for (u32 k = from; k < std::min(from + AROUND, count); ++k) {
        float number;
        memcpy(&number, list + k, 4);
        snprintf(text, sizeof text, " %g", number);
        line += text;
    }
    say("    as fractions:%s", line.c_str());
}

void damage_print(const std::vector<Damage> &all) {
    for (const Damage &one : all) {
        const Sent *piece = sent_piece(one.index);
        const u32 *copy = piece ? sent_copy(*piece) : nullptr;
        if (!copy || told++ >= TOLD) return;
        say("  commands changed after they were sent: %llu words between %#llx and %#llx, %llu bytes", one.count, one.from, one.to, one.to - one.from);
        around_print("sent:", copy, piece->count, one.word);
        around_print("now: ", piece->cpu, piece->count, one.word);
        numbers_print(piece->cpu, piece->count, one.word);
        block_print(one.from);
    }
}

bool command(u32 word, u32 *left) {
    u32 kind = word >> 29;
    if (kind == 1 || kind == 3 || kind == 5) *left = word >> 16 & 0x1FFF;
    return !word || kind == 1 || kind == 3 || kind == 4 || kind == 5;
}

bool words_read(const Sent &piece, const u32 *list, u32 *left) {
    for (u32 k = 0; k < piece.count; ++k) {
        if (*left ? (--*left, true) : command(list[k], left)) continue;
        say("  word %u of %u at %#llx is no command", k, piece.count, piece.at + k * 4ull);
        around_print("read:", list, piece.count, k);
        return false;
    }
    return true;
}

bool lists_read(u64 first, u64 end, const std::vector<bool> &reused) {
    u32 left = 0;
    for (u64 k = first; k < end; ++k) {
        const Sent *piece = sent_piece(k);
        const u32 *copy = piece ? sent_copy(*piece) : nullptr;
        const u32 *list = !piece || copy ? copy : (const u32 *)memory_cpu(piece->at, piece->count * 4ull);
        bool arguments = piece && left && left >= piece->count;
        if (!list || arguments || (!copy && reused[k - first])) {
            left = arguments ? left - piece->count : 0;
            continue;
        }
        if (!words_read(*piece, list, &left)) return false;
    }
    return true;
}

}

void sent_start(bool keep) {
    if (keep) copies = (u32 *)malloc(WORDS * 4ull);
    if (copies) say("GPU lists: every command is copied when it is sent and compared later");
}

bool sent_kept(void) { return copies; }
u64 sent_now(void) { return __atomic_load_n(&made, __ATOMIC_ACQUIRE); }
void sent_taken(u64 end) { __atomic_store_n(&taken, end, __ATOMIC_RELEASE); }
u64 sent_most(void) { return __atomic_load_n(&most, __ATOMIC_RELAXED); }

const Sent *sent_piece(u64 index) { return index < sent_now() && sent_now() - index < PIECES ? &pieces[index % PIECES] : nullptr; }

const u32 *sent_copy(const Sent &piece) {
    bool kept = copies && piece.cpu && __atomic_load_n(&words, __ATOMIC_ACQUIRE) - piece.copy <= WORDS;
    return kept ? copies + piece.copy % WORDS : nullptr;
}

u32 sent_changed(const Sent &piece) {
    const u32 *copy = sent_copy(piece);
    return copy ? (u32)memcmp(piece.cpu, copy, piece.count * 4ull) != 0 : 0;
}

std::vector<bool> sent_reused(u64 first, u64 end) {
    std::vector<bool> out(end - first);
    std::map<DkGpuAddr, DkGpuAddr> later;
    for (u64 k = end; k-- != first;) {
        const Sent *piece = sent_piece(k);
        if (!piece) break;
        DkGpuAddr from = piece->at, to = piece->at + piece->count * 4ull;
        auto next = later.upper_bound(from);
        bool free = (next == later.end() || next->first >= to) && (next == later.begin() || std::prev(next)->second <= from);
        if (free) later[from] = to;
        out[k - first] = !free;
    }
    return out;
}

void sent_check(u64 batch, u64 first, u64 end) {
    if (!copies) return;
    std::vector<Damage> damage;
    for (u64 k = first; k < end; ++k)
        if (const Sent *piece = sent_piece(k); piece && piece->lasting && sent_changed(*piece)) damage_find(k, damage);
    if (damage.empty() || told >= TOLD) return;
    say("GPU lists: batch %llu ran to its end, but its commands were written over", batch);
    damage_print(damage);
}

void sent_seen(u64 batch, u64 first, u64 end, const Seen &seen) {
    u64 compared = 0, wrong = 0;
    for (u64 k = first; k < end; ++k) {
        const Sent *piece = sent_piece(k);
        const u32 *copy = piece ? sent_copy(*piece) : nullptr;
        if (!copy || piece->at < seen.at || piece->at + piece->count * 4ull > seen.at + seen.size) continue;
        const u32 *read = seen.words + (piece->at - seen.at) / 4;
        compared += piece->count;
        for (u32 n = 0; n < piece->count; ++n) {
            if (read[n] == copy[n]) continue;
            if (wrong++ || told++ >= TOLD) continue;
            say("GPU lists: at the start of batch %llu the GPU did not see what was sent, first at %#llx: its cache or its writes", batch, piece->at + n * 4ull);
            around_print("sent:       ", copy, piece->count, n);
            around_print("the GPU saw:", read, piece->count, n);
            around_print("now:        ", piece->cpu, piece->count, n);
            block_print(piece->at + n * 4ull);
        }
    }
    if (wrong) say("  %llu of %llu words of this batch are different for the GPU", wrong, compared);
    else if (calls_stopping()) say("GPU lists: at the start of batch %llu the GPU saw all %llu words as they were sent", batch, compared);
}

void sent_print(u64 first) {
    u64 end = sent_now();
    std::vector<bool> reused = sent_reused(first, end);
    std::vector<Damage> damage;
    u64 compared = 0;
    for (u64 k = first; k < end; ++k) {
        const Sent *piece = sent_piece(k);
        if (!piece || reused[k - first] || !sent_copy(*piece)) continue;
        ++compared;
        damage_find(k, damage);
    }
    say("GPU lists: %llu pieces of commands on their way, %llu compared with their copy, written over in %zu places", end - first, compared, damage.size());
    damage_print(damage);
    bool whole = lists_read(first, end, reused);
    if (!copies) say(whole ? "  every word reads as a command now; the next start keeps copies to tell whether they changed" : "  the next start keeps copies to tell whether it was sent so or written over");
    else if (!whole) say("  that word was sent so: it was wrong before the GPU saw it");
    else if (damage.empty()) say("  the commands are what was sent and every one reads: look at the cache of the GPU and at what the commands point to");
}

extern "C" void commands_sent(u64 at, u32 count, u32 flags) {
    if (calls_stopping()) return;
    Sent &piece = pieces[made % PIECES];
    piece = {at, nullptr, 0, count, flags, false};
    if (copies) keep(piece);
    __atomic_store_n(&made, made + 1, __ATOMIC_RELEASE);
    u64 waiting = made - __atomic_load_n(&taken, __ATOMIC_ACQUIRE);
    if (waiting > most) __atomic_store_n(&most, waiting, __ATOMIC_RELAXED);
}
