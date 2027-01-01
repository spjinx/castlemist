/// @file
/// @brief What the game's own pixel shader makes of a particle: which parts of the picture and of the particle's
///        colour go into the colour and the opacity it writes.
///
/// The particle materials do not agree on it. Many double the colour, some take a picture that is multiplied by its
/// alpha already, and some read no colour at all: there the particle's red is how solid it is. In many the
/// particle's alpha does not fade the picture evenly but eats it away from its thin parts. In the shaders of weapon
/// trails the particle's colour is no colour: it says how far the picture is there, and the colour runs between two of
/// the material's own. In others the particle's red says which frame of the picture is shown, and the colour is all the
/// material's. So the shader is run on the CPU for a few values, and the rule is read off what comes out. A
/// shader that follows none of these rules has no law, and its sprites are picture times colour.
/// @ingroup extract

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

struct GameMaterial;

namespace castlemist::extract {

/// @brief How a particle's alpha takes the picture away.
enum class SpriteFade : uint8_t {
    Even,     ///< all of it alike
    Alpha,    ///< the parts with little alpha first (a material with a `stepmin`)
    Picture,  ///< the parts with little alpha, or where that is low the dark parts first (one with a `step`)
    Light,    ///< the dark parts first
    Between,  ///< the particle's green and blue are the picture's alphas that show nothing and all; then all of it alike
    BetweenFaded,  ///< the same, for the picture's alpha times the particle's
};

/// How much of picture @p t a particle of colour @p v leaves. @p from: the material's constant, for Alpha, Picture
/// and Light.
float sprite_fade(SpriteFade how, const float t[4], const float v[4], float from);

/// @brief What the colour runs by, between two of the material's own.
enum class SpritePair : uint8_t {
    None,    ///< it has no such two
    ByRed,   ///< the particle's red
    ByFade,  ///< the fade
    ByAlpha, ///< the particle's alpha
};
struct SpriteColours {
    SpritePair by = SpritePair::None;
    float low[3] = {1, 1, 1}, high[3] = {1, 1, 1};
    float power = 1;            ///< of what it runs by
    float edge[2] = {0, 1};     ///< where it leaves low and reaches high, for ByFade
};

/// @brief The rule of one particle material. t: the picture, v: the particle's colour, fade: sprite_fade().
struct SpriteLaw {
    bool known = false;
    float gain = 1;             ///< colour: times this
    bool tint = true;           ///< colour: times v's colour, without `pair`
    bool colour_picture = false;  ///< colour: times the picture's alpha
    bool colour_fade = false;     ///< colour: times the fade
    bool colour_red = false;      ///< colour: times v's red
    float solid = 1;              ///< opacity: times this
    bool solid_picture = true;    ///< opacity: times the picture's alpha
    bool solid_fade = true;       ///< opacity: times the fade
    bool solid_red = false;       ///< opacity: times v's red
    SpriteFade fade = SpriteFade::Even;
    float from = 0;               ///< sprite_fade()
    SpriteColours pair;           ///< colour: times one between these two
    float weak = 1;               ///< the material's `diffade`, which a clip may move: how strongly it shows
    bool weak_colour = false;     ///< colour: times weak
    bool weak_solid = false;      ///< opacity: times weak
    int mask = -1;                ///< 0 to 2: the picture is no colour. This channel of it says where between the two of `pair`
    int picture = -1;             ///< another texture of the material has the sprite's shape: draw with that one
    int frames[2] = {1, 1};       ///< columns and rows of the picture, when v's red says which of them is shown

    /// What the game writes for these.
    std::array<float, 4> apply(const float t[4], const float v[4]) const;
    /// The part of the picture (u0, v0, u1, v1) that a particle of this red shows of @p uv: one frame, or all of it.
    std::array<float, 4> frame(const float uv[4], float red) const;
};

/// @brief A whole picture in one colour, and how far its texels stray from it (standard deviation).
struct PictureMean {
    std::array<float, 4> colour{1, 1, 1, 1}, stray{};
};
PictureMean picture_mean(const std::vector<uint8_t>& rgba);

/// @brief What a shader's constants speak of: the rules worth a try beside the plain ones.
struct SpriteHints {
    float step = 0;             ///< `step` or `stepmin`, 0: none
    SpriteColours pair;         ///< which of the two is low is tried out, and with ByRed also ByAlpha
    int frames[2] = {1, 1};     ///< `uvmvspd`: the picture's columns and rows
};

/// @brief The law that @p run (t, v, what the shader writes; false: it draws nothing) follows. Checked with other
///        values than it is read from; none when they do not fit.
SpriteLaw fit_sprite_law(const std::function<bool(const float t[4], const float v[4], float out[4])>& run,
                         const SpriteHints& hints = {});

/// @brief The law of a shader that asks nothing of the particle's colour: it is the material's own, times the picture or
///        by one channel of it (`mask`). @p run as above, but its other pictures as they are.
SpriteLaw fit_own_colour(const std::function<bool(const float t[4], const float v[4], float out[4])>& run, float step = 0);

/// @brief Whether the particle's red picks one of @p frames, by where the shader reads its picture for a sprite's
///        middle. @p reads: red to the places, u and v in turn.
bool picks_frames(const int frames[2], const std::function<std::vector<float>(float red)>& reads);

/// @brief The law of @p g's shaders, in a white light, nothing near behind it. @p picture: the texture the sprite is
///        drawn with (GameSamplerCPU::gameTex), for a shader that reads more than one: the others count as white.
///        @p mean: the mean colour of another one, asked for only when no other rule fits; without it fit_own_colour() is
///        not tried. Its rule counts only if it still holds where the others are brighter than that.
SpriteLaw read_sprite_law(const GameMaterial& g, int picture = -1, const std::function<PictureMean(int)>& mean = {});

}  // namespace castlemist::extract
