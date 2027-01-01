/// @file
/// @brief The ring on the ground of a capture point: its picture in the colours of two teams.
///
/// The game lays one picture on the ground and colours it in its shader: a part of the circle, clockwise
/// from the top, in the colour of the team that takes the point, the rest in the other team's. Teams,
/// progress, radius and picture come from the server; the files have the way it is coloured, and the
/// picture for some. docs/research/gw2-engine-model-parts.md, chapter 6.
#pragma once

#include "castlemist/extract/model_types.h"

#include <cstdint>
#include <vector>

namespace castlemist::extract {

/// @brief The game's team numbers.
enum class CaptureTeam { None, Blue, Red, Green, Yellow };
inline constexpr int kCaptureTeams = 5;

/// @brief The file with the way round the circle: red goes from 0 to 1 clockwise from the top.
inline constexpr uint32_t kCaptureSweepFile = 588207;

/// @brief What the ring's picture is multiplied with for @p team: the program's own table.
const float* capture_team_colour(CaptureTeam team);

/// @brief @p picture (RGBA) with the share @p progress (0..1) of the circle in @p to's colour and the rest
///        in @p from's. At 1 all of it is @p to's. Empty without two pictures.
std::vector<uint8_t> compose_capture_ring(const ModelTextureCPU& picture, const ModelTextureCPU& sweep, CaptureTeam from,
                                          CaptureTeam to, float progress);

} // namespace castlemist::extract
