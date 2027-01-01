/// @file
/// @brief The composite data viewer's rows (castlemist/ui/shell_composite.h): labels,
///        the overview and its atlas layouts, the race list, a race's overview, parts
///        and variants. Pure: no archive, no window.

#include "castlemist/ui/shell_composite.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <unordered_map>

#include "castlemist/npc/tokens.h"
#include "castlemist/ripper/atlas.h"

namespace castlemist::ui::shell {
namespace {

namespace cmp = castlemist::composite;

const char kSep[] = " \xC2\xB7 ";      // " · "
const char kTimes[] = " \xC3\x97 ";    // " × "
const char kDash[] = "\xE2\x80\x93";   // "–"

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool all_digits(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t");
    return s.substr(a, b - a + 1);
}

bool starts_with(const std::string& s, const std::string& prefix) { return s.compare(0, prefix.size(), prefix) == 0; }

OverviewCell file_cell(uint32_t id, std::string tip = {}) {
    OverviewCell c;
    if (!id) {
        c.text = kDash;
        c.kind = CellKind::Muted;
        return c;
    }
    c.text = std::to_string(id);
    c.kind = CellKind::File;
    c.value = id;
    c.tip = tip.empty() ? "Open file " + c.text : std::move(tip);
    return c;
}

OverviewCell text_cell(std::string text, CellKind kind = CellKind::Text) {
    OverviewCell c;
    c.text = std::move(text);
    c.kind = kind;
    return c;
}

/// A token as a chip: a Part cell when the race has it.
OverviewCell token_cell(const CompositeDoc& doc, int race, uint64_t token) {
    OverviewCell c;
    if (!token) return text_cell(kDash, CellKind::Muted);
    c.text = composite_token_name(token);
    const int part = composite_part_of(doc, race, token);
    if (part >= 0) {
        c.kind = CellKind::Part;
        c.value = static_cast<uint32_t>(part);
        c.tip = "Show " + c.text + " in Parts";
    } else {
        c.kind = CellKind::Muted;
        c.tip = c.text + " is not a part of this race";
    }
    return c;
}

OverviewSection chips(const CompositeDoc& doc, int race, const char* title, const std::vector<uint64_t>& tokens) {
    OverviewSection s;
    s.kind = SectionKind::Chips;
    s.title = title;
    s.count = composite_count_label(tokens.size());
    for (uint64_t t : tokens) s.cells.push_back(token_cell(doc, race, t));
    return s;
}

std::string color_label(const cmp::VariantColor& c) {
    char b[64];
    std::snprintf(b, sizeof b, "%u %u %u %u %u", unsigned{c.brightness}, unsigned{c.contrast}, unsigned{c.hue},
                  unsigned{c.saturation}, unsigned{c.lightness});
    return b;
}

std::string hex(uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llX", static_cast<unsigned long long>(v));
    return b;
}

} // namespace

// ---------------------------------------------------------------- labels --

std::string composite_count_label(uint64_t n) {
    const std::string digits = std::to_string(n);
    std::string out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return out;
}

std::string composite_token_name(uint64_t token) {
    std::string name = castlemist::npc::decode_token(token);
    return name.empty() ? hex(token) : name;
}

std::string composite_slot_name(unsigned type) {
    static const char* const kNames[] = {"chest", "feet",  "hands", "legs",   "beard",    "face",         "hair",     "ears",
                                         "boots", "coat",  "gloves", "helm",  "leggings", "aquatic helm", "shoulders"};
    return type < std::size(kNames) ? kNames[type] : std::string();
}

// ------------------------------------------------------------- the file --

std::shared_ptr<const CompositeDoc> make_composite_doc(cmp::Composite comp) {
    auto doc = std::make_shared<CompositeDoc>();
    auto owned = std::make_shared<const cmp::Composite>(std::move(comp));
    doc->comp = owned;
    doc->parts.resize(owned->races.size());
    doc->variant_race.assign(owned->races.size(), -1);
    std::unordered_map<std::string, int> by_name;
    for (size_t r = 0; r < owned->races.size(); ++r) by_name.emplace(owned->races[r].name, static_cast<int>(r));
    for (size_t r = 0; r < owned->races.size(); ++r) {
        const cmp::CompositeRace& race = owned->races[r];
        std::vector<CompositePart>& parts = doc->parts[r];
        parts.reserve(race.file_data_entries.size());
        std::unordered_map<uint64_t, int> seen;
        for (size_t e = 0; e < race.file_data_entries.size(); ++e) {
            const cmp::CompositeFileData& fd = race.file_data_entries[e];
            CompositePart p;
            p.fd = &fd;
            p.name = composite_token_name(fd.token);
            p.entry = static_cast<int>(e);
            p.first = ++seen[fd.token] == 1;
            parts.push_back(std::move(p));
        }
        for (CompositePart& p : parts) p.same_name = seen[p.fd->token];
        std::stable_sort(parts.begin(), parts.end(), [](const CompositePart& a, const CompositePart& b) {
            return a.name != b.name ? a.name < b.name : a.fd->token < b.fd->token;
        });
        if (race.variant_ref_race) {
            // The token names the race in lower case ("humanmale"); the races carry
            // their name both ways.
            for (size_t o = 0; o < owned->races.size(); ++o)
                if (owned->races[o].name_token == race.variant_ref_race ||
                    lower(owned->races[o].name) == castlemist::npc::decode_token(race.variant_ref_race)) {
                    doc->variant_race[r] = static_cast<int>(o);
                    break;
                }
        }
    }
    return doc;
}

int composite_part_of(const CompositeDoc& doc, int race, uint64_t token) {
    if (race < 0 || static_cast<size_t>(race) >= doc.parts.size()) return -1;
    const std::vector<CompositePart>& parts = doc.parts[static_cast<size_t>(race)];
    // Sorted by name: find the name's run, then the token in it.
    const std::string name = composite_token_name(token);
    auto it = std::lower_bound(parts.begin(), parts.end(), name,
                               [](const CompositePart& p, const std::string& n) { return p.name < n; });
    for (; it != parts.end() && it->name == name; ++it)
        if (it->fd->token == token) return static_cast<int>(it - parts.begin());
    return -1;
}

// -------------------------------------------------------------- overview --

std::string composite_summary(const CompositeDoc& doc) {
    const cmp::Composite& c = *doc.comp;
    return "How player characters and humanoid NPCs are put together. For each race and sex: the skeleton, "
           "faces, hair styles, body shapes, skin patterns, NPC looks, and every body and armour part with its "
           "mesh, textures and dye masks. Chunk version " +
           std::to_string(c.chunk_version) + ", config version " + std::to_string(c.config_version) + ", " +
           composite_count_label(c.bone_scales.size()) + " shared bone scales.";
}

int composite_rect_slot(const cmp::BlitRectSet& set, size_t rect) {
    const std::vector<uint8_t>& idx = set.rect_index;
    if (idx.size() < 2 || idx.front() != 0 || idx.back() != set.rects.size() || rect >= set.rects.size()) return -1;
    for (size_t s = 1; s < idx.size(); ++s)
        if (idx[s] < idx[s - 1]) return -1;
    for (size_t s = 0; s + 1 < idx.size(); ++s)
        if (rect >= idx[s] && rect < idx[s + 1]) return static_cast<int>(s);
    return -1;
}

std::vector<AtlasView> composite_atlases(const cmp::Composite& comp) {
    std::vector<AtlasView> out;
    for (const cmp::BlitRectSet& set : comp.blit_sets) {
        AtlasView a;
        a.name = set.name.empty() ? "(unnamed)" : set.name;
        a.facts = std::to_string(set.width) + kTimes + std::to_string(set.height) + kSep +
                  composite_count_label(set.rects.size()) + (set.rects.size() == 1 ? " rect" : " rects");
        const float w = set.width ? static_cast<float>(set.width) : 1024.0f;
        const float h = set.height ? static_cast<float>(set.height) : 1024.0f;
        for (size_t k = 0; k < set.rects.size(); ++k) {
            const cmp::BlitRect& r = set.rects[k];
            AtlasRectView v;
            v.x = std::clamp(r.x0 / w, 0.0f, 1.0f);
            v.y = std::clamp(r.y0 / h, 0.0f, 1.0f);
            v.w = std::clamp(r.x1 / w, 0.0f, 1.0f) - v.x;
            v.h = std::clamp(r.y1 / h, 0.0f, 1.0f) - v.y;
            if (v.w <= 0 || v.h <= 0) continue;
            v.label = std::to_string(k);
            v.tip = "rect " + v.label + kSep + "(" + std::to_string(r.x0) + ", " + std::to_string(r.y0) + ") " + kDash +
                    " (" + std::to_string(r.x1) + ", " + std::to_string(r.y1) + ")";
            const int slot = composite_rect_slot(set, k);
            if (slot >= 0) {
                v.tip += std::string(kSep) + "slot " + std::to_string(slot);
                if (const char* name = castlemist::ripper::atlas_slot_name(static_cast<size_t>(slot)))
                    v.tip += std::string(": ") + name;
            }
            a.rects.push_back(std::move(v));
        }
        out.push_back(std::move(a));
    }
    return out;
}

// ----------------------------------------------------------------- races --

std::vector<RaceRow> composite_race_rows(const CompositeDoc& doc) {
    std::vector<RaceRow> out;
    for (const cmp::CompositeRace& r : doc.comp->races) {
        RaceRow row;
        row.name = r.name.empty() ? composite_token_name(r.name_token) : r.name;
        const size_t n = r.file_data_entries.size();
        row.counts = composite_count_label(n) + (n == 1 ? " part" : " parts") + kSep +
                     composite_count_label(r.variants.size()) + (r.variants.size() == 1 ? " variant" : " variants");
        out.push_back(std::move(row));
    }
    return out;
}

std::vector<OverviewSection> composite_race_overview(const CompositeDoc& doc, int race) {
    std::vector<OverviewSection> out;
    if (race < 0 || static_cast<size_t>(race) >= doc.comp->races.size()) return out;
    const cmp::CompositeRace& r = doc.comp->races[static_cast<size_t>(race)];

    OverviewSection facts;
    facts.kind = SectionKind::Facts;
    facts.title = "Race";
    auto fact = [&](std::string label, OverviewCell value) {
        value.sub = std::move(value.text);
        value.text = std::move(label);
        facts.cells.push_back(std::move(value));
    };
    fact("Skeleton", file_cell(r.skeleton_file, "Open the skeleton"));
    {
        size_t repeated = 0;
        for (const CompositePart& p : doc.parts[static_cast<size_t>(race)]) repeated += p.same_name > 1 && !p.first;
        OverviewCell c = text_cell(composite_count_label(r.file_data_entries.size()));
        if (repeated) {
            c.text += " (" + composite_count_label(repeated) + " repeat a name)";
            c.tip = "These entries carry the name of an earlier entry. Castlemist looks a part up by name and finds "
                    "the first; which one the game uses is UNPROVEN.";
        }
        fact("Parts", std::move(c));
    }
    fact("Variants", text_cell(composite_count_label(r.variants.size())));
    const int ref = static_cast<size_t>(race) < doc.variant_race.size() ? doc.variant_race[static_cast<size_t>(race)] : -1;
    if (r.variant_ref_race)
        fact("Variants use", text_cell(ref >= 0 ? doc.comp->races[static_cast<size_t>(ref)].name
                                                : composite_token_name(r.variant_ref_race)));
    if (r.base_head_token) fact("Base head", token_cell(doc, race, r.base_head_token));
    fact("Type", text_cell(std::to_string(r.type)));
    fact("Flags", text_cell(hex(r.flags)));
    if (!r.eye_color_palette.empty()) fact("Eye colors", text_cell(r.eye_color_palette));
    if (!r.hair_color_palette.empty()) fact("Hair colors", text_cell(r.hair_color_palette));
    if (!r.skin_color_palette.empty()) fact("Skin colors", text_cell(r.skin_color_palette));
    if (!r.skin_pattern_palette.empty()) fact("Pattern colors", text_cell(r.skin_pattern_palette));
    std::string physiques = composite_count_label(r.body_bone_scales.size());
    if (!r.body_bone_scale_files.empty()) {
        physiques += ":";
        for (size_t i = 0; i < r.body_bone_scale_files.size(); ++i)
            physiques += (i ? ", " : " ") + r.body_bone_scale_files[i];
    }
    fact("Body shapes", text_cell(physiques));
    fact("Face shapes", text_cell(composite_count_label(r.face_bone_scales.size())));
    out.push_back(std::move(facts));

    if (!r.faces.empty()) out.push_back(chips(doc, race, "Faces", r.faces));
    if (!r.hair_styles.empty()) out.push_back(chips(doc, race, "Hair styles", r.hair_styles));
    if (!r.ears.empty()) out.push_back(chips(doc, race, "Ears", r.ears));
    if (!r.beards.empty()) out.push_back(chips(doc, race, "Beards", r.beards));

    if (!r.skin_styles.empty()) {
        OverviewSection s;
        s.kind = SectionKind::Table;
        s.title = "Body styles";
        s.count = composite_count_label(r.skin_styles.size());
        s.columns = {"#", "chest", "feet", "hands", "legs"};
        for (size_t i = 0; i < r.skin_styles.size(); ++i) {
            s.cells.push_back(text_cell(std::to_string(i), CellKind::Muted));
            for (uint64_t t : r.skin_styles[i]) s.cells.push_back(token_cell(doc, race, t));
        }
        out.push_back(std::move(s));
    }
    if (!r.skin_patterns.empty()) {
        OverviewSection s;
        s.kind = SectionKind::Table;
        s.title = "Skin patterns";
        s.count = composite_count_label(r.skin_patterns.size());
        s.columns = {"#", "chest", "face", "feet", "hands", "legs", "ears"};
        for (size_t i = 0; i < r.skin_patterns.size(); ++i) {
            s.cells.push_back(text_cell(std::to_string(i), CellKind::Muted));
            for (uint32_t f : r.skin_patterns[i]) s.cells.push_back(file_cell(f));
        }
        out.push_back(std::move(s));
    }
    if (!r.anim_overrides.empty()) {
        OverviewSection s;
        s.kind = SectionKind::Pairs;
        s.title = "Animation overrides";
        s.count = composite_count_label(r.anim_overrides.size());
        for (const cmp::AnimOverride& a : r.anim_overrides) {
            OverviewCell c = file_cell(a.file_id, "Open the animation for " + composite_token_name(a.anim_role));
            c.sub = std::move(c.text);
            c.text = composite_token_name(a.anim_role);
            s.cells.push_back(std::move(c));
        }
        out.push_back(std::move(s));
    }
    return out;
}

// ----------------------------------------------------------------- parts --

std::vector<int> composite_part_filter(const CompositeDoc& doc, int race, const std::string& filter) {
    std::vector<int> out;
    if (race < 0 || static_cast<size_t>(race) >= doc.parts.size()) return out;
    const std::vector<CompositePart>& parts = doc.parts[static_cast<size_t>(race)];
    const std::string f = lower(trim(filter));
    const bool digits = all_digits(f);
    const uint32_t number = digits && f.size() <= 10 ? static_cast<uint32_t>(std::min(std::stoull(f), 0xFFFFFFFFull)) : 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        const cmp::CompositeFileData& fd = *parts[i].fd;
        bool keep = f.empty();
        if (!keep && digits) {
            keep = fd.mesh_base && starts_with(std::to_string(fd.mesh_base), f);
            const uint32_t ids[] = {fd.mesh_base,  fd.mesh_overlap,   fd.texture_base, fd.texture_normal, fd.mask_cut,
                                    fd.mask_dye[0], fd.mask_dye[1], fd.mask_dye[2],   fd.mask_dye[3]};
            for (uint32_t id : ids) keep = keep || (number && id == number);
        }
        if (!keep && !digits && !f.empty()) keep = lower(parts[i].name).find(f) != std::string::npos;
        if (keep) out.push_back(static_cast<int>(i));
    }
    return out;
}

