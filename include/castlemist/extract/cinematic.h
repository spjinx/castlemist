/// @file
/// @brief Packed CSCN timelines in CINP cinematics.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace castlemist::extract {

struct CinematicCurveKey {
    float time, value, inTangent, outTangent;
};

struct CinematicFlagKey {
    float time, value;
};

struct CinematicTrack {
    uint64_t name;  ///< qword, not a token64 in the template.
    uint8_t type;
    std::vector<CinematicCurveKey> curveKey;
    std::vector<CinematicFlagKey> flagKey;
};

/// Inferred roles. The on-disk byte is version-dependent.
enum class CinematicGroupKind {
    Unknown, AmbientLight, Audio, Camera, CameraCuts, ColourFilter, DirectionalLight,
    Framing, Image, Model, ScreenEffect, Script, Text, Video, Volume
};

struct CinematicGroup {
    uint64_t name;  ///< token64
    uint8_t type;   ///< Raw TrackGroupData.type. Its meaning depends on version.
    CinematicGroupKind kind;
    std::vector<CinematicTrack> track;
};

struct CinematicSequence {
    uint64_t name;  ///< token64
    std::vector<CinematicGroup> trackGroup;
};

struct CinematicTracks {
    int version;
    std::vector<CinematicSequence> sequence;
    std::optional<CinematicGroup> trackGroup;  ///< Separate SceneData pointer, omitted if null or aliased.
};

/// Sequence, group, track and key order are preserved. No partial results on malformed
/// arrays, non-finite keys or unsupported versions. Trigger keys are outside this view.
std::optional<CinematicTracks> parse_cscn_tracks(const std::vector<uint8_t>& blob);

CinematicGroupKind cscn_group_kind(int version, uint8_t type);
const char* cscn_group_label(CinematicGroupKind kind);

/// Inferences about TrackData.type only. PropertyData has a separate namespace.
struct CinematicChannel {
    const char* label = "unknown";
    const char* confidence = "unknown";
};
CinematicChannel cinematic_channel(int version, uint8_t group, uint8_t track,
                                   bool synchronized_light = false);

/// A track's value at @p time, as the client works it out. Keys must be in time order.
/// Both tangents of a key shape the stretch that STARTS there: `outTangent` is the slope
/// leaving the key, `inTangent` the slope arriving at the next one, both as the change over
/// the whole stretch. Before the first key and after the last their values hold; the last
/// of keys at one time counts; no keys give 0 (cinematic_track_default() has the client's).
double cinematic_curve_at(std::span<const CinematicCurveKey> keys, double time);
float cinematic_flag_at(std::span<const CinematicFlagKey> keys, double time);

} // namespace castlemist::extract
