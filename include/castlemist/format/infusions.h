/// @file
/// @brief The game's infusions: which there are and what each does to the character, read from the
///        content packs of the archive. No web API and no list of our own.
///
/// What an infusion is, where each field sits and which parts are proven in the client:
/// docs/research/skin-infusions.md. Showing them on a character was Ridwan Hidayatullah's idea
/// (R-Hidayatullah/castlemist, MIT).
/// @ingroup format

#pragma once

#include "castlemist/format/cntc_pack.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model_types.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::infusion {

/// Which materials an effect takes, by the material's own token64 ("skin", "hair", "eye", "armor", ...).
struct Filter {
    std::vector<uint64_t> only;   ///< empty: every material
    std::vector<uint64_t> skip;
    bool takes(uint64_t material) const;
    bool operator==(const Filter&) const = default;
};

/// How the client lays the colour over a material (its own numbers).
enum class Op : uint32_t { Add = 0, Blend = 1, Mod2x = 3, Rim = 5, Transparent = 6 };

/// A colour over the material: another effect of the same AMAT.
struct Tint {
    Filter on;
    Op op = Op::Blend;
    uint32_t argb = 0;
    int priority = 0;
    bool operator==(const Tint&) const = default;
};

/// Another AMAT in place of the material's own.
struct Swap {
    struct Texture {
        uint64_t role = 0;
        uint32_t file = 0;   ///< 0: the character's own atlas
        bool operator==(const Texture&) const = default;
    };
    struct Constant {
        uint32_t name = 0;   ///< token32
        uint32_t argb = 0;   ///< the last key where it moves
        bool operator==(const Constant&) const = default;
    };
    Filter on;
    uint32_t amat = 0;
    std::vector<Texture> textures;   ///< by the place the AMAT's shaders ask for them (in_shader_order())
    std::vector<Constant> constants;
    int priority = 0;
    bool operator==(const Swap&) const = default;
};

/// A model of its own hung from the character: particles, glowing eyes.
struct Attached {
    uint64_t at = 0, clip = 0;   ///< token64: attach point, clip
    uint32_t model = 0;
    bool operator==(const Attached&) const = default;
};

/// All an infusion does to one race and sex.
struct Effects {
    std::vector<Tint> tints;
    std::vector<Swap> swaps;
    std::vector<Attached> attached;
    bool empty() const { return tints.empty() && swaps.empty() && attached.empty(); }
    /// Whether it changes a surface at all; the rest only adds things around the body.
    bool on_surface() const { return !tints.empty() || !swaps.empty(); }
    bool operator==(const Effects&) const = default;
};

/// What of @p Effects reaches one material: of each kind the one with the highest priority, the later
/// one where two are equal (as the client does).
struct Applied {
    const Swap* swap = nullptr;
    const Tint* tint = nullptr;
    explicit operator bool() const { return swap || tint; }
    bool operator==(const Applied&) const = default;
};
Applied applied_to(const Effects& e, uint64_t material_token);

/// @p m as the client draws it: its AMAT, textures and constants, and the colour as the shader's
/// `fxclr`. Returns the AMAT effect to draw with (AmatEffectV1::token), 0 = the material's usual one.
uint64_t apply(castlemist::model::Material& m, const Applied& a);

/// The shader's `fxclr` for a colour laid on in full, as the client works it out.
std::array<float, 4> fxclr(Op op, uint32_t argb);
/// The AMAT effect the client picks for @p op ("blend", "mod x", ...), 0 for none.
uint64_t effect_token(Op op);

struct Infusion {
    uint32_t item = 0;             ///< the lowest item id with this look; what a look stores
    std::vector<uint32_t> items;   ///< every item with it (one per stat), sorted
    uint32_t icon = 0;             ///< file id, 0 = none
    /// By race and sex: [race * 2 + male], races as race_index().
    std::array<uint8_t, 10> variant{};
    std::vector<Effects> variants;
    const Effects& effects(int race, bool male) const;
    /// A colour that stands for it: its strongest tint's, or none.
    std::optional<uint32_t> colour() const;
};

/// 0 Asura, 1 Charr, 2 Human, 3 Norn, 4 Sylvari; -1 for any other word. Any case.
int race_index(std::string_view race);
/// Whether an effect slot of a skill ("CharrEffectBuff", "Effect Human F", "NonCharrBuff",
/// "MyEffect") is for this race and sex. nullopt: for whoever no other slot names ("NormalEffectBuff").
std::optional<bool> slot_fits(std::string_view slot, int race, bool male);

struct Table {
    std::vector<Infusion> list;   ///< by item id
    /// The one with item @p id among its items; null when there is none.
    const Infusion* find(uint32_t id) const;
    /// Of the infusions a character wears (@p worn, item ids in the order of its slots) the one to show, as
    /// only one goes on: the one that changes a surface with the highest priority, the later of two equal
    /// ones; else the first that hangs something on this race and sex. Null: none shows.
    const Infusion* shown(const std::vector<uint32_t>& worn, int race, bool male) const;
};

/// @p listed, as an infusion lists them, in the order of the AMAT's own names @p roles: its shaders
/// ask for a texture by its place there. One that is not listed is the character's own atlas; one the
/// AMAT has no name for is not read.
std::vector<Swap::Texture> in_shader_order(const std::vector<Swap::Texture>& listed, const std::vector<uint64_t>& roles);

/// Reads every infusion out of @p packs (finished). The textures as the infusion lists them.
Table read_table(const cntc::PackSet& packs);
/// The same from an open archive, the textures in the shaders' order: about a second. Null when @p stop said so.
std::shared_ptr<const Table> read_table(Gw2Dat& dat, const std::function<bool()>& stop = {});
/// The table of the archive at this path, read once per process and archive (path, size, time).
std::shared_ptr<const Table> table_of(Gw2Dat& dat, const std::function<bool()>& stop = {});

/// The names of an infusion's items as one: "Crystal Infusion of Boon Duration" and "... of Healing"
/// are "Crystal Infusion". @p name gives an item's name, "" when it is not known.
std::string shared_name(const Infusion& i, const std::function<std::string(uint32_t)>& name);

}  // namespace castlemist::infusion
