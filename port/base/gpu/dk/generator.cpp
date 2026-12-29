#include "generator.h"

#include <string.h>
#include <sys/stat.h>

#include <array>
#include <string>

#include <lsfg/backend/binding.hpp>
#include <lsfg/backend/cache_load.hpp>
#include <lsfg/backend/schedule.hpp>
#include <lsfg/common/cache_store.hpp>
#include <lsfg/common/dksh.hpp>

#include "../../menu/panel.h"
#include "blocks.h"
#include "memory_switch.h"
#include "paint.h"
#include "waves.h"

namespace {

namespace backend = lsfg::backend;
namespace graph = lsfg::graph;

constexpr u32 LOW_IMAGE = 8, MADE = graph::history_image_count;

static_assert(graph::history_image_count == GENERATOR_PICTURES);

struct Way {
    const char *folder;
    graph::Config config;
};

constexpr Way ways_known[GENERATOR_WAYS] = {{"/Performance", {.performance = true, .flow_denominator = 4}}, {"/Quality", {.performance = false, .flow_denominator = 2}}};

struct Step {
    const DkShader *code;
    DkGpuAddr constants;
    u32 slot, x, y, first, textures, storages;
    bool waits, drops;
};

struct Named {
    u32 sampled, storage;
};

struct Chain {
    lsfg::cache::Loaded set;
    backend::Schedule schedule;
    backend::Plan plan;
    backend::DescriptorLayout layout;
    std::vector<const DkShader *> codes;
    std::vector<DkImage> images;
    std::vector<Named> named;
    std::array<Named, GENERATOR_PICTURES> made;
    std::array<u32, backend::sampler_descriptor_count> samplers;
    DkGpuAddr constants;
    std::vector<DkResHandle> handles;
    std::vector<std::vector<Step>> rounds;
};

Chain chain;
u32 turn, fed;

std::string folder_of(const Way &way) { return std::string(switch_frames_folder()) + way.folder; }

const char *reason(lsfg::ErrorCode code) { return lsfg::succeeded(code) ? nullptr : lsfg::error_name(code).data(); }

const char *set_check(void) {
    std::vector<lsfg::cache::PassEntry> passes;
    std::vector<lsfg::cache::SlotEntry> slots;
    for (const lsfg::cache::LoadedPass &pass : chain.set.passes) {
        passes.push_back(pass.entry);
        passes.back().slot_first = (u32)slots.size();
        slots.insert(slots.end(), pass.slots.begin(), pass.slots.end());
    }
    lsfg::cache::describe(chain.set.header, chain.set.graph);
    return reason(lsfg::cache::validate(chain.set.header, passes, slots, chain.set.graph));
}

const char *set_read(const Way &way) {
    if (const char *problem = reason(lsfg::cache::read(folder_of(way), chain.set))) return problem;
    if (const char *problem = reason(graph::build(way.config, chain.set.graph))) return problem;
    if (const char *problem = set_check()) return problem;
    if (const char *problem = reason(backend::schedule(chain.set.graph, chain.schedule))) return problem;
    if (chain.schedule.cycle % GENERATOR_PICTURES) return "an odd number of rounds";
    backend::Rejection why;
    if (!backend::accept(chain.set, {.config = way.config, .output = {SCREEN_WIDTH, SCREEN_HEIGHT}}, chain.plan, why)) return why.reason.data();
    if (chain.plan.max_scratch_bytes_per_warp > PACK_SCRATCH) return "it needs more scratch memory than the queue has";
    return reason(backend::describe(chain.set.graph, chain.layout));
}

DkMemBlock block_make(u32 size, u32 flags, MemoryKind kind) {
    DkMemBlockMaker about;
    dkMemBlockMakerDefaults(&about, device, (size + 0xFFF) & ~0xFFFu);
    about.flags = flags;
    DkMemBlock block = dkMemBlockCreate(&about);
    if (!block) stop("no memory for the pictures between the frames");
    memory_add(block, about.size, kind);
    return block;
}

DkImageFormat format_of(graph::Format format) {
    switch (format) {
    case graph::Format::rgba8: return DkImageFormat_RGBA8_Unorm;
    case graph::Format::r8: return DkImageFormat_R8_Unorm;
    case graph::Format::rgba16f: return DkImageFormat_RGBA16_Float;
    }
    return DkImageFormat_None;
}

u32 images_make(void) {
    const std::vector<backend::ImagePlan> &plans = chain.plan.images;
    std::vector<DkImageLayout> layouts(plans.size());
    std::vector<u32> places(plans.size());
    u32 size = 0;
    for (size_t k = MADE + 1; k < plans.size(); ++k) {
        DkImageLayoutMaker about;
        dkImageLayoutMakerDefaults(&about, device);
        about.flags = DkImageFlags_UsageLoadStore | (plans[k].extent.height <= LOW_IMAGE ? DkImageFlags_CustomTileSize : 0);
        about.tileSize = DkTileSize_OneGob;
        about.format = format_of(plans[k].format);
        about.dimensions[0] = plans[k].extent.width;
        about.dimensions[1] = plans[k].extent.height;
        dkImageLayoutInitialize(&layouts[k], &about);
        u32 align = dkImageLayoutGetAlignment(&layouts[k]);
        places[k] = (size + align - 1) / align * align;
        size = places[k] + (u32)dkImageLayoutGetSize(&layouts[k]);
    }
    DkMemBlock block = block_make(size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image | DkMemBlockFlags_ZeroFillInit, MEMORY_PICTURES);
    chain.images.resize(plans.size());
    for (size_t k = MADE + 1; k < plans.size(); ++k) dkImageInitialize(&chain.images[k], &layouts[k], block, places[k]);
    return size;
}

Named name(const DkImage *image, const backend::ImageDescriptors &wanted) {
    DkImageView view;
    dkImageViewDefaults(&view, image);
    return {wanted.sampled == backend::no_descriptor ? 0 : descriptor_image(view, false), wanted.storage == backend::no_descriptor ? 0 : descriptor_image(view, true)};
}

void images_name(const GeneratorPictures &pictures) {
    const std::vector<backend::ImageDescriptors> &wanted = chain.layout.images;
    chain.named.resize(wanted.size());
    for (u32 k = 0; k < GENERATOR_PICTURES; ++k) {
        chain.named[k] = name(pictures.scenes[k], wanted[k]);
        chain.made[k] = name(pictures.made[k], wanted[MADE]);
    }
    for (size_t k = MADE + 1; k < wanted.size(); ++k) chain.named[k] = name(&chain.images[k], wanted[k]);
}

void samplers_name(void) {
    for (u32 k = 0; k < chain.samplers.size(); ++k) {
        DkSampler about;
        dkSamplerDefaults(&about);
        about.minFilter = about.magFilter = DkFilter_Linear;
        about.mipFilter = DkMipFilter_Linear;
        bool edge = k == (u32)graph::Sampler::edge || k == backend::introduced_sampler;
        for (DkWrapMode &mode : about.wrapMode) mode = edge ? DkWrapMode_ClampToEdge : DkWrapMode_ClampToBorder;
        if (k == (u32)graph::Sampler::border_white)
            for (auto &color : about.borderColor) color.value_f = 1;
        chain.samplers[k] = descriptor_sampler(about);
    }
}

void constants_fill(void) {
    u32 count = chain.plan.uniform_buffers;
    DkMemBlock block = block_make(count * backend::uniform_buffer_stride, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, MEMORY_OTHER);
    for (u32 k = 0; k < count; ++k) {
        graph::ConstantBuffer values = graph::constant_buffer(k, chain.set.graph.config);
        memcpy((u8 *)dkMemBlockGetCpuAddr(block) + k * backend::uniform_buffer_stride, &values, sizeof values);
    }
    chain.constants = dkMemBlockGetGpuAddr(block);
}

const char *step_add(std::vector<Step> &steps, const Turn &next, u32 round) {
    backend::DispatchBinding about;
    if (const char *problem = reason(backend::bind(chain.set, chain.plan, chain.layout, next.dispatch, round, about))) return problem;
    std::array<DkResHandle, backend::max_texture_slots> textures = {};
    std::array<DkResHandle, backend::max_storage_slots> storages = {};
    Step step = {.code = chain.codes[about.pass], .x = about.groups_x, .y = about.groups_y, .first = (u32)chain.handles.size(), .waits = next.waits, .drops = next.drops};
    if (about.uniform_slot != backend::no_slot) step.slot = about.uniform_slot, step.constants = chain.constants + about.uniform_buffer * backend::uniform_buffer_stride;
    for (u32 k = 0; k < about.texture_count; ++k) {
        const backend::TextureBinding &from = about.textures[k];
        textures[from.slot] = dkMakeTextureHandle(chain.named[from.image].sampled, chain.samplers[from.sampler]);
        step.textures = std::max(step.textures, from.slot + 1);
    }
    for (u32 k = 0; k < about.storage_count; ++k) {
        const backend::StorageBinding &to = about.storages[k];
        storages[to.slot] = dkMakeImageHandle(to.image == MADE ? chain.made[round % GENERATOR_PICTURES].storage : chain.named[to.image].storage);
        step.storages = std::max(step.storages, to.slot + 1);
    }
    chain.handles.insert(chain.handles.end(), textures.begin(), textures.begin() + step.textures);
    chain.handles.insert(chain.handles.end(), storages.begin(), storages.begin() + step.storages);
    steps.push_back(step);
    return nullptr;
}

const char *rounds_make(void) {
    chain.rounds.resize(chain.schedule.cycle);
    for (u32 round = 0; round < chain.schedule.cycle; ++round)
        for (const Turn &next : waves_of(chain.set.graph, round))
            if (const char *problem = step_add(chain.rounds[round], next, round)) return problem;
    return nullptr;
}

void run(DkCmdBuf to, const Step &step) {
    const DkResHandle *handles = &chain.handles[step.first];
    if (step.waits) dkCmdBufBarrier(to, DkBarrier_Primitives, step.drops ? DkInvalidateFlags_Image : 0);
    dkCmdBufBindShaders(to, DkStageFlag_Compute, &step.code, 1);
    if (step.textures) dkCmdBufBindTextures(to, DkStage_Compute, 0, handles, step.textures);
    if (step.storages) dkCmdBufBindImages(to, DkStage_Compute, 0, handles + step.textures, step.storages);
    if (step.constants) dkCmdBufBindUniformBuffer(to, DkStage_Compute, step.slot, step.constants, backend::uniform_buffer_stride);
    dkCmdBufDispatchCompute(to, step.x, step.y, 1);
}

}

