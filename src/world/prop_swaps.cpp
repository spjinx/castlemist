/// @file
/// @brief The distinct texture swap sets of a map's props (see prop_swaps.h).

#include "castlemist/world/prop_swaps.h"

#include <algorithm>
#include <map>

namespace castlemist::world {

namespace {

int slot_of(const std::string& name) {
    for (int k = 0; k < static_cast<int>(std::size(kPropBlitSlots)); ++k)
        if (name == kPropBlitSlots[k]) return k;
    return -1;
}

} // namespace

uint32_t swapped_texture(const BlitSlots& slots, uint32_t fileId, const PropBlit& blit) {
    if (fileId == 0) return 0;
    for (const auto& [own, name] : slots) {
        if (own != fileId) continue;
        const int k = slot_of(name);
        if (k >= 0 && blit[static_cast<size_t>(k)]) return blit[static_cast<size_t>(k)];
    }
    return fileId;
}

PropBlit effective_blit(const BlitSlots& slots, const PropBlit& blit) {
    PropBlit out{};
    for (const auto& [own, name] : slots) {
        const int k = slot_of(name);
        if (k < 0) continue;
        const uint32_t to = blit[static_cast<size_t>(k)];
        if (to && to != own) out[static_cast<size_t>(k)] = to;
    }
    return out;
}

std::array<uint8_t, 4> placed_color(const uint8_t c[4]) {
    const bool neutral = c[0] == 0x80 && c[1] == 0x80 && c[2] == 0x80 && c[3] == 0x80;
    return neutral ? std::array<uint8_t, 4>{} : std::array<uint8_t, 4>{c[0], c[1], c[2], c[3]};
}

std::array<float, 4> model_color(const std::array<uint8_t, 4>& c) {
    if (c == std::array<uint8_t, 4>{}) return {0.5f, 0.5f, 0.5f, 0.5f};
    return {c[2] / 255.0f, c[1] / 255.0f, c[0] / 255.0f, c[3] / 255.0f};
}

PropSwaps prop_swaps(const WorldScene& s) {
    PropSwaps out;
    out.ofProp.assign(s.props.size(), -1);
    out.ofModel.resize(s.models.size());
    std::map<PropSwap, int32_t> seen;
    for (size_t i = 0; i < s.props.size(); ++i) {
        const PropInstance& p = s.props[i];
        if (p.model >= s.models.size()) continue;
        PropSwap b{p.model, {}, p.constants, placed_color(p.color), p.animSequence, {}};
        std::copy(std::begin(p.blit), std::end(p.blit), b.blit.begin());
        if (b == PropSwap{p.model}) continue;
        const auto [it, fresh] = seen.try_emplace(b, static_cast<int32_t>(out.sets.size()));
        if (fresh) {
            out.ofModel[p.model].push_back(static_cast<uint32_t>(out.sets.size()));
            out.sets.push_back(std::move(b));
        }
        out.ofProp[i] = it->second;
    }
    return out;
}

} // namespace castlemist::world