std::string composite_filter_count(size_t shown, size_t all, const char* noun) {
    const std::string n = std::string(" ") + noun + (all == 1 ? "" : "s");
    if (shown == all) return composite_count_label(all) + n;
    return composite_count_label(shown) + " of " + composite_count_label(all) + n;
}

// -------------------------------------------------------------- variants --

namespace {

/// The part a variant component names: in the race, else in the race its variants
/// use. {race, part}; part -1 when neither has it.
std::pair<int, int> component_part(const CompositeDoc& doc, int race, uint64_t token) {
    const int own = composite_part_of(doc, race, token);
    if (own >= 0) return {race, own};
    const int ref = static_cast<size_t>(race) < doc.variant_race.size() ? doc.variant_race[static_cast<size_t>(race)] : -1;
    if (ref >= 0) {
        const int other = composite_part_of(doc, ref, token);
        if (other >= 0) return {ref, other};
    }
    return {race, -1};
}

} // namespace

std::vector<VariantRow> composite_variant_rows(const CompositeDoc& doc, int race, const std::string& filter) {
    std::vector<VariantRow> out;
    if (race < 0 || static_cast<size_t>(race) >= doc.comp->races.size()) return out;
    const cmp::CompositeRace& r = doc.comp->races[static_cast<size_t>(race)];
    const std::string f = lower(trim(filter));
    for (size_t i = 0; i < r.variants.size(); ++i) {
        const cmp::CompositeVariant& v = r.variants[i];
        VariantRow row;
        row.variant = static_cast<int>(i);
        row.name = composite_token_name(v.token);
        row.components = composite_count_label(v.components.size());
        // Into the presets all races share. The name is that of the same body type in the race
        // whose parts the look wears: its own, else the one an NPC race refers to.
        const int ref = doc.variant_race[static_cast<size_t>(race)];
        const cmp::CompositeRace& owner = r.body_bone_scale_files.empty() && ref >= 0 ? doc.comp->races[static_cast<size_t>(ref)] : r;
        const auto& own = owner.body_bone_scales;
        const size_t at = v.bone_scale_index < doc.comp->bone_scales.size()
                              ? static_cast<size_t>(std::find(own.begin(), own.end(), doc.comp->bone_scales[v.bone_scale_index]) - own.begin())
                              : own.size();
        row.preset = at < std::min(own.size(), owner.body_bone_scale_files.size()) ? owner.body_bone_scale_files[at]
                     : v.bone_scale_index == 0xFFFFFFFFu ? std::string("no build")
                                                         : "build #" + std::to_string(v.bone_scale_index);
        row.skin = "style " + std::to_string(v.skin_style) + kSep + "color " + std::to_string(v.skin_index);
        for (size_t k = 0; k < v.components.size(); ++k)
            row.names += (k ? ", " : "") + composite_token_name(v.components[k].token);
        if (!f.empty() && lower(row.name).find(f) == std::string::npos && lower(row.names).find(f) == std::string::npos) continue;
        out.push_back(std::move(row));
    }
    return out;
}

