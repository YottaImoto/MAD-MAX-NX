#include "stopped.h"

#include <algorithm>
#include <set>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "memory_switch.h"
#include "sent.h"
#include "system.h"

namespace {

constexpr u32 PAGE = 4096, REACH_MOST = 64 << 10, PAGES_MOST = 6144, BOUNCE = 256 << 10, VERSION = 3;
enum { PIECE_REUSED = 1, PIECE_BEFORE = 2, PIECE_KEPT = 4 };

enum ItemKind { ITEM_RETURN, ITEM_JUMP, ITEM_CALL, ITEM_WORDS, ITEM_WAIT, ITEM_SIGNAL, ITEM_SHADER, ITEM_BUFFER, ITEM_HANDLE, ITEM_DISPATCH, ITEM_INDIRECT };

struct Item {
    u64 type : 8, extra : 24, arg : 32;
};

struct Words {
    DkGpuAddr at;
    u32 count, flags;
};

struct Piece {
    char name[8];
    u64 at, size;
};

struct Head {
    u64 version, build, frame, batch, mark;
    u32 first, passed, suspects_end, last;
};

struct Reach {
    DkGpuAddr at;
    u64 size;
};

std::vector<Memory> memory;
FILE *file;
u8 *bounce;

const Memory *memory_of(DkGpuAddr at) {
    for (const Memory &one : memory)
        if (at >= one.gpu && at - one.gpu < one.size) return &one;
    return nullptr;
}

void piece(const char *name, u64 at, const void *data, u64 size) {
    Piece head = {{}, at, size};
    strncpy(head.name, name, sizeof head.name);
    fwrite(&head, sizeof head, 1, file);
    for (u64 done = 0; done < size; done += BOUNCE) {
        u64 now = std::min<u64>(size - done, BOUNCE);
        memcpy(bounce, (const u8 *)data + done, now);
        fwrite(bounce, 1, now, file);
    }
}

u64 item_size(const Item *item) {
    static constexpr u32 sizes[] = {8, 16, 16, 8, 16, 16, 56, 16, 8, 16, 16};
    return sizes[item->type] + (item->type == ITEM_WORDS ? (u64)item->arg * sizeof(Words) : 0);
}

template <typename Each>
bool list_walk(DkCmdList list, Each each) {
    for (const Item *item = (const Item *)list; item;) {
        if (item->type > ITEM_INDIRECT) return false;
        if (item->type == ITEM_JUMP) {
            item = *(const Item *const *)(item + 1);
            continue;
        }
        each(item);
        if (item->type == ITEM_RETURN) return true;
        item = (const Item *)((const u8 *)item + item_size(item));
    }
    return true;
}

void pointers_find(const u32 *words, u64 count, std::vector<Reach> &out) {
    for (u64 k = 0; k + 1 < count; ++k) {
        u32 size = k + 2 < count && words[k + 2] ? std::min(words[k + 2], REACH_MOST) : PAGE;
        u64 low_first = words[k] | (u64)words[k + 1] << 32, high_first = (u64)words[k] << 32 | words[k + 1];
        if (memory_of(low_first)) out.push_back({low_first, size});
        if (memory_of(high_first)) out.push_back({high_first, PAGE});
    }
}

class Seeker {
    const Stopped &stopped;
    bool over = false;

    void mark(u32 value) {
        if ((s32)(value - stopped.range.passed) < 0) reaches.clear();
        if ((s32)(value - stopped.range.passed) > 0) over = true;
    }

    void words(const u32 *at, u32 count) {
        u32 high = (u32)(stopped.mark >> 32), low = (u32)stopped.mark, from = 0;
        for (u32 k = 0; k + 2 < count && !over; ++k) {
            if (at[k] != high || at[k + 1] != low) continue;
            pointers_find(at + from, k - from, reaches);
            mark(at[k + 2]);
            from = k + 3;
        }
        if (!over) pointers_find(at + from, count - from, reaches);
    }

public:
    std::vector<Reach> reaches;

    explicit Seeker(const Stopped &about) : stopped(about) {}

    void item(const Item *item) {
        if (over) return;
        u64 value = item->type >= ITEM_BUFFER ? *(const u64 *)(item + 1) : 0;
        if (item->type == ITEM_BUFFER) reaches.push_back({value, std::min<u32>(item->arg, REACH_MOST)});
        if (item->type == ITEM_INDIRECT) reaches.push_back({value, PAGE});
        if (item->type != ITEM_WORDS) return;
        const Words *list = (const Words *)(item + 1);
        for (u32 k = 0; k < item->arg && !over; ++k)
            if (const u8 *cpu = memory_cpu(list[k].at, list[k].count * 4ull)) words((const u32 *)cpu, list[k].count);
    }

