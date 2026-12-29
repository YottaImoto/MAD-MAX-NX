#pragma once

#include <algorithm>
#include <span>
#include <vector>

#include <lsfg/common/image_graph.hpp>

struct Turn {
    uint32_t dispatch;
    bool waits, drops;
};

struct Touched {
    std::span<const uint32_t> reads, writes;
};

inline Touched touched_by(const lsfg::graph::Graph &graph, uint32_t number, uint32_t round) {
    const auto &dispatch = graph.dispatches[number];
    const auto &variant = graph.variants[dispatch.variant_first + round % dispatch.variant_count];
    const uint32_t *first = graph.bindings.data() + variant.binding_first;
    return {{first, variant.texture_count}, {first + variant.texture_count, variant.storage_count}};
}

inline std::vector<Turn> waves_of(const lsfg::graph::Graph &graph, uint32_t round) {
    std::vector<uint32_t> after_write(graph.images.size()), after_read(graph.images.size());
    std::vector<std::vector<uint32_t>> waves;
    for (uint32_t number = 0; number < graph.dispatches.size(); ++number) {
        Touched touched = touched_by(graph, number, round);
        uint32_t wave = 0;
        for (uint32_t image : touched.reads) wave = std::max(wave, after_write[image]);
        for (uint32_t image : touched.writes) wave = std::max({wave, after_write[image], after_read[image]});
        for (uint32_t image : touched.reads) after_read[image] = std::max(after_read[image], wave + 1);
        for (uint32_t image : touched.writes) after_write[image] = std::max(after_write[image], wave + 1);
        if (wave >= waves.size()) waves.resize(wave + 1);
        waves[wave].push_back(number);
    }
    std::vector<Turn> turns;
    std::vector<bool> fresh(graph.images.size());
    for (const std::vector<uint32_t> &wave : waves) {
        bool drops = false;
        for (uint32_t number : wave)
            for (uint32_t image : touched_by(graph, number, round).reads) drops |= fresh[image];
        if (drops) fresh.assign(fresh.size(), false);
        for (uint32_t number : wave) {
            bool first = number == wave.front() && !turns.empty();
            for (uint32_t image : touched_by(graph, number, round).writes) fresh[image] = true;
            turns.push_back({number, first, first && drops});
        }
    }
    return turns;
}
