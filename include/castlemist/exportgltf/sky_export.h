/// @file
/// @brief Skybox export: a map's sky as Unity-ready skybox images plus a
///        `sky.json` sidecar.
/// @ingroup exportgltf
///
/// Two stages. load_sky_inputs() reads the dat (parseMapSky, texture decoding,
/// the env light rig) and must run on the thread that owns the Gw2Dat.
/// write_skybox() is pure: it bakes, writes PNGs and `sky.json`, and can run
/// on a worker thread.
///
/// Output, under `<parentDir>/<name>/`:
///
///     .castlemist-sky                       ownership marker (kSkyOwnerMarker)
///     sky.json
///     <mode>/baked/equirect.png             Skybox/Panoramic
///     <mode>/baked/{px,nx,py,ny,pz,nz}.png  Skybox/6 Sided, baked
///     <mode>/skybox/{px,...,nz}.png         the map's own cube, as stored
///
/// `<mode>` is "day" and "night" for the two picture sets the map shows: sets 0
/// and 1, or 2 and 3 when the sky's flag is set. The other sets are "mode<n>".
/// sky.json's "set" has the number (docs/research/gw2-sky.md §3).

#pragma once

#include "castlemist/exportgltf/sky_bake.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::exportgltf::sky {

/// Everything write_skybox() needs, read from the dat.
struct SkyInputs {
    castlemist::model::Extractor::MapSky sky;
    TextureMap textures;                          ///< every fileId the sky names that decoded, star atlas included
    /// The `starFile` packfile's STAR chunk (gw2-sky.md §8.2); not present
    /// when the map has no star file or it could not be read.
    castlemist::model::Extractor::MapStars stars;
    std::vector<std::string> decodeWarnings;      ///< "fileId N: not a decodable texture"
    /// parseMapEnv() with the auto (day) preset. Only the "day" mode
    /// gets it: no proven link ties the 3 lighting presets to the sky modes.
    /// sky.json's sun.direction is its sunDir in Unity axes: the direction the
    /// light travels (a Directional Light's forward), not toward the sun.
    castlemist::model::Extractor::MapEnvLight daySun;
    uint32_t mapFileId = 0;
    /// Camera height (GW2 z, up = -z) the approximate sky's cloud layers are
    /// seen from; when !hasCameraZ, approx_inputs() takes the terrain's
    /// median height (MapSky::groundZ), else 0. The note says where it came from.
    bool hasCameraZ = false;
    float cameraZ = 0;
    std::string cameraNote;
};

/// Which env block the approximate sky takes its haze from: -1 dataGlobal,
/// else dataLocalArray[zone]; `note` says why (gw2-sky.md amendment
/// 2026-10-17). The block that covers most of parm.rect by its shapes'
/// area wins; dataGlobal covers what no zone shape does.
struct EnvBlockChoice {
    int zone = -1;
    std::string note;
};
EnvBlockChoice choose_env_block(const castlemist::model::Extractor::MapSky& s);

/// The labelled inputs of the approximate sky for sky mode @p mode of @p in
/// (gw2-sky.md amendment 2026-10-17): FogColorFar from the chosen env
/// block's haze slot (0 day / 1 night), the sun and SH stand-ins from
/// dataGlobal lighting[slot], the camera height, the fades, Time and AlphaRef.
ApproxInputs approx_inputs(const SkyInputs& in, size_t mode);

/// The part of approx_inputs that comes from one haze and from one light: their numbers, without labels. For a
/// view whose haze and light change with the place.
void approx_haze(ApproxInputs& a, const castlemist::model::Extractor::MapHaze& haze);
void approx_light(ApproxInputs& a, const castlemist::model::Extractor::MapEnvLight& light);

/// Parse the sky of map packfile @p mapBytes and decode every texture it names.
/// Only safe on the thread that owns @p dat.
/// @p approx also decodes what only the approximate sky reads (the flow-fire
/// material card's textures).
SkyInputs load_sky_inputs(Gw2Dat& dat, const std::vector<uint8_t>& mapBytes,
                          const nlohmann::json& tpl, uint32_t mapFileId, bool approx = false);

/// The texture half of load_sky_inputs, for a caller that already holds the
/// parsed sky (e.g. WorldScene::environment.sky): decodes every fileId
/// `in.sky` names, and the star file and its atlas, into `in.textures` /
/// `in.stars`, appending to `in.decodeWarnings`. Nothing when !in.sky.present.
/// Read-only lookups on @p dat, as load_sky_inputs. @p live also takes the textures
/// of every material card and lens flare, of the map's zones too (a view that draws them itself).
void load_sky_textures(Gw2Dat& dat, const nlohmann::json& tpl, SkyInputs& in, bool approx = false,
                       bool live = false);

