#include "draw.h"
#include "../../menu/panel.h"

#include <algorithm>
#include <string.h>
#include <unordered_set>
#include <utility>

#include "stopped.h"

extern "C" bool video_screen(int32_t index, Screen *out);

u64 constants_copied, sharing;

namespace {

constexpr u32 COPIED_MOST = 65536;

struct PushData {
    float xoffset, yoffset, xscale, yscale;
    u32 offsets[12];
    u32 sizes[GCN_MAX_BUFFERS];
    float point_size;
    u32 object_id, pad[2];
};

struct Parts {
    struct Part {
        u64 from, to;
        bool written;
    } list[PACK_BUFFERS];
    u32 count = 0;

    void add(u64 from, u32 size, bool written) { list[count++] = {from, from + size, written}; }

    bool meet() const {
        for (u32 a = 0; a < count; ++a)
            for (u32 b = 0; b < count && list[a].written; ++b)
                if (a != b && list[a].from < list[b].to && list[b].from < list[a].to) return true;
        return false;
    }
};

void constants_fill(Span block, u32 at, u64 from, u64 room, u32 bytes) {
    u32 inside = (u32)std::min<u64>(room, bytes);
    if (inside < bytes) memset(block.cpu + at + inside, 0, bytes - inside);
    if (!inside) return;
    if (const void *latest = guest_latest(from, inside)) {
        memcpy(block.cpu + at, latest, inside);
        return;
    }
    DkGpuAddr source = guest_gpu(from, inside, false);
    barrier_wanted();
    barrier_place();
    put([=](DkCmdBuf to) { dkCmdBufCopyBuffer(to, source, block.gpu + at, inside); }, call_add({.kind = CALL_COPY, .count = inside, .hash = block.gpu + at, .other = source}));
    barrier_wanted();
    ++constants_copied;
}

bool table_ready(const Stage &stage, u64 *at) {
    const PackEntry *pack = stage.shader->pack;
    u64 start, end;
    if (!stage.shader->fast() || !pack->table_words) return false;
    if (pack->table_slot != PACK_POINTER) return true;
    *at = stage.flat[pack->table_from] | (u64)stage.flat[pack->table_from + 1] << 32;
    return !(*at & 3) && guest_piece(*at, &start, &end) && end - *at >= pack->table_words * 4;
}

void boundless_tell(u64 hash) {
    static std::unordered_set<u64> told;
    if (told.insert(hash).second) say("shader %016llx reads a buffer without bounds, only its first megabyte is written back", hash);
}

bool push_wanted(DkStage where, const PackEntry *pack) {
    static u64 vertices;
    if (where == DkStage_Fragment) return pack->buffer_count > 0 || pack->hash == 0x41e0f7f6ull;
    return where != DkStage_Vertex || std::exchange(vertices, batch_number) != batch_number;
}

Span global_store;
Marks global_marks;

template <typename Item, typename Work>
void put_list(const Item *items, u32 count, Work work) {
    auto send = [&]<u32 MOST>() {
        struct List {
            Item items[MOST];
        } list;
        memcpy(list.items, items, count * sizeof(Item));
        put([=](DkCmdBuf to) { work(to, list.items, count); });
    };
    if (count <= 1) send.template operator()<1>();
    else if (count <= 4) send.template operator()<4>();
    else if (count <= 8) send.template operator()<8>();
    else if (count <= 12) send.template operator()<12>();
    else if (count <= 16) send.template operator()<16>();
    else send.template operator()<32>();
}

void store_start(void) {
    if (global_store.gpu) return;
    DkMemBlockMaker about;
    dkMemBlockMakerDefaults(&about, device, GLOBAL_STORE);
    about.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_ZeroFillInit;
    DkMemBlock memory = dkMemBlockCreate(&about);
    memory_add(memory, GLOBAL_STORE, MEMORY_OTHER);
    global_store = {dkMemBlockGetGpuAddr(memory), (u8 *)dkMemBlockGetCpuAddr(memory), GLOBAL_STORE};
}

void store_send(DkGpuAddr to, DkGpuAddr from) {
    barrier_wanted();
    barrier_place();
    put([=](DkCmdBuf list) { dkCmdBufCopyBuffer(list, from, to, 4); }, call_add({.kind = CALL_COPY, .count = 4, .hash = to, .other = from}));
    barrier_wanted();
}

}