bool render_makes_frames(void) {
    static const bool found = [] {
        struct stat about;
        for (const Way &way : ways_known)
            if (!stat((folder_of(way) + "/" + std::string(lsfg::cache::manifest_name)).c_str(), &about)) return true;
        return false;
    }();
    return found;
}

bool generator_start(u32 number, const GeneratorPictures &pictures) {
    const Way &way = ways_known[number];
    const char *problem = set_read(way);
    if (!problem) {
        for (const lsfg::cache::LoadedPass &pass : chain.set.passes) chain.codes.push_back(code_own(pass.dksh.data(), (u32)pass.dksh.size()));
        u32 size = images_make();
        images_name(pictures);
        samplers_name();
        constants_fill();
        problem = rounds_make();
        if (!problem) say("frames between: ready from %s, %zu dispatches, %u rounds, %u KB of its own", folder_of(way).c_str(), chain.set.graph.dispatches.size(), chain.schedule.cycle, size >> 10);
    }
    if (problem) say("frames between: off, %s: %s", folder_of(way).c_str(), problem);
    return !problem;
}

u32 generator_turn(void) { return turn % GENERATOR_PICTURES; }

static void turn_next(void) { turn = (turn + 1) % chain.schedule.cycle; }

bool generator_skip(void) {
    turn_next();
    fed = 0;
    return false;
}

bool generator_make(void) {
    gpu_stamp(PAINT_BETWEEN, 6, SCREEN_WIDTH, SCREEN_HEIGHT);
    put([round = turn](DkCmdBuf to) {
        dkCmdBufBarrier(to, DkBarrier_Full, DkInvalidateFlags_Image);
        for (const Step &step : chain.rounds[round]) run(to, step);
        dkCmdBufBarrier(to, DkBarrier_Full, DkInvalidateFlags_Image);
    }, call_add({.kind = CALL_SCREEN, .width = SCREEN_WIDTH, .height = SCREEN_HEIGHT}));
    turn_next();
    return ++fed > chain.schedule.warmup_frames;
}
