/// @file
/// @brief Where the game's own windows put their camera before a character, by race.
/// @ingroup render
///
/// The game's equipment preview looks at a body from far away through a narrow lens: level,
/// straight from the front, 17.2 degrees across the diagonal of its window. A wide lens close
/// by makes the nose big and the ears small. docs/research/gw2-engine-cameras.md, section 7.
///
/// The numbers are pure and the same for both renderers; place_character() puts the model
/// renderer's current view there, gw2bgfxview::place_character() the Game 1:1 one's.

#pragma once

#include <string_view>

namespace castlemist::render {

enum class CharacterCamera {
    Free = 0,      ///< the view's own camera: it turns every way
    Preview = 1,   ///< the game's equipment preview: the whole body
    Face = 2,      ///< the same lens on the face
};

/// The game's numbers for a race in its equipment preview.
struct PreviewFraming {
    float distance;   ///< from the eye to the body's axis
    float anchor;     ///< how far up the window the eye's level lies, 0..1
    float offset;     ///< the eye is 0.85 of it above the feet
};
/// @p race as "Human" or "HumanMale"; an unknown one is framed as a human.
const PreviewFraming& preview_framing(std::string_view race);

/// The equipment preview's lens, radians across the diagonal, and the shape of its window (494 x 670).
inline constexpr float kPreviewDiagonal = 0.3f;
inline constexpr float kPreviewAspect = 494.0f / 670.0f;

/// The middle of a race's head, and how much of the body the Face camera shows: units, above the feet.
struct HeadFraming {
    float middle, height;
};
HeadFraming head_framing(std::string_view race);

/// A level camera before a body that stands on its model's origin. Lengths are model units.
struct CharacterPlace {
    float distance = 435;   ///< from the eye to the body's axis
    float level = 60;       ///< the eye's height above the feet
    float bottom = 0;       ///< the height at the picture's lower edge, on the axis
    float top = 100;        ///< and at its upper edge
    float turn = 0;         ///< the body's turn, radians; 0: it faces the camera
    float half_tan() const { return 0.5f * (top - bottom) / distance; }   ///< of half the lens, up and down
    float fov_y() const;
    /// Where the eye's level lies in the picture: -1 its lower edge, 1 its upper one.
    float shift() const { return (2.0f * level - top - bottom) / (top - bottom); }
};

/// The camera for a window shaped like the game's or wider. @p zoom: under 1 is nearer to the face.
/// The eye stays where it is, only the lens narrows, so a face keeps its shape.
CharacterPlace character_place(CharacterCamera camera, std::string_view race, float zoom = 1.0f, float turn = 0.0f);
/// The nearest and farthest zoom there is for it.
void zoom_range(CharacterCamera camera, std::string_view race, float& nearest, float& farthest);
/// The same for a window of @p aspect (width / height): a narrower one shows more above and below,
/// so that the sides stay in.
CharacterPlace fitted(CharacterPlace place, float aspect);
/// Part of the way from @p a to @p b, 0..1.
CharacterPlace between(const CharacterPlace& a, const CharacterPlace& b, float t);

/// Puts the model renderer's current view there. reset_view() and home_view() end it. Until then zoom()
/// narrows the lens and leaves the eye where it is.
void place_character(const CharacterPlace& place);

} // namespace castlemist::render
