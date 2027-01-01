#ifndef CASTLEMIST_FORMAT_FACE_SLIDERS_H
#define CASTLEMIST_FORMAT_FACE_SLIDERS_H

// The character creator's face sliders, as the game's own content records list them: one
// record per playable race and sex (content type 137), its slider groups, and per slider the
// range and what it drives -- a shape of the face / ear / horn models (ModelMeshMorphTarget's
// token) or a bone region of the Composite's faceBoneScales. docs/research/gw2-face-morphs.md.
//
// The layout was found by Ridwan Hidayatullah (the original Castlemist, MIT, commit ed2c257);
// the name's text id, the race of a record and the middle of a slider were found here.

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::face {

/// The content type of the records.
inline constexpr uint32_t kSliderContentType = 137;

/// A lower-case name of up to 12 letters and spaces as the game's token64 ("head size").
constexpr uint64_t name_token(std::string_view name) {
    uint64_t t = 0;
    for (size_t i = 0; i < name.size() && i < 12; ++i)
        if (name[i] >= 'a' && name[i] <= 'z') t |= static_cast<uint64_t>(name[i] - 'a' + 1) << (5 * i);
    return t;
}

struct Slider {
    std::string name;    ///< the game's name, one of a kind in its set ("Nose Bridge Width"): looks and shape keys use it
    std::string label;   ///< the name as the game shows it under `group` ("Bridge Width")
    std::string group;   ///< "Eyes", "Nose", ...
    uint32_t steps = 0;  ///< the game counts 0..steps (255)
    uint32_t option = 0; ///< the game's number for it: where a saved look keeps it (format/saved_look.h)
    float low = 0, high = 0;
    uint64_t region = 0;    ///< a bone region, or 0
    uint64_t negative = 0;  ///< the shape below zero; with no `positive` the one shape for both sides
    uint64_t positive = 0;

    /// What the game puts on for a position 0..1. 0.5 is the middle: the place the game's own
    /// characters leave a slider at (128 of 255), which is not always the model as it is made.
    float value(float position) const { return low + (high - low) * position; }
};

/// A body the creator offers: a size of the bones and a bare-body style.
struct Body {
    std::string name;         ///< a name of CompositeRace::body_bone_scale_files
    uint32_t number = 0;      ///< the number a saved look has for it
    uint32_t skin_style = 0;  ///< index into CompositeRace::skin_styles
};

struct SliderSet {
    std::string race;             ///< "HumanFemale", as composite::CompositeRace::name
    std::vector<uint64_t> faces;  ///< the faces the creator offers (tokens)
    std::vector<Slider> sliders;  ///< in the game's order
    std::vector<Body> bodies;     ///< in the game's order, which is not the numbers'
    /// Ready-made looks the game comes with, 45 numbers each (format/saved_look.h).
    std::vector<std::array<uint8_t, 45>> looks;
    const Slider* find(std::string_view name) const;
};

/// The sets of one decompressed content pack; empty when it holds none (or is damaged: every
/// offset is checked, and a record that does not read is left out).
std::vector<SliderSet> parse_slider_sets(std::span<const uint8_t> pack);

/// Whether `name` is a slider name of the game's or of Castlemist before 0.6.3: what a file that
/// must hold no free text may repeat.
bool known_slider_name(std::string_view name);

/// Saved slider positions under the names of `set`. A name of an older Castlemist goes to the
/// game's slider of that name or meaning, its position kept: the old list was the sylvari one of
/// the makeover kit. The rest has no such slider on this race and sex; `unknown` gets those names.
std::map<std::string, float> match_sliders(const SliderSet& set, const std::map<std::string, float>& saved,
                                           std::vector<std::string>* unknown = nullptr);

} // namespace castlemist::face

#endif // CASTLEMIST_FORMAT_FACE_SLIDERS_H