void textures_prepare(Stage &stage, Bound &bound) {
    constexpr u32 NOTHING = ~0u, WRITTEN = ~1u;
    struct Wanted {
        u32 words[8], place;
    } wanted[128];
    u32 count = (u32)std::min<size_t>(stage.shader->images.size(), std::size(wanted));
    for (u32 k = 0; k < count; ++k) {
        bool found = gcn_shader_fetch_image_sharp(stage.shader->shader, k, stage.flat.data(), wanted[k].words);
        wanted[k].place = !found ? NOTHING : stage.shader->images[k].is_storage ? WRITTEN : image_place(wanted[k].words);
    }
    for (u32 k = 0; k < count && ways.ahead; ++k)
        if (wanted[k].place < WRITTEN) image_ahead(wanted[k].place);
    for (u32 k = 0; k < count; ++k) {
        const gcn_image_binding &binding = stage.shader->images[k];
        const u32 *words = wanted[k].words;
        Place place = wanted[k].place == NOTHING ? Place{} : wanted[k].place == WRITTEN ? image_of(words, true) : image_kept(words, wanted[k].place);
        for (u32 level = 0; level < binding.num_bindings && level < 16; ++level) bound.images[k][level] = place.image ? image_view(place, words, binding, level) : image_null(binding.view_type, binding.is_storage);
        if (!place.image) continue;
        if (binding.is_storage) bound.written.push_back(place.image);
        else bound.sampled.push_back(image_held(place.image, words, stage.shader->info.pgm_hash));
    }
}