    void deeper(void) {
        for (size_t k = 0, count = reaches.size(); k < count; ++k) {
            Reach reach = reaches[k];
            const Memory *place = memory_of(reach.at);
            const u8 *cpu = memory_cpu(reach.at, reach.size);
            if (place && place->kind == MEMORY_UPLOAD && cpu && !(reach.at & 3)) pointers_find((const u32 *)cpu, reach.size / 4, reaches);
        }
    }
};

std::set<u64> pages_of(const std::vector<Reach> &reaches) {
    std::set<u64> pages;
    for (const Reach &reach : reaches) {
        const Memory *place = memory_of(reach.at);
        if (!place || !place->cpu || place->kind == MEMORY_COMMANDS || place->kind == MEMORY_CODE || !reach.size) continue;
        u64 end = std::min(reach.at + reach.size, place->gpu + place->size);
        for (u64 page = reach.at / PAGE; page * PAGE < end && pages.size() < PAGES_MOST; ++page) pages.insert(page);
    }
    return pages;
}

void pages_write(const std::set<u64> &pages) {
    for (u64 page : pages) {
        const Memory *place = memory_of(page * PAGE);
        const u8 *cpu = memory_cpu(page * PAGE, PAGE);
        if (!place || !cpu) continue;
        if (place->kind == MEMORY_GAME) {
            if (!switch_memory_committed((u64)cpu)) continue;
            system_cache_flush(cpu, PAGE);
        }
        piece("data", page * PAGE, cpu, PAGE);
    }
}

void commands_write(const Stopped &stopped) {
    std::vector<u8> plain;
    Seeker seeker(stopped);
    bool whole = list_walk(stopped.list, [&](const Item *item) {
        plain.insert(plain.end(), (const u8 *)item, (const u8 *)item + item_size(item));
        seeker.item(item);
        const Words *list = (const Words *)(item + 1);
        for (u32 k = 0; item->type == ITEM_WORDS && k < item->arg; ++k)
            if (const u8 *cpu = memory_cpu(list[k].at, list[k].count * 4ull)) piece("words", list[k].at, cpu, list[k].count * 4ull);
    });
    piece("list", whole, plain.data(), plain.size());
    seeker.deeper();
    pages_write(pages_of(seeker.reaches));
}

void sent_write(const Stopped &stopped) {
    struct Row {
        u64 at;
        u32 count, flags;
    };
    std::vector<Row> rows;
    u64 first = stopped.before_sent, end = sent_now();
    std::vector<bool> reused = sent_reused(first, end);
    for (u64 k = first; k < end; ++k) {
        const Sent *one = sent_piece(k);
        if (!one) continue;
        const u32 *copy = sent_copy(*one);
        rows.push_back({one->at, one->count, one->flags | (reused[k - first] ? PIECE_REUSED : 0u) | (k < stopped.first_sent ? PIECE_BEFORE : 0u) | (copy ? PIECE_KEPT : 0u)});
        if (copy) piece("copy", rows.size() - 1, copy, one->count * 4ull);
        if (reused[k - first]) continue;
        if (const u8 *cpu = memory_cpu(one->at, one->count * 4ull)) piece("words", one->at, cpu, one->count * 4ull);
    }
    piece("sent", first, rows.data(), rows.size() * sizeof(Row));
    if (stopped.seen.size) piece("seen", stopped.seen.at, stopped.seen.words, stopped.seen.size);
}

u64 code_end(const Memory &block, const std::vector<Placed> &placed) {
    u64 end = block.gpu;
    for (const Placed &one : placed)
        if (one.at - block.gpu < block.size) end = std::max(end, one.at + one.size);
    return end;
}

void tables_write(const Stopped &stopped) {
    const std::vector<Placed> &placed = shaders_placed();
    piece("why", 0, stopped.why, strlen(stopped.why));
    piece("calls", sizeof(Call), stopped.calls, (stopped.range.last - stopped.range.first) * sizeof(Call));
    piece("memory", sizeof(Memory), memory.data(), memory.size() * sizeof(Memory));
    piece("placed", sizeof(Placed), placed.data(), placed.size() * sizeof(Placed));
    for (const Memory &one : memory) {
        if (one.kind == MEMORY_CODE) piece("code", one.gpu, one.cpu, code_end(one, placed) - one.gpu);
        if (one.kind == MEMORY_PICTURE_LIST) piece("pictures", one.gpu, one.cpu, one.size);
        if (one.kind == MEMORY_SAMPLER_LIST) piece("samplers", one.gpu, one.cpu, one.size);
    }
}

}

void stopped_known(const Stopped &stopped) {
    memory = blocks_now();
    memory.insert(memory.end(), stopped.memory.begin(), stopped.memory.end());
}

const u8 *memory_cpu(DkGpuAddr at, u64 size) {
    for (const Memory &one : memory)
        if (at >= one.gpu && at - one.gpu + size <= one.size) return one.cpu ? one.cpu + (at - one.gpu) : nullptr;
    return nullptr;
}

u64 list_reach(DkCmdList list, DkGpuAddr from, u64 room) {
    u64 reach = 0;
    list_walk(list, [&](const Item *item) {
        const Words *words = (const Words *)(item + 1);
        for (u32 k = 0; item->type == ITEM_WORDS && k < item->arg; ++k)
            if (words[k].at - from < room) reach = std::max<u64>(reach, words[k].at + words[k].count * 4ull - from);
    });
    return reach;
}

void record_start(void) {
    remove(switch_record_file(true));
    rename(switch_record_file(false), switch_record_file(true));
}

bool record_write(const Stopped &stopped) {
    file = fopen(switch_record_file(false), "wb");
    bounce = (u8 *)malloc(BOUNCE);
    if (!file || !bounce) return false;
    Head head = {VERSION, system_build(), frame_number, stopped.range.batch, stopped.mark, stopped.range.first, stopped.range.passed, stopped.suspects_end, stopped.range.last};
    piece("GPUSTOP", 0, &head, sizeof head);
    tables_write(stopped);
    commands_write(stopped);
    sent_write(stopped);
    bool whole = !ferror(file);
    return !fclose(file) && whole;
}
