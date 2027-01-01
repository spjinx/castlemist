/// @file
/// @brief The other skins out of the content packs (castlemist/format/more_skins.h).

#include "castlemist/format/more_skins.h"

#include "content_pack_view.h"

#include <algorithm>
#include <set>
#include <unordered_map>
#include <utility>

namespace castlemist::collect {
namespace {

namespace cs = castlemist::cschema;
using cs::Pack, cs::Ref, cs::kNoRef, cs::ref_of;

enum Type : uint32_t { kColor = 9, kGlider = 23, kItem = 35, kJadeBot = 38, kDoor = 42, kMailCarrier = 44, kFinisher = 55, kSkin = 66, kEffect = 183 };
constexpr uint32_t kToolSkin = 9;   // a skin's type, at +128: gathering tools and fishing rods

struct Color {
    Ref at = 0;
    uint32_t id = 0;
};
struct Item {
    uint32_t id = 0, text = 0;
    Ref to = kNoRef;
};
struct Effect {
    uint32_t file = 0;        ///< its model
    uint64_t bone = 0, clip = 0;
    uint32_t sound = 0;       ///< its sound script
    std::vector<Ref> parts;   ///< of a group
};
struct Found {
    MoreSkin s;
    std::vector<Ref> effects;
    std::array<Ref, 4> colors{kNoRef, kNoRef, kNoRef, kNoRef};
};
struct Part {
    std::vector<Found> found;
    std::vector<Color> colors;
    std::vector<Item> items;
    std::vector<std::pair<Ref, Effect>> effects;
    std::vector<Ref> glider_effects;
};

uint64_t token(const Pack& p, uint32_t row, uint32_t at) { return p.u32(row, at) | uint64_t{p.u32(row, at + 4)} << 32; }

/// What a rod or a tool is for: the first number of the block behind its +136.
uint32_t tool_use(const Pack& p, uint32_t row) {
    const auto at = p.list_start(row, 136);
    return at ? p.u32(at->first, at->second) : UINT32_MAX;
}

/// What a tool without a model of its own shows at work, like a beast that digs: effects in the same
/// block, its list at +24, the count at +32, one every 32 bytes.
std::vector<Ref> tool_effects(const Pack& p, uint32_t row) {
    const auto at = p.list_start(row, 136);
    return at ? p.list(at->first, at->second + 24, at->second + 32, 32) : std::vector<Ref>{};
}

std::optional<Found> read_found(const Pack& p, uint32_t row, uint32_t type) {
    Found f;
    MoreSkin& s = f.s;
    s.id = p.u32(row, 40);
    const auto effect = [&](uint32_t at) {
        if (const Ref r = p.link(row, at); r != kNoRef) f.effects.push_back(r);
    };
    switch (type) {
    case kJadeBot:
        s.kind = MoreKind::JadeBot;
        s.name_text = p.u32(row, 128), s.about_text = p.u32(row, 132);
        s.icon = p.file(row, 120);
        effect(48);
        break;
    case kMailCarrier:
        s.kind = MoreKind::MailCarrier;
        s.name_text = p.u32(row, 88), s.about_text = p.u32(row, 92);
        s.icon = p.file(row, 80);
        effect(64);
        effect(48);
        break;
    case kDoor:
        s.kind = MoreKind::Door;
        s.name_text = p.u32(row, 44), s.about_text = p.u32(row, 48);
        s.icon = p.file(row, 56);
        if (const uint32_t model = p.file(row, 64)) s.models.push_back(model), s.sounds.push_back(p.file(row, 152));
        for (uint32_t i = 0; i < 4; ++i) f.colors[i] = p.link(row, 80 + 8 * i), s.dyes[i].material = p.u32(row, 112 + 4 * i);
        break;
    case kFinisher:
        s.kind = MoreKind::Finisher;
        s.icon = p.file(row, 56);
        effect(112);
        break;
    case kSkin: {
        if (p.u32(row, 128) != kToolSkin) return std::nullopt;
        const uint32_t use = tool_use(p, row);
        if (use > static_cast<uint32_t>(ToolUse::Lure)) return std::nullopt;
        s.use = static_cast<ToolUse>(use);
        s.kind = s.use == ToolUse::Rod ? MoreKind::FishingRod : MoreKind::Tool;
        s.name_text = p.u32(row, 104);
        s.icon = p.file(row, 88);
        if (const uint32_t model = p.file(row, 48)) s.models.push_back(model);
        else f.effects = tool_effects(p, row);
        break;
    }
    default: return std::nullopt;
    }
    s.clips.resize(s.models.size());
    s.sounds.resize(s.models.size());
    return f;
}

Part read_part(const Pack& p, uint32_t number) {
    Part out;
    for (uint32_t row = 0; row < p.rows().size(); ++row) {
        const uint32_t type = p.rows()[row].type;
        switch (type) {
        case kColor: out.colors.push_back({p.ref(row), p.u32(row, 40)}); break;
        case kItem:
            // What it unlocks: which of the two goes by the item's own kind.
            for (const uint32_t at : {264u, 248u})
                if (const Ref to = p.link(row, at); to != kNoRef) out.items.push_back({p.u32(row, 40), p.u32(row, 128), to});
            break;
        case kGlider:
            for (const uint32_t at : {64u, 72u})
                if (const Ref r = p.link(row, at); r != kNoRef) out.glider_effects.push_back(r);
            break;
        case kEffect: {
            Effect e;
            const uint32_t kind = p.u32(row, 40);
            if (kind == 1) e.parts = p.list(row, 96, 104, 8);
            else if (kind == 6) e.file = p.file(row, 120), e.bone = token(p, row, 96), e.clip = token(p, row, 136), e.sound = p.u32(row, 192) & 1 ? 0 : p.file(row, 104);
            else break;   // a sound, a light: no model
            out.effects.emplace_back(p.ref(row), std::move(e));
            break;
        }
        default:
            if (auto f = read_found(p, row, type)) {
                f->s.place = {cs::CONTENT_ROOT_FILE_ID + number, p.rows()[row].offset};
                out.found.push_back(std::move(*f));
            }
            break;
        }
    }
    return out;
}

using Effects = std::unordered_map<Ref, Effect>;

/// Every model under an effect, in order; a group holds more effects.
void add_models(const Effects& effects, Ref effect, std::set<Ref>& seen, MoreSkin& out) {
    const auto e = effects.find(effect);
    if (e == effects.end() || !seen.insert(effect).second) return;
    if (e->second.file && std::ranges::find(out.models, e->second.file) == out.models.end()) {
        out.models.push_back(e->second.file);
        out.clips.push_back(e->second.clip);
        out.sounds.push_back(e->second.sound);
    }
    for (const Ref r : e->second.parts) add_models(effects, r, seen, out);
}

void add_held(const Effects& effects, Ref effect, std::set<Ref>& seen, std::unordered_map<uint32_t, HeldModel>& out) {
    const auto e = effects.find(effect);
    if (e == effects.end() || !seen.insert(effect).second) return;
    if (e->second.file) out.try_emplace(e->second.file, HeldModel{e->second.bone, e->second.clip, e->second.sound});
    for (const Ref r : e->second.parts) add_held(effects, r, seen, out);
}

void join(std::vector<Part>& parts, MoreSkins& all) {
    Effects effects;
    std::unordered_map<Ref, uint32_t> colors;
    std::unordered_map<Ref, size_t> by_place;
    std::vector<Found> found;
    for (Part& p : parts) {
        for (auto& [at, e] : p.effects) effects.emplace(at, std::move(e));
        for (const Color& c : p.colors) colors.emplace(c.at, c.id);
        std::ranges::move(p.found, std::back_inserter(found));
    }
    for (size_t i = 0; i < found.size(); ++i)
        by_place.emplace(ref_of(found[i].s.place.pack_file_id - cs::CONTENT_ROOT_FILE_ID, found[i].s.place.offset), i);
    // The oldest item that gives it.
    for (const Part& p : parts)
        for (const Item& item : p.items)
            if (const auto it = by_place.find(item.to); it != by_place.end())
                if (MoreSkin& s = found[it->second].s; !s.item || item.id < s.item) s.item = item.id, s.item_text = item.text;

    std::set<Ref> seen_gliders;
    for (const Part& p : parts)
        for (const Ref r : p.glider_effects) add_held(effects, r, seen_gliders, all.gliders);

    std::vector<MoreSkin>& out = all.list;
    out.reserve(found.size());
    for (Found& f : found) {
        for (size_t k = 0; k < 4; ++k) {
            if (const auto c = colors.find(f.colors[k]); c != colors.end()) f.s.dyes[k].color = c->second;
            if (f.s.dyes[k].material > 3) f.s.dyes[k].material = 0;
        }
        std::set<Ref> seen;
        for (const Ref r : f.effects) add_models(effects, r, seen, f.s);
        out.push_back(std::move(f.s));
    }
    std::ranges::sort(out, {}, [](const MoreSkin& s) { return std::pair{s.kind, s.id}; });
}

} // namespace

uint32_t content_type(MoreKind kind) {
    static constexpr uint32_t k[kMoreKinds] = {kJadeBot, kMailCarrier, kDoor, kSkin, kSkin, kFinisher};
    return k[static_cast<size_t>(kind)];
}

const char* tool_word(ToolUse use) {
    static constexpr const char* k[] = {"Sickle", "Axe", "Pick", "Fishing rod", "Bait", "Lure"};
    return k[static_cast<size_t>(use)];
}

MoreSkins load_more_skins(const cs::ReadContentPack& read_pack, const std::function<void(size_t)>& progress, const std::function<bool()>& stop) {
    MoreSkins out;
    auto got = cs::read_pack_parts<Part>(read_pack, read_part, progress, stop);
    out.error = std::move(got.error), out.stopped = got.stopped;
    if (!got.parts.empty()) join(got.parts, out);
    return out;
}

} // namespace castlemist::collect