bool stage_bind(const GpuState *state, Stage &stage, const Bound &bound, DkStage where, u32 groups, bool sharp) {
    store_start();
    Built *shader = stage.shader;
    const PackEntry *pack = shader->pack;
    const AmdGpu::Regs &registers = registers_of(state);
    const AmdGpu::ViewportBounds &port = registers.viewports[0];
    PushData push = {};
    push.xoffset = registers.viewport_control.xoffset_enable ? port.xoffset : 0;
    push.xscale = registers.viewport_control.xscale_enable ? port.xscale : 1;
    push.yoffset = registers.viewport_control.yoffset_enable ? port.yoffset : 0;
    push.yscale = registers.viewport_control.yscale_enable ? port.yscale : 1;
    push.point_size = 1;
    if (where == DkStage_Fragment && pack->hash == 0x41e0f7f6ull) {
        Screen sc = {};
        if (option(SET_SHARP_SIGNS) && video_screen(0, &sc) && sc.height && sc.height < SCREEN_HEIGHT) {
            push.xscale = (float)sc.width / (float)SCREEN_WIDTH;
            push.yscale = (float)sc.height / (float)SCREEN_HEIGHT;
        } else {
            push.xscale = push.yscale = 1.0f;
        }
    }
    DkBufExtents extents[PACK_BUFFERS] = {};
    Parts parts;
    Span constants = {};
    u32 filled = pack->flat * 4, table = pack->table_words * 4;
    u64 table_at = 0;
    bool bends = where == DkStage_Compute && gpu_shader_skin(shader->info.pgm_hash);
    bool tabled = table_ready(stage, &table_at), pointed = tabled && pack->table_slot == PACK_POINTER;
    u32 room = pack->words * 4 + (tabled ? table : 0);
    if (room) {
        u8 *data;
        constants = upload_room(room, &data);
        u32 size = std::min<u32>((u32)stage.flat.size() * 4, filled);
        memcpy(data, stage.flat.data(), size);
        memset(data + size, 0, filled - size);
    }
    if (pointed) constants_fill(constants, pack->words * 4, table_at, table, table);
    for (u32 slot = 0; slot < pack->buffer_count; ++slot) {
        const gcn_buffer_binding &binding = shader->buffers[pack->buffers[slot]];
        extents[slot] = {global_store.gpu, 256};
        u32 first = pack->constants[slot][0] * 4u, bytes = pack->constants[slot][1] * 4u, at = filled;
        filled += bytes;
        switch (binding.type) {
        case GCN_BUFFER_GUEST: {
            u32 words[4];
            gcn_buffer_desc about;
            u64 start, end;
            bool found = gcn_shader_fetch_buffer_sharp(shader->shader, pack->buffers[slot], stage.flat.data(), stage.code, words);
            if (found) gcn_decode_buffer(words, &about);
            found = found && about.size_bytes && guest_piece(about.base_address, &start, &end);
            u32 size = found ? (u32)std::min<u64>(about.size_bytes, end - about.base_address) : 0;
            if (where != DkStage_Compute && (binding.is_read || !binding.is_written)) late.read(about.base_address, size);
            if (where != DkStage_Compute && binding.is_written) late.wrote(about.base_address, size, false);
            const std::vector<u8> *held = found ? held_at(stage, about.base_address) : nullptr;
            if (bytes && held) {
                memset(constants.cpu + at, 0, bytes);
                if (size > first) memcpy(constants.cpu + at, held->data() + first, std::min(size - first, bytes));
                break;
            }
            if (bytes) {
                constants_fill(constants, at, found ? (about.base_address & ~3ull) + first : 0, size > first ? size - first : 0, bytes);
                break;
            }
            if (tabled && slot == pack->table_slot) {
                constants_fill(constants, pack->words * 4, found ? about.base_address & ~3ull : 0, size, table);
                break;
            }
            if (!found) break;
            if (held) {
                extents[slot] = {upload(held->data(), size).gpu, size};
                if (binding.buffer_slot < GCN_MAX_BUFFERS) push.sizes[binding.buffer_slot] = size;
                break;
            }
            const void *latest = shader->fast() && pack->wide >> slot & 1 && about.base_address & 12 && !(about.base_address & 3) && !binding.is_written && size <= COPIED_MOST ? guest_latest(about.base_address, size) : nullptr;
            if (latest) {
                extents[slot] = {upload(latest, size).gpu, size};
                if (binding.buffer_slot < GCN_MAX_BUFFERS) push.sizes[binding.buffer_slot] = size;
                break;
            }
            if (!binding.is_written && about.size_bytes > end - about.base_address) boundless_tell(pack->hash);
            DkGpuAddr gpu = guest_gpu(about.base_address, about.size_bytes, binding.is_written, end);
            if (gpu == DK_GPU_ADDR_INVALID) break;
            extents[slot] = {gpu & ~3ull, (u32)(size + (gpu & 3))};
            if (binding.buffer_slot < GCN_MAX_BUFFERS) push.sizes[binding.buffer_slot] = (u32)(size + (gpu & 3));
            parts.add(about.base_address, size, binding.is_written);
            if (binding.is_written) {
                if (size >= 1000000) {
                    static u32 cw_log;
                    if (cw_log++ < 8) say("buf_write_big#%u: shader=%016llx at=%#llx size=%llu", cw_log, pack->hash, about.base_address, size);
                }
                bends ? guest_bent(about.base_address, size) : guest_written(about.base_address, size), hazards.range(about.base_address, size, true);
            }
            if (binding.is_read || !binding.is_written) hazards.range(about.base_address, size, false);
            break;
        }
        case GCN_BUFFER_GDS: extents[slot] = {global_store.gpu, GLOBAL_STORE}, hazards.image(global_marks, Use::Store); break;
        case GCN_BUFFER_BDA_PAGETABLE:
            if (!pointed) guest_window_ready(), hazards.everything(where == DkStage_Compute), extents[slot] = {guest_window(0), ~0u};
            break;
        case GCN_BUFFER_FAULT_BUFFER:
            if (!pointed) extents[slot] = {guest_window(1), ~0u};
            break;
        case GCN_BUFFER_SHARED_MEMORY: {
            u8 *data;
            u32 size = shader->info.shared_memory_size * groups;
            extents[slot] = {upload_room(size, &data).gpu, size};
            break;
        }
        case GCN_BUFFER_CLIP_PLANES: extents[slot] = {upload(&registers.clip_user_data[0], 96).gpu, 96}; break;
        default: break;
        }
    }
    u32 bound_count = std::min<u32>(pack->buffer_count, PACK_BOUND);
    bool aligned = true;
    for (u32 slot = 0; slot < pack->buffer_count; ++slot) aligned = aligned && !(pack->wide >> slot & 1 && extents[slot].addr & 15);
    if (pack->buffer_count > PACK_BOUND) {
        u64 rest[PACK_BUFFERS - PACK_BOUND][2] = {};
        for (u32 slot = PACK_BOUND; slot < pack->buffer_count; ++slot) rest[slot - PACK_BOUND][0] = extents[slot].addr, rest[slot - PACK_BOUND][1] = extents[slot].size;
        DkGpuAddr gpu = upload(rest, sizeof rest).gpu;
        put([=](DkCmdBuf to) { dkCmdBufBindUniformBuffer(to, where, PACK_REST, gpu, sizeof(u64[PACK_BUFFERS - PACK_BOUND][2])); });
    }
    if (bound_count) put_list(extents, bound_count, [=](DkCmdBuf to, const DkBufExtents *list, u32 count) { dkCmdBufBindStorageBuffers(to, where, 0, list, count); });
    if (room) {
        DkGpuAddr gpu = constants.gpu;
        u32 size = (room + 255) & ~255u;
        put([=](DkCmdBuf to) { dkCmdBufBindUniformBuffer(to, where, PACK_FLAT, gpu, size); });
    }
    if (pack->push && push_wanted(where, pack)) {
        DkGpuAddr gpu = upload(&push, sizeof push).gpu;
        put([=](DkCmdBuf to) { dkCmdBufBindUniformBuffer(to, where, 0, gpu, (sizeof(PushData) + 255) & ~255u); });
    }
    if (where == DkStage_Fragment && frame_number >= 250 && (pack->hash == 0x1b8c8733ull || pack->hash == 0x1436abc4ull || pack->hash == 0x3d66a09aull || pack->hash == 0x07047b1aull)) {
        static u32 pd_seen;
        u32 bit = pack->hash == 0x1b8c8733ull ? 1u : pack->hash == 0x1436abc4ull ? 2u : pack->hash == 0x3d66a09aull ? 4u : 8u;
        if (!(pd_seen & bit)) {
            pd_seen |= bit;
            say("post_diag %016llx: sampled=%zu room=%u", pack->hash, bound.sampled.size(), room);
            for (size_t i = 0; i < bound.sampled.size(); ++i) {
                const Image *im = bound.sampled[i];
                say("  tex[%zu]: at=%#llx %ux%u pitch=%u lvls=%u skip=%u fmt=%d", i, im->address, im->surface.width, im->surface.height, im->surface.pitch, im->surface.levels, im->skipped, (int)im->format);
            }
            if (pack->hash == 0x1b8c8733ull && room >= 40 * 4 && constants.cpu) {
                const float *f = (const float *)constants.cpu;
                say("  1b8c8733 c9=(%.4f, %.4f, %.4f, %.4f) c0=(%.4f, %.4f, %.4f, %.4f)", f[36], f[37], f[38], f[39], f[0], f[1], f[2], f[3]);
            }
        }
    }
    DkResHandle handles[PACK_TEXTURES], storage[PACK_STORAGE];
    for (u32 slot = 0; slot < pack->texture_count; ++slot) {
        u32 image = pack->textures[slot][0], number = pack->textures[slot][1], sampler = 0;
        if (number != UINT16_MAX) {
            u32 words[4] = {};
            gcn_shader_fetch_sampler_sharp(shader->shader, number, stage.flat.data(), words);
            sampler = sampler_of(words, shader->samplers[number].is_depth, sharp);
        }
        handles[slot] = dkMakeTextureHandle(bound.images[image][0], sampler);
    }
    if (pack->texture_count) put_list(handles, pack->texture_count, [=](DkCmdBuf to, const DkResHandle *list, u32 count) { dkCmdBufBindTextures(to, where, 0, list, count); });
    for (u32 slot = 0; slot < pack->storage_count; ++slot) storage[slot] = dkMakeImageHandle(bound.images[pack->storage[slot] & 255][pack->storage[slot] >> 8]);
    if (pack->storage_count) put_list(storage, pack->storage_count, [=](DkCmdBuf to, const DkResHandle *list, u32 count) { dkCmdBufBindImages(to, where, 0, list, count); });
    for (Image *image : bound.sampled) hazards.image(image->marks, Use::Sample);
    for (Image *image : bound.written) hazards.image(image->marks, Use::Store);
    bool shares = where == DkStage_Compute && shader->fast() && parts.meet();
    sharing += shares;
    return aligned && !shares && tabled == (pack->table_words > 0);
}

void render_store_set(u32 place, u32 value) {
    store_start();
    store_send(global_store.gpu + place, upload(&value, 4).gpu);
}

void render_store_get(u64 to, u32 place) {
    store_start();
    late_wrote(to, 4);
    DkGpuAddr target = guest_gpu(to, 4, true);
    if (target == DK_GPU_ADDR_INVALID) return;
    store_send(target, global_store.gpu + place);
    guest_written(to, 4);
}
