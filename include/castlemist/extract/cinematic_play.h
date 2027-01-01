/// @file
/// @brief A cinematic sequence as something that can be played: at any second, which
///        camera looks where, where each actor stands, and which clip it plays.
/// @ingroup extract
///
/// Pure maths over read_cinematic()'s keys; nothing is loaded. The rules (axes, turn
/// order, tangents, defaults, clip timing) are the client's own, read from its code and
/// checked on the archive's scenes: docs/research/gw2-cinematic-tracks.md, "Amendment
/// 2026-12-23". Space: the map's, as stored (inches, up = -Z).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "castlemist/extract/cinematic_view.h"

namespace castlemist::extract {

/// The number a track type has in v33 to v36 (older files number some one lower);
/// -1 where the version's numbering is not known.
int cinematic_track_type(int version, uint8_t type);
/// What a curve track without keys is worth (the client's table); 0 past its end.
float cinematic_track_default(int type);
/// The model property that names the model file, and the one that says which space the
/// actor stands in, as CinematicProperty::type; -1 where the version's are not known.
int cinematic_file_property(int version);
int cinematic_space_property(int version);
/// The model property that names a file of clips the actor plays besides its model's own; -1 as above.
int cinematic_animation_property(int version);

/// One track's curve keys, ready to ask: in time order, never NaN.
struct CineCurve {
    std::vector<CinematicCurveKey> keys;
    float rest = 0.0f;  ///< the value without keys
    double at(double time) const;
    /// The area under the curve from @p from to @p to (0 when to <= from).
    double area(double from, double to) const;
};

/// Where a camera is and looks.
struct CineCameraPose {
    std::array<float, 3> pos{}, forward{1, 0, 0}, up{0, 0, -1};
    float fovY = 1.3f;  ///< vertical field of view, radians
};

struct CinePlayCamera {
    int group = -1;                 ///< in the sequence's trackGroup
    uint64_t name = 0;
    bool follows = false;           ///< aims at a target instead of by its angles (not done here)
    std::array<CineCurve, 3> pos;   ///< tracks 24, 25, 26
    CineCurve pitch, roll, yaw;     ///< tracks 27, 28, 29, degrees
    CineCurve fov;                  ///< track 13, degrees
    CineCameraPose at(double time) const;
};

/// One clip command of an actor (a type 3 trigger).
struct CinePlayClip {
    double time = 0.0;
    uint64_t clip = 0;      ///< token64 of the clip's name; 0 = no clip
    double start = 0.0;     ///< the time inside the clip it begins at
    double blendIn = 0.25;  ///< seconds
    double limit = 0.0;     ///< > 0: it stops after this long
    bool once = false;      ///< plays once and holds its last pose; else it loops
};

/// What an actor's rig shows at a time.
struct CineClipAt {
    int command = -1;       ///< index into CinePlayActor::clips; -1 = none yet
    double time = 0.0;      ///< seconds into the clip, not yet looped or held
    float weight = 1.0f;    ///< how far it has blended in; below 1 the one before still shows
    double before = 0.0;    ///< the time inside the clip of command - 1
};

struct CinePlayActor {
    int group = -1;
    uint64_t name = 0;
    uint32_t fileId = 0;            ///< its model; 0 = none named, or a bare body the game dresses when it plays
    uint32_t animFileId = 0;        ///< a file whose clips it plays besides its model's own; 0 = none
    bool screen = false;            ///< stands on a screen layer, not in the map
    std::array<CineCurve, 3> pos;
    CineCurve pitch, roll, yaw, size, opacity, speed;
    std::vector<CinematicFlagKey> shown;
    std::vector<CinePlayClip> clips;

    /// On, not fully see-through, and of a size above 0.
    bool visible(double time) const;
    float opacity_at(double time) const;  ///< 0..1
    /// Model space to the scene, column-major (p' = M p). Always finite.
    std::array<float, 16> matrix(double time) const;
    CineClipAt clip_at(double time) const;
};

/// A directional or ambient light: colour and strength. Which way a directional light
/// shines is not settled, so no direction is given.
struct CinePlayLight {
    int group = -1;
    bool ambient = false;
    std::array<CineCurve, 3> rgb;   ///< tracks 9, 8, 7: 0..255
    CineCurve strength;             ///< track 15, 0..100
    std::array<float, 3> at(double time) const;  ///< 0..1, colour times strength
};

/// A colour over the whole picture: how a scene fades from and to white or black.
struct CinePlayFilter {
    int group = -1;
    bool special = false;           ///< mixed with the picture in a way of its own (not known here)
    std::array<CineCurve, 3> rgb;   ///< tracks 9, 8, 7: 0..255
    CineCurve amount;               ///< track 22, 0..100
    std::vector<CinematicFlagKey> shown;
    std::array<float, 4> at(double time) const;  ///< red, green, blue and how much of it, 0..1
};

/// What a scene does to the whole picture besides (group `screen effect`). Only what the light adjustment needs is read.
struct CinePlayScreenEffect {
    int group = -1;
    std::vector<CinematicFlagKey> shown;    ///< flag track 0; none: on
    std::vector<CinematicFlagKey> adjusts;  ///< flag track 58; none: off
};

struct CineCut {
    double time = 0.0;
    int camera = -1;  ///< index into CinematicPlay::cameras; -1 = a name no camera has
};

struct CinematicPlay {
    bool ok = false;
    std::string why;                ///< why it cannot play ("" when ok)
    int sequence = -1;
    double length = 0.0;            ///< seconds
    std::wstring map;               ///< the map path the sequence names
    uint32_t environmentMap = 0;
    std::vector<CinePlayCamera> cameras;
    std::vector<CineCut> cuts;      ///< in time order
    std::vector<CinePlayActor> actors;
    std::vector<CinePlayLight> lights;
    std::vector<CinePlayFilter> filters;
    std::vector<CinePlayScreenEffect> effects;
    int images = 0;                 ///< pictures the scene lays over the screen
    int videos = 0;

    /// The camera on at @p time; -1 without one.
    int camera_at(double time) const;
    /// All filters at @p time as one colour to lay over the picture: red, green, blue, amount.
    std::array<float, 4> filter_at(double time) const;
    /// filter_at() where it is a fade. None in a scene the filters cover for most of its time: there the color lies
    /// under pictures or a movie over the screen, which nothing here draws, and would hide all there is.
    std::array<float, 4> fade_at(double time) const;
    bool covered = false;           ///< such a scene
    /// Whether the game's light adjustment goes on at @p time: a screen effect that is on stops it, unless it asks for it.
    bool adjusts_light(double time) const;
    /// True: the scene plays in map space. False: its actors stand on a screen layer.
    bool in_map() const;
    /// Whether @p actor belongs to the space that plays.
    bool plays(const CinePlayActor& actor) const { return actor.screen != in_map(); }
};

/// Everything @p sequence of @p view needs to play. Never throws for bad keys: a key that
/// is not a number is left out, and a curve that runs off to infinity gives its rest value.
CinematicPlay make_cinematic_play(const CinematicView& view, int sequence);

/// The sequence to show of a file that is looked at through its camera: the one it starts with, or the
/// first that has a camera where that one has none; -1 when none has.
int cinematic_camera_sequence(const CinematicView& view);

/// The map's name in a sequence's map path: its last part without the extension, in lower
/// case ("...\Maps\ValleyHill.mpc" gives "valleyhill"). "" for none.
std::string cinematic_map_codename(const std::wstring& path);

} // namespace castlemist::extract
