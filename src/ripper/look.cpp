#include "castlemist/ripper/look.h"

#include <algorithm>
#include <iterator>

#include "castlemist/ripper/dye.h"

namespace castlemist::ripper {

RacePalettes race_palettes(const std::string& race, const std::string& gender) {
    (void)gender;  // both genders share their race's palettes
    // Palette uids, matched against the wiki's per-race swatch lists (regular +
    // makeover-kit exclusive counts):
    //   skin:    67 human/norn (36), 89 asura (34), 20 charr fur (35), 70 sylvari (96)
    //   hair:    72 human/norn/asura (46+72), 57 charr (35+72), 50 sylvari (76+72)
    //   eyes:    6 human/norn (31+50), 15 asura/charr (43+50), 25 sylvari (36+50)
    //   pattern: 66 norn tattoos (14), 75 sylvari (64); the others reuse skin
    //   glow:    52 sylvari (40);  accessory: 51 (21+30)
    if (race == "Human") return {67, 72, 6, 67, 0, 51};
    if (race == "Norn") return {67, 72, 6, 66, 0, 51};
    if (race == "Asura") return {89, 72, 15, 89, 0, 51};
    if (race == "Charr") return {20, 57, 15, 20, 0, 51};
    if (race == "Sylvari") return {70, 50, 25, 75, 52, 0};
    return {};
}

character::DyeShift to_dye_shift(const cmap::ColorShift& s) {
    return {s.brightness, s.contrast, s.hue, s.saturation, s.lightness};
}

std::optional<character::DyeShift> palette_shift(uint32_t palette_uid, uint32_t color_id) {
    if (!palette_uid || !color_id) return std::nullopt;
    const cmap::Palette* p = cmap::palette(palette_uid);
    if (!p) return std::nullopt;
    for (const cmap::PaletteColor& c : p->colors)
        if (c.id == color_id && !c.materials.empty()) return to_dye_shift(c.materials[0]);
    return std::nullopt;
}

std::array<uint8_t, 3> swatch_rgb(const cmap::Palette& palette, const cmap::PaletteColor& color) {
    const std::array<uint8_t, 3> base =
        palette.base == std::array<uint8_t, 3>{} ? std::array<uint8_t, 3>{192, 0, 0} : palette.base;
    if (color.materials.empty()) return base;
    return apply_dye(dye_matrix(to_dye_shift(color.materials[0])), base);
}

namespace {
struct NamedColor {
    uint32_t id;
    const char8_t* name;
};
constexpr NamedColor kColorNames[] = {
#include "color_names.inc"
};
} // namespace

std::string color_name(uint32_t color_id) {
    auto it = std::lower_bound(std::begin(kColorNames), std::end(kColorNames), color_id,
                               [](const NamedColor& c, uint32_t id) { return c.id < id; });
    if (it == std::end(kColorNames) || it->id != color_id) return {};
    const char8_t* s = it->name;
    return std::string(reinterpret_cast<const char*>(s));
}

namespace {
std::optional<character::DyeShift> first_colour(uint32_t palette_uid, bool read_map);
}

void apply_look(AssemblyOptions& options, const character::CharacterLook& look, const std::string& race,
                const std::string& gender) {
    const RacePalettes pal = race_palettes(race, gender);
    options.face = look.face;
    options.hair = look.hair;
    options.beard = look.beard;
    options.beard_tints = {};
    options.skin_tint = palette_shift(pal.skin, look.skin_color);
    options.hair_tint = palette_shift(pal.hair, look.hair_color);
    // Its own list, and no colour is a choice too. A look of an older Castlemist can have one of the hair's.
    options.hair_tint2 = palette_shift(pal.accessory, look.hair_color2);
    if (!options.hair_tint2) options.hair_tint2 = pal.accessory ? palette_shift(pal.hair, look.hair_color2) : options.hair_tint;
    options.ears = look.ears;
    options.eye_tint = palette_shift(pal.eye, look.eye_color);
    // An eye's texture is only the base its colour is made from: a Charr's is bright red.
    if (!options.eye_tint) options.eye_tint = first_colour(pal.eye, true);
    options.pattern = look.pattern;
    options.pattern_tint = palette_shift(pal.pattern, look.pattern_color);
    options.glow_rgb.reset();
    options.glow_swatch.reset();
    options.glow_intensity = look.glow_intensity;
    options.physique = look.physique;
    options.npc_build = -1;
    options.skin_style = look.skin_style;
    options.face_sliders = look.sliders;
    if (look.glow_color && pal.glow)
        if (const cmap::Palette* p = cmap::palette(pal.glow))
            for (const cmap::PaletteColor& c : p->colors)
                if (c.id == look.glow_color) {
                    // Glow swatches are dim (Banana = 5A3D00); the game adds the glow
                    // boosted. Light it at full brightness, same hue.
                    std::array<uint8_t, 3> rgb = swatch_rgb(*p, c);
                    options.glow_swatch = rgb;
                    const int peak = std::max({rgb[0], rgb[1], rgb[2]});
                    if (peak > 0)
                        for (uint8_t& v : rgb) v = static_cast<uint8_t>(v * 255 / peak);
                    options.glow_rgb = rgb;
                }
}

std::array<float, 4> shader_glow(const AssemblyOptions& options) {
    if (!options.glow_rgb || options.glow_intensity <= 0) return {};
    std::array<float, 4> out{0, 0, 0, std::clamp(options.glow_intensity, 0.0f, kMostGlow)};
    // glow_rgb is the swatch at full brightness. Most swatches peak near a third of that.
    for (size_t c = 0; c < 3; ++c)
        out[c] = options.glow_swatch ? float((*options.glow_swatch)[c]) / 255 : float((*options.glow_rgb)[c]) / 255 / 3;
    return out;
}

namespace {

/// The colour a new character has from each palette race_palettes() names for a skin, a head of hair and an eye.
struct FirstColour {
    uint32_t palette;
    character::DyeShift shift;
    uint32_t color = 0;  // 0: the palette's first
};
constexpr FirstColour kFirstColours[] = {
    {67, {-8, 1, 4, 1.03125f, 0.8984375f}, 416},           // skin: human, norn. "Mid 1". The first of these three is almost white
    {89, {-6, 1, 8, 0.2734375f, 1.359375f}, 770},          // asura. "Shale"
    {20, {0, 1, 5, 0.6796875f, 1.1015625f}, 491},          // charr. "Bobcat", the nearest to the paint itself
    {70, {17, 1.2109375f, 85, 0.328125f, 1.25f}},          // sylvari
    {72, {-46, 0.7578125f, 257, 0.140625f, 1.5234375f}},   // hair: human, norn, asura
    {57, {0, 1, 5, 0.6796875f, 1.1015625f}, 491},          // charr: as the fur
    {50, {45, 1.4453125f, 10, 0.0234375f, 1.5625f}},       // sylvari
    {51, {12, 1.25f, 50, 0.15625f, 1.9921875f}},           // the second one: human, norn, asura, charr
    {6, {0, 1, 40, 0.234375f, 0.3984375f}},                // eyes: human, norn
    {15, {0, 1, 80, 0.125f, 0.71875f}},                    // asura, charr
    {25, {4, 1.25f, 5, 0.28125f, 1.9921875f}},             // sylvari
};

std::optional<character::DyeShift> first_colour(uint32_t palette_uid, bool read_map) {
    const auto* known = std::find_if(std::begin(kFirstColours), std::end(kFirstColours),
                                     [&](const FirstColour& c) { return c.palette == palette_uid; });
    if (known == std::end(kFirstColours)) known = nullptr;
    if (read_map && cmap::built()) {
        if (known && known->color)
            if (const auto shift = palette_shift(palette_uid, known->color)) return shift;
        if (const cmap::Palette* p = cmap::palette(palette_uid))
            if (!p->colors.empty() && !p->colors.front().materials.empty())
                return to_dye_shift(p->colors.front().materials[0]);
    }
    return known ? std::optional(known->shift) : std::nullopt;
}

} // namespace

std::optional<character::DyeShift> first_skin_colour(const std::string& race_key) {
    const std::string gender = race_key.ends_with("Female") ? "Female" : "Male";
    if (!race_key.ends_with(gender)) return std::nullopt;
    return first_colour(race_palettes(race_key.substr(0, race_key.size() - gender.size()), gender).skin, false);
}

namespace {

struct ClothColour {
    uint32_t id;
    const char* name;
    character::DyeShift shift;   // the API's, on cloth: the content map is not always there
};
constexpr ClothColour kBlueRose{9, "Blue Rose", {-5, 1, 192, 1.328125f, 0.9765625f}};
constexpr ClothColour kSky{10, "Sky", {22, 1.25f, 196, 0.7421875f, 1.328125f}};
constexpr ClothColour kHotPink{126, "Hot Pink", {14, 1.2109375f, 340, 0.8203125f, 1.4453125f}};
constexpr ClothColour kTruffle{103, "Truffle", {5, 1.0546875f, 28, 0.1953125f, 1.2890625f}};
constexpr ClothColour kPeachTint{447, "Peach Tint", {12, 1.25f, 25, 0.3515625f, 1.9921875f}};
constexpr ClothColour kCountryTeal{39, "Country Teal", {-8, 1, 196, 0.3125f, 1.2109375f}};
constexpr ClothColour kLemonade{148, "Lemonade", {26, 1.25f, 45, 0.9375f, 1.2109375f}};
constexpr ClothColour kShale{465, "Shale", {-8, 1.0546875f, 50, 0.1953125f, 1.2109375f}};
constexpr ClothColour kMidnightOlive{81, "Midnight Olive", {-18, 1, 45, 0.234375f, 0.8984375f}};
constexpr ClothColour kClay{457, "Clay", {-5, 1.0546875f, 38, 0.3125f, 1.2890625f}};
constexpr ClothColour kEnvy{370, "Envy", {-18, 1, 69, 0.625f, 1.015625f}};
constexpr ClothColour kCeylon{53, "Ceylon", {10, 1.171875f, 85, 0.390625f, 1.25f}};
constexpr ClothColour kFrost{93, "Frost", {14, 1.25f, 190, 0.1015625f, 1.875f}};

struct Underwear {
    std::string_view race_key;
    bool skin;   // the first channel takes the skin colour
    std::array<const ClothColour*, 2> colours;   // the channels after that
};
constexpr Underwear kUnderwear[] = {
    {"AsuraMale", false, {&kBlueRose, &kSky}},       {"AsuraFemale", false, {&kHotPink, nullptr}},
    {"CharrMale", false, {&kTruffle, nullptr}},      {"CharrFemale", false, {&kPeachTint, nullptr}},
    {"HumanMale", false, {&kCountryTeal, nullptr}},  {"HumanFemale", false, {&kLemonade, nullptr}},
    {"NornMale", false, {&kShale, &kMidnightOlive}}, {"NornFemale", false, {&kClay, nullptr}},
    {"SylvariMale", true, {&kEnvy, &kCeylon}},       {"SylvariFemale", true, {&kEnvy, &kFrost}},
};

} // namespace

std::vector<character::ManifestDye> underwear_dyes(const std::string& race_key, const std::optional<character::DyeShift>& skin) {
    std::vector<character::ManifestDye> dyes;
    const auto it = std::find_if(std::begin(kUnderwear), std::end(kUnderwear), [&](const Underwear& u) { return u.race_key == race_key; });
    if (it == std::end(kUnderwear)) return dyes;
    int slot = 0;
    if (it->skin) {
        if (skin) {
            character::ManifestDye d;
            d.slot = slot;
            d.shift = skin;
            dyes.push_back(std::move(d));
        }
        ++slot;
    }
    for (const ClothColour* c : it->colours) {
        if (!c) continue;
        character::ManifestDye d;
        d.slot = slot++;
        d.color_id = c->id;
        d.color_name = c->name;
        d.material = "cloth";
        d.shift = c->shift;
        d.known = true;
        dyes.push_back(std::move(d));
    }
    return dyes;
}

void apply_first_colours(AssemblyOptions& options, const std::string& race, const std::string& gender, bool read_map) {
    const RacePalettes pal = race_palettes(race, gender);
    options.skin_tint = first_colour(pal.skin, read_map);
    options.hair_tint = first_colour(pal.hair, read_map);
    options.hair_tint2 = pal.accessory ? first_colour(pal.accessory, read_map) : options.hair_tint;
    options.eye_tint = first_colour(pal.eye, read_map);
}

} // namespace castlemist::ripper
