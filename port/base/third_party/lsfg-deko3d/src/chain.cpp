// Copyright 2026 PalindromicBreadLoaf (palindromicbreadloaf@tuta.com)
// SPDX-License-Identifier: GPL-3.0-or-later

#include <lsfg/common/shader_set.hpp>

#include <array>

namespace lsfg::shaders {
namespace {

constexpr std::array<ChainSlot, 26> chain{{
    {"mipmaps", 1, false},
    {"alpha.0", 13, true},
    {"alpha.1", 14, true},
    {"alpha.2", 15, true},
    {"alpha.3", 16, true},
    {"beta.0", 21, true},
    {"beta.1", 22, true},
    {"beta.2", 23, true},
    {"beta.3", 24, true},
    {"beta.4", 25, true},
    {"gamma.0", 3, true},
    {"gamma.1", 5, true},
    {"gamma.2", 6, true},
    {"gamma.3", 7, true},
    {"gamma.4", 8, true},
    {"delta.0", 3, true},
    {"delta.1", 9, true},
    {"delta.2", 10, true},
    {"delta.3", 11, true},
    {"delta.4", 12, true},
    {"delta.5", 4, true},
    {"delta.6", 17, true},
    {"delta.7", 18, true},
    {"delta.8", 19, true},
    {"delta.9", 20, true},
    {"generate", 2, false},
}};

}

std::span<const ChainSlot> chain_slots() noexcept {
    return chain;
}

}
