/// @file
/// @brief Dyes on the whole character (castlemist/ui/char_dyes.h).

#include "castlemist/ui/char_dyes.h"

#include "detail/dye_list.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "castlemist/armor/set_assembly.h"
#include "castlemist/character/resolver.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/look.h"

namespace castlemist::ui::char_editor {

namespace rp = castlemist::ripper;
using character::ManifestDye;
using composite::CompositeFileData;

bool offers_dye(const CompositeFileData& piece, int c) {
    return c >= 0 && c < 4 && piece.mask_dye[static_cast<size_t>(c)] && !(c == 0 && (piece.flags & kChannel1IsSkin));
}

int dye_material(const CompositeFileData& piece, int c) { return armor::dye_material(piece.dye_flags, static_cast<size_t>(c)); }

std::optional<ManifestDye> dye_on(const cmap::Palette& palette, uint32_t color, int c, int material) {
    const auto it = std::find_if(palette.colors.begin(), palette.colors.end(), [&](const cmap::PaletteColor& p) { return p.id == color; });
    if (it == palette.colors.end() || it->materials.empty()) return std::nullopt;
    const size_t m = static_cast<size_t>(std::clamp(material, 0, 3));
    ManifestDye d;
    d.slot = c;
    d.color_id = color;
    d.color_name = rp::color_name(color);
    d.material = rp::kDyeMaterials[m];
    d.shift = rp::to_dye_shift(it->materials[m < it->materials.size() ? m : 0]);   // no entry for it: cloth's
    d.rgb = rp::apply_dye(rp::dye_matrix(*d.shift), palette.base);
    d.known = true;
    return d;
}

namespace {

const ManifestDye* on_channel(const std::vector<ManifestDye>& dyes, int c) {
    const auto it = std::find_if(dyes.begin(), dyes.end(), [&](const ManifestDye& d) { return d.slot == c; });
    return it == dyes.end() ? nullptr : &*it;
}

int material_index(const std::string& name) {
    for (int i = 0; i < 4; ++i)
        if (name == rp::kDyeMaterials[i]) return i;
    return 0;
}

int material_of(const DyePart& part, int c) {
    if (part.piece) return dye_material(*part.piece, c);
    const ManifestDye* own = on_channel(part.own, c);
    return own ? material_index(own->material) : 0;
}

/// Whether a dye on channel @p c shows on @p part.
bool takes(const DyeThing& thing, const DyePart& part, int c) {
    return thing.offered[static_cast<size_t>(c)] && (part.piece ? offers_dye(*part.piece, c) : on_channel(part.own, c) != nullptr);
}

/// The skin a slot was asked to wear, 0 when it was no skin's number.
uint32_t skin_asked(const Editor& editor, Slot slot) {
    const SlotRequest* rq = editor.request(slot);
    return rq && rq->kind == SourceKind::Skin ? static_cast<uint32_t>(std::strtoul(rq->text.c_str(), nullptr, 10)) : 0;
}

/// The default dyes of the skin worn as @p token: the one asked for, or the first that is this piece.
std::array<uint32_t, 4> default_dyes(uint32_t asked, uint64_t token) {
    if (const cmap::ArmorSkinFacts* a = asked ? cmap::armor_skin(asked) : nullptr; a && a->token == token) return a->default_dyes;
    for (const cmap::ArmorSkinFacts& a : cmap::armor_skins())
        if (token && a.token == token) return a.default_dyes;
    return {};
}

/// The own dyes of the back item with model @p model.
std::vector<ManifestDye> back_own(uint32_t asked, uint32_t model, const std::string& race) {
    const character::CmapAssetLookup assets;
    const auto has = [&](uint32_t skin) { return cmap::back_model(skin, race) == model; };
    if (asked && has(asked)) return assets.back_dyes(asked);
    uint32_t first = 0;
    for (const auto& [skin, facts] : cmap::skin_facts())
        if (facts.type == cmap::SkinFacts::kBack && (!first || skin < first) && has(skin)) first = skin;
    return first ? assets.back_dyes(first) : std::vector<ManifestDye>{};
}

} // namespace

const ManifestDye* DyeThing::now(int c) const {
    for (const DyePart& p : parts)
        if (takes(*this, p, c))
            if (const ManifestDye* d = on_channel(p.now, c)) return d;
    return nullptr;
}
const ManifestDye* DyeThing::own(int c) const {
    for (const DyePart& p : parts)
        if (takes(*this, p, c))
            if (const ManifestDye* d = on_channel(p.own, c)) return d;
    return nullptr;
}

std::vector<ManifestDye> own_dyes(const cmap::Palette& palette, const CompositeFileData& piece, const std::array<uint32_t, 4>& colors) {
    std::vector<ManifestDye> out;
    for (int c = 0; c < 4; ++c) {
        if (!piece.mask_dye[static_cast<size_t>(c)]) continue;
        const int material = dye_material(piece, c);
        const uint32_t own = colors[static_cast<size_t>(c)];
        std::optional<ManifestDye> d = own ? dye_on(palette, own, c, material) : std::nullopt;
        if (!d) d = dye_on(palette, rp::kDyeRemover, c, material);
        if (d) out.push_back(std::move(*d));
    }
    return out;
}

int outfit_channels(uint32_t id) {
    // Outfit record (content type 51) +0x58, read for all 138 outfits on 2026-12-30: these have 3, the others 4. Some
    // of these have a fourth mask on norn bodies all the same.
    constexpr uint32_t kThree[] = {1, 20, 62, 63, 64, 66, 67, 71, 89, 90, 95, 113, 132};
    return std::binary_search(std::begin(kThree), std::end(kThree), id) ? 3 : 4;
}

void settle(DyeThing& thing) {
    thing.offered = {};
    thing.skin_channel = false;
    for (const DyePart& p : thing.parts) {
        if (!p.piece) {
            for (int c = 0; c < 4 && on_channel(p.own, c); ++c) thing.offered[static_cast<size_t>(c)] = true;
            continue;
        }
        for (int c = 0; c < 4; ++c)
            if (offers_dye(*p.piece, c)) thing.offered[static_cast<size_t>(c)] = true;
        if (p.piece->mask_dye[0] && !offers_dye(*p.piece, 0)) thing.skin_channel = true;
    }
    for (int c = thing.channels; c < 4; ++c) thing.offered[static_cast<size_t>(c)] = false;
    if (thing.offered[0]) thing.skin_channel = false;   // an outfit where only some pieces do
}

std::vector<DyeThing> dyeable(const Editor& editor) {
    std::vector<DyeThing> out;
    const cmap::Palette* palette = rp::dye_palette();
    const auto comp = editor.composite_file();
    if (!editor.live() || !palette || !comp) return out;
    character::CharacterManifest manifest;
    rp::AssemblyOptions look;
    character::WornOutfit outfit;
    editor.composed(manifest, look, &outfit);
    const std::string race = manifest.race + manifest.gender;
    const composite::CompositeRace* body = comp->race(race);
    if (!body) return out;
    const bool outfit_on = editor.outfit_seen();
    if (outfit_on && outfit.id) {
        DyeThing t;
        t.slot = Slot::Outfit;
        t.channels = outfit_channels(outfit.id);
        for (character::ManifestPiece& p : character::outfit_pieces(outfit.id, *comp, race, character::CmapAssetLookup{})) {
            const std::optional<Slot> slot = slot_for_manifest(p.slot);
            const CompositeFileData* fd = comp->piece(*body, p.skin_token);
            if (!slot || !fd) continue;
            DyePart part;
            part.slot = *slot;
            part.piece = *fd;
            part.own = own_dyes(*palette, *fd, {});
            for (ManifestDye& d : part.own)   // the outfit names its colours itself
                if (const ManifestDye* named = on_channel(p.dyes, d.slot)) d = *named;
            const auto worn = outfit.dyes.find(p.slot);
            part.now = worn != outfit.dyes.end() ? worn->second : p.dyes;
            t.parts.push_back(std::move(part));
        }
        settle(t);
        out.push_back(std::move(t));
    }
    for (const character::ManifestPiece& p : manifest.pieces) {
        const std::optional<Slot> slot = slot_for_manifest(p.slot);
        if (!slot || p.file_ids.empty()) continue;
        DyeThing t;
        t.slot = *slot;
        DyePart part;
        part.slot = *slot;
        part.now = p.dyes;
        if (*slot == Slot::Back) {
            part.own = back_own(skin_asked(editor, *slot), p.file_ids.front(), race);
        } else {
            if (p.skin_type != "Armor") continue;
            if (outfit_on) continue;   // under it
            const CompositeFileData* fd = comp->piece(*body, p.skin_token);
            if (!fd) continue;
            part.piece = *fd;
            part.own = own_dyes(*palette, *fd, default_dyes(skin_asked(editor, *slot), p.skin_token));
        }
        t.parts.push_back(std::move(part));
        settle(t);
        out.push_back(std::move(t));
    }
    std::stable_sort(out.begin(), out.end(), [](const DyeThing& a, const DyeThing& b) {   // from head to foot, the back last
        const auto rank = [](Slot s) {
            constexpr Slot kOrder[] = {Slot::Outfit, Slot::Head, Slot::Shoulders, Slot::Chest, Slot::Gloves, Slot::Legs, Slot::Boots, Slot::Back};
            return std::find(std::begin(kOrder), std::end(kOrder), s) - std::begin(kOrder);
        };
        return rank(a.slot) < rank(b.slot);
    });
    return out;
}

std::vector<ManifestDye> in_set(const cmap::Palette& palette, const DyeThing& thing, const DyePart& part, const DyeSet& set) {
    std::vector<ManifestDye> out;
    for (int c = 0; c < 4; ++c) {
        if (!takes(thing, part, c)) {
            if (const ManifestDye* now = on_channel(part.now, c)) out.push_back(*now);
            continue;
        }
        const uint32_t want = set[static_cast<size_t>(c)];
        std::optional<ManifestDye> d = want > rp::kDyeRemover ? dye_on(palette, want, c, material_of(part, c)) : std::nullopt;
        if (!d)
            if (const ManifestDye* own = on_channel(part.own, c)) d = *own;
        if (d) out.push_back(std::move(*d));
    }
    return out;
}

Editor::Picks set_picks(const cmap::Palette& palette, const std::vector<DyeThing>& things, const DyeSet& set) {
    Editor::Picks out;
    for (const DyeThing& t : things) {
        if (std::find(t.offered.begin(), t.offered.end(), true) == t.offered.end()) continue;
        for (const DyePart& p : t.parts)
            (t.slot == Slot::Outfit ? out.outfit_dyes : out.slot_dyes)[p.slot] = in_set(palette, t, p, set);
    }
    return out;
}

Editor::Picks channel_picks(const cmap::Palette& palette, const DyeThing& thing, int c, uint32_t color) {
    Editor::Picks out;
    if (c < 0 || c > 3 || !thing.offered[static_cast<size_t>(c)]) return out;
    DyeThing one = thing;   // the channel alone
    one.offered = {};
    one.offered[static_cast<size_t>(c)] = true;
    DyeSet set{};
    set[static_cast<size_t>(c)] = color;
    for (const DyePart& p : one.parts)
        (thing.slot == Slot::Outfit ? out.outfit_dyes : out.slot_dyes)[p.slot] = in_set(palette, one, p, set);
    return out;
}

// ---- finding a dye -----------------------------------------------------------------------

std::vector<DyeColour> dye_book(const cmap::Palette& palette) {
    std::vector<DyeColour> out;
    for (const cmap::PaletteColor* c : dyes_by_colour(palette)) {
        if (c->id <= rp::kDyeRemover || c->materials.empty()) continue;
        DyeColour d;
        d.id = c->id;
        d.name = rp::color_name(c->id);
        if (d.name.empty()) d.name = "Dye " + std::to_string(c->id);
        for (size_t m = 0; m < 4; ++m) {
            d.rgb[m] = rp::dye_swatch(palette, *c, m < c->materials.size() ? static_cast<int>(m) : 0);
            d.lab[m] = colour::to_lab(d.rgb[m]);
        }
        out.push_back(std::move(d));
    }
    return out;
}

const DyeColour* find_dye(const std::vector<DyeColour>& book, uint32_t id) {
    const auto it = std::find_if(book.begin(), book.end(), [&](const DyeColour& d) { return d.id == id; });
    return it == book.end() ? nullptr : &*it;
}

MaterialShare materials_of(const std::vector<DyeThing>& things, int c) {
    MaterialShare out{};
    for (const DyeThing& t : things)
        for (const DyePart& p : t.parts)
            if (c >= 0 && c < 4 && takes(t, p, c)) out[static_cast<size_t>(material_of(p, c))] += 1;
    if (out == MaterialShare{}) out[0] = 1;
    return out;
}

int main_material(const MaterialShare& share) {
    return static_cast<int>(std::max_element(share.begin(), share.end()) - share.begin());
}

namespace {

double apart(const DyeColour& d, const colour::Lab& want, const MaterialShare& share) {
    double sum = 0, all = 0;
    for (size_t m = 0; m < 4; ++m)
        if (share[m] > 0) sum += share[m] * colour::difference(d.lab[m], want), all += share[m];
    return all > 0 ? sum / all : colour::difference(d.lab[0], want);
}

/// The nearest dye that is not in @p used, and not so like one of them that nobody sees two.
uint32_t nearest_other(const std::vector<DyeColour>& book, const colour::Lab& want, const MaterialShare& share, const std::vector<uint32_t>& used) {
    uint32_t best = 0;
    double least = 1e30;
    for (const DyeColour& d : book) {
        if (std::any_of(used.begin(), used.end(), [&](uint32_t id) {
                const DyeColour* u = find_dye(book, id);
                return u && (u->id == d.id || colour::difference(u->lab[0], d.lab[0]) < 3);
            }))
            continue;
        if (const double a = apart(d, want, share); a < least) least = a, best = d.id;
    }
    return best;
}

} // namespace

std::vector<DyeMatch> nearest_dyes(const std::vector<DyeColour>& book, colour::Rgb8 want, const MaterialShare& share) {
    const colour::Lab lab = colour::to_lab(want);
    std::vector<DyeMatch> out;
    out.reserve(book.size());
    for (size_t i = 0; i < book.size(); ++i) out.push_back({i, apart(book[i], lab, share)});
    std::stable_sort(out.begin(), out.end(), [](const DyeMatch& a, const DyeMatch& b) { return a.apart < b.apart; });
    return out;
}

const char* closeness(double apart) {
    return apart < 2.5 ? "Almost the same" : apart < 6 ? "Very close" : apart < 12 ? "Close" : apart < 25 ? "Not close" : "Far off";
}

std::vector<ReadySet> sets_from(const std::vector<DyeColour>& book, uint32_t start, const std::array<MaterialShare, 4>& share) {
    const DyeColour* first = find_dye(book, start);
    if (!first) return {};
    const colour::Lab& c = first->lab[0];
    // The same colour turned on the wheel, and lighter or darker.
    const auto turned = [&](double degrees, double lighter, double chroma = 1) {
        const double a = degrees * 3.14159265358979 / 180;
        return colour::to_lab(colour::to_rgb({std::clamp(c.l + lighter, 4.0, 96.0), chroma * (c.a * std::cos(a) - c.b * std::sin(a)),
                                              chroma * (c.a * std::sin(a) + c.b * std::cos(a))}));
    };
    const auto make = [&](const char* name, std::array<colour::Lab, 3> with) {
        ReadySet s{name, {start, 0, 0, 0}};
        std::vector<uint32_t> used{start};
        for (size_t i = 0; i < 3; ++i) used.push_back(s.dyes[i + 1] = nearest_other(book, with[i], share[i + 1], used));
        return s;
    };
    const bool grey = std::hypot(c.a, c.b) < 8;   // no opposite on the wheel: from dark to light instead
    const double step = c.l > 70 ? -22 : 22, down = c.l < 30 ? 44 : -22;   // away from white and from black
    std::vector<ReadySet> out;
    out.push_back(make("Light and dark", {turned(0, c.l < 30 ? 22 : -22), turned(0, c.l > 70 ? -44 : c.l < 30 ? 44 : 22), turned(0, 0, 0.35)}));
    if (grey) {
        const colour::Lab other{c.l > 50 ? 15.0 : 90.0, 0, 0}, between{50, 0, 0};
        out.push_back(make("Opposite", {other, between, {c.l > 50 ? 30.0 : 70.0, 0, 0}}));
    } else {
        out.push_back(make("Opposite", {turned(180, 0), turned(0, down), turned(180, step)}));
        out.push_back(make("Neighbors", {turned(35, 0), turned(-35, 0), turned(0, down)}));
    }
    return out;
}

DyeSet set_of(const std::vector<DyeColour>& book, const std::vector<colour::Rgb8>& colours, const std::array<MaterialShare, 4>& share) {
    DyeSet out{};
    if (colours.empty()) return out;
    std::vector<uint32_t> used;
    const size_t n = std::min<size_t>(4, colours.size());
    for (size_t i = 0; i < n; ++i) used.push_back(out[i] = nearest_other(book, colour::to_lab(colours[i]), share[i], used));
    for (size_t i = n; i < 4; ++i) out[i] = out[i % n];
    return out;
}

} // namespace castlemist::ui::char_editor
