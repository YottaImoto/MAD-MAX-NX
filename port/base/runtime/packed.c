#include "packed.h"
#include "edits.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../platform/packed.h"
#include "lz4/lz4.h"

enum { SCRATCHES = 4, SCRATCH = 2 << 20 };

struct Packed {
    PackedHead head;
    int file;
    u64 *places;
    u8 *kept;
    u32 kept_block, guard;
    Edits edits;
};

static struct {
    u8 *data;
    u32 busy;
} scratches[SCRATCHES];

static u32 scratch_take(void) {
    for (;;) {
        for (u32 k = 0; k < SCRATCHES; ++k) {
            if (__atomic_exchange_n(&scratches[k].busy, 1, __ATOMIC_ACQUIRE)) continue;
            if (!scratches[k].data) scratches[k].data = malloc(SCRATCH);
            return k;
        }
        host_sleep(50000);
    }
}
static void scratch_give(u32 k) { __atomic_store_n(&scratches[k].busy, 0, __ATOMIC_RELEASE); }

Packed *packed_open(int file, const char *path) {
    PackedHead head;
    if (host_read_at(file, &head, sizeof head, 0) != sizeof head || memcmp(head.mark, PACKED_MARK, sizeof head.mark) || head.version != PACKED_LZ4 || head.block > SCRATCH) return NULL;
    Packed *packed = calloc(1, sizeof *packed);
    packed->head = head;
    packed->file = file;
    packed->kept_block = ~0u;
    packed->edits = edits_for(path);
    packed->places = malloc((head.count + 1ull) * sizeof *packed->places);
    off_t end = lseek(file, 0, SEEK_END);
    PackedFoot foot;
    u32 *sizes = malloc(head.count * 4ull);
    if (host_read_at(file, &foot, sizeof foot, end - (i64)sizeof foot) != sizeof foot || memcmp(foot.mark, PACKED_END, sizeof foot.mark) ||
        host_read_at(file, sizes, head.count * 4ull, (i64)foot.index_at) != (i64)(head.count * 4ull))
        stop("a packed file is broken: %u blocks", head.count);
    packed->places[0] = sizeof head;
    for (u32 k = 0; k < head.count; ++k) packed->places[k + 1] = packed->places[k] + sizes[k];
    free(sizes);
    return packed;
}

void packed_close(Packed *packed) {
    free(packed->places);
    free(packed->kept);
    free(packed);
}

u64 packed_size(const Packed *packed) { return packed->head.size; }

static u32 plain_size(const Packed *packed, u32 block) {
    u64 left = packed->head.size - (u64)block * packed->head.block;
    return left < packed->head.block ? (u32)left : packed->head.block;
}

static bool unpack(const u8 *from, u32 size, u8 *to, u32 plain) {
    if (size == plain) return memcpy(to, from, plain), true;
    return LZ4_decompress_safe((const char *)from, (char *)to, (int)size, (int)plain) == (int)plain;
}

static bool blocks_read(Packed *packed, u32 first, u32 last, u8 *out) {
    u64 range_start = packed->places[first], range_size = packed->places[last] - range_start;
    u64 plain_total = (u64)(last - first - 1) * packed->head.block + plain_size(packed, last - 1);
    if (range_size == plain_total) return host_read_at(packed->file, out, plain_total, (i64)range_start) == (i64)plain_total;
    u32 k = scratch_take();
    bool good = true;
    while (good && first < last) {
        u32 end = first + 1;
        while (end < last && packed->places[end + 1] - packed->places[first] <= SCRATCH) ++end;
        u64 start = packed->places[first], size = packed->places[end] - start;
        good = host_read_at(packed->file, scratches[k].data, size, (i64)start) == (i64)size;
        for (; good && first < end; ++first) {
            u32 plain = plain_size(packed, first);
            good = unpack(scratches[k].data + (packed->places[first] - start), (u32)(packed->places[first + 1] - packed->places[first]), out, plain);
            out += plain;
        }
    }
    scratch_give(k);
    return good;
}

i64 packed_read(Packed *packed, void *out, u64 size, u64 at) {
    if (at >= packed->head.size) return 0;
    if (size > packed->head.size - at) size = packed->head.size - at;
    u64 done = 0;
    while (done < size) {
        u64 now = at + done, left = size - done;
        u32 block = (u32)(now / packed->head.block), inside = (u32)(now % packed->head.block), plain = plain_size(packed, block);
        if (!inside && left >= plain) {
            u32 last = block + 1;
            u64 covered = plain;
            while (last < packed->head.count && covered + plain_size(packed, last) <= left) covered += plain_size(packed, last++);
            if (!blocks_read(packed, block, last, (u8 *)out + done)) return -1;
            done += covered;
            continue;
        }
        u32 piece = plain - inside < left ? plain - inside : (u32)left;
        lock_take(&packed->guard);
        if (!packed->kept) packed->kept = malloc(packed->head.block);
        bool good = packed->kept_block == block || blocks_read(packed, block, block + 1, packed->kept);
        packed->kept_block = good ? block : ~0u;
        if (good) memcpy((u8 *)out + done, packed->kept + inside, piece);
        lock_give(&packed->guard);
        if (!good) return -1;
        done += piece;
    }
    edits_apply(&packed->edits, out, done, at);
    return (i64)done;
}
