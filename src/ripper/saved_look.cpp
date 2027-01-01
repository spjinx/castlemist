#include "castlemist/ripper/saved_look.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>

#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/look.h"

namespace castlemist::ripper {
namespace {

namespace lb = look::look_byte;
using character::DyeShift;

/// The five races' names as the manifest has them, out of a Composite race name.
std::string race_word(const composite::CompositeRace& r) {
    for (const char* w : {"Asura", "Charr", "Human", "Norn", "Sylvari"})
        if (r.name.starts_with(w)) return w;
    return {};
}
bool is_male(const composite::CompositeRace& r) { return !r.name.ends_with("Female"); }

const cmap::Palette* palette_of(const LookLists& l, uint32_t uid) {
    return !uid ? nullptr : l.palette ? l.palette(uid) : cmap::palette(uid);
}

bool same(const std::optional<DyeShift>& a, const std::optional<DyeShift>& b) {
    if (!a || !b) return !a && !b;
    return a->brightness == b->brightness && a->contrast == b->contrast && a->hue == b->hue && a->saturation == b->saturation &&
           a->lightness == b->lightness;
}

std::optional<DyeShift> shift_at(const cmap::Palette* p, size_t i) {
    if (!p || i >= p->colors.size() || p->colors[i].materials.empty()) return std::nullopt;
    return to_dye_shift(p->colors[i].materials[0]);
}

/// The palette's colour that looks most like @p s.
std::optional<size_t> nearest(const cmap::Palette* p, const DyeShift& s) {
    if (!p) return std::nullopt;
    cmap::PaletteColor want;
    want.materials.push_back({s.brightness, s.contrast, s.hue, s.saturation, s.lightness});
    const std::array<uint8_t, 3> to = swatch_rgb(*p, want);
    std::optional<size_t> best;
    long best_off = 0;
    for (size_t i = 0; i < p->colors.size() && i < 256; ++i) {
        const auto has = shift_at(p, i);
        if (!has) continue;
        if (same(has, s)) return i;
        const std::array<uint8_t, 3> c = swatch_rgb(*p, p->colors[i]);
        long off = 0;
        for (size_t k = 0; k < 3; ++k) off += long(c[k] - to[k]) * long(c[k] - to[k]);
        if (!best || off < best_off) best = i, best_off = off;
    }
    return best;
}

/// A colour of the look: which number it is, in which palette, and the option it sets.
struct Colour {
    size_t at;
    uint32_t palette;
    std::optional<DyeShift> AssemblyOptions::*to;
    const char* name;
    bool or_none;   ///< a number past the palette's end is no colour, not one from the start again
};
std::vector<Colour> colours_of(const LookLists& l) {
    const std::string race = race_word(*l.race);
    const RacePalettes pal = race_palettes(race, is_male(*l.race) ? "Male" : "Female");
    std::vector<Colour> c = {{lb::kSkinColor, pal.skin, &AssemblyOptions::skin_tint, "the skin color", false},
                             {lb::kEyeColor, pal.eye, &AssemblyOptions::eye_tint, "the eye color", false},
                             {lb::kPatternColor, pal.pattern, &AssemblyOptions::pattern_tint, "the skin pattern's color", false}};
    if (race == "Sylvari") {
        c.push_back({lb::kHairColor2, pal.hair, &AssemblyOptions::hair_tint, "the hair color", false});
    } else {
        c.push_back({lb::kHairColor, pal.hair, &AssemblyOptions::hair_tint, "the hair color", false});
        c.push_back({lb::kHairColor2, pal.accessory, &AssemblyOptions::hair_tint2, "the second hair color", true});
    }
    return c;
}

/// A place in one of the race's lists.
struct Choice {
    size_t at;
    size_t count;
    int AssemblyOptions::*to;
    const char* name;
    bool with_none;   ///< 0 is none, and the first is 1
};
std::vector<Choice> choices_of(const LookLists& l) {
    const composite::CompositeRace& r = *l.race;
    std::vector<Choice> c = {{lb::kFace, r.faces.size(), &AssemblyOptions::face, "the face", false},
                             {lb::kHair, r.hair_styles.size(), &AssemblyOptions::hair, "the hair", false},
                             {lb::kEars, r.ears.size(), &AssemblyOptions::ears, "the ears", false},
                             {lb::kPattern, r.skin_patterns.size(), &AssemblyOptions::pattern, "the skin pattern", true}};
    const std::string race = race_word(r);
    if (is_male(r) && (race == "Human" || race == "Norn")) c.push_back({lb::kBeard, r.beards.size(), &AssemblyOptions::beard, "the beard", true});
    return c;
}

const face::Body* body_numbered(const LookLists& l, uint8_t number) {
    if (l.sliders)
        for (const face::Body& b : l.sliders->bodies)
            if (b.number == number) return &b;
    return nullptr;
}
int physique_named(const composite::CompositeRace& r, const std::string& name) {
    const auto it = std::find(r.body_bone_scale_files.begin(), r.body_bone_scale_files.end(), name);
    return it == r.body_bone_scale_files.end() ? -1 : static_cast<int>(it - r.body_bone_scale_files.begin());
}

/// A slider's place; none for a slider this Castlemist does not know the place of.
std::optional<size_t> place_of(const face::Slider& s) {
    const int at = look::look_byte_of_option(s.option);
    return at < 0 ? std::nullopt : std::optional(static_cast<size_t>(at));
}

void set_glow(AssemblyOptions& o, const LookLists& l, uint8_t strength, uint8_t colour, std::vector<std::string>* left_out) {
    // As the game's shaders get it: twice the number's part of 255.
    o.glow_intensity = static_cast<float>(strength) * 2.0f / 255.0f;
    o.glow_rgb.reset();
    o.glow_swatch.reset();
    const cmap::Palette* p = palette_of(l, race_palettes("Sylvari", "").glow);
    if (!p || p->colors.empty()) {
        if (left_out && strength) left_out->push_back("the glow color");
        return;
    }
    const std::array<uint8_t, 3> swatch = swatch_rgb(*p, p->colors[colour % p->colors.size()]);
    std::array<uint8_t, 3> lit = swatch;
    if (const int peak = std::max({lit[0], lit[1], lit[2]}); peak > 0)
        for (uint8_t& v : lit) v = static_cast<uint8_t>(v * 255 / peak);
    o.glow_swatch = swatch;
    o.glow_rgb = lit;
}

} // namespace

void apply_saved_look(AssemblyOptions& o, const look::SavedLook& look, const LookLists& l, std::vector<std::string>* left_out) {
    if (!l.race) return;
    const auto miss = [&](const char* what) {
        if (left_out) left_out->push_back(what);
    };
    const auto& b = look.bytes;
    o.beard = -1;
    o.beard_tints = {};
    o.glow_rgb.reset();
    o.glow_swatch.reset();
    for (const Choice& c : choices_of(l)) {
        const int n = static_cast<int>(b[c.at]) - (c.with_none ? 1 : 0);
        o.*c.to = n < 0 ? -1 : c.count ? n % static_cast<int>(c.count) : c.with_none ? -1 : 0;
        if (n >= 0 && !c.count && c.with_none) miss(c.name);
    }
    o.face_variant = b[lb::kFaceVariant] & 15;
    for (const Colour& c : colours_of(l)) {
        const cmap::Palette* p = palette_of(l, c.palette);
        const size_t n = p ? p->colors.size() : 0;
        o.*c.to = n && !(c.or_none && b[c.at] >= n) ? shift_at(p, b[c.at] % n) : std::nullopt;
        if (!n && (c.at != lb::kPatternColor || o.pattern >= 0)) miss(c.name);
    }
    if (race_word(*l.race) == "Sylvari") {
        o.hair_tint2 = o.hair_tint;
        set_glow(o, l, b[lb::kBeard], b[lb::kGlowColor], left_out);
    }
    const face::Body* body = body_numbered(l, b[lb::kBody]);
    o.physique = body ? physique_named(*l.race, body->name) : -1;
    o.npc_build = -1;
    o.skin_style = body && body->skin_style < l.race->skin_styles.size() ? static_cast<int>(body->skin_style) : 0;
    if (!body || o.physique < 0) miss("the body type");
    o.face_sliders.clear();
    o.face_as_made = false;
    if (l.sliders)
        for (const face::Slider& s : l.sliders->sliders)
            if (const auto at = place_of(s)) o.face_sliders[s.name] = static_cast<float>(b[*at]) / 255.0f;
    if (!l.sliders || l.sliders->sliders.empty()) miss("the face sliders");
    if (std::fabs(look.height() - 1.0f) > 0.004f) miss("the height");
}

look::SavedLook saved_look_of(const AssemblyOptions& o, const LookLists& l, const look::SavedLook& base, std::vector<std::string>* left_out) {
    look::SavedLook out = base;
    if (!l.race) return out;
    const auto close_to = [&](const char* what) {
        if (left_out) left_out->push_back(what);
    };
    AssemblyOptions was;
    apply_saved_look(was, base, l);
    auto& b = out.bytes;
    for (const Choice& c : choices_of(l)) {
        const int now = o.*c.to;
        if (now == was.*c.to) continue;
        const int n = now + (c.with_none ? 1 : 0);
        if (n < 0 || n > 255) close_to(c.name);
        else b[c.at] = static_cast<uint8_t>(n);
    }
    if (o.face_variant != was.face_variant) b[lb::kFaceVariant] = static_cast<uint8_t>(o.face_variant);
    for (const Colour& c : colours_of(l)) {
        const auto& now = o.*c.to;
        if (same(now, was.*c.to)) continue;
        if (!now) {
            if (c.or_none) b[c.at] = 255;
            continue;   // "as the texture is": the look has a colour in any case
        }
        const cmap::Palette* p = palette_of(l, c.palette);
        const auto i = nearest(p, *now);
        if (i) b[c.at] = static_cast<uint8_t>(*i);
        if (!i || !same(shift_at(p, *i), now)) close_to(c.name);
    }
    if (race_word(*l.race) == "Sylvari" && (o.glow_rgb != was.glow_rgb || o.glow_intensity != was.glow_intensity)) {
        b[lb::kBeard] = o.glow_rgb ? static_cast<uint8_t>(std::clamp(std::lround(o.glow_intensity * 127.5f), 0l, 255l)) : uint8_t{0};
        const cmap::Palette* p = palette_of(l, race_palettes("Sylvari", "").glow);
        if (o.glow_rgb && o.glow_rgb != was.glow_rgb && p) {
            const std::array<uint8_t, 3> want = o.glow_swatch.value_or(*o.glow_rgb);
            long best_off = -1;
            for (size_t i = 0; i < p->colors.size() && i < 256; ++i) {
                const std::array<uint8_t, 3> c = swatch_rgb(*p, p->colors[i]);
                long off = 0;
                for (size_t k = 0; k < 3; ++k) off += long(c[k] - want[k]) * long(c[k] - want[k]);
                if (best_off < 0 || off < best_off) best_off = off, b[lb::kGlowColor] = static_cast<uint8_t>(i);
            }
            if (best_off) close_to("the glow color");
        }
    }
    const int style = skin_style_of(l.sliders, *l.race, o.physique, o.skin_style);
    if (o.physique < 0 && o.npc_build >= 0) {
        close_to("the body type");   // only NPCs have it
    } else if (o.physique != was.physique || style != skin_style_of(l.sliders, *l.race, was.physique, was.skin_style)) {
        const face::Body* body = nullptr;
        if (l.sliders)
            for (const face::Body& x : l.sliders->bodies) {
                const bool size = physique_named(*l.race, x.name) == o.physique;
                if (size && static_cast<int>(x.skin_style) == style) {
                    body = &x;
                    break;
                }
                if (size && !body) body = &x;
            }
        if (body && body->number < 256) b[lb::kBody] = static_cast<uint8_t>(body->number);
        if (!body || static_cast<int>(body->skin_style) != style) close_to("the body type");
    }
    if (l.sliders) {
        const std::map<std::string, float> now = face::match_sliders(*l.sliders, o.face_sliders);
        for (const face::Slider& s : l.sliders->sliders) {
            const auto at = place_of(s);
            if (!at) continue;
            const auto it = now.find(s.name);
            const float to = it == now.end() ? 0.5f : std::clamp(it->second, 0.0f, 1.0f);
            const long n = std::lround(to * 255.0f);
            if (n != b[*at] && to != was.face_sliders[s.name]) b[*at] = static_cast<uint8_t>(n);
        }
    }
    return out;
}

look::SavedLook a_saved_look(const LookLists& l) {
    look::SavedLook s;
    if (l.sliders && !l.sliders->looks.empty()) {
        s.bytes = l.sliders->looks.front();
        return s;
    }
    if (!l.race) return s;
    s.bytes[lb::kRace] = static_cast<uint8_t>(std::max(look::saved_look_race(race_word(*l.race)), 0));
    s.bytes[lb::kSex] = is_male(*l.race) ? 0 : 1;
    s.bytes[lb::kHeight] = 7;
    if (l.sliders)
        for (const face::Slider& x : l.sliders->sliders)
            if (const auto at = place_of(x)) s.bytes[*at] = 128;
    return s;
}

} // namespace castlemist::ripper