OverviewSection composite_variant_detail(const CompositeDoc& doc, int race, int variant) {
    OverviewSection s;
    s.kind = SectionKind::Table;
    if (race < 0 || static_cast<size_t>(race) >= doc.comp->races.size()) return s;
    const cmp::CompositeRace& r = doc.comp->races[static_cast<size_t>(race)];
    if (variant < 0 || static_cast<size_t>(variant) >= r.variants.size()) return s;
    const cmp::CompositeVariant& v = r.variants[static_cast<size_t>(variant)];
    s.title = composite_token_name(v.token);
    s.count = composite_count_label(v.components.size());
    s.columns = {"component", "slot", "color 1", "color 2", "color 3", "color 4"};
    s.note = "Colors as stored: brightness, contrast, hue, saturation, lightness. How the game turns them into "
             "RGB is not decoded (UNPROVEN).";
    for (const cmp::VariantComponent& c : v.components) {
        const auto [owner, part] = component_part(doc, race, c.token);
        OverviewCell name;
        name.text = composite_token_name(c.token);
        if (part >= 0 && owner == race) {
            name.kind = CellKind::Part;
            name.value = static_cast<uint32_t>(part);
            name.tip = "Show " + name.text + " in Parts";
        } else {
            name.kind = CellKind::Muted;
            name.tip = part >= 0 ? name.text + " is a part of " + doc.comp->races[static_cast<size_t>(owner)].name
                                 : name.text + " is not a part of this race";
        }
        s.cells.push_back(std::move(name));
        std::string slot;
        if (part >= 0) {
            const cmp::CompositeFileData& fd = *doc.parts[static_cast<size_t>(owner)][static_cast<size_t>(part)].fd;
            const std::string what = composite_slot_name(fd.type);
            slot = std::to_string(fd.type) + (what.empty() ? "" : " " + what);
        }
        s.cells.push_back(text_cell(slot.empty() ? std::string(kDash) : slot, slot.empty() ? CellKind::Muted : CellKind::Text));
        for (const cmp::VariantColor& col : c.colors) s.cells.push_back(text_cell(color_label(col), CellKind::Muted));
    }
    // The look's own colours, one row.
    const std::pair<const char*, const cmp::VariantColor*> own[] = {
        {"eyes", &v.eye}, {"hair", &v.hair}, {"hair 2", &v.hair2}, {"pattern", &v.pattern}, {"skin", &v.skin}};
    for (const auto& [label, col] : own) {
        s.cells.push_back(text_cell(label));
        s.cells.push_back(text_cell(kDash, CellKind::Muted));
        s.cells.push_back(text_cell(color_label(*col), CellKind::Muted));
        for (int k = 0; k < 3; ++k) s.cells.push_back(text_cell("", CellKind::Muted));
    }
    return s;
}

} // namespace castlemist::ui::shell
