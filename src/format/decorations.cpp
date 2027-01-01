/// @file
/// @brief Homestead and guild hall decorations (castlemist/format/decorations.h).

#include "castlemist/format/decorations.h"

#include "content_pack_view.h"

#include "castlemist/format/gadgets.h"

#include <algorithm>
#include <iterator>

namespace castlemist::cschema {
namespace {

constexpr uint32_t kColorType = 9;

/// An object something points at.
struct Target {
    Ref at = 0;
    uint32_t id = 0, model = 0, kind = 0, sound = 0;
};

struct Found {
    Decoration d;
    Ref gadget = kNoRef;
};

struct FoundDoor {
    DoorSkin d;
    std::array<Ref, 4> colors{kNoRef, kNoRef, kNoRef, kNoRef};
};

/// What one pack has of all this.
struct Part {
    std::vector<Found> homestead, guild;
    std::vector<FoundDoor> doors;
    std::vector<Target> gadgets, colors;
};

Part read_part(const Pack& p, uint32_t) {
    Part out;
    for (uint32_t row = 0; row < p.rows().size(); ++row) {
        switch (p.rows()[row].type) {
        case kHomesteadDecorationType: {
            Found f;
            f.d.id = p.u32(row, 40);
            f.gadget = p.link(row, 48);
            f.d.own_model = p.file(row, 64);
            f.d.clip = p.u32(row, 96) | uint64_t{p.u32(row, 100)} << 32;
            out.homestead.push_back(f);
            break;
        }
        case kGuildDecorationType: {
            Found f;
            f.d.id = p.u32(row, 40);
            f.gadget = p.link(row, 248);
            f.d.own_model = p.file(row, 264);
            out.guild.push_back(f);
            break;
        }
        case kDoorSkinType: {
            FoundDoor f;
            f.d.id = p.u32(row, 40);
            f.d.model = p.file(row, 64);
            for (uint32_t i = 0; i < 4; ++i) {
                f.colors[i] = p.link(row, 80 + 8 * i);
                f.d.materials[i] = p.u32(row, 112 + 4 * i);
            }
            out.doors.push_back(f);
            break;
        }
        case kGadgetType: out.gadgets.push_back({p.ref(row), p.u32(row, 40), p.file(row, 120), p.u32(row, 56), p.file(row, 112)}); break;
        case kColorType: out.colors.push_back({p.ref(row), p.u32(row, 40)}); break;
        default: break;
        }
    }
    return out;
}

std::vector<Target> by_place(std::vector<Part>& parts, std::vector<Target> Part::*which) {
    std::vector<Target> all;
    for (Part& p : parts) std::ranges::move(p.*which, std::back_inserter(all));
    std::ranges::sort(all, {}, &Target::at);
    return all;
}

const Target* at(const std::vector<Target>& all, Ref r) {
    const auto it = std::ranges::lower_bound(all, r, {}, &Target::at);
    return it != all.end() && it->at == r ? &*it : nullptr;
}

} // namespace

DecorationTable read_decorations(const ReadContentPack& read_pack, const std::function<bool()>& stop) {
    DecorationTable out;
    PackParts<Part> read = read_pack_parts<Part>(read_pack, read_part, {}, stop);
    out.error = std::move(read.error), out.stopped = read.stopped;
    if (out.stopped || !out.error.empty()) return out;
    const std::vector<Target> gadgets = by_place(read.parts, &Part::gadgets), colors = by_place(read.parts, &Part::colors);
    // The guild hall list holds more than decorations (upgrades, unlocks): those lead to no gadget.
    const auto add = [&](const std::vector<Found>& found, auto& list, bool only_gadgets) {
        for (const Found& f : found) {
            const Target* g = at(gadgets, f.gadget);
            if (f.d.id == 0 || (!g && only_gadgets)) continue;
            Decoration d = f.d;
            if (g) d.model = g->model, d.kind = g->kind, d.sound = g->sound;
            if (!d.model) d.model = d.own_model;
            list.emplace(d.id, d);
        }
    };
    for (const Part& p : read.parts) {
        add(p.homestead, out.homestead, false);
        add(p.guild, out.guild, true);
        for (const FoundDoor& f : p.doors) {
            DoorSkin d = f.d;
            for (size_t i = 0; i < 4; ++i)
                if (const Target* c = at(colors, f.colors[i])) d.dyes[i] = c->id;
            out.doors.push_back(d);
        }
    }
    std::ranges::sort(out.doors, {}, &DoorSkin::id);
    return out;
}

} // namespace castlemist::cschema