struct SkyExportOptions {
    int faceSize = 1024;        ///< baked cube faces, pixels per side
    int equirectWidth = 4096;   ///< baked equirect; height = width / 2
    /// Bake the approximate sky (approx_inputs) instead of the proven-only
    /// one; sky.json says which ("approximate") and lists every input's label.
    /// Off by default: its haze, sun and cloud inputs are not all proven.
    bool approximate = false;
    GroundOptions ground;       ///< what the bakes show below the horizon
    /// Approximate sky without the horizon haze (and the cards' haze fade):
    /// for open-space skies (Mists vaults) whose haze reads as a band.
    bool noHaze = false;
    /// Approximate sky: scale on the flow-fire material cards' opacity.
    float cardOpacity = 1;
    /// Set (by another thread) to stop the export (review R24 M1: the
    /// application is closing, or the world export it belongs to was
    /// cancelled). Checked between files, before each retry of a file another
    /// program holds and after each wait, and before the export is recorded
    /// as complete. A cancelled export removes its temporary file, leaves its
    /// marker saying incomplete (the files it wrote recorded, so the next
    /// export replaces them), writes no sky.json after it is cancelled, and
    /// reports cancelled.
    const std::atomic<bool>* cancel = nullptr;
};

struct SkyExportReport {
    /// False also when images were written but sky.json or the ownership
    /// marker could not be, or when any image a mode needed failed to write
    /// (an I/O failure; sky.json then lists it in that mode's "notWritten" and
    /// says so in its warnings): the export is incomplete, and error says
    /// which. A mode the inputs cannot make (a missing face or layer) and a
    /// name taken by a file that is not the export's -- also one that appears
    /// there while the file is being written (R21 M2) -- stay warnings.
    bool ok = false;
    std::string error;          ///< "no sky" when the map has nothing to write
    std::string folder;         ///< <parentDir>/<name>
    int modesWritten = 0;       ///< modes with their own folder (aliases excluded)
    int rawSkyboxes = 0;        ///< modes whose stored cube went out as skybox/
    std::vector<std::string> warnings;
    /// SkyExportOptions::cancel stopped the export (ok false, error "export cancelled").
    bool cancelled = false;
};

/// The ownership marker write_skybox() keeps in its folder (contract K8b,
/// T09b-F02, review R4 S1): `{"format":"castlemist-sky-export","version":2,
/// "complete":bool,"files":[{"path","size","fnv1a64"[,"pending":true]}],
/// "dirs":[...]}`, the files and folders that export generation created
/// (relative '/' paths). It is written before any content and updated as
/// files are written; a file is recorded as pending, with the size and hash
/// of the bytes about to be written, before it is written (review R8-1). A
/// version-1 marker (no file list), a record without size and hash, or a
/// pending record in a marker marked complete grants nothing.
inline constexpr const char* kSkyOwnerMarker = ".castlemist-sky";

/// Write the export folder `<parentDir>/<name>`.
/// @p name must be one plain folder name (not empty, `.`, `..`, a path, a drive,
/// a device name such as CON, or a name safe_file_name would change); anything
/// else is refused with an error and nothing is touched. An existing
/// `<parentDir>/<name>` is used only when it is empty or a previous skybox
/// export (it holds one valid kSkyOwnerMarker, found in any letter case, a
/// plain file with no other hard link). Replacing a previous export deletes
/// exactly the files its marker lists, when each holds the recorded bytes
/// (size and FNV-1a hash; a pending record too); folders are left in place,
/// even empty ones (review R8-3). Anything else in the folder is kept, and a
/// name the new export would write that is taken is not overwritten (a
/// warning). A listed file that differs from its record refuses the
/// replacement before anything is deleted, and is kept. A file, a link or
/// junction, a non-empty folder without a valid marker is refused and left
/// as it is. One export at a time per folder (review R8-2): the export holds
/// the lock file `.castlemist-sky.lock` inside the folder from inspection to
/// its last marker write, and stops with "busy or stale lock: <path>" when
/// that name is taken.
/// parentDir and the folders above it may be links (resolved once); all work
/// inside the folder is done relative to a held handle (owned_dir.h).
/// Writes nothing (and leaves an existing folder alone) when there is no sky.
SkyExportReport write_skybox(const SkyInputs& in, const std::string& parentDir,
                             const std::string& name, const SkyExportOptions& opt = {});

/// Sky mode @p j bakes exactly like mode @p i: the same textures and the
/// same day/night attribute values (write_skybox writes it as an alias).
/// False when either index is out of range.
bool same_sky_mode(const castlemist::model::Extractor::MapSky& s, size_t i, size_t j);

/// Folder name of picture set @p index of @p s: "day" and "night" for the two the map shows
/// (MapSky::setFor), "mode<index>" for the others.
std::string mode_name(const castlemist::model::Extractor::MapSky& s, size_t index);

/// The report as JSON, for the CLI.
nlohmann::json report_json(const SkyExportReport& r);

} // namespace castlemist::exportgltf::sky
