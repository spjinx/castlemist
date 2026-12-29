// gw2dat_cli -- headless command-line front-end over the reverse-engineered
// GW2 archive/decompress/parse code. Emits JSON on stdout so a thin MCP layer
// (see ../server/server.py) can shell out to it. All the heavy lifting stays
// in C++: gw2dat.cpp (MFT), cmp_decompress_method0.hpp (ANet Method0),
// gw2_atex.hpp (ATEX->RGBA), BinaryParser.cpp (packfile template engine).
//
// Commands (every one prints a single JSON object to stdout):
//   info     --dat <path>
//   list     --dat <path> [--limit N] [--offset K]
//   history record --index <db> [--history <db>]
//   history list --history <db>
//   history events --history <db> [--since N]
//   history backfill --history <db> --index <older.db> [--observed-at YYYY-MM-DDTHH:MM:SSZ]
//   lookup   --dat <path> (--file-id N | --base-id N | --search-file-id N | --search-base-id N)
//            -- MIGRATION (2026-12-04, contract K2): "mftIndex" is now the 0-based MFT row
//            (baseId - 1), the value --index takes; it used to repeat baseId. A miss is
//            null, not 0, and row 0 is a valid hit (baseId 1). --file-id: "found" is
//            true when the fileId is in the file-id table; "found":true with
//            "mftIndex":null means its baseId has no MFT row in this archive.
//            --base-id: "fileIds" (may be empty) and "mftIndex" (null: no row).
//            Use "baseId", never "mftIndex", where a baseId is meant. See --help.
//   resolve  --dat <path> --id N   -- N read both as a baseId and as a fileId
//   extract  --dat <path> (--index N | --base-id N | --file-id N) (--out <file> | --out-dir <dir>)
//            [--convert] [--template <json>]
//            -- the entry's bytes as they are; --out-dir names the file <baseId><extension> by
//            its type; --convert writes the sound file inside a packed sound instead
//   texture  --dat <path> (--index N | --base-id N | --file-id N) --out <png> [--mip L]
//            texture --full --file-id N: the full-resolution copy
//   parse    (--dat <path> (--index N | --file-id N) | --data <bin>) --template <json>
//                                            [--max-depth D] [--max-nodes N] [--out <json>]
//   collision-manifest --dat <path> --index <db> --template <json>
//            -- dump the cmaC manifests, including original asset paths and collision fileIds
//   gen-template --exe <Gw2-64.exe> --out <gw2_packfile.json>
//   fvf-census --dat <path> --index <db> [--template <json>] [--offset N --count N --examples N]
//   morph-census --dat <path> --index <db> [--template <json>] [--offset N --count N]
//            -- every MODL's blend shapes (ModelMeshData.morphTargets) and every clip's morph track groups
//   humanoid-census --dat <path> --index <db> [--template <json>] [--file-id F | --offset N --count N --step N --examples N --all]
//            -- every MODL vertex buffer's FVF: bit counts, bits 24-31, stride fit
//   cloth-census --dat <path> --index <db> [--template <json>] [--offset N --count N --examples N --rows 1 --parts 1]
//            [--bases-file <txt>]
//            -- every MODL cloth piece's own bone weights (ModelClothData.groups): how many, do the bones resolve
//   terrain-census --dat <path> --index <db> [--template <json>] [--value V, default 10000]
//   map-layers --dat <path> --index <db> [--template <json>] [--map <fileId>]
//   map-overrides --dat <path> --index <db> [--template <json>] [--examples N] [--map <fileId>]
//            -- every map's highest height and its samples at exactly V, against the cut hole tiles
//   cinematic-tracks --dat <path> (--index N | --base-id N | --file-id N) [--details]
//   sniff    --dat <path> (--index N | --base-id N | --file-id N) [--template <json>]
//            -- what one entry is, by the code the index builder and the browser run
//            (extract/entry_identity.h): magic, type, container, fact, category, label, extension
//   sniff-census --dat <path> --index <db> [--template <json>] [--stride N] [--offset N --count N]
//            [--examples N] [--jobs N]
//            -- this program's answer for every entry beside the catalogue's, from the index
//   star-field --dat <path> (--index N | --base-id N | --file-id N) [--out <stars.glb>]
//            -- a sky's star field (STAR packfile, docs/research/gw2-sky.md §8.2): scale S,
//            count, atlasFileId, the azimuth / elevation {min, max} (radians) and every star
//            {index, azimuth, elevation, u0, u1, v0, v1}; a malformed file is an error
//   map      (--dat <path> (--index N | --file-id N) | --data <bin>) --template <json>
//            -- a map's props, terrain, collision and zones (zon2 placements: count,
//            byType, layerUnresolved). zones: the client decode of flags (count, value
//            pairs, raw bytes without encodeData), the cell's vertex x0 + 48 c and model
//            slot (flag >> 1) & 7 (world foliage spec M2-M3); output changed 2026-10-16
//   skybox   --dat <path> --file-id N --template <json> --out <dir> [--name NAME]
//            [--size <face px>] [--equirect <width px>] [--approx [--no-haze] [--card-opacity <x, default 1>]]
//            [--ground black|white|skirt|mirror] [--ground-fade <degrees, default 10>]
//            -- a map's sky as Unity skybox images in <out>/<name> (default map_<fileId>)
//   world-export --dat <path> --file-id N --template <json> (--out <file.glb> | --out-dir <dir>)
//            [--foliage off|colliders|all] [--no-unity-terrain] [--region cx0,cy0,cx1,cy1] [--no-fbx] ...
//            -- a map as one .glb, or as the world export folder (flags: cmd_world_export_folder);
//            --foliage (default all) picks the zone foliage records written;
//            --no-unity-terrain leaves out the unityTerrain tiles (terrain/)
//   character (--key-name NAME | --key-stdin | --key KEY) [--character NAME] [--tab N]
//            [--out <json>] [--cmap <content_map.bin>]
//            -- lists an account's characters, or resolves one character's
//            equipment to a manifest (GOES ONLINE: api.guildwars2.com only);
//            with no key flag the key is read from GW2_API_KEY; --key works but
//            warns (the command line is visible to other programs)
//            [--dat <path> [--index <db>]] rebuilds a missing content map first
//            --key-name reads the protected key store (%APPDATA%\castlemist\api_keys.dpapi,
//            DPAPI, KEY1); a plain api_keys.json beside the exe is imported into it
//            first (a notice on stderr; the plain file is kept: keys --delete-plain).
//            --plain-keys (or CASTLEMIST_PLAIN_KEYS=1): use the plain api_keys.json
//   keys [--delete-plain] [--plain-keys]
//            -- where the saved API keys are and their names (never the keys);
//            imports a plain api_keys.json into the protected store when there is
//            none yet; --delete-plain then deletes the plain file (no backup),
//            refused while it holds a key the protected store does not
//   character-export --manifest <json> --dat <path> --out <dir> [--index <db>]
//            -- one .glb per equipped piece (race model, dyes baked), plus a report
//   character-vrchat --manifest <json> --dat <path> --out <dir> [--weapons ..] [--blender <exe>]
//            [--dress NAME [--dress-file FILE]] [--outfit ID [--no-outfit-helm]]
//            -- VRChat avatar (.glb + .fbx via Blender + setup notes), with the saved look
//   manifests [--local-dat <Local.dat>] [--dat <path>] [--group NAME [--offset K] [--limit N] [--missing] | --file-id N]
//            -- the game's own load lists: the groups, one group's files, or the groups that hold a file
//   armor-sets [--dat <path> --index <db>] [--weight W] [--complete] [--filter TEXT] [--set KEY] ...
//            -- the game's armor sets (castlemist::armor): full and partial sets and town
//            clothes, each with how it was found (name, internal name, box, list, achievement)
//   armor-set-export --set KEY --race R --gender G --dat <path> (--glb <file> | --pieces <dir> | --vrchat <dir>)
//            [--physique N] [--dye a,b,c,d] [--piece Slot=skin,...] [--look-of NAME] ...
//            -- one armor set on a race body, through the Character Ripper's exports
//   palette  [--id N] [--dat <path>]   -- colour palettes (character creator colours)
//   look-options --race R --gender G --dat <path>   -- faces, hair styles, skin/hair colours
//   look-set --character NAME [--face N] [--hair N] [--beard N] [--skin-color ID] [--hair-color ID]
//            [--hair-color2 ID] [--ears N] [--eye-color ID] [--pattern N] [--pattern-color ID]
//            [--glow-color ID] [--glow-intensity 0..1] [--physique N] [--remove]
//            -- saves the look character-assemble applies
//   content --dat <path> --namespaces [--verify-names] [--name-source <source>]
//           [--word-list <file>] [--literal-words] [--max-name-attempts <N>] [--no-known-names]
//   content --dat <path> --objects [--type <N|label>] [--name <text>] [--folder <text>]
//           [--proven] [--limit <N>] [--guess-names [--name-source <source>] [--word-list <file>]
//           [--literal-words]] [--no-known-names]
//   cntc-dump --dat <path> --out-dir <dir>   -- research: every content pack, decompressed
//   composite-types --race R --gender G --dat <path> [--type N]
//            -- research: a race's Composite entries by piece type, physiques, face presets
//   composite-colors --race R --gender G --dat <path>
//            -- research: every variant's colour byte tuples by role (components c0-c3, eye, hair, hair2,
//               pattern, skin); what npc/look.h's byte->dye-shift mapping was measured against
//   character-assemble --manifest <json> --dat <path> --out <dir | file.glb with --combined>
//            [--combined [--hide-under-armor]] [--weapons stowed|hands|none] [--face N] [--hair N] [--beard N] [--metres] [--index <db>]
//            [--skin-color ID] [--hair-color ID] [--hair-color2 ID] [--no-look] [--aquatic]
//            [--dress NAME [--dress-file FILE]] [--outfit ID [--no-outfit-helm]]
//            [--animations [--clips all|locomotion|<prefix,...>] [--stance u,w,g]]
//            [--research [--record-identity]]
//            -- body.glb + one .glb per piece on one skeleton (default), or one combined .glb
//               (the whole body, unless --hide-under-armor leaves out what armor covers in game);
//               --animations (needs --combined) carries the race's clips; --research (G2-T10)
//               writes one combined .glb with the rig as the dat has it (no VRChat preparation,
//               folding, pruning or renaming; physique only with --physique; GW2 units unless
//               --metres) and <out stem>.research.json for tools/blender/castlemist_research.py:
//               a research projection of the manifest and the recognised settings only (no
//               character or tab name, no file names or paths; --record-identity adds the names
//               and the files' base names), each clip's stance and loop from the animation
//               machine's plan for --stance (default u) and the emote table
//
// On success exit code is 0 and the JSON has "ok": true; on failure exit code
// is 1 and the JSON is {"ok": false, "error": "..."}. `gw2dat_cli --help` (or
// help, or any command with --help) prints {"ok": true, "usage": ..., "commands": [...],
// "environment": [...], "notes": [...]}.
//
// The commands and flags above are also data: castlemist/core/cli_reference.h is the table
// --help prints and the app's Help > Command-line reference shows. A command or a flag added
// here goes into that table too (tests/test_cli_reference.cpp fails otherwise).
//
// Ids (contract K2): every fileId / baseId / --index argument goes through
// parse_id -- decimal digits only, at most 4294967295 -- so an out-of-range id
// is an error, never wrapped onto another entry.

#include <algorithm>
#include <array>
#include <bit>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <span>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <nlohmann/json.hpp>

#include "castlemist/format/dds.h"
#include "castlemist/format/infusions.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/media/audio_player.h"
#include "castlemist/format/content_map_guids.h"
#include "castlemist/format/map_metadata.h"
#include "castlemist/format/map_names.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/format/text_voices.h"
#include "castlemist/core/cli_reference.h"
#include "castlemist/core/packfile.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/cmp_compress_method0.hpp"
#include "castlemist/native/decoder_check.h"
#include "castlemist/native/gw2_atex.hpp"
#include "castlemist/native/gw2_atex_encode.hpp"
#include "castlemist/native/BinaryParser.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/native/granny_anim.hpp"
#include "castlemist/native/granny_clips.hpp"
#include "castlemist/format/chat_link.h"
#include "castlemist/format/sdk_image.h"
#include "castlemist/format/collision_manifest.h"
#include "castlemist/format/star_field.h"
#include "castlemist/exportgltf/star_export.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_professions.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_objects.h"
#include "castlemist/extract/model_similar.h"
#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/content_names.h"
#include "castlemist/extract/content_types.h"
#include "castlemist/character/fetch.h"
#include "castlemist/character/key_source.h"
#include "castlemist/character/key_store.h"
#include "castlemist/character/key_vault.h"
#include "castlemist/character/dress_store.h"
#include "castlemist/character/look_store.h"
#include "castlemist/character/manifest_json.h"
#include "castlemist/core/write_atomic.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/db/asset_age.h"
#include "castlemist/db/whats_new.h"
#include "castlemist/extract/content_snapshot.h"
#include "castlemist/db/index_db.h"
#include "castlemist/npc/catalogue.h"
#include "castlemist/npc/export.h"
#include "castlemist/npc/look.h"
#include "castlemist/npc/tokens.h"
#include "castlemist/npc/unity_folder.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/fxsim/features.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/dxbc_ir.hpp"
#include "castlemist/fxsim/sim.h"
#include "castlemist/skillfx/evtc.h"
#include "castlemist/skillfx/export.h"
#include "castlemist/skillfx/pairing.h"
#include "castlemist/skillfx/skill_set.h"
#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/cinematic_view.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/entry_identity.h"
#include "castlemist/extract/load_lists.h"
#include "castlemist/db/entry_kind.h"
#include "castlemist/db/sniff.h"
#include "castlemist/exportgltf/vrchat_export.h"
#include "castlemist/exportgltf/unity_project.h"
#include "castlemist/exportgltf/sound_export.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/exportgltf/humanoid_map.h"
#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/exportgltf/sound_export.h"
#include "castlemist/exportgltf/world_export.h"
#include "castlemist/exportgltf/world_dat_source.h"
#include "castlemist/exportgltf/shader_profiles.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/exportgltf/world_folder.h"
#include "castlemist/world/prop_swaps.h"
#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/exportgltf/world_splats.h"
#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/exportgltf/world_manifest.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/format/template_generator.h"
#include "castlemist/armor/dress.h"
#include "castlemist/armor/set_assembly.h"
#include "castlemist/armor/sets.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/research.h"
#include "castlemist/ripper/shader_dye.h"
#include "castlemist/character/gw2_api.h"
#include "castlemist/ripper/infusion.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/vrchat.h"
#include "castlemist/ripper/vrchat_avatar.h"
#include "castlemist/ripper/unity_export.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/world/anim.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/homestead_lookup.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/map_sounds.h"
#include "castlemist/world/terrain.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

// Private (static) copies: castlemist_exportgltf and castlemist_format carry
// their own stb implementations, and this tool links both through
// castlemist::ripper, so non-static copies collide in static (release) links.
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <climits>

using json = nlohmann::json;

// ---------------------------------------------------------------------------
//  small utilities
// ---------------------------------------------------------------------------
namespace {

// JSON as text. A path or a name that is not UTF-8 gets replacement characters: plain dump()
// throws on it, and from fail() that ended the program with no output at all.
std::string to_text(const json& j, int indent = -1) {
    return j.dump(indent, ' ', false, json::error_handler_t::replace);
}

[[noreturn]] void fail(const std::string& msg) {
    json j;
    j["ok"] = false;
    j["error"] = msg;
    std::fputs(to_text(j).c_str(), stdout);
    std::fputc('\n', stdout);
    std::exit(1);
}

void emit(const json& j) {
    std::fputs(to_text(j).c_str(), stdout);
    std::fputc('\n', stdout);
}

// Writes a whole output file; fails with its name when any step does (a full disk can show
// only at the close).
void write_out(const std::filesystem::path& out, const void* data, size_t size, const std::string& shown) {
    std::ofstream of(out, std::ios::binary);
    if (!of) fail("cannot write output file: " + shown);
    of.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    of.close();
    if (!of) fail("could not write all of " + shown + " (is the disk full?)");
}

using Args = std::map<std::string, std::string>;

Args parse_args(const std::vector<char*>& args) {
    Args a;
    const size_t n = args.size();
    for (size_t i = 0; i < n; ++i) {
        std::string tok = args[i];
        if (tok.rfind("--", 0) == 0) {
            std::string key = tok.substr(2);
            if (i + 1 < n && std::string(args[i + 1]).rfind("--", 0) != 0) {
                a[key] = args[++i];
            } else {
                a[key] = "true"; // bare flag
            }
        }
    }
    return a;
}

std::string need(const Args& a, const std::string& key) {
    auto it = a.find(key);
    if (it == a.end()) fail("missing required argument --" + key);
    return it->second;
}

bool has(const Args& a, const std::string& key) { return a.find(key) != a.end(); }

// Review R20 #8: the archive every index lookup is checked against is the Gw2.dat
// instance the command reads entries from. Every --dat load goes through here: it
// binds that instance's revision, and an open index that is not a complete build of
// exactly it is closed (reason on stderr; stdout stays the command's JSON). A load that
// throws leaves the command failed, not reading through a stale binding.
void close_unusable_index() {
    std::string why;
    if (!castlemist::db::is_open() || castlemist::db::usable_for_archive(&why)) return;
    const std::u8string u8 = std::filesystem::path(castlemist::db::path()).u8string();
    std::fprintf(stderr,
                 "gw2dat_cli: index %s not used: %s Rebuild it: gw2index --dat <Gw2.dat> --out <that "
                 "file> (re-reads only changed entries).\n",
                 std::string(u8.begin(), u8.end()).c_str(), why.c_str());
    // Closed, not kept open answering nothing: every command already handles "no
    // index", whereas an empty answer would read as "no entries" (and ensure_cmap
    // would cache an empty content map).
    castlemist::db::close();
}

void load_cli_dat(Gw2Dat& dat, const std::string& path) {
    load_dat_file(dat, path);
    castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
    close_unusable_index();
}

// R12: switches that only turn something on (--delete-plain deletes a file, --plain-keys picks the
// plain key file). parse_args would take a word after one as its value and a repeat silently, and
// has() would still see the switch, so "--delete-plain false" deleted. Checked on the raw tokens:
// each at most once, with nothing after it but another --option. "" when fine.
std::string bare_switch_error(const std::vector<char*>& args) {
    static const char* const kBare[] = {"--delete-plain", "--plain-keys"};
    for (const char* sw : kBare) {
        int seen = 0;
        for (size_t i = 0; i < args.size(); ++i) {
            if (std::strcmp(args[i], sw) != 0) continue;
            if (++seen > 1) return std::string(sw) + " is given more than once";
            if (i + 1 < args.size() && std::strncmp(args[i + 1], "--", 2) != 0)
                return std::string(sw) + " takes no value; give it alone to turn it on";   // the word is not echoed
        }
    }
    return {};
}

// The whole text as a decimal number. std::stoull took "-1" (as 2^64 - 1), "12abc" and "0x1F" (as 0),
// and its error for "abc" was the one word "stoull".
uint64_t to_u64(const std::string& s) {
    uint64_t v = 0;
    const char* end = s.data() + s.size();
    const auto r = std::from_chars(s.data(), end, v);
    if (r.ec == std::errc::result_out_of_range) fail("\"" + s + "\" is too large a number");
    if (r.ec != std::errc{} || r.ptr != end) fail("\"" + s + "\" is not a whole number (digits 0 to 9 only)");
    return v;
}

// A number without the spaces around it and one + before it: those are fine, as they always were.
std::string bare_number(const std::string& given) {
    const size_t from = given.find_first_not_of(" \t");
    if (from == std::string::npos) return {};
    std::string s = given.substr(from, given.find_last_not_of(" \t") - from + 1);
    if (s.size() > 1 && s[0] == '+' && s[1] != '-' && s[1] != '+') s.erase(0, 1);
    return s;
}

// The whole text as an integer that may be negative, or as a number with a fraction. std::stoi and
// std::stod took "3x" as 3, and their error for "abc" was the one word "stoi".
int to_int(const std::string& given) {
    const std::string s = bare_number(given);
    int v = 0;
    const char* end = s.data() + s.size();
    const auto r = std::from_chars(s.data(), end, v);
    if (r.ec != std::errc{} || r.ptr != end) fail("\"" + given + "\" is not a whole number");
    return v;
}

double to_number(const std::string& given) {
    const std::string s = bare_number(given);
    double v = 0;
    const char* end = s.data() + s.size();
    const auto r = std::from_chars(s.data(), end, v);
    if (r.ec != std::errc{} || r.ptr != end || !std::isfinite(v)) fail("\"" + given + "\" is not a number");
    return v;
}

bool same_word(std::string_view a, std::string_view b) {
    const auto low = [](unsigned char c) { return std::tolower(c); };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](char x, char y) { return low(x) == low(y); });
}

// --race and --gender as the game's data spells them ("Human", "Female"), typed in any case. A race
// that no player can pick (the data has a few) must be typed as it is.
std::string race_arg(const Args& a) {
    const std::string s = need(a, "race");
    for (const char* r : {"Asura", "Charr", "Human", "Norn", "Sylvari"})
        if (same_word(s, r)) return r;
    return s;
}
std::string gender_arg(const Args& a) {
    const std::string s = need(a, "gender");
    for (const char* g : {"Male", "Female"})
        if (same_word(s, g)) return g;
    return s;
}

[[noreturn]] void model_not_loaded(uint32_t file_id) {
    const std::string what = "model " + std::to_string(file_id) + " did not load";
    fail(castlemist::tpl::available() ? what : what + ": there is no struct template (dumps/packfile/gw2_packfile.json; "
                                                     "gen-template makes one)");
}

std::optional<int> beard_arg(const Args& a) {
    if (!has(a, "beard")) return std::nullopt;
    const std::string& s = a.at("beard");
    const char* end = s.data() + s.size();
    int value = 0;
    const auto parsed = std::from_chars(s.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        fail("--beard expects an integer index (-1 for none)");
    return value;
}

// A fileId / baseId / --index argument through the one checked parser
// (gw2dat.h parse_id_text, contract K2, review I1): decimal digits only, at
// most 4294967295. Anything else -- a sign, a space, trailing text, or a value
// past 32 bits -- fails with the argument's name instead of wrapping or
// truncating to an unrelated id (std::stoull accepts "-1", "12abc" and " 7",
// and static_cast<uint32_t> of 4294974297 is 7001). 0 parses; the caller
// decides whether 0 is a valid id there.
uint32_t parse_id(const std::string& s, const std::string& what) {
    uint32_t id = 0;
    std::string why;
    if (!parse_id_text(s, id, why))
        fail(what + " " + why + ": " + (why.rfind("out of range", 0) == 0 ? s : "\"" + s + "\""));
    return id;
}

// parse_id on argument --key (required).
uint32_t id_arg(const Args& a, const std::string& key) { return parse_id(need(a, key), "--" + key); }

// parse_id on each entry of a comma-separated list of ids (empty entries skipped).
std::vector<uint32_t> id_list(const std::string& s, const std::string& what) {
    std::vector<uint32_t> ids;
    std::stringstream ss(s);
    for (std::string t; std::getline(ss, t, ',');)
        if (!t.empty()) ids.push_back(parse_id(t, what));
    return ids;
}

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) fail("cannot open file: " + path);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// ---------------------------------------------------------------------------
//  DAT helpers
// ---------------------------------------------------------------------------

// Resolve --index / --base-id / --file-id (in `a`) to a concrete MFT index.
// Three id kinds (gw2dat.h, contract K2): --index is the 0-based MFT row;
// --base-id is 1-based (row = baseId - 1, 0 is invalid); --file-id is the
// game's logical id, mapped to a baseId by the file-id table first.
uint32_t resolve_index(Gw2Dat& dat, const Args& a) {
    if (has(a, "index")) {
        const uint32_t idx = id_arg(a, "index");
        if (idx >= dat.mft_data_list.size()) fail("index out of range");
        return idx;
    }
    uint32_t row = 0;
    if (has(a, "base-id")) {
        if (!mft_row_of_base_id(dat, id_arg(a, "base-id"), row)) fail("base-id out of range");
        return row;
    }
    if (has(a, "file-id")) {
        const uint32_t file_id = id_arg(a, "file-id");
        uint32_t base_id = 0;
        if (mft_row_of_file_id(dat, file_id, base_id, row)) return row;
        if (base_id == 0) fail("file-id not found: " + std::to_string(file_id));
        fail("resolved MFT index out of range");
    }
    fail("need --index or --base-id or --file-id");
}

// Replicates entry_extractor.cpp's decompress_raw_entry() minus the GUI image
// path: strip the per-chunk CRC32C framing, then (if compressed) run Method0.
std::vector<uint8_t> decompress_entry(const std::vector<uint8_t>& raw, uint16_t compression_flag) {
    return castlemist::cmp::decode_entry(raw, compression_flag != 0);
}

// The ATEX-family texture magics gw2atex understands, plus the "C" siblings
// (CTEX/CTTX/CTEC/CTEP/CTEU/CTET) which share the exact same on-disk layout --
// same fourcc + width/height + mip records -- and differ only in this tag.
// alias_texture_magic() below rewrites C->A so the same decoder handles both.
bool is_texture_magic(const std::vector<uint8_t>& d) {
    if (d.size() < 4) return false;
    static const char* MAG[] = {"ATEX", "ATTX", "ATEC", "ATEP", "ATEU", "ATET",
                                "CTEX", "CTTX", "CTEC", "CTEP", "CTEU", "CTET"};
    for (auto* m : MAG)
        if (std::memcmp(d.data(), m, 4) == 0) return true;
    return false;
}

// If `d` starts with a "C" texture magic, flip byte 0 to 'A' in place so
// castlemist::atex::parse (which whitelists only the A-family) accepts it. Returns the
// original 4-byte magic, or "" if nothing was changed.
std::string alias_texture_magic(std::vector<uint8_t>& d) {
    if (d.size() >= 4 && d[0] == 'C') {
        static const char* CVAR[] = {"CTEX", "CTTX", "CTEC", "CTEP", "CTEU", "CTET"};
        for (auto* m : CVAR) {
            if (std::memcmp(d.data(), m, 4) == 0) {
                std::string orig(reinterpret_cast<char*>(d.data()), 4);
                d[0] = 'A';
                return orig;
            }
        }
    }
    return "";
}

std::string utf8_arg(const char* flag);  // below: --flag value as UTF-8
std::filesystem::path exe_dir();

// What decompressed bytes are. This program decides no type of its own (2026-12-21):
// every "type", category and extension it prints comes from the code the index builder
// and the browser run, through extract/entry_identity.h's identify_payload().
//
// sniff_type: the index's type alone (db/sniff.h), for a report that needs no more.
std::string sniff_type(const std::vector<uint8_t>& d) { return castlemist::db::sniff_payload(d).type; }

// The struct template a model's parts and a manifest are read with, loaded once and only
// when a payload needs it: --template, else dumps/packfile/gw2_packfile.json of the
// checkout this program runs from. Null when there is none (the entry then keeps its
// parent category, as in an index without facts). @p must: a --template that cannot be
// read ends the command; `extract` goes on without it, as the bytes do not need it.
const json* identity_template(const Args& a, bool must) {
    static bool tried = false;
    static json tpl;
    static bool loaded = false;
    if (!tried) {
        tried = true;
        const bool given = has(a, "template");
        const std::filesystem::path path = given ? std::filesystem::path(utf8_arg("--template"))
            : castlemist::character::find_castlemist_root(exe_dir()) / "dumps" / "packfile" / "gw2_packfile.json";
        std::ifstream in(path, std::ios::binary);
        if (!in && given && must) fail("cannot open template: " + path.string());
        if (in) {
            try { in >> tpl; loaded = true; }
            catch (const std::exception& ex) { if (given && must) fail(std::string("template JSON error: ") + ex.what()); }
        }
    }
    return loaded ? &tpl : nullptr;
}

// identify_payload() for one entry, with the template only when its clue reader takes one.
castlemist::extract::EntryIdentity identify(const std::vector<uint8_t>& d, const Args& a, bool must_template = true) {
    const castlemist::db::Sniff s = castlemist::db::sniff_payload(d);
    const bool templated = s.type == "packfile" && (s.container == "MODL" || s.container == "mapc" || s.container == "cmaC");
    return castlemist::extract::identify_payload(d, templated ? identity_template(a, must_template) : nullptr);
}

// The identity's fields as every command prints them. "type" is the index's type; the
// rest are additions: "container" (a packfile's fourcc, a raw asnd's codec), "fact"
// (what the index's entry_facts holds: a text's kind, a model's parts, a packed sound's
// codec), "category" (the browser's tree), "label" (its Type column), "extension" (what
// the bytes are saved with), and "previewAudio" (a sound the preview plays from a
// payload the index calls binary).
void put_identity(json& j, const castlemist::extract::EntryIdentity& id) {
    j["type"] = id.input.type;
    if (!id.input.container.empty()) j["container"] = id.input.container;
    if (!id.input.fact.empty()) j["fact"] = id.input.fact;
    if (id.input.width && id.input.height) { j["width"] = id.input.width; j["height"] = id.input.height; }
    j["category"] = id.category;
    j["label"] = id.label;
    j["extension"] = id.extension;
    if (id.facts_wanted && !id.facts_read) j["factsRead"] = false;
    // Facts the app takes from other files, through its index: say so, rather than let
    // "without animation" or a bare "Strings" read as checked.
    if (id.category.find("without animation") != std::string::npos) j["notChecked"] = "animation (it can be in another file; the app's index knows)";
    else if (id.input.type == "strs") j["notChecked"] = "language (another file lists it; the app's index knows)";
    if (!id.preview_audio.empty()) j["previewAudio"] = id.preview_audio;
}

// Printable 4-byte tag at `pos` (non-printable -> '.'), or "" if out of range.
std::string tag_at(const std::vector<uint8_t>& d, size_t pos) {
    if (d.size() < pos + 4) return "";
    std::string s;
    for (size_t i = pos; i < pos + 4; ++i) {
        uint8_t c = d[i];
        s += (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '.';
    }
    return s;
}

// Compact description of decompressed bytes: 4-byte magic, the identity (put_identity),
// and (for a PF container) the fourcc at offset 8 that names the real payload
// (MODL/AMAT/ASND/ABNK/...).
json describe(const std::vector<uint8_t>& d, const Args& a) {
    json j;
    j["magic"] = tag_at(d, 0);
    put_identity(j, identify(d, a));
    j["size"] = d.size();
    if (d.size() >= 2 && d[0] == 'P' && d[1] == 'F') j["containerType"] = tag_at(d, 8);
    if (is_texture_magic(d)) j["fourcc"] = tag_at(d, 4); // DXT1/DXT5/3DCX/... without decoding
    return j;
}

// ParsedNode tree -> JSON (depth-capped so huge packfiles stay printable).
json node_to_json(const ParsedNodePtr& n, int depth, int max_depth) {
    json j;
    j["name"] = n->name;
    j["type"] = n->typeName;
    j["offset"] = n->offset;
    j["size"] = n->size;
    if (!n->valueString.empty()) j["value"] = n->valueString;
    if (!n->children.empty()) {
        if (depth >= max_depth) {
            j["childrenTruncated"] = n->children.size();
        } else {
            json arr = json::array();
            for (const auto& c : n->children) arr.push_back(node_to_json(c, depth + 1, max_depth));
            j["children"] = std::move(arr);
        }
    }
    return j;
}

// ---------------------------------------------------------------------------
//  commands
// ---------------------------------------------------------------------------

void cmd_info(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    json j;
    j["ok"] = true;
    j["filePath"] = dat.file_info.file_path;
    j["fileSize"] = dat.file_info.file_size;
    j["version"] = dat.dat_header.version;
    j["chunkSize"] = dat.dat_header.chunk_size;
    j["mftOffset"] = dat.dat_header.mft_offset;
    j["mftSize"] = dat.dat_header.mft_size;
    j["mftEntryCount"] = dat.mft_data_list.size();
    j["fileIdCount"] = dat.mft_file_id_data_list.size();
    j["baseIdCount"] = dat.mft_base_id_data_list.size();
    emit(j);
}

void cmd_list(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    size_t offset = has(a, "offset") ? to_u64(a.at("offset")) : 0;
    size_t limit = has(a, "limit") ? to_u64(a.at("limit")) : 100;
    size_t total = dat.mft_data_list.size();
    size_t end = offset < total ? offset + std::min(limit, total - offset) : total;
    json entries = json::array();
    for (size_t i = offset; i < end; ++i) {
        const MftData& e = dat.mft_data_list[i];
        entries.push_back({{"index", i},
                           {"offset", e.offset},
                           {"size", e.size},
                           {"compressionFlag", e.compression_flag},
                           {"entryFlag", e.entry_flag},
                           {"uncompressedSize", e.uncompressed_size},
                           {"crc", e.crc}});
    }
    json j;
    j["ok"] = true;
    j["total"] = total;
    j["offset"] = offset;
    j["count"] = entries.size();
    j["entries"] = std::move(entries);
    emit(j);
}

void cmd_lookup(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    json j;
    j["ok"] = true;
    if (has(a, "file-id")) {
        const uint32_t file_id = id_arg(a, "file-id");
        uint32_t base_id = 0, row = 0;
        const bool has_row = mft_row_of_file_id(dat, file_id, base_id, row);
        j["fileId"] = file_id;
        j["baseId"] = base_id;   // 1-based; 0 = not found
        // The 0-based row extract --index takes (baseId - 1); null without one.
        j["mftIndex"] = has_row ? json(row) : json(nullptr);
        // In the file-id table. found:true with mftIndex:null = a baseId with no
        // MFT row in this archive (nothing to extract). See --help, MIGRATION.
        j["found"] = base_id != 0;
    } else if (has(a, "base-id")) {
        const uint32_t base_id = id_arg(a, "base-id");
        if (base_id == 0) fail("base-id out of range (baseIds start at 1)");
        uint32_t row = 0;
        j["baseId"] = base_id;
        j["fileIds"] = get_by_file_id(dat, base_id);
        j["mftIndex"] = mft_row_of_base_id(dat, base_id, row) ? json(row) : json(nullptr);
    } else if (has(a, "search-file-id")) {
        j["query"] = a.at("search-file-id");
        j["fileIds"] = search_by_file_id(dat, id_arg(a, "search-file-id"));
    } else if (has(a, "search-base-id")) {
        j["query"] = a.at("search-base-id");
        j["baseIds"] = search_by_base_id(dat, id_arg(a, "search-base-id"));
    } else {
        fail("lookup needs one of --file-id / --base-id / --search-file-id / --search-base-id");
    }
    emit(j);
}

// manifests [--local-dat <Local.dat>] [--dat <Gw2.dat>] [--group NAME [--offset K] [--limit N] [--missing] | --file-id N]
void cmd_manifests(const Args& a) {
    namespace ex = castlemist::extract;
    std::filesystem::path local = ex::default_local_dat();
    if (has(a, "local-dat")) {
        const std::string p = utf8_arg("--local-dat");
        local = std::filesystem::path(std::u8string(p.begin(), p.end()));
    }
    const ex::LoadLists lists = ex::read_load_lists(local);
    if (lists.status != ex::LoadListsStatus::Ok) fail(ex::load_lists_message(lists.status));

    std::optional<ex::FileTable> table;
    std::vector<ex::Coverage> coverage;
    if (has(a, "dat")) {
        Gw2Dat dat;
        load_dat_file(dat, a.at("dat"));
        table.emplace(dat.mft_file_id_data_list, dat.mft_data_list.size());
        coverage = ex::load_list_coverage(lists, *table);
    }
    const auto group_json = [&](size_t i) {
        const ex::LoadGroup& g = lists.groups[i];
        json j = {{"name", g.head.name}, {"id", g.head.asset_id}, {"files", g.files.size()}, {"bytes", g.bytes},
                  {"textureLinks", g.streams.size()}, {"language", g.head.language()}};
        if (!g.ok) j["error"] = "this list does not read";
        if (table) {
            j["found"] = coverage[i].found;
            j["otherVersion"] = coverage[i].other_version;
            if (g.head.language()) j["notInstalled"] = ex::language_not_installed(lists, coverage, i);
        }
        return j;
    };
    json out = {{"ok", true}, {"build", lists.build}};
    if (has(a, "file-id")) {
        const uint32_t id = id_arg(a, "file-id");
        out["fileId"] = id;
        out["groups"] = json::array();
        for (size_t i : ex::groups_with(lists, std::span(&id, 1))) out["groups"].push_back(lists.groups[i].head.name);
        return emit(out);
    }
    if (!has(a, "group")) {
        out["fileCount"] = lists.file_count;
        out["unreadLists"] = lists.unread;
        out["groups"] = json::array();
        for (size_t i = 0; i < lists.groups.size(); ++i) out["groups"].push_back(group_json(i));
        return emit(out);
    }
    const std::string wanted = utf8_arg("--group");
    const auto same = [&](const std::string& name) {
        return std::ranges::equal(name, wanted, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
    };
    size_t at = 0;
    while (at < lists.groups.size() && !same(lists.groups[at].head.name)) ++at;
    if (at == lists.groups.size()) fail("no group is called " + wanted + " (run manifests without --group for the names)");
    const bool missing_only = has(a, "missing");
    if (missing_only && !table) fail("--missing needs --dat");
    const size_t offset = has(a, "offset") ? id_arg(a, "offset") : 0, limit = has(a, "limit") ? id_arg(a, "limit") : 100;
    const ex::LoadGroup& g = lists.groups[at];
    out["group"] = group_json(at);
    std::unordered_map<uint32_t, uint32_t> larger;
    for (const auto& s : g.streams) larger.emplace(s.parent, s.stream);
    json files = json::array();
    size_t matched = 0;
    for (const auto& f : g.files) {
        const uint32_t base = table ? table->base(f.file_id) : 0;
        if (missing_only && base) continue;
        if (matched++ < offset || files.size() >= limit) continue;
        json j = {{"assetId", f.asset_id}, {"fileId", f.file_id}, {"size", f.size}, {"flags", f.flags}};
        if (table) j["baseId"] = base ? json(base) : json(nullptr);
        if (const auto it = larger.find(f.asset_id); it != larger.end()) j["largerAssetId"] = it->second;
        files.push_back(std::move(j));
    }
    out["matched"] = matched;
    out["files"] = std::move(files);
    emit(out);
}

// Extract + decompress by explicit MFT index; returns describe() or an error
// object (never throws) -- used by `resolve` to probe both interpretations.
json probe_index(Gw2Dat& dat, uint64_t idx, const Args& a) {
    json j;
    if (idx >= dat.mft_data_list.size()) {
        j["valid"] = false;
        j["error"] = "index out of range";
        return j;
    }
    try {
        const MftData& e = dat.mft_data_list[idx];
        const std::vector<uint8_t> data = read_entry(dat.file_info.file_path, e);
        j = describe(data, a);
        j["valid"] = true;
        j["mftIndex"] = idx;
        j["compressionFlag"] = e.compression_flag;
    } catch (const std::exception& ex) {
        j["valid"] = false;
        j["mftIndex"] = idx;
        j["error"] = ex.what();
    }
    return j;
}

// resolve: show how one number decodes under *both* id namespaces, so a
// curated id of unknown kind (fileId vs baseId) can be disambiguated. Both
// readings go through the one baseId -> row conversion (gw2dat.h): the entry
// probed is MFT row baseId - 1, as extract/sniff --base-id/--file-id read it
// (T02-F02: this used to probe row baseId, the neighbouring entry).
void cmd_resolve(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const uint32_t id = id_arg(a, "id");   // a fileId or a baseId: both 32-bit
    json j;
    j["ok"] = true;
    j["id"] = id;

    // (1) as a baseId (1-based; 0 is never one)
    json as_base;
    uint32_t row = 0;
    if (mft_row_of_base_id(dat, id, row)) {
        as_base = probe_index(dat, row, a);
    } else {
        as_base["valid"] = false;
        as_base["error"] = id == 0 ? "baseId 0 is not valid (baseIds start at 1)" : "baseId out of range";
    }
    as_base["baseId"] = id;
    j["asBaseId"] = as_base;

    // (2) as a game fileId -> look up its baseId, then probe that baseId's row
    json as_file;
    uint32_t base = 0;
    const bool has_row = mft_row_of_file_id(dat, id, base, row);
    if (base == 0) {
        as_file["found"] = false;
    } else {
        if (has_row) {
            as_file = probe_index(dat, row, a);
        } else {
            as_file["valid"] = false;
            as_file["error"] = "resolved MFT index out of range";
        }
        as_file["found"] = true;
        as_file["fileId"] = id;
        as_file["baseId"] = base;
    }
    j["asFileId"] = as_file;
    emit(j);
}

// Extract + decompress one entry, returning the decompressed file bytes. A wrong checksum
// or an archive that ends early is an error (read_entry), never a silent bad file.
std::vector<uint8_t> extract_bytes(Gw2Dat& dat, const Args& a, uint32_t& idx_out) {
    uint32_t idx = resolve_index(dat, a);
    idx_out = idx;
    return read_entry(dat.file_info.file_path, dat.mft_data_list[idx]);
}

void cmd_cinematic_tracks(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    uint32_t row = 0;
    const auto bytes = extract_bytes(dat, a, row);
    const auto scene = castlemist::extract::read_cinematic(bytes);
    if (!scene.ok) {
        if (!castlemist::core::is_packfile(bytes)) fail("not a packfile");
        for (const auto& c : castlemist::core::chunks(bytes)) {
            if (std::strcmp(c.name, "CSCN") != 0) continue;
            const std::string v = "CSCN v" + std::to_string(c.version);
            if (c.version < castlemist::extract::kCinematicFirstVersion || c.version > castlemist::extract::kCinematicLastVersion)
                fail("unsupported " + v + " (expected v6-v36)");
            fail("malformed " + v + " timeline");
        }
        fail("packfile has no CSCN chunk");
    }

    // Preserve qwords and token64s exactly even for JSON consumers using doubles.
    const bool details = has(a, "details");
    auto group_json = [&](const castlemist::extract::CinematicGroupView& g) {
        json group = {{"name", std::to_string(g.name)},
                      {"nameText", castlemist::npc::decode_token(g.name)},
                      {"type", g.type}, {"kind", castlemist::extract::cscn_group_label(g.kind)},
                      {"track", json::array()}};
        if (details) {
            group["flags"] = g.flags;
            group["prop"] = json::array();
            for (const auto& p : g.prop)
                group["prop"].push_back({{"type", p.type}, {"value", std::to_string(p.value)},
                                         {"fileId", p.fileId}});
        }
        const bool synchronized_light = details && g.lightCurves().has_value();
        for (const auto& t : g.track) {
            json track = {{"name", std::to_string(t.name)}, {"type", t.type},
                          {"curveKey", json::array()}, {"flagKey", json::array()}};
            for (const auto& k : t.curveKey)
                track["curveKey"].push_back({{"time", k.time}, {"value", k.value},
                                             {"inTangent", k.inTangent}, {"outTangent", k.outTangent}});
            for (const auto& k : t.flagKey)
                track["flagKey"].push_back({{"time", k.time}, {"value", k.value}});
            if (details) {
                const auto channel = castlemist::extract::cinematic_channel(
                    scene.version, g.type, t.type, synchronized_light);
                track["channel"] = channel.label;
                track["confidence"] = channel.confidence;
                track["triggerKey"] = json::array();
                for (const auto& k : t.triggerKey) {
                    // JSON renders non-finite floats as null. Keep the payload bits too.
                    track["triggerKey"].push_back({
                        {"time", k.time}, {"flags", k.flags}, {"token1", std::to_string(k.token1)},
                        {"token2", std::to_string(k.token2)}, {"value", k.value},
                        {"valueBits", std::bit_cast<std::array<uint32_t, 4>>(k.value)}});
                }
            }
            group["track"].push_back(std::move(track));
        }
        return group;
    };
    json result = {{"ok", true}, {"baseId", row + 1}, {"version", scene.version},
                   {"sequence", json::array()}, {"trackGroup", nullptr}};
    for (const auto& s : scene.sequence) {
        json seq = {{"name", std::to_string(s.name)},
                    {"nameText", castlemist::npc::decode_token(s.name)},
                    {"trackGroup", json::array()}};
        for (const auto& g : s.trackGroup) seq["trackGroup"].push_back(group_json(g));
        result["sequence"].push_back(std::move(seq));
    }
    if (scene.trackGroup) result["trackGroup"] = group_json(*scene.trackGroup);
    emit(result);
}

// A stored movie (up to 104 MB, the largest stored files) is copied piece by piece instead
// of being held in memory: its header is all put_identity needs. Empty for any other entry.
std::vector<uint8_t> stored_movie_head(const Gw2Dat& dat, const MftData& e) {
    if (e.compression_flag != 0 || e.size < 0x100000) return {};
    std::vector<uint8_t> head = read_entry(dat.file_info.file_path, e, 4096);
    uint32_t rest = 0;   // the file size the movie records, less 8
    std::memcpy(&rest, head.data() + 4, 4);
    if (uint64_t{rest} + 8 > castlemist::cmp::unframed_size(e.size)) return {};
    // The sniffer compares that size with the bytes it is given: give the head its own.
    const uint32_t own = static_cast<uint32_t>(head.size()) - 8;
    std::memcpy(head.data() + 4, &own, 4);
    return castlemist::db::sniff_payload(head).type == "bink" ? head : std::vector<uint8_t>();
}

// Writes stored entry @p e to @p out through "<out>.part", so a damaged entry leaves no file
// and an older one in its place stays.
void write_stored(const Gw2Dat& dat, const MftData& e, const std::filesystem::path& out, const std::string& shown) {
    std::filesystem::path part = out;
    part += ".part";
    std::ofstream of(part, std::ios::binary);
    if (!of) fail("cannot write output file: " + shown);
    std::error_code ec;
    try {
        read_stored_entry(dat.file_info.file_path, e, [&](std::span<const uint8_t> piece) {
            of.write(reinterpret_cast<const char*>(piece.data()), static_cast<std::streamsize>(piece.size()));
        });
    } catch (const std::exception&) {
        of.close();
        std::filesystem::remove(part, ec);
        throw;
    }
    of.close();
    const bool written = static_cast<bool>(of);
    if (written) std::filesystem::rename(part, out, ec);
    if (written && !ec) return;
    std::filesystem::remove(part, ec);
    fail(written ? "cannot write output file: " + shown : "could not write all of " + shown + " (is the disk full?)");
}

// extract: one entry's decompressed bytes, as they are. --out <file> is written as given;
// --out-dir <dir> names the file <baseId><extension>, the extension following the
// entry's type (put_identity: ".bk2", ".mp3", ".js", ".png", ".modl", ...).
// --convert (2026-12-21) writes the sound file inside a packed sound instead (an
// ASND packfile, a raw asnd, or a payload the preview plays): the first decodable clip,
// named by its codec. Nothing else is ever converted here (`texture` makes a PNG).
void cmd_extract(const Args& a) {
    const bool to_dir = has(a, "out-dir");
    if (to_dir == has(a, "out")) fail("give one of --out <file> and --out-dir <dir>");
    if (const std::string v = need(a, to_dir ? "out-dir" : "out"); v.empty() || v.rfind("--", 0) == 0 || (v == "true" && utf8_arg(to_dir ? "--out-dir" : "--out") != v))
        fail(to_dir ? "--out-dir needs a folder" : "--out needs a file name");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    uint32_t idx = resolve_index(dat, a);
    const MftData& entry = dat.mft_data_list[idx];
    std::vector<uint8_t> data = has(a, "convert") ? std::vector<uint8_t>() : stored_movie_head(dat, entry);
    const bool in_pieces = !data.empty();
    if (!in_pieces) data = read_entry(dat.file_info.file_path, entry);
    const castlemist::extract::EntryIdentity id = identify(data, a, false);
    json j;
    put_identity(j, id);
    std::string ext = id.extension;
    if (has(a, "convert")) {
        const castlemist::audio::Clip* clip = nullptr;
        std::vector<castlemist::audio::Clip> clips;
        const bool sound = id.input.type == "asnd" || castlemist::db::is_packed_sound(id.kind) || !id.preview_audio.empty();
        if (sound) clips = castlemist::audio::extract(data.data(), data.size());
        for (const auto& k : clips)
            if (!clip && !k.data.empty() && k.codec != castlemist::audio::CODEC_UNKNOWN) clip = &k;
        if (!clip) fail(sound ? "--convert: no whole sound file inside this entry"
                              : "--convert only takes the sound file out of a packed sound (" + id.label + " is written as it is; `texture` makes a PNG)");
        ext = castlemist::audio::fileExtension(clip->codec);
        j["convertedFrom"] = id.extension;
        j["extension"] = ext;
        std::vector<uint8_t> audio = clip->data;
        data = std::move(audio);
    }
    // The path as UTF-8 (utf8_arg is empty when the wide command line has no such flag).
    const char* flag = to_dir ? "out-dir" : "out";
    const std::string given = utf8_arg(to_dir ? "--out-dir" : "--out").empty() ? need(a, flag) : utf8_arg(to_dir ? "--out-dir" : "--out");
    std::filesystem::path out = std::filesystem::u8path(given);
    std::string shown = given;
    if (to_dir) {
        std::error_code ec;
        std::filesystem::create_directories(out, ec);
        const std::string name = std::to_string(idx + 1) + ext;
        out /= name;
        shown += (given.empty() || given.back() == '/' || given.back() == '\\' ? "" : "/") + name;
    }
    std::error_code exists_ec;
    const bool replaced = std::filesystem::is_regular_file(out, exists_ec);
    if (in_pieces) write_stored(dat, entry, out, shown);
    else write_out(out, data.data(), data.size(), shown);
    if (replaced) j["replaced"] = true;
    j["ok"] = true;
    j["index"] = idx;
    j["baseId"] = idx + 1;
    j["out"] = shown;
    j["bytesWritten"] = in_pieces ? castlemist::cmp::unframed_size(entry.size) : data.size();
    emit(j);
}

// check-decoders: unpacks entries with every decoder we have and with the slow reference
// one (native/decoder_check.h), and says whether all bytes are the same. One entry, the
// base ids in --base-ids (one per line), or --sample N entries spread evenly over the
// archive. "different" has the first byte where a decoder and the reference part;
// "damaged" the entries whose checksum is wrong or that the archive cuts off; "notPacked"
// those no decoder can unpack (all agree on that, so it is not a difference).
// The exit code is 1 when anything is in "different" or "damaged".
void cmd_check_decoders(const Args& a) {
    namespace cmp = castlemist::cmp;
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::vector<uint32_t> rows;
    const bool single = has(a, "index") || has(a, "base-id") || has(a, "file-id");
    if (int(single) + int(has(a, "base-ids")) + int(has(a, "sample")) != 1)
        fail("give one entry (--file-id, --base-id or --index), --base-ids <file> or --sample N");
    if (single) {
        rows.push_back(resolve_index(dat, a));
        if (!dat.mft_data_list[rows[0]].framed) fail("this row is one of the archive's own tables, not a file");
    } else if (has(a, "base-ids")) {
        std::ifstream in(std::filesystem::u8path(utf8_arg("--base-ids")));
        if (!in) fail("cannot open file: " + utf8_arg("--base-ids"));
        for (std::string line; std::getline(in, line);) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (line.empty()) continue;
            uint32_t row = 0;
            if (!mft_row_of_base_id(dat, parse_id(line, "--base-ids"), row)) fail("--base-ids: base id " + line + " is not in this archive");
            rows.push_back(row);
        }
    } else {
        std::vector<uint32_t> files;
        for (uint32_t r = 0; r < dat.mft_data_list.size(); ++r)
            if (dat.mft_data_list[r].framed && dat.mft_data_list[r].size) files.push_back(r);
        const size_t n = std::min<size_t>(id_arg(a, "sample"), files.size());
        for (size_t i = 0; i < n; ++i) rows.push_back(files[i * files.size() / n]);
    }
    if (rows.empty()) fail("no entries to check");

    struct Row { cmp::DecoderCheck check; std::string damaged; };
    std::vector<Row> done(rows.size());
    std::atomic<size_t> next{0};
    const auto work = [&] {
        for (size_t i = next++; i < rows.size(); i = next++) {
            const MftData& e = dat.mft_data_list[rows[i]];
            if (e.size == 0) continue;
            try {
                std::vector<cmp::NamedDecoder> decoders = cmp::entry_decoders(e.compression_flag != 0);
                decoders.push_back({"disk", [&](std::span<const uint8_t>) { return read_entry(dat.file_info.file_path, e); }});
                const std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, e);
                if (const size_t bad = e.framed ? cmp::first_bad_block(raw) : cmp::no_bad_block; bad != cmp::no_bad_block)
                    throw cmp::entry_damaged(bad, (raw.size() + CHUNK_SIZE - 1) / CHUNK_SIZE);
                done[i].check = cmp::check_decoders(raw, e.compression_flag != 0, decoders);
            } catch (const std::exception& ex) {
                done[i].damaged = ex.what();
            }
        }
    };
    const uint32_t threads = std::clamp<uint32_t>(has(a, "threads") ? id_arg(a, "threads") : 4, 1, 64);
    std::vector<std::thread> pool;
    for (uint32_t t = 1; t < std::min<size_t>(threads, rows.size()); ++t) pool.emplace_back(work);
    work();
    for (std::thread& t : pool) t.join();

    json different = json::array(), damaged = json::array(), refused = json::array();
    uint64_t bytes = 0;
    size_t packed = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        const uint32_t base = rows[i] + 1;
        const Row& r = done[i];
        packed += dat.mft_data_list[rows[i]].compression_flag != 0;
        bytes += r.check.size;
        if (!r.damaged.empty()) damaged.push_back({{"baseId", base}, {"error", r.damaged}});
        if (!r.check.refused.empty()) refused.push_back({{"baseId", base}, {"error", r.check.refused}});
        for (const cmp::DecoderDifference& d : r.check.differences) {
            json row{{"baseId", base}, {"decoder", d.decoder}, {"expectedSize", d.expected_size}, {"gotSize", d.got_size}};
            if (d.error.empty()) {
                row["offset"] = d.offset;
                row["expected"] = d.expected < 0 ? json(nullptr) : json(d.expected);
                row["got"] = d.got < 0 ? json(nullptr) : json(d.got);
            } else {
                row["error"] = d.error;
            }
            different.push_back(std::move(row));
        }
    }
    json j;
    j["ok"] = different.empty() && damaged.empty();
    if (!different.empty()) j["error"] = "a decoder gives other bytes than the reference decoder";
    else if (!damaged.empty()) j["error"] = "damaged entries in this archive";
    j["checked"] = rows.size();
    j["packed"] = packed;
    j["stored"] = rows.size() - packed;
    j["bytes"] = bytes;
    j["different"] = std::move(different);
    j["damaged"] = std::move(damaged);
    j["notPacked"] = std::move(refused);
    emit(j);
    if (!j["ok"].get<bool>()) std::exit(1);
}

// The audio of each --file-ids (comma separated) as <out-dir>/<fileId>.<mp3|mp2|mp1|ogg|wav|flac> (ASND / ABNK:
// the first decodable clip), e.g. a music playlist's files (2026-10-26).
void cmd_audio_extract(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const std::filesystem::path dir(need(a, "out-dir"));
    std::filesystem::create_directories(dir);
    json files = json::array();
    std::string all = need(a, "file-ids"), cur;
    std::vector<std::string> ids;
    for (char ch : all + ",") { if (ch == ',') { if (!cur.empty()) ids.push_back(cur); cur.clear(); } else cur.push_back(ch); }
    size_t saved = 0;
    bool unwritten = false;
    for (const std::string& id : ids) {
        Args one = a;
        one["file-id"] = id;
        uint32_t idx = 0, base = 0;
        if (!mft_row_of_file_id(dat, parse_id(id, "--file-ids"), base, idx)) {   // the others are still written
            files.push_back({{"fileId", id}, {"error", "file-id not found"}});
            continue;
        }
        std::vector<uint8_t> data;
        try { data = extract_bytes(dat, one, idx); } catch (const std::exception& ex) { files.push_back({{"fileId", id}, {"error", ex.what()}}); continue; }
        const std::vector<castlemist::audio::Clip> clips = castlemist::audio::extract(data.data(), data.size());
        const castlemist::audio::Clip* c = nullptr;
        for (const auto& k : clips) if (!k.data.empty() && k.codec != castlemist::audio::CODEC_UNKNOWN) { c = &k; break; }
        if (!c) { files.push_back({{"fileId", id}, {"error", "no decodable audio"}}); continue; }
        const char* ext = castlemist::audio::fileExtension(c->codec);
        const std::filesystem::path out = dir / (id + ext);
        std::ofstream of(out, std::ios::binary);
        of.write(reinterpret_cast<const char*>(c->data.data()), static_cast<std::streamsize>(c->data.size()));
        of.close();
        if (!of) { unwritten = true; files.push_back({{"fileId", id}, {"error", "cannot write " + out.generic_string()}}); continue; }
        files.push_back({{"fileId", id}, {"path", out.generic_string()}, {"bytes", c->data.size()}});
        ++saved;
    }
    // One bad id is only named in its row; no sound at all, or a file that could not be saved, is a failure.
    json j{{"ok", saved != 0 && !unwritten}, {"files", files}};
    if (saved == 0) j["error"] = files.size() == 1 ? files[0]["error"] : json("no sound was saved");
    else if (unwritten) j["error"] = "not every sound could be saved";
    emit(j);
    if (!j["ok"].get<bool>()) std::exit(1);
}

// music-list --dat <dat> --template <json> [--file-id <amsp>] [--contains a,b]: every music playlist of the global
// audio settings AMSP (default 184774, the 11-10 patch's) as one JSON line each: name, category, files (fileId,
// weight, volume), timing, iterate mode. --contains keeps playlists whose name or category holds one of the
// (lower-case) strings. For maps whose data names no playlist (Janthir Syntri, 2026-11-24).
void cmd_music_list(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::ifstream tin(need(a, "template"), std::ios::binary);
    if (!tin) fail("cannot open template");
    json tpl; tin >> tpl;
    Args one = a;
    if (!has(a, "file-id") && !has(a, "index")) one["file-id"] = "184774";
    uint32_t idx = 0;
    const std::vector<uint8_t> data = extract_bytes(dat, one, idx);
    const castlemist::model::Extractor::AudioSettings S = castlemist::model::Extractor(data, tpl).parseAudioSettings();
    if (!S.present) fail("no audioSettings in that AMSP");
    std::vector<std::string> want;
    if (has(a, "contains")) {
        std::string all = a.at("contains"), cur;
        for (char ch : all + ",") { if (ch == ',') { if (!cur.empty()) want.push_back(cur); cur.clear(); } else cur.push_back((char)std::tolower((unsigned char)ch)); }
    }
    size_t n = 0;
    for (size_t i = 0; i < S.playlists.size(); ++i) {
        const auto& P = S.playlists[i];
        const std::string name = castlemist::model::detokenizeName64(P.name), cat = castlemist::model::detokenizeName64(P.category);
        if (!want.empty()) {
            bool hit = false;
            for (const std::string& w : want) if (name.find(w) != std::string::npos || cat.find(w) != std::string::npos) hit = true;
            if (!hit) continue;
        }
        json fl = json::array();
        for (const auto& f : P.files) fl.push_back({{"fileId", f.fileId}, {"weight", f.weight}, {"volume", f.volume}});
        json j = {{"index", i}, {"name", name}, {"category", cat},
                  {"primary", castlemist::model::detokenizeName64(P.primary)}, {"secondary", castlemist::model::detokenizeName64(P.secondary)},
                  {"files", fl}, {"initialSilence", {P.initialSilence[0], P.initialSilence[1]}},
                  {"intervalSilence", {P.intervalSilence[0], P.intervalSilence[1]}},
                  {"fadeIn", P.fadeIn}, {"fadeOut", P.fadeOut}, {"volume", P.volume}, {"iterateMode", P.iterateMode}, {"flags", P.flags}};
        std::cout << j.dump() << "\n";
        ++n;
    }
    std::cerr << n << " of " << S.playlists.size() << " playlists" << std::endl;
}

// Research aid (2026-10-27): every AMSP sound script in the index DB whose metaSound names or
// categories contain one of --contains (comma separated, case-insensitive; detokenized names), as one
// JSON line each on stdout: {"script", "sounds": [{name, category, files}]}. Progress on stderr.
void open_index(const Args& a);
void cmd_soundscan(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::ifstream tin(need(a, "template"), std::ios::binary);
    if (!tin) fail("cannot open template");
    json tpl; tin >> tpl;
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    const bool dump = has(a, "dump");
    std::vector<std::string> want;
    if (!dump) { std::string all = need(a, "contains"), cur;
      for (char ch : all + ",") { if (ch == ',') { if (!cur.empty()) want.push_back(cur); cur.clear(); } else cur.push_back((char)std::tolower((unsigned char)ch)); } }
    const std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "AMSP", 0, false, false, 1000000);
    size_t done = 0, hits = 0;
    for (uint32_t b : bases) {
        if (++done % 2000 == 0) std::cerr << done << "/" << bases.size() << " (" << hits << " hits)" << std::endl;
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        std::vector<uint8_t> data;
        try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, dat.mft_data_list[b - 1]), dat.mft_data_list[b - 1].compression_flag); }
        catch (...) { continue; }
        if (dump) {
            // Research aid (2026-12-22): every script whole, one JSON line each, for a census
            // of the enum values and the handler byteCode. Names are detokenized; numbers as stored.
            namespace cmm = castlemist::model;
            try {
                cmm::Extractor ex(data, tpl);
                const cmm::Extractor::ScriptDetails det = ex.parseScriptDetails();
                const cmm::SoundScript sc = ex.parseSoundScript();
                const cmm::Extractor::ScriptLinks ln = ex.parseScriptLinks();
                auto rng = [](const cmm::SoundRange& r) { return json{r.min, r.max, r.bias}; };
                auto par = [&](const cmm::SoundParam& p) {
                    json j = {{"v", p.value}, {"t", p.type}};
                    if (p.hasRandom) { j["rv"] = rng(p.randomValue); j["rt"] = rng(p.randomTime); }
                    if (p.hasEnvelope) {
                        j["e"] = {{"it", p.envelope.inputType}, {"ip", cmm::detokenizeName64(p.envelope.inputParameter)},
                                  {"is", p.envelope.inputScale}, {"io", p.envelope.inputOffset},
                                  {"os", p.envelope.outputScale}, {"oo", p.envelope.outputOffset},
                                  {"n", p.envelope.points.size()}, {"legacy", p.envelope.legacy},
                                  {"props", (p.envelope.inputOffsetProperty | p.envelope.inputScaleProperty |
                                             p.envelope.outputOffsetProperty | p.envelope.outputScaleProperty) != 0}};
                    }
                    return j;
                };
                json sounds = json::array();
                for (const auto& m : sc.sounds) {
                    json files = json::array();
                    for (const auto& f : m.files)
                        files.push_back({f.fileId, f.weight, f.volume, f.audioType, f.noteBase, f.noteMin, f.noteMax,
                                         cmm::detokenizeName64(f.language), cmm::detokenizeName64(f.condition)});
                    json j = {{"name", cmm::detokenizeName64(m.name)}, {"cat", cmm::detokenizeName64(m.category)}, {"files", files},
                              {"bone", cmm::detokenizeName64(m.offsetBone)}, {"posMode", m.positionMode},
                              {"posOff", {m.positionOffset[0], m.positionOffset[1], m.positionOffset[2]}},
                              {"posAngle", rng(m.positionOffsetAngle)}, {"posRange", rng(m.positionRange)},
                              {"chMax", m.channelMax}, {"chFadeIn", m.channelFadeIn}, {"chFadeOut", m.channelFadeOut},
                              {"chMode", m.channelMode}, {"chPrio", m.channelPriority}, {"musicPrio", m.musicPriority},
                              {"repFrom", m.repeatTimeFrom}, {"start", rng(m.startTimeOffset)}, {"repCount", rng(m.repeatCount)},
                              {"repTime", rng(m.repeatTime)}, {"endCue", cmm::detokenizeName64(m.endCue)},
                              {"playlist", cmm::detokenizeName64(m.playlistId)}, {"endCueOff", m.endCueOffset},
                              {"scaleFactor", m.modelScaleSizeFactor}, {"fadeIn", m.fadeIn}, {"fadeOut", m.fadeOut},
                              {"playLen", {m.playLength[0], m.playLength[1], m.playLengthBias}},
                              {"replay", {m.replayDelay[0], m.replayDelay[1], m.replayDelayBias}},
                              {"initDelay", {m.initialDelay[0], m.initialDelay[1], m.initialDelayBias}},
                              {"loopCount", m.loopCount}, {"flags", m.flags}, {"loopMode", m.loopMode},
                              {"playMode", m.playbackMode}, {"iter", m.fileIterateMode}, {"dsp", m.dspCount},
                              {"volume", par(m.volume)}, {"pitch", par(m.pitch)}, {"pan", par(m.pan)}, {"depth", par(m.depth)},
                              {"pitchMS", par(m.pitchMS)}, {"volumeMS", par(m.volumeMS)}};
                    if (m.hasAttenuation) {
                        json at = {{"doppler", m.attenuationData.doppler}};
                        for (int c = 0; c < cmm::kSoundCurveCount; ++c)
                            if (m.attenuationData.has[c]) at[cmm::soundCurveField(c)] = par(m.attenuationData.curve[c]);
                        j["att"] = at;
                    }
                    sounds.push_back(std::move(j));
                }
                json trig = json::array();
                for (const auto& t : sc.triggers) {
                    json mk = json::array();
                    for (const auto& k : t.markers) mk.push_back({cmm::detokenizeName64(k.cue), k.time, k.type, cmm::detokenizeName64(k.end)});
                    trig.push_back({{"name", cmm::detokenizeName64(t.name)}, {"m", mk}});
                }
                json hd = json::array();
                static const char* hx = "0123456789abcdef";
                for (size_t i = 0; i < ln.handlerCode.size(); ++i) {
                    std::string hex;
                    for (uint8_t c : ln.handlerCode[i].second) { hex.push_back(hx[c >> 4]); hex.push_back(hx[c & 15]); }
                    hd.push_back({{"name", cmm::detokenizeName64(ln.handlerCode[i].first)}, {"code", hex},
                                  {"flags", i < det.handlerFlags.size() ? det.handlerFlags[i] : 0u}});
                }
                json props = json::array();
                for (const auto& pp : det.properties)
                    props.push_back({cmm::detokenizeName64(pp.name), cmm::detokenizeName64(pp.tokenValue), pp.floatValue});
                json refs = json::array();
                for (const auto& r : ln.scriptRefs) refs.push_back({cmm::detokenizeName64(r.first), r.second});
                std::vector<uint32_t> f = get_by_file_id(dat, b);
                std::cout << json{{"baseId", b}, {"script", f.empty() ? 0u : *std::min_element(f.begin(), f.end())},
                                  {"ver", det.version}, {"size", data.size()}, {"sounds", sounds}, {"triggers", trig},
                                  {"handlers", hd}, {"props", props}, {"refs", refs}, {"settings", det.audioSettings},
                                  {"truncated", ex.scriptBudgetHit()}}.dump() << "\n";
                ++hits;
            } catch (const std::exception& e) {
                std::cout << json{{"baseId", b}, {"error", e.what()}}.dump() << "\n";
            }
            continue;
        }
        castlemist::model::SoundScript script;
        try { script = castlemist::model::Extractor(data, tpl).parseSoundScript(); } catch (...) { continue; }
        json sounds = json::array();
        for (const auto& m : script.sounds) {
            const std::string name = castlemist::model::detokenizeName64(m.name), cat = castlemist::model::detokenizeName64(m.category);
            bool ok = false;
            for (const std::string& w : want) if (name.find(w) != std::string::npos || cat.find(w) != std::string::npos) ok = true;
            if (!ok) continue;
            json files = json::array();
            for (const auto& f : m.files) files.push_back(f.fileId);
            sounds.push_back({{"name", name}, {"category", cat}, {"files", files}});
        }
        if (sounds.empty()) continue;
        ++hits;
        std::vector<uint32_t> f = get_by_file_id(dat, b);
        std::cout << json{{"baseId", b}, {"script", f.empty() ? 0u : *std::min_element(f.begin(), f.end())}, {"sounds", sounds}}.dump() << std::endl;
    }
    std::cerr << "done: " << done << " scripts, " << hits << " hits" << std::endl;
}

// Which sound scripts name a token64 (a music playlist, a handler...): every AMSP (from the index DB) whose
// decompressed bytes hold the token's low 56 bits (2026-11-11, used to tie maps to their playlists).
// --tokens a,b,c (lower-case names); --min-size N also lists every AMSP of at least N bytes (the global
// audio settings). One JSON line per hit.
void cmd_amsp_token(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    std::vector<std::string> names;
    { std::string all = need(a, "tokens"), cur;
      for (char ch : all + ",") { if (ch == ',') { if (!cur.empty()) names.push_back(cur); cur.clear(); } else cur.push_back((char)std::tolower((unsigned char)ch)); } }
    std::vector<uint64_t> toks;
    for (const std::string& n : names) {
        uint64_t v = 0; int sh = 0;
        for (char ch : n) { if (ch >= 'a' && ch <= 'z') v |= (uint64_t)(ch - 'a' + 1) << sh; sh += 5; }
        toks.push_back(v);
    }
    const size_t minSize = has(a, "min-size") ? to_u64(a.at("min-size")) : 0;
    const std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "AMSP", 0, false, false, 1000000);
    size_t done = 0, hits = 0;
    for (uint32_t b : bases) {
        if (++done % 2000 == 0) std::cerr << done << "/" << bases.size() << " (" << hits << " hits)" << std::endl;
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        std::vector<uint8_t> data;
        try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, dat.mft_data_list[b - 1]), dat.mft_data_list[b - 1].compression_flag); }
        catch (...) { continue; }
        json found = json::array();
        for (size_t t = 0; t < toks.size(); ++t) {
            uint8_t pat[7];
            for (int k = 0; k < 7; ++k) pat[k] = (uint8_t)(toks[t] >> (8 * k));
            size_t count = 0;
            for (size_t i = 0; i + 8 <= data.size(); ++i)
                if (std::memcmp(&data[i], pat, 7) == 0 && (data[i + 7] & 0x0f) == (uint8_t)((toks[t] >> 56) & 0x0f)) ++count;
            if (count) found.push_back({{"token", names[t]}, {"count", count}});
        }
        const bool big = minSize && data.size() >= minSize;
        if (found.empty() && !big) continue;
        ++hits;
        std::vector<uint32_t> f = get_by_file_id(dat, b);
        std::cout << json{{"baseId", b}, {"fileIds", f}, {"size", data.size()}, {"tokens", found}}.dump() << std::endl;
    }
    std::cerr << "done: " << done << " scripts, " << hits << " hits" << std::endl;
}

// star-field: a STAR packfile's stars as JSON (format/star_field.h star_field_json), with the
// entry's index, baseId and fileIds. Not a STAR packfile, or one whose chunk does not hold
// together (count x 24 bytes past the chunk, the atlas reference outside it, ...): an error.
// --out: also the stars as a 3D model (exportgltf/star_export.h).
std::string utf8_arg(const char* flag);  // below: --flag value as UTF-8
void cmd_star_field(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    uint32_t row = 0;
    const std::vector<uint8_t> bytes = extract_bytes(dat, a, row);
    if (!castlemist::core::is_packfile(bytes)) fail("not a packfile");
    if (!castlemist::core::is_packfile(bytes, "STAR")) fail("not a STAR packfile");
    const castlemist::format::StarField field = castlemist::format::read_star_field(bytes.data(), bytes.size());
    if (!field.ok()) fail(field.error);
    json j = castlemist::format::star_field_json(field);
    j["ok"] = true;
    j["index"] = row;
    j["baseId"] = row + 1;
    const std::vector<uint32_t> fileIds = get_by_file_id(dat, row + 1);
    j["fileIds"] = fileIds;
    if (has(a, "out")) {
        namespace eg = castlemist::exportgltf;
        const std::string out = utf8_arg("--out").empty() ? need(a, "out") : utf8_arg("--out");
        const eg::StarAtlas atlas = field.atlas ? eg::load_star_atlas(dat, field.atlas) : eg::StarAtlas{};
        const eg::StarDomeReport rep = eg::write_star_dome_glb(field, atlas, out);
        if (!rep.error.empty()) fail("cannot write " + out + ": " + rep.error);
        j["model"] = {{"file", out}, {"stars", rep.stars}, {"radiusMetres", eg::kStarModelRadius}, {"picture", atlas.ok()}};
    }
    emit(j);
}

void cmd_sniff(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    uint32_t idx = 0;
    std::vector<uint8_t> data = extract_bytes(dat, a, idx);
    json j = describe(data, a);
    j["ok"] = true;
    j["index"] = idx;
    j["baseId"] = idx + 1;
    j["decompressedSize"] = data.size();
    emit(j);
}

// Many entries in one dat load (2026-10-25, the UI-art survey): --base-ids <file> lists base ids
// (one per line). --mode headers (default) prints each texture's magic, format and size;
// --mode png also writes <out>/<baseId>.png for each whose largest side is within
// [--min-dim, --max-dim] (ATEX family through gw2_atex, RIFF/PNG/JPEG through sdk_image).
// Research aid (2026-10-25): every model in --base-ids (one base id per line) whose mesh names or
// material names contain one of --contains (comma separated, case-insensitive), as one JSON line
// each on stdout: {"baseId", "meshes": [[meshName, materialName]...]}. Progress on stderr.
// 2026-10-27: --textures (comma separated fileIds) also matches a model whose materials use one of
// them (either option may be given alone). --sound-scripts (comma separated fileIds): a model whose
// ModelFileData.soundScript is one of them (the waypoint's "waypoint" sound sits in script 106173).
void cmd_modelscan(const Args& a) {
    std::ifstream tin(need(a, "template"), std::ios::binary);
    if (!tin) fail("cannot open template");
    json tpl; tin >> tpl;
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::ifstream in(need(a, "base-ids"));
    if (!in) fail("cannot read --base-ids");
    std::vector<std::string> needles;
    std::set<uint32_t> textures;
    if (has(a, "textures")) {
        std::string cur;
        for (char c : a.at("textures") + ",") {
            if (c == ',') { if (!cur.empty()) textures.insert(parse_id(cur, "--textures")); cur.clear(); }
            else cur.push_back(c);
        }
    }
    std::set<uint32_t> scripts;
    if (has(a, "sound-scripts")) {
        std::string cur;
        for (char c : a.at("sound-scripts") + ",") {
            if (c == ',') { if (!cur.empty()) scripts.insert(parse_id(cur, "--sound-scripts")); cur.clear(); }
            else cur.push_back(c);
        }
    }
    if (has(a, "contains") || (textures.empty() && scripts.empty())) {
        std::string all = need(a, "contains"), cur;
        for (char c : all + ",") {
            if (c == ',') { if (!cur.empty()) needles.push_back(cur); cur.clear(); }
            else cur.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    auto lower = [](std::string s) { for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; };
    size_t scanned = 0, hits = 0, failed = 0;
    for (std::string line; std::getline(in, line);) {
        const uint64_t base = std::strtoull(line.c_str(), nullptr, 10);
        if (base == 0 || base - 1 >= dat.mft_data_list.size()) continue;
        if (++scanned % 5000 == 0) { std::fprintf(stderr, "scanned %zu hits %zu failed %zu\n", scanned, hits, failed); std::fflush(stderr); }
        try {
            const MftData& e = dat.mft_data_list[base - 1];
            const std::vector<uint8_t> d = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag);
            const castlemist::model::Model m = castlemist::model::Extractor(d, tpl).extract();
            bool hit = false;
            json meshes = json::array();
            for (const auto& mesh : m.meshes) {
                meshes.push_back({mesh.meshName, mesh.materialName});
                const std::string s = lower(mesh.meshName + " " + mesh.materialName);
                for (const auto& n : needles) hit = hit || s.find(n) != std::string::npos;
            }
            for (const auto& mat : m.materials)
                for (const auto& t : mat.textures) hit = hit || textures.count(t.fileId) > 0;
            hit = hit || (m.soundScript && scripts.count(m.soundScript) > 0);
            if (!hit) continue;
            ++hits;
            std::printf("%s\n", json{{"baseId", base}, {"soundScript", m.soundScript}, {"meshes", meshes}}.dump().c_str());
            std::fflush(stdout);
        } catch (const std::exception&) { ++failed; }
    }
    std::fprintf(stderr, "done: scanned %zu hits %zu failed %zu\n", scanned, hits, failed);
}

void cmd_texbatch(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::ifstream in(need(a, "base-ids"));
    if (!in) fail("cannot read --base-ids");
    const bool png = has(a, "mode") && a.at("mode") == "png";
    const std::string out = png ? need(a, "out") : std::string();
    const int minDim = has(a, "min-dim") ? static_cast<int>(to_u64(a.at("min-dim"))) : 0;
    const int maxDim = has(a, "max-dim") ? static_cast<int>(to_u64(a.at("max-dim"))) : 1 << 30;
    if (png) std::filesystem::create_directories(std::filesystem::u8path(out));
    json rows = json::array();
    size_t written = 0, failed = 0;
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line[0] == '#') continue;
        const uint64_t base = std::strtoull(line.c_str(), nullptr, 10);
        if (base == 0 || base - 1 >= dat.mft_data_list.size()) continue;
        json r{{"baseId", base}};
        try {
            const MftData& e = dat.mft_data_list[base - 1];
            std::vector<uint8_t> d = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag);
            if (d.size() >= 4 && d[0] == 'C') d[0] = 'A';   // CTEX family -> ATEX
            int w = 0, h = 0;
            std::vector<uint8_t> rgba;
            if (is_texture_magic(d) && d.size() >= 12) {
                r["magic"] = std::string(reinterpret_cast<char*>(d.data()), 4);
                r["format"] = std::string(reinterpret_cast<char*>(d.data() + 4), 4);
                w = d[8] | (d[9] << 8);
                h = d[10] | (d[11] << 8);
                if (png && std::max(w, h) >= minDim && std::max(w, h) <= maxDim) {
                    castlemist::atex::Texture tex = castlemist::atex::parse(d.data(), d.size());
                    castlemist::atex::Image img = castlemist::atex::decode(tex, 0);
                    w = img.width; h = img.height;
                    rgba = std::move(img.rgba);
                }
            } else if (castlemist::img::is_image(d.data(), d.size())) {
                auto img = castlemist::img::decode(d.data(), d.size());
                if (!img) throw std::runtime_error("image decode declined");
                r["magic"] = img->format;
                w = int(img->width); h = int(img->height);
                if (png && std::max(w, h) >= minDim && std::max(w, h) <= maxDim) rgba = std::move(img->rgba);
            } else {
                r["magic"] = sniff_type(d);
            }
            r["width"] = w;
            r["height"] = h;
            if (!rgba.empty()) {
                const std::string path = out + "/" + std::to_string(base) + ".png";
                if (stbi_write_png(path.c_str(), w, h, 4, rgba.data(), w * 4)) { r["png"] = path; ++written; }
            }
        } catch (const std::exception& ex) {
            r["error"] = ex.what();
            ++failed;
        }
        rows.push_back(std::move(r));
    }
    json j{{"ok", true}, {"count", rows.size()}, {"pngs", written}, {"failed", failed}, {"entries", std::move(rows)}};
    emit(j);
}

// Cheaply read an ATEX-family header (magic/fourcc/w/h) for a DAT entry without
// a full BCn decode -- used to detect the half-res sibling at baseId-1. Returns
// false if the entry isn't a decodable ATEX-family texture.
bool peek_texture_header(Gw2Dat& dat, uint32_t idx, std::string& fourcc, int& w, int& h) {
    if (idx >= dat.mft_data_list.size()) return false;
    try {
        const MftData& e = dat.mft_data_list[idx];
        std::vector<uint8_t> d = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag);
        if (d.size() >= 128 && std::memcmp(d.data(), "DDS ", 4) == 0) {   // a plain DDS: DDS_HEADER height, width
            uint32_t dh = 0, dw = 0;
            std::memcpy(&dh, d.data() + 12, 4);
            std::memcpy(&dw, d.data() + 16, 4);
            if (dw == 0 || dh == 0 || dw > 16384 || dh > 16384) return false;
            fourcc = "DDS ";
            w = static_cast<int>(dw);
            h = static_cast<int>(dh);
            return true;
        }
        if (d.size() >= 4 && d[0] == 'C') d[0] = 'A'; // CTEX->ATEX alias
        if (!is_texture_magic(d) || d.size() < 12) return false;
        fourcc.assign(reinterpret_cast<char*>(d.data() + 4), 4);
        w = d[8] | (d[9] << 8);
        h = d[10] | (d[11] << 8);
        return true;
    } catch (const std::exception&) { return false; }
}

void cmd_texture(const Args& a) {
    std::string out = need(a, "out");
    if (has(a, "full")) {   // the full-resolution copy, as the character ripper bakes it (decode_texture_full)
        Gw2Dat dat;
        load_cli_dat(dat, need(a, "dat"));
        ModelTextureCPU t;
        int exact = 0;
        if (!decode_texture_full(dat, id_arg(a, "file-id"), t, &exact) || t.width <= 0)
            fail("full texture decode failed");
        if (!stbi_write_png(out.c_str(), t.width, t.height, 4, t.rgba.data(), t.width * 4)) fail("failed to write PNG: " + out);
        emit({{"ok", true}, {"out", out}, {"width", t.width}, {"height", t.height}, {"exactWidth", exact}});
        return;
    }
    const uint32_t requested_mip = has(a, "mip") ? id_arg(a, "mip") : 0;
    if (requested_mip > INT_MAX) fail("--mip is out of range: " + std::to_string(requested_mip));
    const int mip = static_cast<int>(requested_mip);
    int idx = -1;

    // Source: raw decompressed file (--data) or a DAT entry.
    Gw2Dat dat;
    bool haveDat = false;
    std::vector<uint8_t> data;
    if (has(a, "data")) {
        data = read_file(a.at("data"));
    } else {
        load_cli_dat(dat, need(a, "dat"));
        haveDat = true;
        uint32_t i = 0;
        data = extract_bytes(dat, a, i);
        idx = static_cast<int>(i);
    }

    // Accept the CTEX/CTEU/... siblings by aliasing their magic to the A-family
    // the decoder whitelists; the rest of the container is identical.
    std::string aliased = alias_texture_magic(data);

    try {
        json j;
        if (data.size() >= 4 && std::memcmp(data.data(), "DDS ", 4) == 0) {
            // A plain 32-bit 2D DDS (a model's ramp or detail map): any stored level, X8 padding as
            // opaque. Other DDS layouts (V8U8, cubes): the top level only, where decode_rgba8 reads it.
            uint32_t w = 0, h = 0;
            std::vector<uint8_t> rgba;
            size_t stored = 1;
            const std::optional<castlemist::dds::DdsTexture2D> dds =
                castlemist::dds::parse_texture_2d(data.data(), data.size());
            if (dds && !dds->block_compressed) {
                stored = dds->mips.size();
                if (static_cast<size_t>(mip) >= stored)
                    fail("--mip " + std::to_string(mip) + " is past the " + std::to_string(stored) + " stored level(s)");
                w = dds->mips[static_cast<size_t>(mip)].width;
                h = dds->mips[static_cast<size_t>(mip)].height;
                rgba = castlemist::dds::rgba8_mip(data.data(), data.size(), *dds, static_cast<size_t>(mip));
            } else if (mip != 0 || !castlemist::dds::decode_rgba8(data.data(), data.size(), w, h, rgba)) {
                fail("this DDS layout is not decoded here");
            }
            if (w == 0 || h == 0 || rgba.size() < static_cast<size_t>(w) * h * 4) fail("texture decoded to an empty image");
            if (!stbi_write_png(out.c_str(), static_cast<int>(w), static_cast<int>(h), 4, rgba.data(), static_cast<int>(w) * 4))
                fail("failed to write PNG: " + out);
            j["ok"] = true;
            if (idx >= 0) j["index"] = idx;
            j["out"] = out;
            j["width"] = w;
            j["height"] = h;
            j["format"] = "DDS";
            j["magic"] = "DDS ";
            j["mip"] = mip;
            j["mipCount"] = stored;
            j["complete"] = true;
        } else {
        castlemist::atex::Texture tex = castlemist::atex::parse(data.data(), data.size());
        castlemist::atex::Image img = castlemist::atex::decode(tex, mip);
        if (img.width <= 0 || img.height <= 0 || img.rgba.empty()) fail("texture decoded to an empty image");
        if (!stbi_write_png(out.c_str(), img.width, img.height, 4, img.rgba.data(), img.width * 4))
            fail("failed to write PNG: " + out);
        j["ok"] = true;
        if (idx >= 0) j["index"] = idx;
        j["out"] = out;
        j["width"] = img.width;
        j["height"] = img.height;
        j["format"] = tex.fmt_name;
        j["magic"] = aliased.empty() ? std::string(tex.magic, 4) : aliased;
        if (!aliased.empty()) j["aliasedFrom"] = aliased; // original C-family magic
        j["mip"] = mip;
        j["mipCount"] = tex.mips.size();
        j["complete"] = tex.complete;
        }

        // GW2 often stores a texture twice: file F reduced, file F+1 at double size (same
        // format, same picture). The two rows need not sit next to each other in the MFT,
        // and the row before a full copy can be an unrelated texture of the right size, so
        // the pair comes from texture_entry (file ids, format, size and pixels), not from
        // row - 1. Idea of reporting the sibling by file id: Ridwan Hidayatullah's
        // castlemist 5028893 (MIT); the pair test here is ours.
        if (haveDat && idx >= 0) {
            for (uint32_t fid : get_by_file_id(dat, static_cast<uint32_t>(idx) + 1)) {
                size_t reduced = SIZE_MAX, full = SIZE_MAX;
                try {
                    reduced = texture_entry(dat, fid, /*full=*/false);
                    full = texture_entry(dat, fid, /*full=*/true);
                } catch (const std::exception&) { continue; }   // the decode above still stands
                const bool isFull = reduced != SIZE_MAX && reduced != static_cast<size_t>(idx);
                const bool isReduced = full != SIZE_MAX && full != static_cast<size_t>(idx);
                if (!isFull && !isReduced) continue;
                const size_t other = isFull ? reduced : full;
                std::string sf; int sw = 0, sh = 0;
                if (!peek_texture_header(dat, static_cast<uint32_t>(other), sf, sw, sh)) continue;
                // This row's ids each have a neighbour, and only one of them need be the sibling:
                // 1692685's own + 1 is an unrelated hexagon. Name an id that opens that row.
                uint32_t otherId = 0;
                for (uint32_t own : get_by_file_id(dat, static_cast<uint32_t>(idx) + 1)) {
                    const uint32_t next = isFull ? own - 1 : own + 1;
                    if (get_by_base_id(dat, next) == other + 1) { otherId = next; break; }
                }
                if (otherId == 0) continue;
                j[isFull ? "reducedSibling" : "fullSibling"] = {{"index", other}, {"fileId", otherId},
                                                                {"width", sw}, {"height", sh}};
                j["isFullResolution"] = isFull;
                break;
            }
        }
        emit(j);
    } catch (const std::exception& ex) {
        fail(std::string("texture decode failed: ") + ex.what());
    }
}

void cmd_parse(const Args& a) {
    // Load template registry.
    std::string tpl_path = need(a, "template");
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path);
    json tpl;
    try {
        tin >> tpl;
    } catch (const std::exception& ex) {
        fail(std::string("template JSON parse error: ") + ex.what());
    }

    // Source bytes: either a raw file, or extracted+decompressed from the DAT.
    std::vector<uint8_t> data;
    uint32_t idx = 0;
    bool from_dat = has(a, "dat");
    if (has(a, "data")) {
        data = read_file(a.at("data"));
    } else if (from_dat) {
        Gw2Dat dat;
        load_cli_dat(dat, a.at("dat"));
        data = extract_bytes(dat, a, idx);
    } else {
        fail("parse needs --data <bin> or --dat <path> with --index/--file-id");
    }

    int max_depth = has(a, "max-depth") ? static_cast<int>(to_u64(a.at("max-depth"))) : 6;

    BinaryParser parser;
    ParsedNodePtr root;
    std::string err;
    if (!parser.parse(data, tpl, root, err)) fail("parse failed: " + err);

    json tree = node_to_json(root, 0, max_depth);
    json j;
    j["ok"] = true;
    if (from_dat) j["index"] = idx;
    j["sourceSize"] = data.size();
    j["type"] = sniff_type(data);
    j["maxDepth"] = max_depth;
    j["tree"] = std::move(tree);

    if (has(a, "out")) {
        const std::string text = to_text(j);
        write_out(a.at("out"), text.data(), text.size(), a.at("out"));
        json meta;
        meta["ok"] = true;
        if (from_dat) meta["index"] = idx;
        meta["out"] = a.at("out");
        meta["sourceSize"] = data.size();
        meta["type"] = sniff_type(data);
        emit(meta); // keep stdout small when writing to a file
    } else {
        emit(j);
    }
}

// Scan a range of MFT entries (MFT loaded once), decompress each, and report
// packfiles whose container fourcc matches --container (e.g. GRMT). Also counts
// how many contain "DXBC" bytes. For confirming shader storage in the dat.
// Walk an AMAT packfile's BGFX chunk: report the shader list + the matched
// technique[0] VS/PS indices + sampler bindings, and dump the selected pair's
// DXBC to --out-dir (or every shader with --dump-all).
void cmd_amat(const Args& a) {
    std::string tpl_path = need(a, "template");
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path);
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON: ") + ex.what()); }

    std::vector<uint8_t> data;
    if (has(a, "data")) data = read_file(a.at("data"));
    else { Gw2Dat dat; load_cli_dat(dat, need(a, "dat")); uint32_t i = 0; data = extract_bytes(dat, a, i); }

    // --token: a MODL material's token (`model` prints it), the key that picks this
    // material's effect; without it the engine's default token decides.
    const uint64_t token = has(a, "token") ? to_u64(a.at("token")) : 0;
    castlemist::model::AmatSet set = castlemist::model::Extractor(data, tpl).extractAmat(token);
    if (!set.error.empty()) fail(set.error);

    auto sampJson = [](const castlemist::model::AmatShader& s) {
        json arr = json::array();
        for (const auto& b : s.samplers)
            arr.push_back({{"token", b.token}, {"textureIndex", b.textureIndex}, {"textureSlot", b.textureSlot}});
        return arr;
    };
    if (has(a, "out-dir")) std::filesystem::create_directories(utf8_arg("--out-dir"));
    auto dump = [&](int idx, const std::string& key) {
        if (idx < 0 || idx >= (int)set.shaders.size()) return;
        const auto& s = set.shaders[idx];
        if (has(a, "out-dir") && !s.dxbc.empty()) {
            std::string fn = a.at("out-dir") + "/" + key + "_" + std::to_string(idx) + ".bgfxsh";
            write_out(fn, s.dxbc.data(), s.dxbc.size(), fn);
        }
    };
    dump(set.vsIndex, "vs");
    dump(set.psIndex, "ps");
    dump(set.skinVsIndex, "vsskin");
    if (has(a, "dump-all"))
        for (int i = 0; i < (int)set.shaders.size(); ++i) dump(i, "all");

    using castlemist::model::AmatShaderStage;
    int vsN = 0, psN = 0, unknownN = 0;
    for (const auto& s : set.shaders) {
        switch (s.stage) {
            case AmatShaderStage::Vertex: ++vsN; break;
            case AmatShaderStage::Pixel: ++psN; break;
            case AmatShaderStage::Unknown: ++unknownN; break;
        }
    }
    json j;
    j["ok"] = true;
    j["shaderCount"] = set.shaders.size();
    j["vertexShaders"] = vsN;
    j["pixelShaders"] = psN;
    j["unknownShaders"] = unknownN;
    j["selected"] = {{"vsIndex", set.vsIndex}, {"psIndex", set.psIndex}, {"renderState", set.renderState},
                     {"skinVsIndex", set.skinVsIndex}};
    if (set.vsIndex >= 0 && set.vsIndex < (int)set.shaders.size())
        j["selected"]["vsBlobSize"] = set.shaders[set.vsIndex].dxbc.size();
    if (set.psIndex >= 0 && set.psIndex < (int)set.shaders.size()) {
        j["selected"]["psBlobSize"] = set.shaders[set.psIndex].dxbc.size();
        j["selected"]["psSamplers"] = sampJson(set.shaders[set.psIndex]);
    }
    // best transparent-pass effect (shaderPassFlags & AMAT_PASSFLAG_TRANSPARENT), if any -- this
    // is what a material with MODL sortLayer>0 should actually draw with, not the opaque one above.
    j["hasTransparentEffect"] = set.hasTrans;
    if (set.hasTrans) {
        j["transparent"] = {{"vsIndex", set.transVsIndex}, {"psIndex", set.transPsIndex}, {"renderState", set.transRenderState},
                            {"skinVsIndex", set.transSkinVsIndex}};
        if (set.transPsIndex >= 0 && set.transPsIndex < (int)set.shaders.size())
            j["transparent"]["psSamplers"] = sampJson(set.shaders[set.transPsIndex]);
    }
    j["prepassCutout"] = set.prepassCutout;
    j["prepassTextureCutout"] = set.prepassTextureCutout;
    if (has(a, "out-dir")) j["outDir"] = a.at("out-dir");
    emit(j);
}

void cmd_scanpf(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::string want = has(a, "container") ? a.at("container") : "";
    size_t offset = has(a, "offset") ? to_u64(a.at("offset")) : 0;
    size_t count = has(a, "count") ? to_u64(a.at("count")) : 20000;
    size_t step = has(a, "step") ? to_u64(a.at("step")) : 1;
    size_t maxHits = has(a, "limit") ? to_u64(a.at("limit")) : 10;
    size_t minSize = has(a, "min-size") ? to_u64(a.at("min-size")) : 0;
    size_t total = dat.mft_data_list.size();
    size_t end = std::min(total, offset + count);

    json hits = json::array();
    size_t scanned = 0, pfCount = 0, matchCount = 0;
    for (size_t i = offset; i < end && hits.size() < maxHits; i += step) {
        const MftData& e = dat.mft_data_list[i];
        if (e.size == 0 || e.size < minSize) continue; // size pre-filter skips decompressing small entries
        std::vector<uint8_t> data;
        try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); }
        catch (...) { continue; }
        ++scanned;
        if (data.size() < 16 || data[0] != 'P' || data[1] != 'F') continue;
        ++pfCount;
        std::string ct = tag_at(data, 8);
        if (!want.empty() && ct != want) continue;
        ++matchCount;
        // does it contain DXBC bytecode?
        bool hasDxbc = false;
        for (size_t k = 0; k + 4 <= data.size(); ++k)
            if (data[k]=='D'&&data[k+1]=='X'&&data[k+2]=='B'&&data[k+3]=='C'){ hasDxbc=true; break; }
        hits.push_back({{"index", i}, {"container", ct}, {"size", data.size()}, {"hasDXBC", hasDxbc}});
    }
    json j;
    j["ok"] = true;
    j["scanned"] = scanned; j["packfiles"] = pfCount; j["matched"] = matchCount;
    j["hits"] = std::move(hits);
    emit(j);
}

// Census every AMAT packfile in an MFT range (--offset/--count; dat loaded once).
// Per AMAT: extractAmat(0), FNV-1a-64 of the selected opaque PS blob and of the
// transparent PS blob, each distinct blob written once to --out-dir/<hash>.bgfxsh.
// One JSON line per AMAT on stdout; progress on stderr; a final {"done":...} line.
void cmd_amat_census(const Args& a) {
    std::string tpl_path = need(a, "template");
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path);
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON: ") + ex.what()); }
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const std::string outDir = has(a, "out-dir") ? a.at("out-dir") : "";
    if (!outDir.empty()) std::filesystem::create_directories(outDir);
    const size_t total = dat.mft_data_list.size();
    const size_t offset = has(a, "offset") ? to_u64(a.at("offset")) : 0;
    const size_t count = has(a, "count") ? to_u64(a.at("count")) : total;
    const size_t end = std::min(total, offset + count);
    std::fprintf(stderr, "mft entries %zu, scanning [%zu, %zu)\n", total, offset, end);

    auto fnv = [](const std::vector<uint8_t>& b) {
        uint64_t h = 1469598103934665603ull;
        for (uint8_t c : b) { h ^= c; h *= 1099511628211ull; }
        return h;
    };
    auto hex = [](uint64_t h) { char buf[17]; std::snprintf(buf, sizeof buf, "%016llx", (unsigned long long)h); return std::string(buf); };
    std::set<uint64_t> written;
    auto blob = [&](const castlemist::model::AmatSet& s, int idx, json& j, const char* hk, const char* sk) {
        if (idx < 0 || idx >= (int)s.shaders.size() || s.shaders[idx].dxbc.empty()) return;
        const auto& d = s.shaders[idx].dxbc;
        const uint64_t h = fnv(d);
        j[hk] = hex(h); j[sk] = d.size();
        if (!outDir.empty() && written.insert(h).second) {
            const std::string fn = outDir + "/" + hex(h) + ".bgfxsh";
            if (!std::filesystem::exists(fn)) {
                write_out(fn, d.data(), d.size(), fn);
            }
        }
    };

    size_t amats = 0, failed = 0;
    for (size_t i = offset; i < end; ++i) {
        if ((i - offset) % 20000 == 0 && i != offset) {
            std::fprintf(stderr, "at %zu: amats %zu failed %zu\n", i, amats, failed); std::fflush(stderr);
        }
        const MftData& e = dat.mft_data_list[i];
        if (e.size == 0) continue;
        // Skip non-AMAT entries before paying for a full decode.
        std::vector<uint8_t> data;
        try {
            const auto head = read_entry(dat.file_info.file_path, e, 16);
            if (head.size() < 16 || head[0] != 'P' || head[1] != 'F' || tag_at(head, 8) != "AMAT")
                continue;
            data = read_entry(dat.file_info.file_path, e);
        } catch (...) { continue; }
        ++amats;
        json j;
        j["index"] = i;
        j["fileIds"] = get_by_file_id(dat, static_cast<uint32_t>(i + 1));  // MFT index -> base id -> file ids
        try {
            castlemist::model::AmatSet s = castlemist::model::Extractor(data, tpl).extractAmat(0);
            if (!s.error.empty()) { j["error"] = s.error; ++failed; }
            j["shaderCount"] = s.shaders.size();
            blob(s, s.psIndex, j, "psHash", "psSize");
            j["renderState"] = s.renderState;
            if (s.hasTrans) {
                blob(s, s.transPsIndex, j, "transPsHash", "transPsSize");
                j["transRenderState"] = s.transRenderState;
            }
        } catch (const std::exception& ex) { j["error"] = ex.what(); ++failed; }
        catch (...) { j["error"] = "unknown exception"; ++failed; }
        emit(j);
        std::fflush(stdout);
    }
    std::fprintf(stderr, "done: amats %zu failed %zu\n", amats, failed);
    emit(json{{"done", true}, {"mftEntries", total}, {"offset", offset}, {"end", end}, {"amats", amats}, {"failed", failed}});
}

// Scan a list of MFT indices (--ids <file>, one per line) for MODL packfiles
// whose ModelFileData.clothData array is non-empty (i.e. the model carries
// authored, simulated cloth). Loads the DAT + template ONCE. Reports the first
// --limit hits with their clothData element count. Used to find a real cloth
// model to validate the file-driven cloth path.
void cmd_scancloth(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::string tpl_path = need(a, "template");
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path);
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON: ") + ex.what()); }

    std::vector<size_t> ids;
    { std::ifstream in(need(a, "ids")); size_t v; while (in >> v) ids.push_back(v); }
    size_t maxHits = has(a, "limit") ? to_u64(a.at("limit")) : 20;

    // Recursively find a node named `nm` and return its ptr (DFS).
    std::function<const ParsedNode*(const ParsedNode*, const std::string&)> findNode =
        [&](const ParsedNode* n, const std::string& nm) -> const ParsedNode* {
            if (!n) return nullptr;
            if (n->name == nm) return n;
            for (const auto& c : n->children) if (auto r = findNode(c.get(), nm)) return r;
            return nullptr;
        };
    auto countFromValue = [](const std::string& v) -> long {
        auto p = v.find("count="); if (p == std::string::npos) return -1;
        return std::strtol(v.c_str() + p + 6, nullptr, 10);
    };

    json hits = json::array();
    size_t scanned = 0, modl = 0;
    for (size_t idx : ids) {
        if (hits.size() >= maxHits) break;
        if (idx >= dat.mft_data_list.size()) continue;
        const MftData& e = dat.mft_data_list[idx];
        if (e.size == 0) continue;
        std::vector<uint8_t> data;
        try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); }
        catch (...) { continue; }
        ++scanned;
        if (data.size() < 16 || data[0] != 'P' || data[1] != 'F' || tag_at(data, 8) != "MODL") continue;
        ++modl;
        ParsedNodePtr root; std::string err;
        try { BinaryParser().parse(data, tpl, root, err); } catch (...) { continue; }
        if (!root) continue;
        const ParsedNode* cd = findNode(root.get(), "clothData");
        if (!cd) continue;
        long cnt = countFromValue(cd->valueString);
        if (cnt > 0)
            hits.push_back({{"index", idx}, {"decompSize", data.size()}, {"clothCount", cnt}});
    }
    json j;
    j["ok"] = true; j["scanned"] = scanned; j["modl"] = modl; j["hits"] = std::move(hits);
    emit(j);
}

// Scan MODL entries for the geometry<->animation wiring, loading the DAT +
// template ONCE. Counts three shapes and lists the models that import:
//   * animationOnly -- ANIM chunk, no meshes: one Granny clip inline, the files
//     a model's banks point AT.
//   * withImports   -- ModelFileAnimationBank.imports is non-empty, i.e. the
//     model names its external animation banks in the file itself.
//   * withClips     -- has at least one decodable clip of its own.
// --ids <file> takes a list of MFT indices (one per line); otherwise
// --offset/--count/--step walk a range. --uv-census adds the clips' uvAnim entries by type
// (uvTypes) and how often a model's clips disagree on a target's initial value.
void cmd_scananim(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::string tpl_path = need(a, "template");
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path);
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON: ") + ex.what()); }

    std::vector<size_t> ids;
    if (has(a, "ids")) {
        std::ifstream in(a.at("ids")); size_t v; while (in >> v) ids.push_back(v);
    } else {
        size_t off  = has(a, "offset") ? to_u64(a.at("offset")) : 0;
        size_t cnt  = has(a, "count")  ? to_u64(a.at("count"))  : 20000;
        size_t step = has(a, "step")   ? to_u64(a.at("step"))   : 1;
        size_t end  = std::min(dat.mft_data_list.size(), off + cnt);
        for (size_t i = off; i < end; i += step) ids.push_back(i);
    }
    size_t maxHits = has(a, "limit") ? to_u64(a.at("limit")) : 20;

    json hits = json::array();
    size_t scanned = 0, modl = 0, withImports = 0, animOnly = 0, withClips = 0;
    // --uv-census: every clip uvAnim entry (AnimClip::UvAnim) by type -- entries, models, the
    // initial x range and up to 8 example MFT indices; and whether the clips of a model agree on
    // a target's initial. Where they disagree the rest state is a choice: clip_material_anim.h's
    // rest rule takes the zeropose clip's initial, and only a target zeropose does not list (or
    // a model without zeropose) falls back to the first clip in file order that lists it.
    const bool uvCensus = has(a, "uv-census");
    struct UvTypeStats { size_t entries = 0, models = 0; float lo = 1e30f, hi = -1e30f; json examples = json::array(); };
    std::map<uint32_t, UvTypeStats> uvTypes;
    size_t uvModels = 0, uvModelsInitialDisagree = 0, constModels = 0, constModelsInitialDisagree = 0;
    json disagreeExamples = json::array();
    for (size_t idx : ids) {
        if (idx >= dat.mft_data_list.size()) continue;
        const MftData& e = dat.mft_data_list[idx];
        if (e.size == 0) continue;
        std::vector<uint8_t> data;
        try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); }
        catch (...) { continue; }
        ++scanned;
        if (data.size() < 16 || data[0] != 'P' || data[1] != 'F' || tag_at(data, 8) != "MODL") continue;
        ++modl;
        castlemist::model::Model m;
        try { m = castlemist::model::Extractor(data, tpl).extract(); } catch (...) { continue; }
        if (!m.anim.present) continue;
        if (!m.anim.clips.empty()) ++withClips;
        if (uvCensus) {
            std::set<uint32_t> typesHere;
            std::map<std::pair<uint32_t, uint32_t>, float> uvInit;   // (uvAnimId, type) -> first initial x
            std::map<std::pair<uint32_t, uint32_t>, std::array<float, 4>> cInit;   // (materialId, token)
            bool uvDis = false, cDis = false;
            for (const auto& c : m.anim.clips) {
                for (const auto& u : c.uvAnims) {
                    UvTypeStats& st = uvTypes[u.type];
                    ++st.entries;
                    st.lo = std::min(st.lo, u.initial[0]); st.hi = std::max(st.hi, u.initial[0]);
                    if (typesHere.insert(u.type).second) {
                        ++st.models;
                        if (st.examples.size() < 8) st.examples.push_back(idx);
                    }
                    auto [it, fresh] = uvInit.emplace(std::make_pair(u.uvAnimId, u.type), u.initial[0]);
                    if (!fresh && std::fabs(it->second - u.initial[0]) > 1e-5f) uvDis = true;
                }
                for (const auto& k : c.matConstAnims) {
                    std::array<float, 4> v{k.initial[0], k.initial[1], k.initial[2], k.initial[3]};
                    auto [it, fresh] = cInit.emplace(std::make_pair(k.materialId, k.constToken), v);
                    if (!fresh)
                        for (int q = 0; q < 4; ++q) if (std::fabs(it->second[q] - v[q]) > 1e-5f) cDis = true;
                }
            }
            if (!uvInit.empty()) { ++uvModels; if (uvDis) ++uvModelsInitialDisagree; }
            if (!cInit.empty()) { ++constModels; if (cDis) ++constModelsInitialDisagree; }
            if ((uvDis || cDis) && disagreeExamples.size() < 16)
                disagreeExamples.push_back({{"index", idx}, {"uv", uvDis}, {"const", cDis}});
        }
        if (m.meshes.empty() && !m.anim.clips.empty()) ++animOnly;
        if (m.anim.imports.empty()) continue;
        ++withImports;
        if (hits.size() >= maxHits) continue;
        json imps = json::array();
        for (const auto& imp : m.anim.imports)
            imps.push_back({{"fileId", imp.fileId}, {"sequenceCount", imp.sequences.size()}});
        hits.push_back({{"index", idx}, {"meshes", m.meshes.size()},
                        {"localClips", m.anim.clips.size()},
                        {"importCount", m.anim.imports.size()}, {"imports", std::move(imps)}});
    }
    json j;
    j["ok"] = true; j["scanned"] = scanned; j["modl"] = modl;
    j["withClips"] = withClips; j["animationOnly"] = animOnly; j["withImports"] = withImports;
    j["hits"] = std::move(hits);
    if (uvCensus) {
        json types = json::object();
        for (auto& [t, st] : uvTypes)
            types[std::to_string(t)] = {{"entries", st.entries}, {"models", st.models},
                                        {"initialMin", st.lo}, {"initialMax", st.hi}, {"examples", st.examples}};
        j["uvTypes"] = std::move(types);
        j["uvModels"] = uvModels; j["uvModelsInitialDisagree"] = uvModelsInitialDisagree;
        j["constModels"] = constModels; j["constModelsInitialDisagree"] = constModelsInitialDisagree;
        j["initialDisagreeExamples"] = std::move(disagreeExamples);
    }
    emit(j);
}

/// amatscan --dat --template --ids <file of MODL base ids, one per line> --amats <a,b,...>:
/// one archive load, then each model's materials; prints one JSON line per material whose
/// AMAT (materialFile) is listed: {"fileId", "baseId", "amat", "material", "triangles"}.
/// Finds test models for a GW2 shader port.
void cmd_amatscan(const Args& a) {
    std::ifstream tin(need(a, "template"), std::ios::binary);
    if (!tin) fail("cannot open template");
    json tpl;
    tin >> tpl;
    std::set<uint32_t> amats;
    {
        for (uint32_t id : id_list(need(a, "amats"), "--amats")) amats.insert(id);
    }
    std::ifstream ids(need(a, "ids"));
    if (!ids) fail("cannot open --ids");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    uint32_t base = 0;
    size_t scanned = 0, failed = 0;
    while (ids >> base) {
        if (base == 0 || base - 1 >= dat.mft_data_list.size()) continue;
        ++scanned;
        try {
            const MftData& e = dat.mft_data_list[base - 1];
            std::vector<uint8_t> data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag);
            castlemist::model::Model model = castlemist::model::Extractor(data, tpl).extract();
            std::vector<uint32_t> fids = get_by_file_id(dat, base);
            for (const auto& mt : model.materials) {
                if (!amats.count(mt.materialFile)) continue;
                size_t tris = 0;
                for (const auto& m : model.meshes)
                    if (m.materialIndex == mt.index) tris += m.indices.size() / 3;
                json j{{"fileId", fids.empty() ? 0u : fids.front()}, {"baseId", base}, {"amat", mt.materialFile},
                       {"material", mt.index}, {"triangles", tris}};
                std::cout << j.dump() << "\n";
            }
        } catch (const std::exception&) {
            ++failed;
        }
    }
    std::cout << json{{"ok", true}, {"scanned", scanned}, {"failed", failed}}.dump() << std::endl;
}

const char* const kClipsHint = "Use --clips all to get them all.";

// --clips and --blend only change an export through Blender, which @p needs asks for.
void note_ignored_clip_options(const Args& a, const char* needs) {
    if (has(a, needs)) return;
    for (const char* flag : {"clips", "blend"})
        if (has(a, flag)) std::cerr << "--" << flag << " is ignored without --" << needs << std::endl;
}

/// model-export --dat --file-id <model> --out-dir <dir>: one model's VRChat folder (glb +
/// materials.json, textures beside it), as the world export writes it per model but self-
/// contained: GW2 UV1 copied to UV4, vertex colours, DDS cubemaps, and the world export's cloth
/// and lightning meshes. For checking shader ports and adding one model to an imported map.
/// --sounds --template <packfile json> (2026-11-08, the warclaw's roars): the model's AMSP sound
/// script as <out-dir>/<id>_sounds.json with its audio files in <out-dir>/sounds/ (sound_export.h).
std::vector<uint8_t> bytes_by_fileid(Gw2Dat& dat, uint32_t fileId);
castlemist::exportgltf::UnityTarget model_unity_plan(const Args& a);
void model_export_unity(const Args& a, const castlemist::exportgltf::UnityTarget& t, Gw2Dat& dat, ModelPreview& m,
                        uint32_t fileId, const json& dyed);

void cmd_model_export(const Args& a) {
    note_ignored_clip_options(a, "unity-project");
    // --unity-project: the folder is planned first, so a refusal (--replace missing) costs nothing.
    std::optional<castlemist::exportgltf::UnityTarget> unity;
    if (has(a, "unity-project")) unity = model_unity_plan(a);
    if (has(a, "template") || has(a, "sounds")) {
        std::string error;
        if (!castlemist::tpl::load_from_file(need(a, "template"), error)) fail(error);
    }
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const uint32_t fileId = id_arg(a, "file-id");
    ModelLoadOptions lo;
    lo.blendShapes = true;
    lo.clothMeshes = true;
    lo.parallel = true;
    std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, fileId, lo);
    if (!m) fail("model " + std::to_string(fileId) + " has no usable geometry");
    castlemist::exportgltf::append_cloth_meshes(*m);   // it is in: this adds the wave mask
    castlemist::exportgltf::append_lightning_meshes(*m);
    if (m->meshes.empty() && !m->hasEffects()) fail("model " + std::to_string(fileId) + " has no drawable meshes or effects");
    // --dyes c1,c2,c3,c4 (colour ids, 0 = as authored) [--dye-material fur]: a shader-dyed model
    // (a mount) dyed as the game draws it, baked through its dyemask. Colours from the public
    // GW2 API (goes online, no key); the material is the skin's dye_slots material.
    json dyed = json::array();
    if (has(a, "dyes")) {
        namespace rp = castlemist::ripper;
        if (!rp::has_shader_dyes(*m)) fail("model " + std::to_string(fileId) + " is not shader-dyed");
        // Positional (slot 1-4): every entry parsed, an empty one too (refused, not skipped).
        std::vector<uint32_t> ids;
        std::stringstream ss(a.at("dyes"));
        for (std::string t; std::getline(ss, t, ',');) ids.push_back(parse_id(t, "--dyes"));
        if (ids.size() > 4) fail("--dyes takes at most four colour ids");
        const std::string material = has(a, "dye-material") ? a.at("dye-material") : "fur";
        castlemist::character::WinHttpClient http;
        castlemist::character::Gw2Api api(http, "");
        const auto colors = api.colors(ids);
        std::array<std::optional<rp::ColorMatrix>, 4> mats;
        for (size_t ch = 0; ch < ids.size(); ++ch) {
            if (!ids[ch]) continue;
            auto c = colors.find(ids[ch]);
            if (c == colors.end() || !c->second.shift.count(material))
                fail("colour " + std::to_string(ids[ch]) + " has no " + material + " shift");
            mats[ch] = rp::dye_matrix(c->second.shift.at(material));
            dyed.push_back({{"channel", ch + 1}, {"color", ids[ch]}, {"name", c->second.name}});
        }
        const ModelPreview pristine = *m;
        rp::set_shader_dyes(*m, pristine, rp::shader_dye_uniforms(mats));
    }
    if (unity) return model_export_unity(a, *unity, dat, *m, fileId, dyed);
    castlemist::exportgltf::VrchatFolderOptions vo;
    vo.gltf.rootRotation = castlemist::exportgltf::kHangingRoot;   // the Unity map tools flip these models
    vo.gltf.uv1CopyToUv4 = true;
    vo.gltf.vertexColors = true;
    const std::string id = std::to_string(fileId);
    const castlemist::exportgltf::VrchatFolderResult r =
        castlemist::exportgltf::write_vrchat_folder(*m, need(a, "out-dir"), id, fileId, vo);
    json j{{"ok", r.ok}, {"error", r.error}, {"warnings", r.warnings}};
    castlemist::exportgltf::add_texture_issues(j, r.missingTextures);
    if (!dyed.empty()) j["dyes"] = dyed;
    if (has(a, "sounds")) {
        // --sound-script <fileId>: a script the model doesn't name (a mount skin's own AMSP, e.g. 3106892 for 3106876)
        if (has(a, "sound-script")) m->soundScript = id_arg(a, "sound-script");
        std::vector<std::string> sw;
        auto readFile = [&](uint32_t f) { try { return bytes_by_fileid(dat, f); } catch (...) { return std::vector<uint8_t>{}; } };
        j["sounds"] = castlemist::exportgltf::write_model_sounds(*m, readFile, *castlemist::tpl::get(),
                                                               need(a, "out-dir"), id, sw);
        j["soundScript"] = m->soundScript;
        j["soundWarnings"] = sw;
    }
    emit(j);
    if (!r.ok) std::exit(1);
}

void cmd_model(const Args& a) {
    note_ignored_clip_options(a, "vrchat");
    std::string tplError;
    if (!castlemist::tpl::load_from_file(need(a, "template"), tplError)) fail(tplError);
    const json& tpl = *castlemist::tpl::get();

    // decompressed MODL bytes, and the model's file id (the built preview and
    // the exports below load by file id, whichever way the entry was picked)
    std::vector<uint8_t> data;
    uint32_t modelFileId = has(a, "file-id") ? id_arg(a, "file-id") : 0;
    if (has(a, "data")) {
        data = read_file(a.at("data"));
    } else {
        Gw2Dat dat;
        load_cli_dat(dat, need(a, "dat"));
        uint32_t idx = 0;
        data = extract_bytes(dat, a, idx);
        if (!modelFileId) {
            std::vector<uint32_t> fids = get_by_file_id(dat, idx + 1);  // MFT index -> base id -> file ids
            if (!fids.empty()) modelFileId = fids.front();
        }
    }

    castlemist::model::Model model = castlemist::model::Extractor(data, tpl).extract();

    // JSON summary
    json meshes = json::array();
    size_t totalV = 0, totalTri = 0, totalShapes = 0;
    for (const auto& m : model.meshes) {
        json bindings = json::array();
        for (size_t k = 0; k < m.boneBindings.size(); ++k) bindings.push_back(m.boneBindings[k]);
        json sampleIdx = json::array();
        for (size_t k = 0; k < m.vertices.size() && k < 6; ++k)
            sampleIdx.push_back({m.vertices[k].boneIdx[0], m.vertices[k].boneIdx[1],
                                 m.vertices[k].boneIdx[2], m.vertices[k].boneIdx[3]});
        float u0mn=1e9f,u0mx=-1e9f,v0mn=1e9f,v0mx=-1e9f,u1mn=1e9f,u1mx=-1e9f,v1mn=1e9f,v1mx=-1e9f;
        for (const auto& v : m.vertices) {
            u0mn=std::min(u0mn,v.u); u0mx=std::max(u0mx,v.u);
            v0mn=std::min(v0mn,v.v); v0mx=std::max(v0mx,v.v);
            u1mn=std::min(u1mn,v.uv[0][0]); u1mx=std::max(u1mx,v.uv[0][0]);
            v1mn=std::min(v1mn,v.uv[0][1]); v1mx=std::max(v1mx,v.uv[0][1]);
        }
        json shapes = json::array();   // the game's own blend shapes; "vertices": how many it moves
        for (const auto& t : m.morphTargets) {
            shapes.push_back({{"name", t.name.empty() ? castlemist::model::labelName64(t.token) : t.name},
                              {"vertices", t.positions.size()}, {"normals", t.normals.size()}});
            if (t.dropped) shapes.back()["damagedRecords"] = t.dropped;
        }
        totalShapes += m.morphTargets.size();
        meshes.push_back({{"fvf", m.fvf},
                          {"blendShapes", std::move(shapes)},
                          {"uv0Range", {u0mn,u0mx,v0mn,v0mx}},
                          {"uv1Range", {u1mn,u1mx,v1mn,v1mx}},
                          {"vertexCount", m.vertices.size()},
                          {"declaredVertexCount", m.vertexCount},
                          {"indexCount", m.indices.size()},
                          {"triangles", m.indices.size() / 3},
                          {"materialIndex", m.materialIndex},
                          {"meshName", m.meshName},
                          {"materialName", m.materialName},
                          {"hasSkin", m.hasSkin},
                          {"hasTangents", m.hasTangents},
                          {"boneBindingCount", m.boneBindings.size()},
                          {"resolvedBindings", [&]{ int n=0; for(int x:m.boneBindingSkelIndex) if(x>=0)++n; return n; }()},
                          {"boneBindings", bindings},
                          {"sampleBlendIdx", sampleIdx},
                          {"minBound", {m.minB[0], m.minB[1], m.minB[2]}},
                          {"maxBound", {m.maxB[0], m.maxB[1], m.maxB[2]}}});
        totalV += m.vertices.size();
        totalTri += m.indices.size() / 3;
    }
    json mats = json::array();
    for (const auto& mt : model.materials) {
        json texs = json::array();
        for (const auto& t : mt.textures)
            texs.push_back({{"fileId", t.fileId}, {"token", t.token}, {"flags", t.flags}, {"uvIndex", t.uvIndex}});
        json consts = json::array();
        for (const auto& c : mt.constants)
            consts.push_back({{"name", c.name}, {"value", {c.value[0], c.value[1], c.value[2], c.value[3]}}});
        json links = json::array();
        for (const auto& l : mt.constLinks)
            links.push_back({{"linkToken", l.linkToken}, {"constantToken", l.constantToken}});
        mats.push_back({{"index", mt.index},
                        {"materialId", mt.materialId},
                        {"token", mt.token},
                        {"materialFile", mt.materialFile},
                        {"materialFlags", mt.materialFlags},
                        {"sortOrder", mt.sortOrder},
                        {"sortLayer", mt.sortLayer},
                        {"textureFileIds", mt.textureFileIds()},
                        {"textures", texs},
                        {"constLinks", links},
                        {"constants", consts}});
    }

    // optional OBJ export (positions + uv + normals + faces), for validation
    if (has(a, "obj")) {
        std::ofstream o(a.at("obj"));
        if (!o) fail("cannot write --obj");
        o << "# gw2model export\n";
        size_t voff = 1;
        for (size_t mi = 0; mi < model.meshes.size(); ++mi) {
            const auto& m = model.meshes[mi];
            o << "o mesh" << mi << "\n";
            for (const auto& v : m.vertices) o << "v " << v.px << " " << v.py << " " << v.pz << "\n";
            for (const auto& v : m.vertices) o << "vt " << v.u << " " << (1.0f - v.v) << "\n";
            for (const auto& v : m.vertices) o << "vn " << v.nx << " " << v.ny << " " << v.nz << "\n";
            for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
                uint64_t a0 = voff + m.indices[i], b0 = voff + m.indices[i+1], c0 = voff + m.indices[i+2];
                o << "f " << a0 << "/" << a0 << "/" << a0 << " " << b0 << "/" << b0 << "/" << b0
                  << " " << c0 << "/" << c0 << "/" << c0 << "\n";
            }
            voff += m.vertices.size();
        }
        o.close();
        if (!o) fail("cannot write --obj");
    }

    json j;
    j["ok"] = true;
    j["meshCount"] = model.meshes.size();
    j["totalVertices"] = totalV;
    j["totalTriangles"] = totalTri;
    j["totalBlendShapes"] = totalShapes;
    j["meshes"] = std::move(meshes);
    j["materials"] = std::move(mats);
    json cloth = json::array();
    for (const auto& cp : model.clothPieces) {
        float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
        for (const auto& v : cp.verts) {
            const float p[3] = {v.px, v.py, v.pz};
            for (int k = 0; k < 3; ++k) mn[k] = std::min(mn[k], p[k]), mx[k] = std::max(mx[k], p[k]);
        }
        float umn = 1e30f, umx = -1e30f, vmn = 1e30f, vmx = -1e30f;
        size_t weighted = 0;
        for (const auto& v : cp.verts) {
            umn = std::min(umn, v.u); umx = std::max(umx, v.u);
            vmn = std::min(vmn, v.v); vmx = std::max(vmx, v.v);
            weighted += (v.boneWt[1] > 0 || v.boneIdx[0] != 0);
        }
        cloth.push_back({{"materialIndex", cp.materialIndex}, {"lockCount", cp.lockCount}, {"vertices", cp.verts.size()},
                         {"uv", {umn, umx, vmn, vmx}}, {"skinnedVerts", weighted},
                         {"triangles", cp.indices.size() / 3}, {"edges", cp.edges.size()},
                         {"min", {mn[0], mn[1], mn[2]}}, {"max", {mx[0], mx[1], mx[2]}}});
    }
    j["cloth"] = std::move(cloth);
    // The built preview's game-shader facts per material (alpha test, extra roles).
    // Needs the archive and a file id: --data alone (a loose MODL) gets only the
    // summary above.
    std::shared_ptr<ModelPreview> pv;
    if (has(a, "dat") && modelFileId) {
        Gw2Dat pdat;
        load_cli_dat(pdat, a.at("dat"));
        ModelLoadOptions lo;
        lo.blendShapes = true;
        lo.clothMeshes = true;
        lo.parallel = true;
        pv = load_model_by_fileid(pdat, modelFileId, lo);
    }
    if (!pv && (has(a, "glb") || has(a, "vrchat"))) {
        if (!has(a, "dat") || !modelFileId)
            fail("--glb/--vrchat need --dat and the model's file id (pass --file-id with --data)");
        fail("Could not load model " + std::to_string(modelFileId) + " for export.");
    }
    if (pv) {
        json gm = json::array();
        for (const auto& g : pv->gameMaterials)
            gm.push_back(json{{"index", g.index}, {"ok", g.ok}, {"prepassCutout", g.prepassCutout}});
        j["gameMaterials"] = gm;
        json roles = json::array();
        for (const auto& m : pv->materials) {
            json r = json::array();
            for (const auto& ex : m.extraTextures)
                r.push_back(json{{"role", ex.role}, {"fileId", ex.fileId}, {"uv", static_cast<int>(ex.uvIndex)}});
            roles.push_back(json{{"index", m.index}, {"extras", r}, {"diffuse", m.diffuseTex}, {"normal", m.normalTex},
                                 {"diffuseUv", static_cast<int>(m.diffuseUv)}, {"normalUv", static_cast<int>(m.normalUv)}});
        }
        j["materialRoles"] = roles;
        if (has(a, "glb")) {  // the same .glb the app's "Export glTF (Model)..." writes
            castlemist::exportgltf::GltfExportOptions opts;
            opts.writeTextureLog = true;
            opts.unmirror = true;
            auto r = castlemist::exportgltf::export_model_gltf(*pv, a.at("glb"), opts);
            j["glb"] = r.ok ? json(r.glbPath) : json{{"error", r.error}};
            if (r.ok) {  // the humanoid bone map beside it, or why there is none
                const auto h = castlemist::ripper::write_model_humanoid_manifest(*pv, r.glbPath);
                j["humanoid"] = {{"humanoid", h.humanoid}, {"manifest", h.manifest}, {"bones", h.bones}, {"note", h.note}};
            }
            castlemist::exportgltf::add_texture_issues(j, r.missingTextures);
            if (!r.ok) j["ok"] = false;
        }
        if (has(a, "vrchat")) {  // the VRChat folder: .glb, .fbx, .blend, Textures, materials.json
            const uint32_t fid = modelFileId;
            castlemist::ripper::VrchatOptions vo;  // [--blender <exe>|-] [--blender-script <py>]
            if (has(a, "blender")) vo.blender_exe = a.at("blender");
            if (has(a, "blender-script")) vo.script = a.at("blender-script");
            // [--clips auto|none|basic|all|name,...] [--blend]: which animations Blender bakes
            if (has(a, "clips") && !castlemist::ripper::parse_clip_pick(a.at("clips"), vo.clips))
                fail("--clips wants auto, none, basic, all or clip names");
            vo.clips_hint = kClipsHint;
            vo.big_blend = has(a, "blend");
            auto r = castlemist::ripper::export_vrchat_model(*pv, a.at("vrchat"), "model_" + std::to_string(fid), fid, vo);
            const bool fbxRequested = (has(a, "blender") || has(a, "blender-script")) && vo.blender_exe != "-";
            const bool ok = r.ok && (!fbxRequested || !r.fbx.empty());
            json v = {{"ok", ok}, {"folder", r.folder}, {"glb", r.glb}, {"fbx", r.fbx}, {"blender", r.blender},
                      {"materials", r.materials}, {"clips", r.clips}, {"warnings", r.warnings},
                      {"avatarManifest", r.avatarManifest}, {"humanoidNote", r.humanoidNote},
                      {"clipsTotal", r.clipsTotal}, {"clipNote", r.clipNote}};
            if (!r.ok) v["error"] = r.error;
            else if (!ok) v["error"] = "Could not write the FBX. See the Blender log.";
            if (!r.blenderLog.empty()) v["blenderLog"] = r.blenderLog;
            castlemist::exportgltf::add_texture_issues(v, r.missingTextures);
            j["vrchat"] = std::move(v);
            if (!ok) j["ok"] = false;
        }
    }
    // particle clouds + effect lights
    const auto& fx = model.effects;
    json emitters = json::array();
    for (const auto& em : fx.emitters) {
        emitters.push_back({{"spawnPeriod", em.spawnPeriod},
                            {"spawnShape", em.spawnShape},
                            {"lifetime", {em.lifetime[0], em.lifetime[1]}},
                            {"spawnGroupSize", {em.spawnGroupSize[0], em.spawnGroupSize[1]}},
                            {"speed", {em.velocity[3][0], em.velocity[3][1]}},
                            {"colorBegin", {em.colorBegin[0][0], em.colorBegin[0][1], em.colorBegin[0][2], em.colorBegin[0][3]}},
                            {"colorEnd", {em.colorEnd[0][0], em.colorEnd[0][1], em.colorEnd[0][2], em.colorEnd[0][3]}},
                            {"windInfluence", em.windInfluence},
                            {"spawnWindSpeed", {em.spawnWindSpeed[0], em.spawnWindSpeed[1]}},
                            {"scaleInitial", {em.scaleInitial[0][0], em.scaleInitial[0][1]}},
                            {"hasPlane", em.hasPlane},
                            {"hasMesh", em.hasMesh},
                            {"meshFileId", em.meshFileId},
                            {"flipbook", em.flipbook.present
                                ? json{{"cols", em.flipbook.columns}, {"rows", em.flipbook.rows}, {"count", em.flipbook.count}, {"fps", em.flipbook.fps}}
                                : json(nullptr)}});
    }
    json clouds = json::array();
    for (const auto& c : fx.clouds)
        clouds.push_back({{"materialIndex", c.materialIndex}, {"bone", c.bone}, {"flags", c.flags},
                          {"gravity", {c.acceleration[0], c.acceleration[1], c.acceleration[2]}},
                          {"emitterIndices", c.emitterIndices}});
    json lights = json::array();
    for (const auto& L : fx.lights)
        lights.push_back({{"bone", L.bone}, {"color", {L.color[0], L.color[1], L.color[2]}},
                          {"intensity", L.intensity}, {"near", L.nearDistance}, {"far", L.farDistance}});
    j["effects"] = {{"cloudCount", fx.clouds.size()}, {"emitterCount", fx.emitters.size()},
                    {"lightCount", fx.lights.size()}, {"clouds", clouds}, {"emitters", emitters}, {"lights", lights}};
    if (has(a, "obj")) j["obj"] = a.at("obj");
    emit(j);
    if (!j["ok"].get<bool>()) std::exit(1);
}

// Scan a range of MODL entries and report which carry particle clouds / lights.
// Survey how AMAT effect selection actually resolves across real models.
//
// Effect selection has two paths: the engine's own token rule, and the content
// heuristic that runs when an AMAT offers no token match. Which one fires, and
// how often, is not something to assume -- this walks real MODLs, resolves every
// material to its AMAT the same way the renderer does, and reports the split
// along with the structure counts that constrain how selection can work at all.
//
//   gw2dat_cli matcensus --dat <Gw2.dat> --template <json> [--count N] [--step N]
void cmd_matcensus(const Args& a) {
    std::string tpl_path = need(a, "template");
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path);
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON: ") + ex.what()); }

    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    size_t offset = has(a, "offset") ? to_u64(a.at("offset")) : 0;
    size_t count  = has(a, "count")  ? to_u64(a.at("count"))  : 20000;
    size_t step   = has(a, "step")   ? to_u64(a.at("step"))   : 1;
    size_t wantModels = has(a, "models") ? to_u64(a.at("models")) : 400;
    size_t end = std::min(dat.mft_data_list.size(), offset + count);

    // Many materials name the same AMAT; decompressing it once per material would
    // dominate the run. Cache the bytes, not the parse -- the parse depends on the
    // material token and so differs per material.
    std::map<uint32_t, std::vector<uint8_t>> amat_cache;

    size_t models = 0, materials = 0, resolved = 0, byToken = 0, byHeuristic = 0;
    size_t opaque = 0, blended = 0, noShader = 0, noAmat = 0, noRgb = 0;
    std::map<uint32_t, size_t> passHist, techHist;
    std::map<int, size_t> qualityHist;

    for (size_t i = offset; i < end && models < wantModels; i += step) {
        const MftData& e = dat.mft_data_list[i];
        if (e.size < 2000) continue;
        std::vector<uint8_t> data;
        try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); }
        catch (...) { continue; }
        if (data.size() < 16 || data[0] != 'P' || data[1] != 'F') continue;
        if (tag_at(data, 8) != "MODL") continue;

        castlemist::model::Model model;
        try { model = castlemist::model::Extractor(data, tpl).extract(); } catch (...) { continue; }
        if (model.materials.empty()) continue;
        ++models;

        for (const auto& m : model.materials) {
            ++materials;
            if (m.materialFile == 0) { ++noAmat; continue; }
            uint32_t fnBase = get_by_base_id(dat, m.materialFile);
            if (fnBase == 0 || fnBase - 1 >= dat.mft_data_list.size()) { ++noAmat; continue; }

            auto it = amat_cache.find(fnBase);
            if (it == amat_cache.end()) {
                std::vector<uint8_t> bytes;
                const MftData& ae = dat.mft_data_list[fnBase - 1];
                try { bytes = decompress_entry(read_entry_bytes(dat.file_info.file_path, ae), ae.compression_flag); }
                catch (...) { bytes.clear(); }
                it = amat_cache.emplace(fnBase, std::move(bytes)).first;
            }
            if (it->second.empty()) { ++noAmat; continue; }

            castlemist::model::AmatSet set;
            try { set = castlemist::model::Extractor(it->second, tpl).extractAmat(m.token); }
            catch (...) { ++noAmat; continue; }
            if (!set.error.empty()) { ++noAmat; continue; }

            ++resolved;
            techHist[set.techniqueCount]++;
            passHist[set.maxPassCount]++;
            qualityHist[set.selectedQuality]++;
            if (set.tokenMatched) ++byToken; else ++byHeuristic;
            if (set.psIndex < 0) ++noShader;
            else if (set.passFlags & 0x000Cu) ++noRgb;  // picked an effect that cannot paint
            else if (castlemist::model::isBlendState(set.renderState)) ++blended;
            else ++opaque;
        }
    }

    auto pct = [](size_t n, size_t d) { return d ? (100.0 * (double)n / (double)d) : 0.0; };
    json j;
    j["ok"] = true;
    j["models"] = models;
    j["materials"] = materials;
    j["resolved"] = resolved;
    j["unresolvableAmat"] = noAmat;
    j["selection"] = {{"byEngineToken", byToken}, {"byHeuristic", byHeuristic},
                      {"tokenMatchPct", pct(byToken, resolved)}};
    // The calibration target: a real frame's material pass is ~82% blend-disabled.
    j["draw"] = {{"opaque", opaque}, {"blended", blended}, {"noShader", noShader},
                 {"selectedNoRgb", noRgb}, {"blendedPct", pct(blended, opaque + blended)}};
    json th = json::object(); for (auto& kv : techHist) th[std::to_string(kv.first)] = kv.second;
    json ph = json::object(); for (auto& kv : passHist) ph[std::to_string(kv.first)] = kv.second;
    json qh = json::object(); for (auto& kv : qualityHist) qh[std::to_string(kv.first)] = kv.second;
    j["techniqueCountHistogram"] = th;   // quality levels per AMAT
    j["maxPassCountHistogram"] = ph;     // does any AMAT carry more than one pass?
    j["selectedQualityHistogram"] = qh;  // 4 ultra / 3 high / 2 medium / 1 low / 0 unknown
    j["uniqueAmats"] = amat_cache.size();
    emit(j);
}

void cmd_effscan(const Args& a) {
    std::string tpl_path = need(a, "template");
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path);
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }

    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    size_t offset = has(a, "offset") ? to_u64(a.at("offset")) : 0;
    size_t count  = has(a, "count")  ? to_u64(a.at("count"))  : 20000;
    size_t step   = has(a, "step")   ? to_u64(a.at("step"))   : 1;
    size_t maxHits= has(a, "limit")  ? to_u64(a.at("limit"))  : 40;
    size_t minSize= has(a, "min-size")? to_u64(a.at("min-size")) : 2000;
    size_t total = dat.mft_data_list.size();
    size_t end = std::min(total, offset + count);

    json hits = json::array();
    size_t scanned = 0, models = 0;
    for (size_t i = offset; i < end && hits.size() < maxHits; i += step) {
        const MftData& e = dat.mft_data_list[i];
        if (e.size == 0 || e.size < minSize) continue;
        std::vector<uint8_t> data;
        try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); }
        catch (...) { continue; }
        if (data.size() < 16 || data[0] != 'P' || data[1] != 'F') continue;
        if (tag_at(data, 8) != "MODL") continue;
        ++scanned;
        castlemist::model::Model model;
        try { model = castlemist::model::Extractor(data, tpl).extract(); } catch (...) { continue; }
        ++models;
        const auto& fx = model.effects;
        if (fx.clouds.empty() && fx.lights.empty()) continue;
        bool anyFlip = false; size_t planeEm = 0;
        for (const auto& em : fx.emitters) { if (em.flipbook.present) anyFlip = true; if (em.hasPlane) ++planeEm; }
        hits.push_back({{"index", i}, {"baseId", i + 1}, {"clouds", fx.clouds.size()},
                        {"emitters", fx.emitters.size()}, {"planeEmitters", planeEm},
                        {"lights", fx.lights.size()}, {"flipbook", anyFlip}, {"bytes", data.size()}});
    }
    json j; j["ok"] = true; j["scannedModels"] = models; j["parsedModels"] = models;
    j["hits"] = std::move(hits);
    emit(j);
}

// ---------------------------------------------------------------------------
//  animmach: dump a `mach` packfile's animation-machine graph
// ---------------------------------------------------------------------------

json animActionsJson(const std::vector<castlemist::model::AnimMachineAction>& actions) {
    using Action = castlemist::model::AnimMachineAction;
    json arr = json::array();
    for (const auto& a : actions) {
        json j{{"kind", a.kind}, {"type", a.type}};
        switch (a.kind) {
        case Action::PlayAnimation:
            j["sequence"] = a.sequence;
            j["sequenceName"] = castlemist::model::detokenizeName64(a.sequence);
            j["blendInTime"] = a.blendInTime;
            j["blendOutTime"] = a.blendOutTime;
            j["flags"] = a.flags;
            break;
        case Action::PlayBlendTree: {
            char hex[33];
            for (int i = 0; i < 16; ++i) std::snprintf(hex + 2 * i, 3, "%02x", a.blendTree[i]);
            j["blendTree"] = hex;  // GUID bytes as stored; `cgraph --find` takes the same hex
            j["blendInTime"] = a.blendInTime;
            break;
        }
        case Action::PlayBlendTreeAlias:
            j["blendTreeAlias"] = a.sequence;
            j["blendTreeAliasName"] = castlemist::model::detokenizeName64(a.sequence);
            j["blendInTime"] = a.blendInTime;
            break;
        case Action::SetAnimationOptions:
            j["blendInTime"] = a.blendInTime;
            j["blendOutTime"] = a.blendOutTime;
            j["flags"] = a.flags;
            break;
        case Action::SetRotation:
            j["rotation"] = {a.rotation[0], a.rotation[1], a.rotation[2], a.rotation[3]};
            break;
        }
        arr.push_back(std::move(j));
    }
    return arr;
}

json animVariantsJson(const std::vector<castlemist::model::AnimMachineActionVariant>& variants) {
    json arr = json::array();
    for (const auto& v : variants)
        arr.push_back({{"token", v.token}, {"actionCount", v.actions.size()}, {"actions", animActionsJson(v.actions)}});
    return arr;
}

json animTransitionsJson(const std::vector<castlemist::model::AnimMachineTransition>& transitions) {
    json arr = json::array();
    for (const auto& t : transitions)
        arr.push_back({{"name", t.name}, {"targetStateName", t.targetStateName},
                       {"actionCount", t.actions.size()}, {"actions", animActionsJson(t.actions)},
                       {"variants", animVariantsJson(t.variants)}});
    return arr;
}

json animStateVariantsJson(const std::vector<castlemist::model::AnimMachineStateVariant>& variants) {
    json arr = json::array();
    for (const auto& v : variants)
        arr.push_back({{"token", v.token}, {"actionCount", v.actions.size()}, {"actions", animActionsJson(v.actions)},
                       {"actionVariants", animVariantsJson(v.actionVariants)},
                       {"transitions", animTransitionsJson(v.transitions)}});
    return arr;
}

// Dump a `mach` (PackAnimMachinesV0/V1) packfile's animation-machine graph:
// every named state, its transitions, and each action decoded from its
// `actionData` variant (play a sequence, play a blend tree by GUID or alias,
// set options, set rotation; see docs/research/gw2-anim-blend-trees.md).
//
//   gw2dat_cli animmach --dat <Gw2.dat> --template <json> (--index N | --file-id N | --base-id N) [--out <path>]
void cmd_animmach(const Args& a) {
    std::string tpl_path = need(a, "template");
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path);
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }

    std::vector<uint8_t> data;
    uint32_t idx = 0;
    bool from_dat = has(a, "dat");
    if (has(a, "data")) {
        data = read_file(a.at("data"));
    } else if (from_dat) {
        Gw2Dat dat;
        load_cli_dat(dat, a.at("dat"));
        data = extract_bytes(dat, a, idx);
    } else {
        fail("animmach needs --data <bin> or --dat <path> with --index/--file-id/--base-id");
    }

    if (data.size() < 16 || data[0] != 'P' || data[1] != 'F') fail("not a PF packfile");
    std::string containerType = tag_at(data, 8);
    // The real on-disk container is "anic" -- "mach" is the CHUNK fourcc
    // findChunk() looks for inside it (confirmed against a real gw2index
    // build: entries.container="anic" nests chunks mach/fall/seqn/cnfg). This
    // check used to require the container itself to be "mach", which no real
    // file's PF header ever is, so it always failed on a genuine anim-machine
    // file passed via --dat --index/--file-id/--base-id.
    if (containerType != "anic")
        fail("container is '" + containerType + "', not 'anic' -- wrong --index/--file-id?");

    castlemist::model::AnimMachineSet set;
    try {
        set = castlemist::model::Extractor(data, tpl).parseAnimMachines();
    } catch (const std::exception& ex) {
        fail(std::string("parse failed: ") + ex.what());
    }
    if (set.machineType.empty()) fail("template has no known PackAnimMachinesV* for this chunk version");

    json models = json::array();
    for (const auto& m : set.models)
        models.push_back({{"modelFileId", m.modelFileId}, {"machineIndex", m.machineIndex}});

    json machines = json::array();
    for (const auto& mach : set.machines) {
        json states = json::array();
        for (const auto& st : mach.states)
            states.push_back({{"name", st.name},
                              {"actionCount", st.actions.size()},
                              {"actions", animActionsJson(st.actions)},
                              {"actionVariants", animVariantsJson(st.actionVariants)},
                              {"transitions", animTransitionsJson(st.transitions)},
                              {"variants", animStateVariantsJson(st.variants)}});
        machines.push_back({{"stateCount", mach.states.size()}, {"states", std::move(states)}});
    }

    json j;
    j["ok"] = true;
    if (from_dat) j["index"] = idx;
    j["machineType"] = set.machineType;  // e.g. "PackAnimMachinesV1"
    j["chunkVersion"] = set.chunkVersion;
    j["machineCount"] = set.machines.size();
    j["modelCount"] = set.models.size();
    j["models"] = std::move(models);
    j["machines"] = std::move(machines);

    if (has(a, "out")) {
        const std::string text = to_text(j);
        write_out(a.at("out"), text.data(), text.size(), a.at("out"));
        json meta;
        meta["ok"] = true;
        if (from_dat) meta["index"] = idx;
        meta["out"] = a.at("out");
        meta["machineCount"] = set.machines.size();
        meta["modelCount"] = set.models.size();
        emit(meta); // keep stdout small when writing to a file
    } else {
        emit(j);
    }
}

// Research (like animmach): what a clip and a sequence key on a time. One file, or a census.
//
//   gw2dat_cli animevents --dat <Gw2.dat> --template <json> (--index N | --file-id N | --base-id N)
//     A MODL: its bank's clips with triggerTimes, triggerTokens and properties as stored
//     (Extractor::parseAnimBankExtras), each clip's decoded duration beside them.
//     An anic: its seqn/fall/cnfg chunks (Extractor::parseAnimGraphExtras), `--limit N`
//     sequences in full (default 20) and a census of the trigger numbers, step types and flags.
//     `--view` on a MODL: the animation viewer's reading of it (extract/anim_view.h), timed.
//     `--hosts` on the anic: the viewer's host map (bank and clip files -> models), timed;
//     `--find <fileId>` adds the models that file maps to.
//   gw2dat_cli animevents --dat ... --template ... --scan [--offset N --count N --step N]
//     Walks MFT rows and counts, over every MODL with a bank: clips with triggers, whether
//     times and tokens pair up, how often a time lies past the clip's end, and the trigger
//     tokens and property ids by how often they occur.
void cmd_animevents(const Args& a) {
    std::string tpl_path = need(a, "template");
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path);
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const auto hex64 = [](uint64_t v) { char b[24]; std::snprintf(b, sizeof b, "0x%016llx", (unsigned long long)v); return std::string(b); };
    const auto tok = [&](uint64_t v) { return json{{"token", hex64(v)}, {"label", castlemist::model::labelName64(v)}}; };

    if (has(a, "scan")) {
        const size_t off = has(a, "offset") ? to_u64(a.at("offset")) : 0;
        const size_t cnt = has(a, "count") ? to_u64(a.at("count")) : dat.mft_data_list.size();
        const size_t step = has(a, "step") ? to_u64(a.at("step")) : 1;
        const size_t end = std::min(dat.mft_data_list.size(), off + cnt);
        size_t scanned = 0, modl = 0, banks = 0, clips = 0, withTriggers = 0, unpaired = 0, triggers = 0,
               pastEnd = 0, timed = 0, withProps = 0, props = 0, additive = 0, variants = 0, compounds = 0, fallbacks = 0;
        std::map<uint64_t, size_t> trigTokens, propIds;
        std::map<uint32_t, size_t> propTypes;
        std::map<uint64_t, json> propExample;
        json examples = json::array();
        for (size_t idx = off; idx < end; idx += step) {
            const MftData& e = dat.mft_data_list[idx];
            if (e.size == 0) continue;
            std::vector<uint8_t> data;
            try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); }
            catch (...) { continue; }
            ++scanned;
            if (data.size() < 16 || data[0] != 'P' || data[1] != 'F' || tag_at(data, 8) != "MODL") continue;
            ++modl;
            castlemist::model::AnimBankExtras x;
            castlemist::model::Model m;
            try {
                castlemist::model::Extractor ex(data, tpl);
                x = ex.parseAnimBankExtras();
                if (!x.hasBank) continue;
                m = ex.extract();
            } catch (...) { continue; }
            ++banks;
            compounds += x.compounds.size();
            fallbacks += x.fallbacks.size();
            bool listed = false;
            for (size_t i = 0; i < x.clips.size(); ++i) {
                const auto& c = x.clips[i];
                ++clips;
                if (c.isAdditive) ++additive;
                if (c.variantCount) ++variants;
                float dur = -1.0f;
                if (i < m.anim.clips.size() && !m.anim.clips[i].rawGranny.empty()) {
                    const auto g = castlemist::granny::parse(m.anim.clips[i].rawGranny.data(), m.anim.clips[i].rawGranny.size(),
                                                             m.anim.clips[i].ptrSize);
                    if (g.valid) dur = g.duration;
                }
                if (!c.triggerTimes.empty() || !c.triggerTokens.empty()) {
                    ++withTriggers;
                    if (c.triggerTimes.size() != c.triggerTokens.size()) ++unpaired;
                    triggers += c.triggerTokens.size();
                    for (uint64_t t : c.triggerTokens) ++trigTokens[t];
                    for (float t : c.triggerTimes)
                        if (dur >= 0) { ++timed; if (t > dur + 1e-3f || t < 0) ++pastEnd; }
                    if (!listed && examples.size() < 12) { examples.push_back(idx); listed = true; }
                }
                if (!c.properties.empty()) {
                    ++withProps;
                    props += c.properties.size();
                    for (const auto& p : c.properties) {
                        ++propIds[p.id]; ++propTypes[p.type];
                        if (!propExample.count(p.id))
                            propExample[p.id] = json{{"mft", idx}, {"type", p.type}, {"time", p.time}, {"val", hex64(p.val)},
                                                     {"strFile", p.strFile}, {"clipDuration", dur}};
                    }
                }
            }
        }
        const auto top = [&](const std::map<uint64_t, size_t>& m, size_t n, bool withExample) {
            std::vector<std::pair<size_t, uint64_t>> v;
            for (const auto& [k, c] : m) v.push_back({c, k});
            std::sort(v.rbegin(), v.rend());
            json out = json::array();
            for (size_t i = 0; i < v.size() && i < n; ++i) {
                json j = tok(v[i].second);
                j["count"] = v[i].first;
                if (withExample) j["example"] = propExample[v[i].second];
                out.push_back(std::move(j));
            }
            return out;
        };
        json types = json::object();
        for (const auto& [k, c] : propTypes) types[std::to_string(k)] = c;
        emit({{"ok", true}, {"scanned", scanned}, {"modl", modl}, {"banks", banks}, {"clips", clips},
              {"clipsWithTriggers", withTriggers}, {"clipsTimesTokensUnpaired", unpaired}, {"triggers", triggers},
              {"triggerTimesChecked", timed}, {"triggerTimesOutsideClip", pastEnd},
              {"distinctTriggerTokens", trigTokens.size()}, {"triggerTokens", top(trigTokens, 60, false)},
              {"clipsWithProperties", withProps}, {"properties", props}, {"distinctPropertyIds", propIds.size()},
              {"propertyIds", top(propIds, 60, true)}, {"propertyTypes", types},
              {"additiveClips", additive}, {"clipsWithVariantCount", variants}, {"compounds", compounds},
              {"bankFallbacks", fallbacks}, {"exampleMft", examples}});
        return;
    }

    uint32_t idx = 0;
    const std::vector<uint8_t> data = extract_bytes(dat, a, idx);
    if (data.size() < 16 || data[0] != 'P' || data[1] != 'F') fail("not a PF packfile");
    const std::string container = tag_at(data, 8);
    const size_t limit = has(a, "limit") ? to_u64(a.at("limit")) : 20;
    if (container == "anic" && has(a, "hosts")) {
        // The animation viewer's host map (extract/anim_view.h): what it reads and how long it takes.
        const castlemist::extract::AnimGraphView g = castlemist::extract::read_anim_graph(data, tpl);
        std::vector<uint32_t> models;
        for (const auto& m : g.set.models) models.push_back(m.modelFileId);
        const auto t0 = std::chrono::steady_clock::now();
        const castlemist::extract::AnimHostMap map = castlemist::extract::build_anim_host_map(
            models, tpl, [&](uint32_t fileId) {
                uint32_t base = 0, row = 0;
                if (!mft_row_of_file_id(dat, fileId, base, row)) return std::vector<uint8_t>();
                const MftData& e = dat.mft_data_list[row];
                return decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag);
            });
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::map<size_t, size_t> perFile;
        for (const auto& [f, v] : map.hosts) ++perFile[v.size()];
        json hist = json::object();
        for (const auto& [k, c] : perFile) hist[std::to_string(k)] = c;
        json sample = json::array();
        if (has(a, "find")) {
            const uint32_t f = id_arg(a, "find");
            const auto it = map.hosts.find(f);
            sample.push_back({{"file", f}, {"hosts", it == map.hosts.end() ? std::vector<uint32_t>() : it->second}});
        }
        emit({{"ok", true}, {"boundModels", models.size()}, {"modelsRead", map.models}, {"banksRead", map.banks},
              {"clipFiles", map.clips}, {"filesMapped", map.hosts.size()}, {"hostsPerFile", hist}, {"seconds", sec},
              {"find", sample}});
        return;
    }
    if (container == "MODL" && has(a, "view")) {
        // The animation viewer's reading of one file (extract/anim_view.h read_anim_file).
        const auto t0 = std::chrono::steady_clock::now();
        const castlemist::extract::AnimFileView v = castlemist::extract::read_anim_file(data, tpl);
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        json clips = json::array();
        size_t decoded = 0, withEvents = 0;
        for (const auto& c : v.clips) {
            if (c.decoded) ++decoded;
            if (!c.events.empty()) ++withEvents;
            if (clips.size() >= limit) continue;
            json ev = json::array();
            for (const auto& e : c.events)
                ev.push_back({{"kind", int(e.kind)}, {"time", e.time}, {"name", e.name}, {"payload", e.payload}, {"proven", e.proven}});
            clips.push_back({{"name", c.name}, {"token", hex64(c.token)}, {"granny", c.grannyName}, {"own", c.ownIndex},
                             {"bank", c.bankFileId}, {"full", c.fullFileId}, {"decoded", c.decoded}, {"reduced", c.reduced},
                             {"duration", c.duration}, {"frames", c.frames}, {"tracks", c.tracks}, {"moveSpeed", c.moveSpeed},
                             {"additive", c.additive}, {"variants", c.variantCount}, {"events", ev}});
        }
        emit({{"ok", true}, {"index", idx}, {"seconds", sec}, {"hasBank", v.hasBank}, {"hasSkeleton", v.hasSkeleton},
              {"hasGeometry", v.hasGeometry}, {"externalSkeleton", v.externalSkeleton}, {"modelReference", v.modelReference},
              {"soundScript", v.soundScript}, {"version", v.version}, {"type", v.type}, {"ownClips", v.ownClips},
              {"clips", v.clips.size()}, {"decoded", decoded}, {"clipsWithEvents", withEvents}, {"imports", v.imports.size()},
              {"compounds", v.compounds.size()}, {"fallbacks", v.fallbacks.size()}, {"joints", v.joints.size()},
              {"sample", clips}});
        return;
    }
    if (container == "anic") {
        castlemist::model::AnimGraphExtras g;
        try { g = castlemist::model::Extractor(data, tpl).parseAnimGraphExtras(); }
        catch (const std::exception& ex) { fail(std::string("parse failed: ") + ex.what()); }
        std::map<uint32_t, size_t> trigNums, trigFlags, stepTypes, stepFlags, dataFlags, dataPerSeq;
        size_t datas = 0, steps = 0, trigs = 0, charges = 0, actions = 0, moves = 0, speedNot1 = 0;
        json seqs = json::array();
        for (const auto& s : g.sequences) {
            ++dataPerSeq[(uint32_t)s.animationData.size()];
            json ds = json::array();
            for (const auto& d : s.animationData) {
                ++datas; ++dataFlags[d.flags];
                steps += d.steps.size(); trigs += d.triggers.size(); charges += d.chargeStages.size();
                json st = json::array(), tr = json::array(), ch = json::array();
                for (const auto& p : d.steps) {
                    ++stepTypes[p.type]; ++stepFlags[p.flags];
                    if (p.hasAction) ++actions;
                    if (p.hasMove) ++moves;
                    if (p.animationSpeed != 1.0f) ++speedNot1;
                    json j{{"type", p.type}, {"speed", p.animationSpeed}, {"flags", p.flags}};
                    if (p.hasAction) j["actionDuration"] = p.actionDuration;
                    if (p.hasMove) {
                        j["moveDuration"] = p.moveDuration;
                        j["velocity"] = {p.velocity[0], p.velocity[1]};
                    }
                    st.push_back(std::move(j));
                }
                for (const auto& t : d.triggers) {
                    ++trigNums[t.trigger]; ++trigFlags[t.flags];
                    tr.push_back({{"trigger", t.trigger}, {"time", t.time}, {"flags", t.flags}});
                }
                for (const auto& c : d.chargeStages) ch.push_back({{"duration", c.duration}, {"level", c.endingChargeLevel}});
                json j = tok(d.token);
                j["flags"] = d.flags; j["blendIn"] = d.blendInTime; j["blendOut"] = d.blendOutTime;
                j["steps"] = std::move(st); j["triggers"] = std::move(tr); j["chargeStages"] = std::move(ch);
                ds.push_back(std::move(j));
            }
            if (seqs.size() < limit) {
                json j = tok(s.sequence);
                j["animationData"] = std::move(ds);
                seqs.push_back(std::move(j));
            }
        }
        const auto hist = [](const std::map<uint32_t, size_t>& m) {
            json o = json::object();
            for (const auto& [k, c] : m) o[std::to_string(k)] = c;
            return o;
        };
        json falls = json::array();
        for (size_t i = 0; i < g.fallbacks.size() && i < limit; ++i) {
            json t = json::array();
            for (uint64_t v : g.fallbacks[i].targets) t.push_back(tok(v));
            json j = tok(g.fallbacks[i].source);
            j["targets"] = std::move(t);
            falls.push_back(std::move(j));
        }
        json aim = json::array(), chains = json::array();
        for (uint64_t v : g.aimIkConfigs) aim.push_back(tok(v));
        for (uint64_t v : g.ikChainGroups) chains.push_back(tok(v));
        emit({{"ok", true}, {"index", idx}, {"container", container}, {"hasSeqn", g.hasSeqn}, {"hasFall", g.hasFall},
              {"hasCnfg", g.hasCnfg}, {"sequences", g.sequences.size()}, {"animationData", datas}, {"steps", steps},
              {"triggers", trigs}, {"chargeStages", charges}, {"stepActions", actions}, {"stepMoves", moves},
              {"stepsSpeedNot1", speedNot1}, {"dataPerSequence", hist(dataPerSeq)}, {"dataFlags", hist(dataFlags)},
              {"stepTypes", hist(stepTypes)}, {"stepFlags", hist(stepFlags)}, {"triggerNumbers", hist(trigNums)},
              {"triggerFlags", hist(trigFlags)}, {"fallbacks", g.fallbacks.size()}, {"fallbackSample", falls},
              {"aimIkConfigs", aim}, {"ikChainGroups", chains}, {"sample", seqs}});
        return;
    }
    if (container != "MODL") fail("container is '" + container + "', neither MODL nor anic");
    castlemist::model::AnimBankExtras x;
    castlemist::model::Model m;
    try {
        castlemist::model::Extractor ex(data, tpl);
        x = ex.parseAnimBankExtras();
        m = ex.extract();
    } catch (const std::exception& ex) { fail(std::string("parse failed: ") + ex.what()); }
    json clips = json::array();
    for (size_t i = 0; i < x.clips.size(); ++i) {
        const auto& c = x.clips[i];
        const bool quiet = c.triggerTokens.empty() && c.triggerTimes.empty() && c.properties.empty();
        if (quiet && !has(a, "all")) continue;
        json j = tok(c.token);
        j["clip"] = i;
        if (i < m.anim.clips.size()) {
            const auto& mc = m.anim.clips[i];
            j["lodFileId"] = mc.lodFileId;
            if (!mc.rawGranny.empty()) {
                const auto g = castlemist::granny::parse(mc.rawGranny.data(), mc.rawGranny.size(), mc.ptrSize);
                if (g.valid) { j["duration"] = g.duration; j["timeStep"] = g.timeStep; j["name"] = g.name; }
            }
        }
        j["triggerTimes"] = c.triggerTimes;
        json tt = json::array();
        for (uint64_t v : c.triggerTokens) tt.push_back(tok(v));
        j["triggerTokens"] = std::move(tt);
        json pr = json::array();
        for (const auto& p : c.properties) {
            json pj = tok(p.id);
            pj["type"] = p.type; pj["time"] = p.time; pj["val"] = hex64(p.val); pj["strFile"] = p.strFile;
            pr.push_back(std::move(pj));
        }
        j["properties"] = std::move(pr);
        j["isAdditive"] = c.isAdditive; j["variantCount"] = c.variantCount;
        j["variantIndices"] = {c.variantIndices[0], c.variantIndices[1], c.variantIndices[2]};
        j["center"] = {c.center[0], c.center[1], c.center[2]}; j["radius"] = c.radius;
        clips.push_back(std::move(j));
        if (clips.size() >= limit && !has(a, "all")) break;
    }
    json comp = json::array();
    for (const auto& k : x.compounds)
        comp.push_back({{"token", tok(k.token)}, {"start", tok(k.start)}, {"loop", tok(k.loop)}, {"end", tok(k.end)}});
    json fb = json::array();
    for (uint64_t v : x.fallbacks) fb.push_back(tok(v));
    emit({{"ok", true}, {"index", idx}, {"container", container}, {"hasBank", x.hasBank}, {"bankClips", x.clips.size()},
          {"modelClips", m.anim.clips.size()}, {"imports", m.anim.imports.size()}, {"compounds", comp},
          {"fallbacks", fb}, {"clips", clips}});
}

// ---- tiny pose math for validating the Granny decode against the bind pose ----
// Bones carry local TRS (Position, Orientation quat xyzw, ScaleShear 3x3 row-major).
// Granny transform: v' = pos + R(quat) * (ScaleShear * v). World = compose down
// parents. jointPos = world translation -- must match the InverseWorld-derived
// bind position (Bone.worldPos) for the "zeropose" clip.
namespace posemath {
inline void quatToM3(const float q[4], float m[9]) {
    float x=q[0],y=q[1],z=q[2],w=q[3];
    float n=x*x+y*y+z*z+w*w; float s = n>1e-12f ? 2.0f/n : 0.0f;
    float xs=x*s,ys=y*s,zs=z*s, wx=w*xs,wy=w*ys,wz=w*zs, xx=x*xs,xy=x*ys,xz=x*zs, yy=y*ys,yz=y*zs,zz=z*zs;
    m[0]=1-(yy+zz); m[1]=xy-wz;   m[2]=xz+wy;
    m[3]=xy+wz;     m[4]=1-(xx+zz);m[5]=yz-wx;
    m[6]=xz-wy;     m[7]=yz+wx;   m[8]=1-(xx+yy);
}
inline void m3mul(const float a[9], const float b[9], float o[9]) {
    for (int r=0;r<3;++r) for (int c=0;c<3;++c)
        o[r*3+c]=a[r*3+0]*b[0*3+c]+a[r*3+1]*b[1*3+c]+a[r*3+2]*b[2*3+c];
}
inline void m3vec(const float m[9], const float v[3], float o[3]) {
    for (int r=0;r<3;++r) o[r]=m[r*3+0]*v[0]+m[r*3+1]*v[1]+m[r*3+2]*v[2];
}
} // namespace posemath

// Compose a clip's per-bone local transforms (Granny track if the name matches,
// otherwise the bone's own bind LocalTransform) down the hierarchy; returns the
// per-bone world positions. Assumes parent index < child index (GW2 order).
std::vector<std::array<float,3>> composePose(const castlemist::model::Skeleton& sk, const castlemist::granny::Anim& anim) {
    using namespace posemath;
    std::vector<std::array<float,9>> wLin(sk.bones.size());
    std::vector<std::array<float,3>> wPos(sk.bones.size());
    // name -> track index
    std::unordered_map<std::string,int> trackByName;
    for (size_t i=0;i<anim.tracks.size();++i) trackByName[anim.tracks[i].name]=(int)i;
    for (size_t i=0;i<sk.bones.size();++i) {
        const auto& b = sk.bones[i];
        float pos[3]={b.localPos[0],b.localPos[1],b.localPos[2]};
        float quat[4]={b.localQuat[0],b.localQuat[1],b.localQuat[2],b.localQuat[3]};
        float ss[9]; std::memcpy(ss,b.scaleShear,sizeof ss);
        auto it = trackByName.find(b.name);
        if (it!=trackByName.end()) {
            const castlemist::granny::Track& tr = anim.tracks[it->second];
            castlemist::granny::sample(tr.pos, 0.0f, pos, 3);
            castlemist::granny::sample(tr.ori, 0.0f, quat, 4);
            castlemist::granny::sample(tr.sca, 0.0f, ss, 9);
        }
        float R[9]; quatToM3(quat,R);
        float L[9]; m3mul(R,ss,L);              // linear = R * ScaleShear
        int p = b.parent;
        if (p>=0 && p<(int)i) {
            float wl[9]; m3mul(wLin[p].data(),L,wl);
            float rp[3]; m3vec(wLin[p].data(),pos,rp);
            std::memcpy(wLin[i].data(),wl,sizeof wl);
            for (int k=0;k<3;++k) wPos[i][k]=wPos[p][k]+rp[k];
        } else {
            std::memcpy(wLin[i].data(),L,sizeof L);
            for (int k=0;k<3;++k) wPos[i][k]=pos[k];
        }
    }
    return wPos;
}

// Parse an `area` (map) packfile's prop placement -> the list of placed models
// with their world transforms. Foundation for rendering a whole map scene.
void cmd_map(const Args& a) {
    std::string tpl_path = need(a, "template");
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path);
    json tpl;
    try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }

    std::vector<uint8_t> data;
    if (has(a, "data")) data = read_file(a.at("data"));
    else { Gw2Dat dat; load_cli_dat(dat, need(a, "dat")); uint32_t i = 0; data = extract_bytes(dat, a, i); }

    castlemist::model::Extractor ex(data, tpl);
    auto props = ex.parseMapProps();
    auto terr = ex.parseTerrain();
    auto coll = ex.parseMapCollision();

    // Unique models + overall bounds.
    std::unordered_map<uint32_t,int> uniq;
    float lo[3]={1e30f,1e30f,1e30f}, hi[3]={-1e30f,-1e30f,-1e30f};
    for (const auto& p : props) {
        uniq[p.fileId]++;
        for (int k=0;k<3;++k){ lo[k]=std::min(lo[k],p.pos[k]); hi[k]=std::max(hi[k],p.pos[k]); }
    }
    json sample = json::array();
    for (size_t i=0;i<props.size() && i<10;++i) {
        const auto& p = props[i];
        sample.push_back({{"fileId",p.fileId},{"pos",{p.pos[0],p.pos[1],p.pos[2]}},
                          {"rot",{p.rot[0],p.rot[1],p.rot[2]}},{"scale",p.scale}});
    }
    json j;
    j["ok"] = true;
    j["propCount"] = props.size();
    j["uniqueModels"] = uniq.size();
    if (!props.empty()) { j["boundsMin"]={lo[0],lo[1],lo[2]}; j["boundsMax"]={hi[0],hi[1],hi[2]}; }
    j["sample"] = std::move(sample);
    if (has(a, "models")) {   // every prop model id, sorted (map fingerprinting)
        std::vector<uint32_t> ids;
        for (const auto& kv : uniq) ids.push_back(kv.first);
        std::sort(ids.begin(), ids.end());
        j["models"] = ids;
    }
    json tj;
    tj["present"] = terr.present;
    if (terr.present) {
        float hlo = 1e30f, hhi = -1e30f;
        for (float h : terr.heights) { hlo = std::min(hlo, h); hhi = std::max(hhi, h); }
        tj["dims"] = {terr.dimX, terr.dimY};
        tj["heightSamples"] = terr.heights.size();
        tj["vertsPerChunkSide"] = terr.vertsPerChunkSide;
        tj["swapDistance"] = terr.swapDistance;
        tj["heightMin"] = hlo; tj["heightMax"] = hhi;
        if (terr.hasRect) tj["rect"] = {terr.rect[0], terr.rect[1], terr.rect[2], terr.rect[3]};
    }
    j["terrain"] = std::move(tj);
    json cj = {{"present", coll.present}, {"hasWater", coll.hasWater}, {"waterZ", coll.waterZ},
               {"verts", coll.verts.size() / 3}, {"tris", coll.indices.size() / 3}};
    if (!coll.verts.empty()) {
        float clo[3] = {1e30f, 1e30f, 1e30f}, chi[3] = {-1e30f, -1e30f, -1e30f};
        for (size_t i = 0; i + 2 < coll.verts.size(); i += 3)
            for (int k = 0; k < 3; ++k) {
                clo[k] = std::min(clo[k], coll.verts[i + k]);
                chi[k] = std::max(chi[k], coll.verts[i + k]);
            }
        cj["boundsMin"] = {clo[0], clo[1], clo[2]};
        cj["boundsMax"] = {chi[0], chi[1], chi[2]};
    }
    for (const auto& kv : coll.counts) cj[kv.first] = kv.second;
    j["collision"] = std::move(cj);
    {
        // The client decode, the cell's vertex and model slot (flag >> 1) & 7 (world
        // foliage spec M2-M3); output changed 2026-10-16.
        auto zones = ex.parseMapZones();
        std::unordered_map<uint32_t,int> zu;
        json zs2 = json::array();
        for (const auto& z : zones) zu[z.fileId]++;
        for (size_t i = 0; i < zones.size() && i < 5; ++i)
            zs2.push_back({{"fileId",zones[i].fileId},{"pos",{zones[i].pos[0],zones[i].pos[1],zones[i].pos[2]}}});
        // Every walk visit by its layer's `type`; a visit whose def, layer or slot
        // does not resolve counts in layerUnresolved instead.
        using Ex = castlemist::model::Extractor;
        const Ex::MapZon2 z2 = ex.parseZon2();
        std::unordered_map<uint32_t, const Ex::Zon2Def*> defs;
        for (const auto& d : z2.defs) defs.emplace(d.token, &d);
        std::map<std::string, size_t> byType;
        size_t unresolved = 0;
        for (const auto& zone : z2.zones) {
            auto it = defs.find(zone.defToken);
            const Ex::Zon2Def* def = it == defs.end() ? nullptr : it->second;
            Ex::walkZoneFlags(zone, [&](uint32_t, int32_t, int32_t, uint8_t f) {
                const uint32_t layer = f >> 4, slot = (f >> 1) & 7u;
                if (!def || layer == 0 || layer > def->layers.size() || slot >= def->layers[layer - 1].models.size()) {
                    ++unresolved;
                    return;
                }
                ++byType[std::to_string(def->layers[layer - 1].type)];
            });
        }
        j["zones"] = {{"placements", zones.size()}, {"uniqueModels", zu.size()}, {"byType", byType},
                      {"layerUnresolved", unresolved}, {"sample", zs2}};
    }
    emit(j);
}

std::string utf8_arg(const char* flag);  // below: --flag value as UTF-8

// Export a map's sky as Unity skybox images: <out>/<name>/sky.json plus
// <mode>/baked/ (equirect + six faces) and <mode>/skybox/ (the stored cube).
void cmd_skybox(const Args& a) {
    namespace sky = castlemist::exportgltf::sky;
    std::string tpl_path = need(a, "template");
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path);
    json tpl;
    try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }

    uint32_t fileId = id_arg(a, "file-id");
    std::string out = utf8_arg("--out").empty() ? need(a, "out") : utf8_arg("--out");
    std::string name = has(a, "name") ? utf8_arg("--name") : "map_" + std::to_string(fileId);

    sky::SkyExportOptions opt;
    if (has(a, "size")) opt.faceSize = static_cast<int>(to_u64(a.at("size")));
    if (has(a, "equirect")) opt.equirectWidth = static_cast<int>(to_u64(a.at("equirect")));
    if (opt.faceSize < 1 || opt.equirectWidth < 2) fail("--size and --equirect must be positive");
    // --approx: the approximate sky (gw2-sky.md amendment 2026-10-17), labelled in sky.json.
    opt.approximate = has(a, "approx");
    opt.noHaze = has(a, "no-haze");
    if (has(a, "card-opacity")) {
        try { opt.cardOpacity = std::stof(a.at("card-opacity")); } catch (const std::exception&) { fail("--card-opacity must be a number"); }
        if (!(opt.cardOpacity >= 0)) fail("--card-opacity must be >= 0");
    }
    if (has(a, "ground") && !sky::parse_ground_fill(a.at("ground"), opt.ground.fill))
        fail("--ground must be black, white, skirt or mirror");
    if (has(a, "ground-fade")) {
        try { opt.ground.fadeDegrees = std::stof(a.at("ground-fade")); } catch (const std::exception&) { fail("--ground-fade must be a number"); }
        if (!(opt.ground.fadeDegrees >= 0 && opt.ground.fadeDegrees <= 90)) fail("--ground-fade must be 0..90 degrees");
    }

    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    uint32_t idx = 0;
    std::vector<uint8_t> data = extract_bytes(dat, a, idx);
    sky::SkyInputs in = sky::load_sky_inputs(dat, data, tpl, fileId, opt.approximate);
    if (has(a, "no-stars")) in.sky.starFile = 0;   // for a star dome beside it (star-field --out)
    sky::SkyExportReport rep = sky::write_skybox(in, out, name, opt);
    json j = sky::report_json(rep);
    emit(j);
    if (!rep.ok) std::exit(1);
}

// Dump the skeleton + embedded animation of a MODL packfile (validation aid).
void cmd_skel(const Args& a) {
    std::string tpl_path = need(a, "template");
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path);
    json tpl;
    try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }

    // The DAT stays open past extraction so --imports can follow the model's
    // external animation banks (each is another MODL, fetched by fileId).
    Gw2Dat dat;
    bool haveDat = false;
    std::vector<uint8_t> data;
    if (has(a, "data")) {
        data = read_file(a.at("data"));
    } else {
        load_cli_dat(dat, need(a, "dat"));
        haveDat = true;
        uint32_t idx = 0;
        data = extract_bytes(dat, a, idx);
    }

    castlemist::model::Model model = castlemist::model::Extractor(data, tpl).extract();

    // --imports: load ModelFileAnimationBank.imports and merge their clips in,
    // the way the client's Model_CreateAnimationBanksFromImports does. Off by
    // default because it multiplies the work -- a character can name 60+ banks.
    int mergedClips = 0;
    if (has(a, "imports") && haveDat) {
        mergedClips = castlemist::model::resolveAnimImports(model, tpl, [&](uint32_t fileId) {
            std::vector<uint8_t> b;
            uint32_t base = get_by_base_id(dat, fileId);
            if (base && base - 1 < dat.mft_data_list.size())
                b = decompress_entry(read_entry_bytes(dat.file_info.file_path,
                                                      dat.mft_data_list[base - 1]),
                                     dat.mft_data_list[base - 1].compression_flag);
            return b;
        });
    }
    const auto& sk = model.skeleton;

    json bones = json::array();
    for (const auto& b : sk.bones)
        bones.push_back({{"name", b.name}, {"parent", b.parent},
                         {"worldPos", {b.worldPos[0], b.worldPos[1], b.worldPos[2]}},
                         {"localPos", {b.localPos[0], b.localPos[1], b.localPos[2]}}});
    json clips = json::array();
    for (const auto& c : model.anim.clips) {
        // Decode the header so the listing is readable: an animation-only file
        // has no token64 (its bank entry lives in whatever model imports it),
        // and the clip's only name is the one inside the Granny blob.
        // A malformed blob reports its status and fault, never a partial decode.
        std::string name, status = "absent", error; float duration = 0; size_t trackGroups = 0;
        if (!c.rawGranny.empty()) {
            castlemist::granny::Anim ga =
                castlemist::granny::parse(c.rawGranny.data(), c.rawGranny.size(), c.ptrSize);
            status = castlemist::granny::statusName(ga.status);
            error = ga.error;
            if (ga.valid) { name = ga.name; duration = ga.duration; trackGroups = ga.tracks.size(); }
        }
        clips.push_back({{"token", c.token}, {"moveSpeed", c.moveSpeed},
                         {"bankFileId", c.bankFileId}, {"status", status}, {"error", error},
                         {"name", name}, {"duration", duration}, {"trackCount", trackGroups},
                         {"grannyBytes", c.rawGranny.size()}, {"fixups", c.fixups.size()},
                         {"grannyFileOffset", c.grannyFileOffset}});
    }

    // Which clip to inspect/validate (default 0 = usually the zeropose).
    size_t clipIdx = 0;
    if (has(a, "clip")) { long v = std::stol(a.at("clip")); if (v >= 0 && (size_t)v < model.anim.clips.size()) clipIdx = (size_t)v; }

    // Optional: dump the selected clip's raw Granny blob + fixup table for offline analysis.
    if (has(a, "anim-out") && !model.anim.clips.empty()) {
        const auto& c = model.anim.clips[clipIdx];
        write_out(a.at("anim-out"), c.rawGranny.data(), c.rawGranny.size(), a.at("anim-out"));
        write_out(a.at("anim-out") + ".fixups", c.fixups.data(), c.fixups.size() * 4, a.at("anim-out") + ".fixups");
    }

    // Decode clip[0]'s Granny animation and verify: composing its per-bone local
    // transforms down the hierarchy must reproduce the InverseWorld-derived bind
    // positions (the embedded clip is "zeropose"). This validates the decoder +
    // pose math end-to-end.
    json validate = json::object();
    if (!model.anim.clips.empty() && !model.anim.clips[clipIdx].rawGranny.empty() && sk.present) {
        const auto& raw = model.anim.clips[clipIdx].rawGranny;
        castlemist::granny::Anim anim = castlemist::granny::parse(raw.data(), raw.size(), model.anim.clips[clipIdx].ptrSize);
        validate["status"] = castlemist::granny::statusName(anim.status);
        if (anim.status == castlemist::granny::Status::Malformed) validate["error"] = anim.error;
        if (anim.status != castlemist::granny::Status::Malformed) {
            validate["clipName"] = anim.name;
            validate["duration"] = anim.duration;
            validate["trackCount"] = anim.tracks.size();
            // Count keyframed curves (knots>0) -> whether the clip has real motion.
            size_t keyframed = 0, totalKnots = 0;
            for (const auto& tr : anim.tracks)
                for (const castlemist::granny::Curve* c : {&tr.ori, &tr.pos, &tr.sca}) {
                    if (!c->knots.empty()) { ++keyframed; totalKnots += c->knots.size(); }
                }
            validate["keyframedCurves"] = keyframed;
            validate["totalKnots"] = totalKnots;
        }
        if (anim.valid) {
            auto posed = composePose(sk, anim);
            double sum2 = 0; float mx = 0; int matched = 0;
            std::unordered_map<std::string,int> tn;
            for (size_t i=0;i<anim.tracks.size();++i) tn[anim.tracks[i].name]=1;
            for (size_t i=0;i<sk.bones.size();++i) {
                if (tn.count(sk.bones[i].name)) matched++;
                float dx=posed[i][0]-sk.bones[i].worldPos[0];
                float dy=posed[i][1]-sk.bones[i].worldPos[1];
                float dz=posed[i][2]-sk.bones[i].worldPos[2];
                double e=std::sqrt((double)dx*dx+dy*dy+dz*dz);
                sum2+=e*e; if (e>mx) mx=(float)e;
            }
            validate["tracksMatchingBones"] = matched;
            validate["rmsError"] = std::sqrt(sum2/std::max<size_t>(1,sk.bones.size()));
            validate["maxError"] = mx;

            // Skin-matrix identity check (mirrors renderer update_bone_palette):
            // SkinMat = InverseWorld(row) * AnimatedWorld(row) must be ~identity at
            // the bind (zeropose) pose, i.e. skinned mesh == rest mesh.
            using namespace posemath;
            std::vector<std::array<float,9>> wLin(sk.bones.size());
            std::vector<std::array<float,3>> wPos(sk.bones.size());
            std::unordered_map<std::string,int> tbn;
            for (size_t i=0;i<anim.tracks.size();++i) tbn[anim.tracks[i].name]=(int)i;
            for (size_t i=0;i<sk.bones.size();++i) {
                const auto& b=sk.bones[i];
                float pos[3]={b.localPos[0],b.localPos[1],b.localPos[2]};
                float quat[4]={b.localQuat[0],b.localQuat[1],b.localQuat[2],b.localQuat[3]};
                float ss[9]; std::memcpy(ss,b.scaleShear,sizeof ss);
                auto it=tbn.find(b.name);
                if (it!=tbn.end()){castlemist::granny::sample(anim.tracks[it->second].pos,0,pos,3);
                    castlemist::granny::sample(anim.tracks[it->second].ori,0,quat,4);
                    castlemist::granny::sample(anim.tracks[it->second].sca,0,ss,9);}
                float R[9]; quatToM3(quat,R); float L[9]; m3mul(R,ss,L);
                int p=b.parent;
                if(p>=0&&p<(int)i){m3mul(wLin[p].data(),L,wLin[i].data());
                    float rp[3];m3vec(wLin[p].data(),pos,rp);
                    for(int k=0;k<3;++k)wPos[i][k]=wPos[p][k]+rp[k];}
                else{std::memcpy(wLin[i].data(),L,sizeof L);for(int k=0;k<3;++k)wPos[i][k]=pos[k];}
            }
            double skinErr=0; float skinMax=0;
            for (size_t b=0;b<sk.bones.size();++b){
                const float* lin=wLin[b].data(); const float* pos=wPos[b].data();
                float Wr[16]={lin[0],lin[3],lin[6],0, lin[1],lin[4],lin[7],0, lin[2],lin[5],lin[8],0, pos[0],pos[1],pos[2],1};
                const float* IB=sk.bones[b].invWorld;
                for(int r=0;r<4;++r)for(int c=0;c<4;++c){
                    float v=IB[r*4+0]*Wr[c]+IB[r*4+1]*Wr[4+c]+IB[r*4+2]*Wr[8+c]+IB[r*4+3]*Wr[12+c];
                    float id=(r==c)?1.0f:0.0f; float e=std::fabs(v-id);
                    skinErr+=e*e; if(e>skinMax)skinMax=e;
                }
            }
            validate["skinIdentityRms"]=std::sqrt(skinErr/std::max<size_t>(1,sk.bones.size()*16));
            validate["skinIdentityMax"]=skinMax;

            // Skin-MOTION test: pose the rig with the renderer's wobble at t=1.0,
            // build the same skin palette, and skin real mesh vertices. Max
            // displacement > 0 proves the mesh follows the bones (CPU side).
            {
                std::vector<std::array<float,9>> wl(sk.bones.size());
                std::vector<std::array<float,3>> wp(sk.bones.size());
                float t=1.0f;
                for (size_t i=0;i<sk.bones.size();++i){
                    const auto& b=sk.bones[i];
                    float pos[3]={b.localPos[0],b.localPos[1],b.localPos[2]};
                    float quat[4]={b.localQuat[0],b.localQuat[1],b.localQuat[2],b.localQuat[3]};
                    float ss[9]; std::memcpy(ss,b.scaleShear,sizeof ss);
                    if (b.parent>=0){ float a=0.35f*std::sin(2.2f*t+i*0.5f),s2=std::sin(a*0.5f),c2=std::cos(a*0.5f);
                        float ex[4]={s2,0,0,c2},q[4];
                        q[0]=quat[3]*ex[0]+quat[0]*ex[3]+quat[1]*ex[2]-quat[2]*ex[1];
                        q[1]=quat[3]*ex[1]-quat[0]*ex[2]+quat[1]*ex[3]+quat[2]*ex[0];
                        q[2]=quat[3]*ex[2]+quat[0]*ex[1]-quat[1]*ex[0]+quat[2]*ex[3];
                        q[3]=quat[3]*ex[3]-quat[0]*ex[0]-quat[1]*ex[1]-quat[2]*ex[2];
                        std::memcpy(quat,q,sizeof q);}
                    float R[9]; quatToM3(quat,R); float L[9]; m3mul(R,ss,L);
                    int p=b.parent;
                    if(p>=0&&p<(int)i){m3mul(wl[p].data(),L,wl[i].data());float rp[3];m3vec(wl[p].data(),pos,rp);
                        for(int k=0;k<3;++k)wp[i][k]=wp[p][k]+rp[k];}
                    else{std::memcpy(wl[i].data(),L,sizeof L);for(int k=0;k<3;++k)wp[i][k]=pos[k];}
                }
                // palette
                std::vector<std::array<float,16>> pal(sk.bones.size());
                for(size_t b=0;b<sk.bones.size();++b){
                    const float* lin=wl[b].data(); const float* pos=wp[b].data();
                    float Wr[16]={lin[0],lin[3],lin[6],0, lin[1],lin[4],lin[7],0, lin[2],lin[5],lin[8],0, pos[0],pos[1],pos[2],1};
                    const float* IB=sk.bones[b].invWorld;
                    for(int r=0;r<4;++r)for(int c=0;c<4;++c)
                        pal[b][r*4+c]=IB[r*4+0]*Wr[c]+IB[r*4+1]*Wr[4+c]+IB[r*4+2]*Wr[8+c]+IB[r*4+3]*Wr[12+c];
                }
                float maxDisp=0; int tested=0, skinnedVerts=0;
                for (const auto& mesh : model.meshes){
                    if (mesh.boneBindingSkelIndex.empty()) continue;
                    for (size_t vi=0; vi<mesh.vertices.size() && vi<2000; ++vi){
                        const auto& vtx=mesh.vertices[vi];
                        float acc[3]={0,0,0}; float wsum=0;
                        for(int c=0;c<4;++c){
                            int raw=vtx.boneIdx[c];
                            int sb=(raw>=0&&raw<(int)mesh.boneBindingSkelIndex.size())?mesh.boneBindingSkelIndex[raw]:-1;
                            float w=vtx.boneWt[c];
                            if(sb<0||sb>=(int)sk.bones.size()||w<=0) continue;
                            const float* m=pal[sb].data();
                            float x=vtx.px,y=vtx.py,z=vtx.pz;
                            // row-vector * row-major matrix
                            acc[0]+=w*(x*m[0]+y*m[4]+z*m[8]+m[12]);
                            acc[1]+=w*(x*m[1]+y*m[5]+z*m[9]+m[13]);
                            acc[2]+=w*(x*m[2]+y*m[6]+z*m[10]+m[14]);
                            wsum+=w;
                        }
                        if(wsum>1e-6f){++skinnedVerts;
                            float dx=acc[0]-vtx.px,dy=acc[1]-vtx.py,dz=acc[2]-vtx.pz;
                            float dsp=std::sqrt(dx*dx+dy*dy+dz*dz); if(dsp>maxDisp)maxDisp=dsp;}
                        ++tested;
                    }
                }
                validate["wobbleMaxDisplacement"]=maxDisp;
                validate["skinnedVertsTested"]=skinnedVerts;
                // sample vertex 0 bone data
                if(!model.meshes.empty() && !model.meshes[0].vertices.empty()){
                    const auto& v0=model.meshes[0].vertices[0];
                    validate["v0_idx"]={v0.boneIdx[0],v0.boneIdx[1],v0.boneIdx[2],v0.boneIdx[3]};
                    validate["v0_wt"]={v0.boneWt[0],v0.boneWt[1],v0.boneWt[2],v0.boneWt[3]};
                }
            }
        }
    }

    // External animation banks: the files this model pulls clips from. Reported
    // unresolved (fileId + declared sequence names) -- following them needs the
    // DAT, which `modelinfo` deliberately does not touch.
    json imports = json::array();
    for (const auto& imp : model.anim.imports) {
        json seqs = json::array();
        for (const auto& s : imp.sequences)
            seqs.push_back({{"token", s.token}, {"duration", s.duration}});
        imports.push_back({{"fileId", imp.fileId}, {"sequenceCount", imp.sequences.size()},
                           {"sequences", std::move(seqs)}});
    }

    json j;
    j["ok"] = true;
    j["skeleton"] = {{"present", sk.present}, {"fileVersion", sk.fileVersion},
                     {"skelDataType", sk.skelDataType}, {"externalRef", sk.externalRef},
                     {"boneCount", sk.bones.size()}, {"bones", std::move(bones)}};
    j["animation"] = {{"present", model.anim.present}, {"chunkVersion", model.anim.chunkVersion},
                      {"typeKey", model.anim.typeKey}, {"clipCount", model.anim.clips.size()},
                      {"clips", std::move(clips)},
                      {"modelReference", model.anim.modelReference},
                      {"importCount", model.anim.imports.size()},
                      {"mergedImportClips", mergedClips},
                      {"imports", std::move(imports)}};
    j["poseValidation"] = std::move(validate);
    emit(j);
}

// ---------------------------------------------------------------------------
//  compression / encoding (inverse tools)
// ---------------------------------------------------------------------------

// compress: raw file --in -> ANet Method0 --out. Default output is a full
// CRC32C-framed MFT entry payload (round-trips through `decompress`, real
// checksums); --bitstream emits the bare Method0 bitstream instead. Always
// self-verifies.
void cmd_compress(const Args& a) {
    std::vector<uint8_t> data = read_file(need(a, "in"));
    std::string out = need(a, "out");
    bool bare = has(a, "bitstream");

    std::vector<uint8_t> packed;
    bool verified = false;
    try {
        if (bare) {
            packed = castlemist::cmp::compress_method0(std::span<const uint8_t>(data));
            std::vector<uint8_t> back = castlemist::cmp::decompress_method0(std::span<const uint8_t>(packed), data.size());
            verified = (back == data);
        } else {
            packed = castlemist::cmp::compress_entry(std::span<const uint8_t>(data));
            std::vector<uint8_t> back = castlemist::cmp::decompress_entry(std::span<const uint8_t>(packed));
            verified = (back == data);
        }
    } catch (const std::exception& ex) {
        fail(std::string("compress failed: ") + ex.what());
    }

    write_out(out, packed.data(), packed.size(), out);

    json j;
    j["ok"] = true;
    j["out"] = out;
    j["originalSize"] = data.size();
    j["compressedSize"] = packed.size();
    j["ratio"] = data.empty() ? 0.0 : (double)packed.size() / (double)data.size();
    j["format"] = bare ? "method0-bitstream" : "method0-entry";
    j["verified"] = verified; // decompress(compress(x)) == x
    if (!verified) j["warning"] = "round-trip verification FAILED -- output is not decodable";
    emit(j);
}

// decompress: a Method0-compressed file --in (full CRC-framed entry) -> raw --out.
// The symmetric counterpart of `compress`, useful for verifying externally.
void cmd_decompress(const Args& a) {
    std::vector<uint8_t> raw = read_file(need(a, "in"));
    std::string out = need(a, "out");
    std::vector<uint8_t> data;
    try {
        data = castlemist::cmp::decompress_entry(std::span<const uint8_t>(raw));
    } catch (const std::exception& ex) {
        fail(std::string("decompress failed: ") + ex.what());
    }
    write_out(out, data.data(), data.size(), out);
    json j;
    j["ok"] = true;
    j["out"] = out;
    j["compressedSize"] = raw.size();
    j["decompressedSize"] = data.size();
    j["type"] = sniff_type(data);
    emit(j);
}

// encode-texture: a PNG/JPG/etc --in -> ATEX --out (DXT1|DXT5, default DXT5).
// Self-verifies by decoding the result back and reporting the mean abs error.
void cmd_encode_texture(const Args& a) {
    std::string in = need(a, "in");
    std::string out = need(a, "out");
    std::string fmt = has(a, "format") ? a.at("format") : "DXT5";

    int W = 0, H = 0, comp = 0;
    unsigned char* pixels = stbi_load(in.c_str(), &W, &H, &comp, 4); // force RGBA
    if (!pixels) fail(std::string("cannot read image: ") + in + " (" + stbi_failure_reason() + ")");
    std::vector<uint8_t> rgba(pixels, pixels + (size_t)W * H * 4);
    stbi_image_free(pixels);

    std::vector<uint8_t> atex;
    try {
        atex = castlemist::atex::encode(rgba.data(), W, H, fmt);
    } catch (const std::exception& ex) {
        fail(std::string("encode failed: ") + ex.what());
    }

    // Verify: parse + decode mip 0, measure reconstruction error vs the source.
    double mae = -1.0; int mipCount = 0;
    try {
        castlemist::atex::Texture tex = castlemist::atex::parse(atex.data(), atex.size());
        mipCount = (int)tex.mips.size();
        castlemist::atex::Image img = castlemist::atex::decode(tex, 0);
        if (img.width == W && img.height == H) {
            bool dxt5 = (fmt == "DXT5");
            double sum = 0; size_t cnt = 0;
            for (size_t p = 0; p < (size_t)W * H; ++p) {
                for (int c = 0; c < 3; ++c) { sum += std::abs((int)img.rgba[p * 4 + c] - (int)rgba[p * 4 + c]); ++cnt; }
                if (dxt5) { sum += std::abs((int)img.rgba[p * 4 + 3] - (int)rgba[p * 4 + 3]); ++cnt; }
            }
            mae = cnt ? sum / (double)cnt : 0.0;
        }
    } catch (const std::exception& ex) {
        fail(std::string("encode produced an ATEX that failed to decode: ") + ex.what());
    }

    write_out(out, atex.data(), atex.size(), out);

    json j;
    j["ok"] = true;
    j["out"] = out;
    j["width"] = W;
    j["height"] = H;
    j["format"] = fmt;
    j["sourceChannels"] = comp;
    j["atexSize"] = atex.size();
    j["mipCount"] = mipCount;
    j["meanAbsError"] = mae; // 0..255 per channel; lossy BCn, small is expected
    emit(j);
}

// The UTF-8 value of `--flag` from the wide command line. argv is in the ANSI
// code page, which mangles character names like "Þórr"; the API needs UTF-8.
// --unity-project (cmd_unity_*) points a command's --out / --out-dir into the project:
// what utf8_arg returns for those flags instead of the command line's.
std::map<std::string, std::string> g_utf8_arg_override;

std::string utf8_arg(const char* flag) {
    if (auto it = g_utf8_arg_override.find(flag); it != g_utf8_arg_override.end()) return it->second;
    int n = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &n);
    std::string out;
    std::wstring wflag(flag, flag + std::strlen(flag));
    for (int i = 0; wargv && i + 1 < n; ++i) {
        if (wflag != wargv[i]) continue;
        const wchar_t* w = wargv[i + 1];
        int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
        out.resize(len > 0 ? static_cast<size_t>(len - 1) : 0);
        if (len > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), len, nullptr, nullptr);
        break;
    }
    if (wargv) LocalFree(wargv);
    return out;
}

int64_t history_timestamp(std::string_view text) {
    using namespace std::chrono;
    constexpr std::string_view format = "--observed-at expects YYYY-MM-DDTHH:MM:SSZ in UTC";
    if (text.size() != 20 || text[4] != '-' || text[7] != '-' || text[10] != 'T' ||
        text[13] != ':' || text[16] != ':' || text[19] != 'Z')
        fail(std::string(format));
    const auto number = [&](size_t start, size_t length) {
        const char* begin = text.data() + start;
        const char* end = begin + length;
        unsigned value = 0;
        const auto parsed = std::from_chars(begin, end, value);
        if (parsed.ec != std::errc{} || parsed.ptr != end) fail(std::string(format));
        return value;
    };
    const year_month_day day{year(static_cast<int>(number(0, 4))), month(number(5, 2)),
                             std::chrono::day(number(8, 2))};
    const auto hour = number(11, 2);
    const auto minute = number(14, 2);
    const auto second = number(17, 2);
    if (!day.ok() || hour >= 24 || minute >= 60 || second >= 60) fail(std::string(format));
    return (sys_days(day) + hours(hour) + minutes(minute) + seconds(second)).time_since_epoch().count();
}

const char* history_event_kind(castlemist::db::FileEventKind kind) {
    using castlemist::db::FileEventKind;
    switch (kind) {
    case FileEventKind::Added: return "Added";
    case FileEventKind::Removed: return "Removed";
    case FileEventKind::Retargeted: return "Retargeted";
    case FileEventKind::PayloadChanged: return "PayloadChanged";
    case FileEventKind::Relocated: return "Relocated";
    }
    throw std::runtime_error("unknown archive history event kind");
}

void cmd_history(const std::vector<char*>& args, const Args& a) {
    namespace db = castlemist::db;
    namespace fs = std::filesystem;
    using namespace std::chrono;
    const std::string_view operation = args.empty() ? "" : args.front();
    const bool backfill = operation == "backfill";
    const bool record = operation == "record";
    const bool list = operation == "list";
    const bool events = operation == "events";
    if (!backfill && !record && !list && !events) fail("history requires record, list, events or backfill");

    std::set<std::string_view> flags;
    for (size_t i = 1; i < args.size(); i += 2) {
        const std::string_view flag = args[i];
        if (flag != "--history" && !((record || backfill) && (flag == "--index" || flag == "--cmap")) &&
            !(backfill && flag == "--observed-at") && !(events && flag == "--since"))
            fail("unexpected argument for history " + std::string(operation) + ": " + std::string(flag));
        if (i + 1 == args.size() || std::string_view(args[i + 1]).starts_with("--") || !*args[i + 1])
            fail(std::string(flag) + " needs a value");
        if (!flags.insert(flag).second) fail(std::string(flag) + " is given more than once");
    }

    const auto path_arg = [&](const char* name) {
        need(a, name);
        const auto value = utf8_arg((std::string("--") + name).c_str());
        return fs::path(std::u8string(value.begin(), value.end()));
    };
    fs::path index;
    if (record || backfill) index = path_arg("index");
    const fs::path path = record && !has(a, "history")
                             ? db::ArchiveHistory::default_path(index) : path_arg("history");
    if ((list || events) && !fs::exists(path)) fail("archive history does not exist");

    int since = -1;
    if (events && has(a, "since")) {
        const auto& value = a.at("since");
        const char* end = value.data() + value.size();
        const auto parsed = std::from_chars(value.data(), end, since);
        if (parsed.ec != std::errc{} || parsed.ptr != end || since < -1)
            fail("--since expects a revision index or -1 for all events");
    }
    int64_t observed_at = floor<seconds>(system_clock::now()).time_since_epoch().count();
    if (backfill) {
        observed_at = has(a, "observed-at")
                          ? history_timestamp(a.at("observed-at"))
                          : floor<seconds>(file_clock::to_sys(fs::last_write_time(index)))
                                .time_since_epoch().count();
        constexpr auto earliest = sys_days{year{2012} / 1 / 1}.time_since_epoch();
        if (seconds(observed_at) < earliest) fail("observation time must be on or after 2012-01-01 UTC");
        const auto latest = floor<seconds>(system_clock::now()).time_since_epoch() + days(1);
        if (seconds(observed_at) > latest) fail("observation time must be no more than one day in the future");
    }

    std::string error;
    auto history = db::ArchiveHistory::open(path, error);
    if (!history) fail(error);
    if (record || backfill) {
        bool added = false;
        if (!history->record(index, observed_at, error, &added)) fail(error);
        const auto revisions = history->revisions(error);
        if (!error.empty()) fail(error);
        if (has(a, "cmap")) {
            // The items and skins of that version. The map must say it is of the index's revision.
            if (!castlemist::cmap::load(path_arg("cmap").wstring())) fail("cannot read the content map --cmap");
            auto snapshot = castlemist::extract::content_snapshot();
            if (snapshot.revision != db::index_archive_revision(index, error))
                fail("the content map --cmap is of another game version than --index");
            if (!history->record_content(std::move(snapshot), error)) fail(error);
        }
        emit({{"ok", true}, {"added", added}, {"revisionCount", revisions.size()}});
    } else if (list) {
        const auto recorded = history->revisions(error);
        if (!error.empty()) fail(error);
        json revisions = json::array();
        for (const auto& rev : recorded) {
            revisions.push_back({{"index", rev.index}, {"revision", rev.revision},
                                 {"observedAtUtc", rev.observed_at_utc}, {"baseline", rev.baseline}});
        }
        emit({{"ok", true}, {"revisions", std::move(revisions)}});
    } else {
        const auto recorded = history->events_since(since, error);
        if (!error.empty()) fail(error);
        json changes = json::array();
        for (const auto& event : recorded) {
            changes.push_back({{"fileId", event.file_id}, {"kind", history_event_kind(event.kind)},
                               {"revision", event.revision}, {"prevBaseId", event.prev_base_id},
                               {"newBaseId", event.new_base_id}, {"suspectedReuse", event.suspected_reuse}});
        }
        emit({{"ok", true}, {"events", std::move(changes)}});
    }
}

// The name of what uses file @p f, from the content map in memory; "" without one.
std::string file_name_of(uint32_t f) {
    const auto names = castlemist::cmap::text_names();
    for (const auto& user : castlemist::cmap::users_of(f))
        if (const std::string& n = names->name(user.type, user.id); !n.empty()) return n;
    const auto minor = names->of_file(f);
    return minor.empty() ? std::string() : names->text(minor.front());
}

json whats_new_entry(const castlemist::db::NewsEntry& n) {
    namespace db = castlemist::db;
    json j{{"category", db::news_category_name(n.category)}, {"change", db::change_name(n.change)}};
    const auto files = [](const std::array<uint32_t, 3>& ids) {
        json out = json::array();
        for (uint32_t f : ids)
            if (f) out.push_back(f);
        return out;
    };
    if (n.is_content()) {
        const auto* kind = castlemist::cmap::content_kind(n.content_type);
        j["kind"] = kind ? kind->name : "";
        j["id"] = n.content_id;
        if (n.change != db::Change::Gone) {
            j["name"] = n.name;
            j["files"] = files(n.files);
        }
        if (n.change != db::Change::New) {
            j["oldName"] = n.old_name;
            j["oldFiles"] = files(n.old_files);
        }
        return j;
    }
    j["fileId"] = n.file_id;
    if (n.change != db::Change::Gone) {
        j["name"] = file_name_of(n.file_id);
        j["baseId"] = n.base_id;
        j["kind"] = n.kind;
        j["size"] = n.size ? json(n.size) : json(nullptr);
    }
    if (n.change != db::Change::New) {
        if (n.change == db::Change::Gone) j["oldName"] = n.old_name;
        j["oldBaseId"] = n.old_base_id;
        j["oldKind"] = n.old_kind;
        j["oldSize"] = n.old_size ? json(n.old_size) : json(nullptr);
    }
    return j;
}

// whats-new: what one game update brought, from the history kept beside the index.
void cmd_whats_new(const Args& a) {
    namespace db = castlemist::db;
    namespace fs = std::filesystem;
    const auto path_arg = [](const char* flag) {
        const auto value = utf8_arg(flag);
        if (value.empty() || value.starts_with("--")) fail(std::string(flag) + " needs a file name");
        return fs::path(std::u8string(value.begin(), value.end()));
    };
    const fs::path path = has(a, "history") ? path_arg("--history")
                          : db::ArchiveHistory::default_path(
                                has(a, "index") ? path_arg("--index")
                                                : castlemist::character::find_castlemist_root(exe_dir()) / "dumps" / "index" /
                                                      "gw2_index.db");
    const fs::path out = has(a, "out") ? path_arg("--out") : fs::path();
    std::string change, category;
    if (has(a, "change")) {
        change = a.at("change");
        if (change != "new" && change != "changed" && change != "gone") fail("--change is new, changed or gone");
    }
    if (has(a, "category")) {
        for (size_t c = 0; c < db::kNewsCategories; ++c) {
            const std::string name = db::news_category_name(static_cast<db::NewsCategory>(c));
            if (_stricmp(name.c_str(), a.at("category").c_str()) == 0) category = name;
        }
        if (category.empty()) fail("--category is Skins, Items, Models, Textures, Maps, Sounds, Text or Other");
    }

    std::string error;
    std::vector<db::ArchiveRevision> revisions;
    std::unique_ptr<db::ArchiveHistory> history;
    if (fs::exists(path)) {
        history = db::ArchiveHistory::open(path, error);
        if (!history) fail(error);
        revisions = history->revisions(error);
        if (!error.empty()) fail(error);
    }
    json updates = json::array();
    for (const auto& r : revisions)
        if (!r.baseline) updates.push_back({{"update", r.index}, {"seen", db::utc_day(r.observed_at_utc)}});
    json result{{"ok", true}, {"updates", updates}};
    if (const std::string why = db::nothing_to_compare(revisions); !why.empty()) {
        result["message"] = why;
        result["entries"] = json::array();
    } else {
        int update = revisions.back().index;
        if (has(a, "update")) {
            const auto& value = a.at("update");
            const char* end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, update);
            if (parsed.ec != std::errc{} || parsed.ptr != end) fail("--update is a number from the list of updates");
        }
        db::WhatsNew news;
        if (!db::load_whats_new(*history, update, news, error)) fail(error);
        // Names of files, when there is a content map of that very version.
        castlemist::cmap::load((has(a, "cmap") ? path_arg("--cmap") : exe_dir() / "content_map.bin").wstring(),
                               revisions[static_cast<size_t>(update)].revision);
        json counts = json::object();
        for (size_t c = 0; c < db::kNewsCategories; ++c)
            counts[db::news_category_name(static_cast<db::NewsCategory>(c))] = {
                {"new", news.counts[c][0]}, {"changed", news.counts[c][1]}, {"gone", news.counts[c][2]}};
        json entries = json::array();
        for (const auto& n : news.entries)
            if ((change.empty() || change == db::change_name(n.change)) &&
                (category.empty() || category == db::news_category_name(n.category)))
                entries.push_back(whats_new_entry(n));
        result["update"] = update;
        result["seen"] = db::utc_day(news.seen_utc);
        result["comparedWith"] = db::utc_day(news.before_utc);
        result["counts"] = std::move(counts);
        result["movedOnly"] = news.moved;
        result["copies"] = news.copies;
        result["itemsAndSkinsCompared"] = news.content_known;
        if (const std::string note = db::content_note(news); !note.empty()) result["message"] = note;
        result["entries"] = std::move(entries);
    }
    if (!out.empty()) {
        std::ofstream file(out, std::ios::binary);
        file << result.dump(2) << '\n';
        file.close();
        if (!file) fail("cannot write --out");
        result["entryCount"] = result["entries"].size();
        result.erase("entries");
        result["out"] = utf8_arg("--out");
    }
    emit(result);
}

void cmd_gen_template(const Args& a) {
    need(a, "exe");
    need(a, "out");
    const auto exe = utf8_arg("--exe");
    const auto out = utf8_arg("--out");
    if (exe.empty() || exe.starts_with("--")) fail("--exe needs a path to Gw2-64.exe");
    if (out.empty() || out.starts_with("--")) fail("--out needs a path to the template JSON");
    const auto r = castlemist::format::generate_struct_template_file(
        std::filesystem::path(std::u8string(exe.begin(), exe.end())),
        std::filesystem::path(std::u8string(out.begin(), out.end())));
    if (!r.ok) fail(r.error);
    emit({{"ok", true}, {"out", out}, {"chunkCount", r.chunk_count}, {"typeCount", r.type_count},
          {"peTimestamp", r.pe_timestamp}, {"exeSize", r.exe_size}, {"warnings", r.warnings}});
}

std::filesystem::path exe_dir() {
    wchar_t exe[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    return std::filesystem::path(exe).parent_path();
}

// Opens the index DB (needed to enumerate content packs and find the Composite):
// --index, else dumps/index/gw2_index.db under the castlemist root. Not fatal.
// With --dat it fails closed (R20 #8): the index stays open only if it is a complete
// build of that archive's revision -- the revision of the instance a load_cli_dat()
// already bound, else read from the file now (a later load_cli_dat re-checks it against
// the instance the command reads). Fails when the archive's identity cannot be read.
void open_index(const Args& a) {
    if (castlemist::db::is_open()) return;
    std::filesystem::path p = has(a, "index") ? std::filesystem::path(utf8_arg("--index"))
                                              : castlemist::character::find_castlemist_root(exe_dir()) / "dumps" /
                                                    "index" / "gw2_index.db";
    std::error_code ec;
    // Why the index the user named is not used goes to stderr: the command itself can only say
    // "no index DB: pass --index", which they did.
    const bool given = has(a, "index");
    if (!std::filesystem::exists(p, ec) || std::filesystem::file_size(p, ec) == 0) {
        if (given) std::fprintf(stderr, "gw2dat_cli: --index %s: no such file, or it is empty\n", utf8_arg("--index").c_str());
        return;
    }
    std::string err;
    if (!castlemist::db::open(p.wstring(), err)) {
        if (given) std::fprintf(stderr, "gw2dat_cli: --index %s: %s\n", utf8_arg("--index").c_str(), err.c_str());
        return;
    }
    if (!has(a, "dat")) return;  // offline inspection: no archive to check against
    if (castlemist::db::bound_archive().empty()) {
        std::string ierr;
        const auto id = castlemist::db::read_archive_identity(a.at("dat"), ierr);
        if (!id) {
            castlemist::db::close();
            fail(ierr);
        }
        castlemist::db::bind_archive(id->to_string());
    }
    close_unusable_index();
}

void cmd_collision_manifest(const Args& a) {
    need(a, "index");
    need(a, "template");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    open_index(a);
    if (!castlemist::db::is_open()) fail("--index must be a complete index of this archive");

    const auto utf8 = utf8_arg("--template");
    const auto path = std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
    std::ifstream input(path, std::ios::binary);
    if (!input) fail("cannot open --template");
    json tpl;
    input >> tpl;

    using castlemist::format::CollisionManifestRead;
    json manifests = json::array();
    for (uint32_t base_id : castlemist::db::packfiles_with_chunk("main", 1)) {
        uint32_t row = 0;
        if (!mft_row_of_base_id(dat, base_id, row)) fail("manifest candidate has no MFT row");
        const auto& mft = dat.mft_data_list[row];
        const auto bytes = decompress_entry(read_entry_bytes(dat.file_info.file_path, mft), mft.compression_flag);
        std::vector<castlemist::format::CollisionManifestEntry> entries;
        size_t dropped_paths = 0;
        const auto status = castlemist::format::read_collision_manifest(bytes, tpl, entries, &dropped_paths);
        if (status == CollisionManifestRead::NotManifest) continue;
        if (status == CollisionManifestRead::Unsupported) fail("--template lacks the collision manifest layout");
        if (status == CollisionManifestRead::Malformed)
            fail("malformed collision manifest at baseId " + std::to_string(base_id));

        json rows = json::array();
        for (const auto& entry : entries) {
            rows.push_back({{"modelFileId", entry.model_file_id}, {"collisionFileId", entry.collision_file_id},
                            {"path", entry.asset_path}, {"scales", entry.scales}});
        }
        const auto ids = get_by_file_id(dat, base_id);
        manifests.push_back({{"fileId", ids.empty() ? json(nullptr) : json(ids.front())}, {"fileIds", ids},
                             {"baseId", base_id}, {"mftIndex", row}, {"entryCount", rows.size()},
                             {"droppedPaths", dropped_paths}, {"entries", std::move(rows)}});
    }
    emit({{"ok", true}, {"manifests", std::move(manifests)}});
}

// The revision a content map must have for this command: the bound archive's, else
// --dat's read now; empty without --dat (offline: any cached map). Fails when --dat cannot be read.
std::string cli_revision(const Args& a) {
    if (!has(a, "dat")) return {};
    if (!castlemist::db::bound_archive().empty()) return castlemist::db::bound_archive();
    std::string ierr;
    const auto id = castlemist::db::read_archive_identity(a.at("dat"), ierr);
    if (!id) fail(ierr);   // every use of --dat would fail the same way, or blame --index or --cmap for it
    castlemist::db::bind_archive(id->to_string());
    return castlemist::db::bound_archive();
}

// The content map: the cache beside the exe (or --cmap) when it was built from --dat's
// revision (R20 #9; any cache without --dat); failing that, with --dat and an index DB,
// a fresh build from the dat's content packs, cached with its revision.
void ensure_cmap(const Args& a) {
    std::filesystem::path cmap_file = has(a, "cmap") ? std::filesystem::path(utf8_arg("--cmap"))
                                                     : exe_dir() / "content_map.bin";
    const std::string want = cli_revision(a);
    if (castlemist::cmap::built() && (want.empty() || castlemist::cmap::revision() == want)) return;
    castlemist::cmap::clear();
    if (castlemist::cmap::load(cmap_file.wstring(), want)) return;
    if (!has(a, "dat")) return;
    open_index(a);
    if (!castlemist::db::is_open()) return;
    Gw2Dat dat;
    load_cli_dat(dat, a.at("dat"));
    if (!castlemist::db::is_open()) return;  // the index is not this instance's
    std::vector<MftData> entries;
    std::vector<uint32_t> file_ids;
    for (uint32_t b : castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000)) {
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        entries.push_back(dat.mft_data_list[b - 1]);
        std::vector<uint32_t> f = get_by_file_id(dat, b);
        file_ids.push_back(f.empty() ? 0 : *std::min_element(f.begin(), f.end()));
    }
    const castlemist::cmap::TextSource texts = castlemist::cmap::text_source_of(dat);
    castlemist::cmap::build(dat.file_info.file_path, entries, file_ids, nullptr, &texts);
    castlemist::cmap::set_revision(castlemist::db::bound_archive());
    castlemist::cmap::save(cmap_file.wstring());
}

// The NPC catalogue: the JSON cache beside the exe (or --npc-cache); failing that,
// built from the dat's content packs (needs the content map), cached.
std::filesystem::path npc_cache_path(const Args& a) {
    return has(a, "npc-cache") ? std::filesystem::path(utf8_arg("--npc-cache")) : exe_dir() / "npc_catalogue.json";
}

castlemist::npc::Catalogue ensure_npc(const Args& a) {
    namespace npc = castlemist::npc;
    std::filesystem::path cache = npc_cache_path(a);
    if (std::optional<npc::Catalogue> c = npc::load(cache, cli_revision(a))) return std::move(*c);
    ensure_cmap(a);
    if (!castlemist::cmap::built())
        fail(std::string(npc::load(cache) ? "the saved NPC list is from other game data and must be made again: " : "no content map: ") +
             "pass --cmap, or --dat with an index DB");
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::vector<MftData> entries;
    std::vector<uint32_t> file_ids;
    for (uint32_t b : castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000)) {
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        entries.push_back(dat.mft_data_list[b - 1]);
        std::vector<uint32_t> f = get_by_file_id(dat, b);
        file_ids.push_back(f.empty() ? 0 : *std::min_element(f.begin(), f.end()));
    }
    const castlemist::db::ContainerTable containers = castlemist::db::load_containers();
    const npc::ContainerOf container_of = npc::catalogue_containers([&](uint32_t fid) -> std::optional<std::string> {
        const uint32_t b = get_by_base_id(dat, fid);
        return b ? containers.find(b) : std::string();
    });
    npc::Catalogue cat = npc::build_catalogue(dat.file_info.file_path, entries, file_ids, container_of, nullptr);
    npc::keep_names(cat, cache);
    if (!cat.npcs.empty()) npc::save(cat, cache);  // never cache an empty (failed) build
    return cat;
}

json npc_json(const castlemist::npc::NpcRecord& n) {
    json weapons = json::array();
    for (const auto& w : n.weapons)
        weapons.push_back({{"slot", w.slot}, {"item", w.item}, {"skin", w.skin}, {"model", w.model}});
    json looks = json::array();
    for (const auto& l : n.looks)
        looks.push_back({{"race", l.race}, {"look", castlemist::npc::decode_token(l.look_token)},
                         {"token", std::to_string(l.look_token)}});
    return {{"id", n.id}, {"codename", n.codename}, {"model", n.model}, {"sound_script", n.sound_script}, {"race", n.race},
            {"modifier", n.modifier}, {"weapons", weapons}, {"skills", n.skills}, {"looks", looks}, {"minipet", n.minipet},
            {"name", n.name}};
}

// fx census: which effect features the dat's models use, with example fileIds (the
// curated test cases are picked from this). One feature counts a model once.
std::vector<std::string> fx_features(const castlemist::model::Model& m) {
    std::set<std::string> f;
    const auto& fx = m.effects;
    auto hex = [](uint32_t v) { char b[16]; std::snprintf(b, sizeof b, "%x", v); return std::string(b); };
    auto nz2 = [](const float p[2]) { return p[0] != 0 || p[1] != 0; };
    if (!fx.clouds.empty()) f.insert("clouds");
    for (const auto& c : fx.clouds) {
        f.insert("cloud_flags_" + hex(c.flags));
        f.insert("cloud_fvf_" + hex(c.fvf));
        if (!c.obstacleIndices.empty()) f.insert("cloud_obstacles");
        if (c.drag != 0) f.insert("cloud_drag");
    }
    for (const auto& e : fx.emitters) {
        f.insert(e.hasV70Extras ? "emitter_v70" : "emitter_pre_v70");
        if (nz2(e.velocityInherit)) f.insert("velocity_inherit");
        if (nz2(e.velocityDistRange) || nz2(e.velocityDistSpeed) || nz2(e.accelerationDistRange) || nz2(e.accelerationDistSpeed))
            f.insert("dist_terms");
        if (e.affinity) f.insert("affinity");
        if (e.mesh.present) f.insert("mesh_emitter");
        if (e.mesh.present) f.insert("mesh_alignment_" + std::to_string(e.mesh.alignment));
        if (e.hasPlane) f.insert("alignment_" + std::to_string(e.alignmentType));
        f.insert("spawn_shape_" + std::to_string(e.spawnShape));
        if (e.opacityCurvePreset) f.insert("opacity_preset_" + std::to_string(e.opacityCurvePreset));
        if (e.scaleCurvePreset) f.insert("scale_preset_" + std::to_string(e.scaleCurvePreset));
        if (!e.opacityCurve.empty()) f.insert("opacity_curve");
        if (!e.scaleCurve.empty()) f.insert("scale_curve");
        for (int b = 0; b < 32; ++b) {
            if (e.emitterFlags & (1u << b)) f.insert("emitter_flag_" + hex(1u << b));
            if (e.flags & (1u << b)) f.insert("flag_" + hex(1u << b));
        }
        if (e.drag != 0) f.insert("emitter_drag");
    }
    if (!fx.streaks.empty()) f.insert("streak");
    if (!fx.obstacles.empty()) f.insert("obstacle");
    for (const auto& o : fx.obstacles) f.insert("obstacle_type_" + std::to_string(o.type) + "_response_" + std::to_string(o.response));
    if (!fx.winds.empty()) f.insert("effect_wind");
    if (!fx.lightningSystems.empty()) f.insert("lightning");
    if (!fx.lights.empty()) f.insert("effect_light");
    static const char* kTarget[] = {"cloud", "light", "streak", "lightning", "wind"};
    for (const auto& c : m.anim.clips)
        for (const auto& t : c.effectTracks)
            f.insert(std::string("track_") + (t.target < 5 ? kTarget[t.target] : "other") + "_type_" + std::to_string(t.type));
    return {f.begin(), f.end()};
}

// fx-census --emitters: counts per emitter (not per model) of what the particle sim has to handle:
// the joint an emitter sits on (its own bone, else its cloud's; the model's own skeleton or the
// external rig it names) turned or scaled in the bind pose, the spawn flags and
// shapes, size rates and flipbooks.
// What a cloud material's own shaders ask of the particle vertex (fx_emitter_census).
struct FxShaderFacts {
    bool resolved = false;
    bool frameBlend = false;   ///< the pixel shader samples one texture at two interpolated pairs, as passed in
    bool noiseInputs = false;  ///< upstream 2551388's "noise plane" test: scalep + scaleb + TexTransform3A
};
// Which interpolated pair a sample's coordinate comes straight from (input register * 4 + its
// first component: v0.xy = 0, v0.zw = 2), else -1. The particle vertex shaders pack uv0 and
// uv1 (the next flipbook frame) into one register.
int fx_direct_texcoord(const castlemist::dxbc::Program& p, const castlemist::dxbc::Operand& o) {
    if (o.type != castlemist::dxbc::kOpInput) return -1;
    const castlemist::dxbc::SigElement* e = p.inputSig(o.reg(), o.swz[0]);
    return e && e->semantic == "TEXCOORD" ? static_cast<int>(o.reg() * 4 + o.swz[0]) : -1;
}
FxShaderFacts fx_shader_facts(const std::vector<uint8_t>& amat, const json& tpl, uint64_t materialToken) {
    namespace dx = castlemist::dxbc;
    FxShaderFacts f;
    castlemist::model::AmatSet set;
    try { set = castlemist::model::Extractor(amat, tpl).extractAmat(materialToken); } catch (...) { return f; }
    const int ps = set.hasTrans ? set.transPsIndex : set.psIndex, vs = set.hasTrans ? set.transVsIndex : set.vsIndex;
    if (ps < 0 || ps >= static_cast<int>(set.shaders.size())) return f;
    f.resolved = true;
    dx::BgfxBlob blob;
    const dx::Program prog = dx::decodeBgfx(set.shaders[static_cast<size_t>(ps)].dxbc.data(),
                                            set.shaders[static_cast<size_t>(ps)].dxbc.size(), &blob);
    std::map<uint32_t, std::set<int>> taps;   // texture register -> the input pairs it is sampled at
    for (const dx::Instruction& ins : prog.code)
        if (!ins.decl && dx::isSample(ins.opcode) && ins.ops.size() >= 3) {
            const int tc = fx_direct_texcoord(prog, ins.ops[1]);
            if (tc >= 0 && ins.ops[2].type == dx::kOpResource) taps[ins.ops[2].reg()].insert(tc);
        }
    for (const auto& [reg, sets] : taps) f.frameBlend = f.frameBlend || sets.size() >= 2;
    bool scalep = false, scaleb = false, tt3 = false;
    for (const dx::BgfxUniform& u : blob.uniforms) { scalep = scalep || u.name == "scalep"; scaleb = scaleb || u.name == "scaleb"; }
    if (vs >= 0 && vs < static_cast<int>(set.shaders.size())) {
        const dx::BgfxBlob vb = dx::parseBgfx(set.shaders[static_cast<size_t>(vs)].dxbc);
        for (const dx::BgfxUniform& u : vb.uniforms) {
            scalep = scalep || u.name == "scalep"; scaleb = scaleb || u.name == "scaleb";
            tt3 = tt3 || u.name == "TexTransform3A";
        }
    }
    f.noiseInputs = scalep && scaleb && tt3;
    return f;
}

void fx_emitter_census(Gw2Dat& dat, const std::vector<uint8_t>& data, const json& tpl, const castlemist::model::Model& fxOnly,
                       std::map<std::string, size_t>& n) {
    namespace gr = castlemist::granny;
    castlemist::model::Model full;
    try { full = castlemist::model::Extractor(data, tpl).extract(); } catch (...) {}
    // A model without bones of its own names another model's rig (as build_model_preview resolves it).
    castlemist::model::Model rig;
    if (full.skeleton.bones.empty() && full.skeleton.externalRef) {
        try { rig = castlemist::model::Extractor(bytes_by_fileid(dat, full.skeleton.externalRef), tpl).extract(); } catch (...) {}
        if (!rig.skeleton.bones.empty()) ++n["models_on_an_external_rig"];
    }
    const auto& sk = rig.skeleton.bones.empty() ? full.skeleton.bones : rig.skeleton.bones;
    std::vector<gr::PoseBone> bones(sk.size());
    std::map<uint64_t, size_t> byToken;
    for (size_t i = 0; i < sk.size(); ++i) {
        bones[i].parent = sk[i].parent;
        bones[i].localPos = sk[i].localPos;
        bones[i].localQuat = sk[i].localQuat;
        bones[i].localScale = sk[i].scaleShear;
        byToken[castlemist::model::tokenizeBoneName(sk[i].name)] = i;
    }
    std::vector<gr::PoseXform> bind;
    gr::composePose(bones, nullptr, 0, bind);
    const auto& fx = fxOnly.effects;
    auto nz2 = [](const float p[2]) { return p[0] != 0 || p[1] != 0; };
    static std::map<std::pair<uint32_t, uint64_t>, FxShaderFacts> shaderCache;   // (AMAT file, material token)
    for (const auto& c : fx.clouds) {
        FxShaderFacts facts;
        if (c.materialIndex < full.materials.size() && full.materials[c.materialIndex].materialFile) {
            const auto& mat = full.materials[c.materialIndex];
            const auto key = std::make_pair(mat.materialFile, mat.token);
            auto it = shaderCache.find(key);
            if (it == shaderCache.end()) {
                FxShaderFacts f;
                try { f = fx_shader_facts(bytes_by_fileid(dat, mat.materialFile), tpl, mat.token); } catch (...) {}
                it = shaderCache.emplace(key, f).first;
            }
            facts = it->second;
        }
        for (uint32_t ei : c.emitterIndices) {
            if (ei >= fx.emitters.size()) continue;
            const auto& e = fx.emitters[ei];
            ++n["emitters"];
            if (facts.resolved) ++n["shader_resolved"];
            if (facts.frameBlend) ++n["shader_frame_blend"];
            if (facts.noiseInputs) ++n["shader_noise_inputs"];
            if (e.hasPlane && e.flipbook.present && e.flipbook.count > 1) {
                if (facts.resolved) ++n["flipbook_shader_resolved"];
                if (facts.frameBlend) ++n["flipbook_shader_frame_blend"];
            }
            const bool cloudSpace = (e.flags & 0x4) != 0;
            if (cloudSpace) ++n["flag_4_cloud_space"];
            const uint64_t tok = e.bone ? e.bone : c.bone;
            if (!tok) ++n["joint_none"];
            else if (!byToken.count(tok)) ++n["joint_unresolved"];
            else {
                const float* m = bind[byToken[tok]].lin;
                float len[3], maxLen = 0, minLen = 1e30f;
                for (int k = 0; k < 3; ++k) {   // column k = the joint's axis k in model space
                    len[k] = std::sqrt(m[k] * m[k] + m[3 + k] * m[3 + k] + m[6 + k] * m[6 + k]);
                    maxLen = std::max(maxLen, len[k]); minLen = std::min(minLen, len[k]);
                }
                const bool scaled = std::fabs(maxLen - 1) > 0.02f || std::fabs(minLen - 1) > 0.02f;
                const bool uneven = maxLen > minLen * 1.02f;
                bool turned = false;
                for (int k = 0; k < 3; ++k) turned = turned || (len[k] > 1e-6f && m[4 * k] / len[k] < 0.999f);
                ++n["joint_resolved"];
                if (turned) ++n["joint_turned"];
                if (scaled) ++n["joint_scaled"];
                if (uneven) ++n["joint_scaled_unevenly"];
                if (turned || scaled) ++n[cloudSpace ? "joint_turned_or_scaled_flag_4" : "joint_turned_or_scaled_no_flag_4"];
            }
            ++n["spawn_shape_" + std::to_string(e.spawnShape)];
            if (e.emitterFlags & 0x100) {
                ++n["emitter_flag_100"];
                if (e.spawnShape == 4 || e.spawnShape == 5) ++n["emitter_flag_100_shape_4_5"];
                if (cloudSpace) ++n["emitter_flag_100_flag_4"];
            }
            if (e.spawnShape == 4 || e.spawnShape == 5) ++n[cloudSpace ? "shape_4_5_flag_4" : "shape_4_5_no_flag_4"];
            if (e.hasTransform) {
                ++n["has_transform"];
                if (cloudSpace) ++n["has_transform_flag_4"];
                if (cloudSpace && (e.transform[3] != 0 || e.transform[7] != 0 || e.transform[11] != 0)) ++n["has_transform_offset_flag_4"];
            }
            if (!e.hasPlane) continue;
            ++n["plane_emitters"];
            const bool rx = nz2(e.scaleChange[0]), ry = nz2(e.scaleChange[1]);
            if (rx || ry) ++n["size_rate"];
            if (ry) ++n["size_rate_y"];
            if (e.flags & 0x10) ++n["flag_10_square"];
            if (ry && (e.flags & 0x10)) ++n["size_rate_y_but_flag_10_square"];
            if (ry && !(e.flags & 0x10)) ++n["size_rate_y_two_extents"];
            const auto& fb = e.flipbook;
            if (fb.present && fb.count > 1 && fb.columns && fb.rows) {
                ++n["flipbook"];
                ++n[fb.fps > 0 ? "flipbook_fps" : "flipbook_over_life"];
            }
        }
    }
}

// fx-census --dat D [--template T --offset N --count N --examples N --emitters]: every MODL entry (from the
// index DB), effects + clips only. Prints {models, effectModels, counts, examples};
// --emitters adds emitterCounts (fx_emitter_census; it parses each effect model whole, so it is slower).
void cmd_fx_census(const Args& a) {
    std::filesystem::path tpl_path = has(a, "template") ? std::filesystem::path(utf8_arg("--template"))
        : castlemist::character::find_castlemist_root(exe_dir()) / "dumps" / "packfile" / "gw2_packfile.json";
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path.string());
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "MODL", 0, false, false, 1000000);
    std::sort(bases.begin(), bases.end());
    const size_t offset = has(a, "offset") ? to_u64(a.at("offset")) : 0;
    const size_t count = has(a, "count") ? to_u64(a.at("count")) : bases.size();
    const size_t maxEx = has(a, "examples") ? to_u64(a.at("examples")) : 8;
    std::map<std::string, size_t> counts;
    std::map<std::string, std::vector<uint32_t>> examples;
    std::map<std::string, size_t> emitterCounts;
    const bool perEmitter = has(a, "emitters");
    size_t models = 0, effectModels = 0, failed = 0;
    for (size_t i = offset; i < bases.size() && i < offset + count; ++i) {
        const uint32_t b = bases[i];
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        const MftData& e = dat.mft_data_list[b - 1];
        std::vector<uint8_t> data;
        try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); }
        catch (...) { ++failed; continue; }
        if (data.size() < 16 || data[0] != 'P' || data[1] != 'F' || tag_at(data, 8) != "MODL") continue;
        castlemist::model::Model model;
        try { model = castlemist::model::Extractor(data, tpl).extractEffects(); } catch (...) { ++failed; continue; }
        ++models;
        std::vector<std::string> feats = fx_features(model);
        if (feats.empty()) continue;
        ++effectModels;
        if (perEmitter && !model.effects.emitters.empty()) fx_emitter_census(dat, data, tpl, model, emitterCounts);
        std::vector<uint32_t> fids = get_by_file_id(dat, b);
        const uint32_t fid = fids.empty() ? 0 : *std::min_element(fids.begin(), fids.end());
        for (const auto& ft : feats) {
            ++counts[ft];
            auto& ex = examples[ft];
            if (ex.size() < maxEx) ex.push_back(fid);
        }
    }
    json out = {{"ok", true}, {"models", models}, {"effectModels", effectModels}, {"failed", failed},
                {"counts", counts}, {"examples", examples}};
    if (perEmitter) out["emitterCounts"] = emitterCounts;
    emit(out);
}

// The share of @p points that lie on the triangles of @p tris (3 corners each), closer than @p reach.
double share_on_surface(const std::vector<std::array<float, 3>>& points, const std::vector<std::array<float, 3>>& tris, float reach) {
    if (points.empty()) return 0;
    using V = std::array<float, 3>;
    const auto sub = [](const V& a, const V& b) { return V{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    const auto dot = [](const V& a, const V& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const auto dist2 = [&](const V& p, const V& a, const V& b, const V& c) {   // Ericson, closest point on a triangle
        const V ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
        const auto from = [&](float v, float w) {
            const V q{ap[0] - v * ab[0] - w * ac[0], ap[1] - v * ab[1] - w * ac[1], ap[2] - v * ab[2] - w * ac[2]};
            return dot(q, q);
        };
        const float d1 = dot(ab, ap), d2 = dot(ac, ap);
        if (d1 <= 0 && d2 <= 0) return from(0, 0);
        const V bp = sub(p, b);
        const float d3 = dot(ab, bp), d4 = dot(ac, bp);
        if (d3 >= 0 && d4 <= d3) return from(1, 0);
        const float vc = d1 * d4 - d3 * d2;
        if (vc <= 0 && d1 >= 0 && d3 <= 0) return from(d1 / (d1 - d3), 0);
        const V cp = sub(p, c);
        const float d5 = dot(ab, cp), d6 = dot(ac, cp);
        if (d6 >= 0 && d5 <= d6) return from(0, 1);
        const float vb = d5 * d2 - d1 * d6;
        if (vb <= 0 && d2 >= 0 && d6 <= 0) return from(0, d2 / (d2 - d6));
        const float va = d3 * d6 - d5 * d4;
        if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
            const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
            return from(1 - w, w);
        }
        const float den = 1.0f / (va + vb + vc);
        return from(vb * den, vc * den);
    };
    size_t on = 0;
    for (const V& p : points)
        for (size_t t = 0; t + 2 < tris.size(); t += 3) {
            bool away = false;
            for (int k = 0; k < 3 && !away; ++k) {
                const auto [lo, hi] = std::minmax({tris[t][k], tris[t + 1][k], tris[t + 2][k]});
                away = p[k] < lo - reach || p[k] > hi + reach;
            }
            if (away || dist2(p, tris[t], tris[t + 1], tris[t + 2]) > reach * reach) continue;
            ++on;
            break;
        }
    return static_cast<double>(on) / static_cast<double>(points.size());
}

// cloth-census --parts 1: what the model's fixed meshes have where each cloth piece hangs. Per piece: the
// vertices of the drawn meshes with its material, and the share of its free (not pinned) vertices that lie
// on those meshes, on any drawn mesh, and on another cloth piece ("on": closer than a tenth of its mean edge).
json cloth_parts_json(const castlemist::model::Model& m) {
    using V = std::array<float, 3>;
    std::vector<uint32_t> flags;
    for (const auto& mesh : m.meshes) flags.push_back(mesh.flags);
    std::vector<bool> shown = castlemist::extract::lod_view_default_shown(flags);
    // At rest: what the "zeropose" clip hides is not there.
    castlemist::extract::PartVisibility rest;
    std::vector<castlemist::extract::ClipVisTracks> clips;
    std::set<uint64_t> keyed;
    for (const auto& clip : m.anim.clips) {
        clips.emplace_back();
        for (const auto& t : clip.visTracks) clips.back().emplace_back(t.bone, t.keys), keyed.insert(t.bone);
    }
    for (const auto& mesh : m.meshes) rest.add(0, mesh.visBone, castlemist::extract::mesh_flags_lod_proxy(mesh.flags));
    for (const auto& cp : m.clothPieces) rest.add(0, cp.visBone, false);
    rest.set_clips(std::move(clips), castlemist::extract::rest_visibility_clip(m.anim.clips.size(), [&](size_t i) {
        return m.anim.clips[i].token == castlemist::model::tokenizeBoneName("zeropose") ? std::string("zeropose") : std::string();
    }));
    rest.update(-1, 0.0f);
    for (size_t i = 0; i < shown.size(); ++i) shown[i] = shown[i] && rest.shown(i);
    std::vector<V> all;
    std::map<uint32_t, std::vector<V>> ofMat;
    std::map<uint32_t, uint32_t> vertsOfMat;
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        const auto& mesh = m.meshes[i];
        if (!shown[i]) continue;
        vertsOfMat[mesh.materialIndex] += static_cast<uint32_t>(mesh.vertices.size());
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            if (std::max({mesh.indices[t], mesh.indices[t + 1], mesh.indices[t + 2]}) >= mesh.vertices.size()) continue;
            for (size_t k = 0; k < 3; ++k) {
                const auto& v = mesh.vertices[mesh.indices[t + k]];
                all.push_back({v.px, v.py, v.pz});
                ofMat[mesh.materialIndex].push_back(all.back());
            }
        }
    }
    json out = json::array();
    for (size_t c = 0; c < m.clothPieces.size(); ++c) {
        const auto& cp = m.clothPieces[c];
        double edge = 0;
        size_t edges = 0;
        for (const auto& e : cp.edges) {
            if (e.relationship == 2 || e.a >= cp.verts.size() || e.b >= cp.verts.size()) continue;
            const auto &a = cp.verts[e.a], &b = cp.verts[e.b];
            edge += std::sqrt((a.px - b.px) * (a.px - b.px) + (a.py - b.py) * (a.py - b.py) + (a.pz - b.pz) * (a.pz - b.pz));
            ++edges;
        }
        const float reach = edges ? static_cast<float>(edge / static_cast<double>(edges)) * 0.1f : 0.0f;
        std::vector<V> free;
        const size_t n = cp.verts.size(), first = std::min<size_t>(cp.lockCount, n), step = std::max<size_t>((n - first) / 150, 1);
        for (size_t i = first; i < n; i += step) free.push_back({cp.verts[i].px, cp.verts[i].py, cp.verts[i].pz});
        std::vector<V> others;
        for (size_t o = 0; o < m.clothPieces.size(); ++o)
            if (o != c && rest.shown(m.meshes.size() + o))
                for (uint32_t i : m.clothPieces[o].indices)
                    if (i < m.clothPieces[o].verts.size())
                        others.push_back({m.clothPieces[o].verts[i].px, m.clothPieces[o].verts[i].py, m.clothPieces[o].verts[i].pz});
        out.push_back({{"material", cp.materialIndex}, {"verts", n}, {"tris", cp.indices.size() / 3}, {"lockCount", cp.lockCount},
                       {"edges", cp.edges.size()}, {"free", free.size()}, {"reach", reach}, {"visBone", cp.visBone ? castlemist::model::labelName64(cp.visBone) : ""},
                       {"visKeyed", keyed.count(cp.visBone) != 0}, {"shownAtRest", rest.shown(m.meshes.size() + c)},
                       {"fvf", cp.fvf}, {"hasColor", cp.hasColor}, {"barycentric", cp.barycentricCount}, {"baryCoords", cp.barycentricCoordCount}, {"lod1Verts", cp.lod1VertexCount}, {"staticVerts", vertsOfMat.count(cp.materialIndex) ? vertsOfMat[cp.materialIndex] : 0},
                       {"onOwnMaterial", share_on_surface(free, ofMat[cp.materialIndex], reach)}, {"halfEdgeOwnMaterial", share_on_surface(free, ofMat[cp.materialIndex], reach * 5)},
                       {"twoEdgesOwnMaterial", share_on_surface(free, ofMat[cp.materialIndex], reach * 20)},
                       {"onAnyMesh", share_on_surface(free, all, reach)}, {"onOtherCloth", share_on_surface(free, others, reach)}});
    }
    return out;
}

// cloth-census --dat D --index I [--template T --offset N --count N --examples N --rows 1 --parts 1]: every cloth piece
// (ModelFileData.clothData) of every MODL entry, read by Extractor::extractCloth. Counts, per MODL version, the
// pieces whose `groups` give one weight list per vertex, how many bones a vertex names, weight sums, and whether
// the bone tokens are in the model's skeleton (its own, or the one it points at). docs/research/gw2-cloth-weights.md.
void cmd_cloth_census(const Args& a) {
    std::filesystem::path tpl_path = has(a, "template") ? std::filesystem::path(utf8_arg("--template"))
        : castlemist::character::find_castlemist_root(exe_dir()) / "dumps" / "packfile" / "gw2_packfile.json";
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path.string());
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::vector<uint32_t> bases;
    if (has(a, "bases-file")) {   // a second pass over the models a first pass found
        std::ifstream in(std::filesystem::path(utf8_arg("--bases-file")));
        if (!in) fail("cannot open --bases-file");
        for (uint32_t b; in >> b;) bases.push_back(b);
    } else {
        bases = castlemist::db::query_base_ids("", "MODL", 0, false, false, 1000000);
    }
    std::sort(bases.begin(), bases.end());
    const size_t offset = has(a, "offset") ? to_u64(a.at("offset")) : 0;
    const size_t count = has(a, "count") ? to_u64(a.at("count")) : bases.size();
    const size_t end = offset >= bases.size() ? offset : offset + std::min(count, bases.size() - offset);
    const size_t maxEx = has(a, "examples") ? to_u64(a.at("examples")) : 6;
    const bool wantRows = has(a, "rows") && a.at("rows") != "0", wantParts = has(a, "parts") && a.at("parts") != "0";
    namespace cmm = castlemist::model;
    auto read_base = [&](uint32_t b, std::vector<uint8_t>& data) {
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) return false;
        const MftData& e = dat.mft_data_list[b - 1];
        try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); }
        catch (...) { return false; }
        return data.size() >= 16 && data[0] == 'P' && data[1] == 'F' && tag_at(data, 8) == "MODL";
    };
    // An external rig's bone tokens, by fileId (many pieces share one race skeleton).
    std::map<uint32_t, std::unordered_set<uint64_t>> rigs;
    auto rig_tokens = [&](uint32_t fid) -> const std::unordered_set<uint64_t>& {
        auto it = rigs.find(fid);
        if (it != rigs.end()) return it->second;
        std::unordered_set<uint64_t>& out = rigs[fid];
        std::vector<uint8_t> data;
        if (read_base(get_by_base_id(dat, fid), data)) {
            try {
                for (const auto& bn : cmm::Extractor(data, tpl).extractCloth().skeleton.bones)
                    out.insert(cmm::tokenizeBoneName(bn.name));
            } catch (...) {}
        }
        return out;
    };
    struct Ver {
        size_t models = 0, pieces = 0, verts = 0, groupsMatch = 0, groupsNone = 0, groupsOther = 0, groupsFewer = 0, weighted = 0;
        size_t resolvedOwn = 0, resolvedExt = 0, partly = 0, noSkeleton = 0, noneFound = 0;
        size_t offSumVerts = 0, unweightedVerts = 0, weightedVerts = 0, withGroupBindings = 0, over4 = 0;
        std::array<size_t, 9> maxInf{};
    };
    std::map<int, Ver> vers;
    // Pieces with fewer groups than vertices: the two ways to pair them, [0] first vertices, [1] last.
    struct Fewer {
        size_t pieces = 0, verts = 0, vertsWithout = 0, groupsAreTheLocked = 0, fewerThanLocked = 0;
        double edgeSum[2] = {0, 0};
        size_t edgeN[2] = {0, 0}, dupSame[2] = {0, 0}, dupAll[2] = {0, 0};
    } fewer;
    std::map<std::string, size_t> boneUse;         // pieces naming each bone (label)
    std::map<std::string, std::vector<uint32_t>> examples;
    json rows = json::array();
    size_t models = 0, failed = 0, clothModels = 0, capeBoneModels = 0;
    auto example = [&](const char* k, uint32_t fid) {
        auto& ex = examples[k];
        if (ex.size() < maxEx && (ex.empty() || ex.back() != fid)) ex.push_back(fid);
    };
    for (size_t i = offset; i < end; ++i) {
        const uint32_t b = bases[i];
        std::vector<uint8_t> data;
        if (!read_base(b, data)) continue;
        cmm::Model m;
        try { m = cmm::Extractor(data, tpl).extractCloth(); } catch (...) { ++failed; continue; }
        const uint16_t ver = m.modlVersion;
        ++models;
        if (m.clothPieces.empty()) continue;
        ++clothModels;
        std::vector<uint32_t> fids = get_by_file_id(dat, b);
        const uint32_t fid = fids.empty() ? 0 : *std::min_element(fids.begin(), fids.end());
        if (wantParts) {
            try {
                const cmm::Model whole = cmm::Extractor(data, tpl).extract();
                size_t meshVerts = 0;
                for (const auto& mesh : whole.meshes) meshVerts += mesh.vertices.size();
                rows.push_back({{"fileId", fid}, {"baseId", b}, {"version", ver}, {"meshes", whole.meshes.size()},
                                {"meshVerts", meshVerts}, {"parts", cloth_parts_json(whole)}});
            } catch (const std::exception&) { ++failed; }
            continue;
        }
        Ver& v = vers[ver];
        ++v.models;
        const bool ownRig = !m.skeleton.bones.empty();
        const std::unordered_set<uint64_t>* ext = nullptr;
        if (!ownRig && m.skeleton.externalRef) ext = &rig_tokens(m.skeleton.externalRef);
        bool cape = false, stowBack = false, holsterBack = false;
        for (const auto& bn : m.skeleton.bones) {
            cape = cape || bn.name == "bone:COGCape";
            stowBack = stowBack || bn.name == "actionpoint:CStowBack";
            holsterBack = holsterBack || bn.name == "actionpoint:CHolsterBack";
        }
        capeBoneModels += cape;
        json pr = json::array();
        for (const auto& cp : m.clothPieces) {
            ++v.pieces;
            v.verts += cp.verts.size();
            if (cp.groupBindingCount) ++v.withGroupBindings;
            if (!cp.groupCount) { ++v.groupsNone; example("noGroups", fid); }
            else if (cp.groupCount < cp.verts.size()) { ++v.groupsFewer; example("fewerGroupsThanVertices", fid); }
            else if (cp.groupCount > cp.verts.size()) { ++v.groupsOther; example("moreGroupsThanVertices", fid); }
            else ++v.groupsMatch;
            const char* state = "noWeights";
            if (cp.hasWeights) {
                ++v.weighted;
                v.weightedVerts += cp.verts.size();
                v.offSumVerts += cp.offSumVerts;
                v.unweightedVerts += cp.unweightedVerts;
                ++v.maxInf[std::min<uint32_t>(cp.maxInfluences, 8)];
                if (cp.maxInfluences > 4) { ++v.over4; example("moreThanFourBones", fid); }
                if (cp.offSumVerts) example("weightSumNot255", fid);
                if (cp.unweightedVerts) example("vertexWithNoBone", fid);
                size_t found = 0;
                for (size_t k = 0; k < cp.boneBindings.size(); ++k) {
                    ++boneUse[cmm::labelName64(cp.boneBindings[k])];
                    if (ownRig) found += k < cp.boneBindingSkelIndex.size() && cp.boneBindingSkelIndex[k] >= 0;
                    else if (ext) found += ext->count(cp.boneBindings[k]);
                }
                if (!ownRig && (!ext || ext->empty())) { ++v.noSkeleton; state = "noSkeleton"; example("noSkeleton", fid); }
                else if (found == cp.boneBindings.size()) { ++(ownRig ? v.resolvedOwn : v.resolvedExt); state = ownRig ? "own" : "external"; }
                else if (found) { ++v.partly; state = "partly"; example("someBonesMissing", fid); }
                else { ++v.noneFound; state = "noneFound"; example("noBoneFound", fid); }
            }
            {
                json row = {{"verts", cp.verts.size()}, {"groups", cp.groupCount}, {"bones", cp.boneBindings.size()},
                            {"maxInfluences", cp.maxInfluences}, {"lockCount", cp.lockCount}, {"state", state},
                            {"material", cp.materialIndex}};
                size_t capeBones = 0;
                for (uint64_t tok : cp.boneBindings) capeBones += cmm::labelName64(tok).rfind("cape", 0) == 0;
                if (capeBones) row["capeBones"] = capeBones;
                if (wantRows) {
                    json names = json::array();
                    for (uint64_t tok : cp.boneBindings) names.push_back(cmm::labelName64(tok));
                    row["boneNames"] = std::move(names);
                }
                if (cp.weightedVerts && cp.weightedVerts < cp.verts.size()) {
                    // Which vertices do the groups belong to: the first `groups`, or the last? Two tests.
                    // Vertices at one position must carry the same bones, and bones change little
                    // along a constraint.
                    const uint32_t G = cp.weightedVerts, N = (uint32_t)cp.verts.size();
                    auto wdiff = [&](uint32_t ga, uint32_t gb) {   // L1 distance of two groups' weights
                        const auto& A = cp.verts[ga]; const auto& B = cp.verts[gb];
                        double d = 0;
                        for (int x = 0; x < 4; ++x) {
                            double other = 0;
                            for (int y = 0; y < 4; ++y) if (B.boneIdx[y] == A.boneIdx[x] && B.boneWt[y] > 0) other = B.boneWt[y];
                            if (A.boneWt[x] > 0) d += std::fabs(A.boneWt[x] - other);
                        }
                        for (int y = 0; y < 4; ++y) {
                            bool inA = false;
                            for (int x = 0; x < 4; ++x) inA = inA || (A.boneIdx[x] == B.boneIdx[y] && A.boneWt[x] > 0);
                            if (!inA && B.boneWt[y] > 0) d += B.boneWt[y];
                        }
                        return d;
                    };
                    for (int mode = 0; mode < 2; ++mode) {   // 0: group g = vertex g; 1: group g = vertex g + N - G
                        const uint32_t shift = mode ? N - G : 0;
                        auto group_of = [&](uint32_t vtx, uint32_t& g) { if (vtx < shift || vtx - shift >= G) return false; g = vtx - shift; return true; };
                        double es = 0; size_t en = 0, dupSame = 0, dupAll = 0;
                        for (const auto& ed : cp.edges) {
                            uint32_t ga, gb;
                            if (ed.relationship == 2 || !group_of(ed.a, ga) || !group_of(ed.b, gb)) continue;
                            es += wdiff(ga, gb); ++en;
                        }
                        std::map<std::array<float, 3>, uint32_t> at;
                        for (uint32_t k = 0; k < N; ++k) {
                            uint32_t g, g0;
                            if (!group_of(k, g)) continue;
                            auto [it, fresh] = at.emplace(std::array<float, 3>{cp.verts[k].px, cp.verts[k].py, cp.verts[k].pz}, k);
                            if (fresh || !group_of(it->second, g0)) continue;
                            ++dupAll;
                            dupSame += wdiff(g, g0) < 0.02;
                        }
                        const char* tag = mode ? "Last" : "First";
                        row[std::string("edgeWeightDiff") + tag] = en ? es / (double)en : -1.0;
                        row[std::string("samePlaceSameBones") + tag] = std::to_string(dupSame) + "/" + std::to_string(dupAll);
                        fewer.edgeSum[mode] += es; fewer.edgeN[mode] += en;
                        fewer.dupSame[mode] += dupSame; fewer.dupAll[mode] += dupAll;
                    }
                    ++fewer.pieces;
                    fewer.vertsWithout += N - G;
                    fewer.verts += N;
                    if (G == cp.lockCount) ++fewer.groupsAreTheLocked;
                    if (G < cp.lockCount) ++fewer.fewerThanLocked;
                }
                if (wantRows) pr.push_back(std::move(row));
            }
        }
        if (wantRows)
            rows.push_back({{"fileId", fid}, {"baseId", b}, {"version", ver}, {"cogCape", cape}, {"cStowBack", stowBack},
                            {"cHolsterBack", holsterBack}, {"ownBones", m.skeleton.bones.size()},
                            {"externalRig", m.skeleton.externalRef}, {"pieces", std::move(pr)}});
    }
    json jv = json::object();
    Ver all;
    for (const auto& [ver, v] : vers) {
        jv[std::to_string(ver)] = {
            {"models", v.models}, {"pieces", v.pieces}, {"verts", v.verts}, {"groupsPerVertex", v.groupsMatch},
            {"noGroups", v.groupsNone}, {"fewerGroupsThanVertices", v.groupsFewer},
            {"moreGroupsThanVertices", v.groupsOther}, {"withWeights", v.weighted},
            {"bonesAllInOwnSkeleton", v.resolvedOwn}, {"bonesAllInExternalSkeleton", v.resolvedExt},
            {"someBonesMissing", v.partly}, {"noBoneFound", v.noneFound}, {"noSkeleton", v.noSkeleton},
            {"weightedVerts", v.weightedVerts}, {"vertsSumNot255", v.offSumVerts}, {"vertsNoBone", v.unweightedVerts},
            {"piecesMoreThanFourBones", v.over4}, {"piecesWithGroupBindings", v.withGroupBindings},
            {"maxBonesPerVertexHistogram", v.maxInf}};
        all.models += v.models; all.pieces += v.pieces; all.weighted += v.weighted;
        all.resolvedOwn += v.resolvedOwn; all.resolvedExt += v.resolvedExt; all.partly += v.partly;
        all.noneFound += v.noneFound; all.noSkeleton += v.noSkeleton;
    }
    std::vector<std::pair<size_t, std::string>> top;
    for (const auto& [n, c] : boneUse) top.emplace_back(c, n);
    std::sort(top.rbegin(), top.rend());
    json jb = json::array();
    for (size_t k = 0; k < top.size() && k < 60; ++k) jb.push_back({top[k].second, top[k].first});
    json j = {{"ok", true}, {"models", models}, {"failed", failed}, {"clothModels", clothModels},
              {"clothPieces", all.pieces}, {"piecesWithWeights", all.weighted},
              {"piecesAllBonesFound", all.resolvedOwn + all.resolvedExt}, {"piecesSomeBonesMissing", all.partly},
              {"piecesNoBoneFound", all.noneFound}, {"piecesNoSkeleton", all.noSkeleton},
              {"modelsWithCOGCapeBone", capeBoneModels}, {"distinctBones", boneUse.size()},
              {"byVersion", jv}, {"topBones", jb}, {"examples", examples}};
    auto side = [&](int m) {
        return json{{"meanWeightChangeAlongConstraints", fewer.edgeN[m] ? fewer.edgeSum[m] / (double)fewer.edgeN[m] : -1.0},
                    {"constraints", fewer.edgeN[m]}, {"samePlacePairs", fewer.dupAll[m]}, {"samePlacePairsSameBones", fewer.dupSame[m]}};
    };
    j["fewerGroupsThanVertices"] = {{"pieces", fewer.pieces}, {"verts", fewer.verts}, {"vertsWithoutGroup", fewer.vertsWithout},
                                    {"groupCountIsLockCount", fewer.groupsAreTheLocked}, {"groupCountBelowLockCount", fewer.fewerThanLocked},
                                    {"groupIsSameNumberedVertex", side(0)}, {"groupsAreTheLastVertices", side(1)}};
    if (wantRows || wantParts) j["rows"] = std::move(rows);
    emit(j);
}

// humanoid-census --dat D --index I [--template T --offset N --count N --step N --examples N]: every MODL entry's
// skeleton through exportgltf::humanoid_map, grouped by rig (the bone names in order). A model with no bones of
// its own counts under the rig file it names. --file-id F: one model's verdict and map instead.
json humanoid_json(const castlemist::exportgltf::HumanoidMap& h) {
    json bones = json::object();
    for (const auto& b : h.bones) bones[b.human] = b.name;
    return {{"humanoid", h.humanoid}, {"doubtful", h.doubtful}, {"reason", h.reason}, {"missing", h.missing},
            {"problems", h.problems}, {"dropped", h.dropped}, {"upright", h.upright}, {"handHeight", h.handHeight},
            {"hipHeight", h.hipHeight}, {"bones", std::move(bones)}};
}

std::vector<ModelJoint> joints_of(const castlemist::model::Skeleton& sk) {
    std::vector<ModelJoint> joints;
    for (const auto& b : sk.bones) {
        ModelJoint j;
        for (int k = 0; k < 3; ++k) j.pos[k] = b.worldPos[k];
        j.parent = b.parent;
        j.name = b.name;
        joints.push_back(std::move(j));
    }
    return joints;
}

void cmd_humanoid_census(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    if (has(a, "file-id")) {
        if (has(a, "template")) {
            std::string err;
            if (!castlemist::tpl::load_from_file(utf8_arg("--template"), err)) fail("template: " + err);
        }
        const uint32_t fid = id_arg(a, "file-id");
        ModelLoadOptions lo;
        lo.decodeTextures = false;  // the rig alone
        lo.resolveAnimImports = false;
        std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, fid, lo);
        if (!m) model_not_loaded(fid);
        json out = humanoid_json(castlemist::exportgltf::humanoid_map(m->joints));
        out["ok"] = true;
        out["joints"] = m->joints.size();
        out["external_skeleton"] = m->externalSkeletonRef;
        json names = json::array();
        for (const ModelJoint& j : m->joints) names.push_back(j.name);
        out["names"] = std::move(names);
        emit(out);
        return;
    }
    std::filesystem::path tpl_path = has(a, "template") ? std::filesystem::path(utf8_arg("--template"))
        : castlemist::character::find_castlemist_root(exe_dir()) / "dumps" / "packfile" / "gw2_packfile.json";
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path.string());
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "MODL", 0, false, false, 1000000);
    std::sort(bases.begin(), bases.end());
    const size_t offset = has(a, "offset") ? to_u64(a.at("offset")) : 0;
    const size_t count = has(a, "count") ? to_u64(a.at("count")) : bases.size();
    const size_t step = std::max<size_t>(1, has(a, "step") ? to_u64(a.at("step")) : 1);
    const size_t maxEx = has(a, "examples") ? to_u64(a.at("examples")) : 6;

    struct Rig {
        size_t joints = 0, models = 0, external = 0;
        std::vector<uint32_t> examples;
        castlemist::exportgltf::HumanoidMap map;
        uint32_t rigFile = 0;  // set when models name it as their skeleton file
    };
    std::map<std::string, Rig> rigs;                 // names in order -> rig
    std::map<uint32_t, std::string> rigOfFile;       // skeleton file -> rig key ("" = it has no bones)
    std::map<uint32_t, std::vector<uint32_t>> waiting;  // skeleton file -> models naming it
    auto key_of = [](const castlemist::model::Skeleton& sk) {
        std::string k;
        for (const auto& b : sk.bones) k += b.name + "\n";
        return k;
    };
    auto add_rig = [&](const castlemist::model::Skeleton& sk) -> std::string {
        const std::string k = key_of(sk);
        auto [it, fresh] = rigs.try_emplace(k);
        if (fresh) {
            it->second.joints = sk.bones.size();
            it->second.map = castlemist::exportgltf::humanoid_map(joints_of(sk));
        }
        return k;
    };
    size_t models = 0, failed = 0, none = 0, inlineRig = 0, external = 0;
    for (size_t i = offset; i < bases.size() && i < offset + count; i += step) {
        const uint32_t b = bases[i];
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        const MftData& e = dat.mft_data_list[b - 1];
        castlemist::model::Model model;
        try {
            std::vector<uint8_t> data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag);
            if (data.size() < 16 || data[0] != 'P' || data[1] != 'F' || tag_at(data, 8) != "MODL") continue;
            model = castlemist::model::Extractor(data, tpl).extract();
        } catch (...) { ++failed; continue; }
        ++models;
        std::vector<uint32_t> fids = get_by_file_id(dat, b);
        const uint32_t fid = fids.empty() ? 0 : *std::min_element(fids.begin(), fids.end());
        if (!model.skeleton.bones.empty()) {
            ++inlineRig;
            Rig& r = rigs[add_rig(model.skeleton)];
            ++r.models;
            if (r.examples.size() < maxEx) r.examples.push_back(fid);
        } else if (model.skeleton.externalRef) {
            ++external;
            waiting[model.skeleton.externalRef].push_back(fid);
        } else {
            ++none;
        }
    }
    size_t unresolved = 0;
    for (const auto& [rigFile, users] : waiting) {
        std::string k;
        try {
            const uint32_t rb = get_by_base_id(dat, rigFile);
            std::vector<uint8_t> bytes;
            if (rb && rb - 1 < dat.mft_data_list.size()) {
                const MftData& re = dat.mft_data_list[rb - 1];
                bytes = decompress_entry(read_entry_bytes(dat.file_info.file_path, re), re.compression_flag);
            }
            if (bytes.size() >= 16 && bytes[0] == 'P' && bytes[1] == 'F') {
                castlemist::model::Model rm = castlemist::model::Extractor(bytes, tpl).extract();
                if (!rm.skeleton.bones.empty()) k = add_rig(rm.skeleton);
            }
        } catch (...) {
        }
        if (k.empty()) { unresolved += users.size(); continue; }
        Rig& r = rigs[k];
        r.rigFile = rigFile;
        r.external += users.size();
        for (uint32_t u : users)
            if (r.examples.size() < maxEx) r.examples.push_back(u);
    }
    size_t humanoidRigs = 0, humanoidModels = 0, doubtfulRigs = 0, skinned = 0;
    json list = json::array();
    std::map<std::string, size_t> reasons;
    for (const auto& [k, r] : rigs) {
        const size_t n = r.models + r.external;
        skinned += n;
        if (r.map.humanoid) { ++humanoidRigs; humanoidModels += n; }
        else ++reasons[r.map.reason];
        if (r.map.doubtful) ++doubtfulRigs;
        if (!r.map.humanoid && !r.map.doubtful && !has(a, "all")) continue;
        json e = humanoid_json(r.map);
        e["bones"] = r.map.bones.size();
        {   // a few bones that are no human bone: they often name the creature
            std::set<std::string> mapped;
            for (const auto& b : r.map.bones) mapped.insert(b.name);
            json other = json::array();
            size_t pos = 0;
            while (pos < k.size() && other.size() < 10) {
                const size_t nl = k.find('\n', pos);
                const std::string name = k.substr(pos, nl - pos);
                pos = nl + 1;
                if (!mapped.count(name) && name.rfind("actionpoint:", 0) != 0 && name != "ArenaExport" && name != "bone:root")
                    other.push_back(name);
            }
            e["otherBones"] = std::move(other);
        }
        e["joints"] = r.joints;
        e["models"] = n;
        e["rigFile"] = r.rigFile;
        e["examples"] = r.examples;
        list.push_back(std::move(e));
    }
    std::sort(list.begin(), list.end(), [](const json& x, const json& y) { return x["models"].get<size_t>() > y["models"].get<size_t>(); });
    emit({{"ok", true}, {"models", models}, {"failed", failed}, {"noSkeleton", none}, {"ownSkeleton", inlineRig},
          {"sharedSkeleton", external}, {"sharedSkeletonUnresolved", unresolved}, {"rigs", rigs.size()},
          {"modelsWithRig", skinned}, {"humanoidRigs", humanoidRigs}, {"humanoidModels", humanoidModels},
          {"doubtfulRigs", doubtfulRigs}, {"notHumanoidReasons", reasons}, {"list", list}});
}

// clip-census --dat D --index I [--template T --offset N --count N --step N --examples N --min N --names]: every MODL
// entry with more than --min animation clips (its own and its banks', as resolveAnimImports merges them), grouped by
// skeleton and clip names, with what the "basic" clip choice of a model export keeps (ripper::plan_clip_pick).
void cmd_clip_census(const Args& a) {
    namespace mdl = castlemist::model;
    namespace rp = castlemist::ripper;
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::filesystem::path tpl_path = has(a, "template") ? std::filesystem::path(utf8_arg("--template"))
        : castlemist::character::find_castlemist_root(exe_dir()) / "dumps" / "packfile" / "gw2_packfile.json";
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path.string());
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "MODL", 0, false, false, 1000000);
    std::sort(bases.begin(), bases.end());
    const size_t offset = has(a, "offset") ? to_u64(a.at("offset")) : 0;
    const size_t count = has(a, "count") ? to_u64(a.at("count")) : bases.size();
    const size_t step = std::max<size_t>(1, has(a, "step") ? to_u64(a.at("step")) : 1);
    const size_t maxEx = has(a, "examples") ? to_u64(a.at("examples")) : 6;
    const size_t minClips = has(a, "min") ? to_u64(a.at("min")) : rp::kManyClips;

    struct Named { uint64_t token; std::string name; };
    // The clips one MODL file holds, named; streamed ones from their own file. Files are read once.
    std::map<uint32_t, std::vector<Named>> files;
    std::function<const std::vector<Named>&(uint32_t)> clips_of;
    auto names_of = [&](const std::vector<mdl::AnimClip>& clips, bool stream) {
        std::vector<Named> out;
        for (const mdl::AnimClip& c : clips) {
            if (stream && c.lodFileId && (c.rawGranny.empty() || c.lodOnly)) {
                const std::vector<Named>& full = clips_of(c.lodFileId);
                if (!full.empty()) { out.push_back({c.token, full.front().name}); continue; }
            }
            if (c.rawGranny.empty()) continue;
            const castlemist::granny::Anim g = castlemist::granny::decodeClip(c);
            if (g.valid) out.push_back({c.token, g.name});
        }
        return out;
    };
    std::set<uint32_t> open;
    clips_of = [&](uint32_t file) -> const std::vector<Named>& {
        auto [it, fresh] = files.try_emplace(file);
        if (!fresh || !open.insert(file).second) return it->second;
        try {
            const std::vector<uint8_t> bytes = bytes_by_fileid(dat, file);
            if (!bytes.empty()) it->second = names_of(mdl::Extractor(bytes, tpl).extract().anim.clips, true);
        } catch (...) {
        }
        return it->second;
    };

    struct Rig {
        size_t joints = 0, models = 0;
        std::vector<uint32_t> examples;
        std::vector<std::string> names;
    };
    std::map<std::string, Rig> rigs;
    size_t models = 0, failed = 0, many = 0;
    for (size_t i = offset; i < bases.size() && i < offset + count; i += step) {
        const uint32_t b = bases[i];
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        const MftData& e = dat.mft_data_list[b - 1];
        mdl::Model model;
        try {
            const std::vector<uint8_t> data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag);
            if (data.size() < 16 || data[0] != 'P' || data[1] != 'F' || tag_at(data, 8) != "MODL") continue;
            model = mdl::Extractor(data, tpl).extract();
        } catch (...) { ++failed; continue; }
        ++models;
        // An animation bank has no rig of its own: it is no model to export.
        if (model.skeleton.bones.empty() && !model.skeleton.externalRef) continue;
        if (model.anim.imports.empty() && model.anim.clips.size() <= minClips) continue;
        std::vector<Named> all = names_of(model.anim.clips, true);
        std::set<uint64_t> seen;
        for (const Named& n : all) if (n.token) seen.insert(n.token);
        for (const mdl::AnimImport& imp : model.anim.imports)
            if (imp.fileId)
                for (const Named& n : clips_of(imp.fileId))
                    if (!n.token || seen.insert(n.token).second) all.push_back(n);
        if (all.size() <= minClips) continue;
        ++many;
        std::string key = std::to_string(model.skeleton.externalRef) + "\n";
        for (const auto& bone : model.skeleton.bones) key += bone.name + "\n";
        for (const Named& n : all) key += "\t" + n.name;
        Rig& r = rigs[key];
        if (r.models++ == 0) {
            r.joints = model.skeleton.bones.size();
            for (const Named& n : all) r.names.push_back(n.name);
        }
        const std::vector<uint32_t> fids = get_by_file_id(dat, b);
        if (r.examples.size() < maxEx && !fids.empty()) r.examples.push_back(*std::min_element(fids.begin(), fids.end()));
    }
    json list = json::array();
    for (const auto& [k, r] : rigs) {
        ModelPreview m;
        for (const std::string& n : r.names) {
            castlemist::granny::Anim c;
            c.name = n;
            m.animClips.push_back(std::move(c));
        }
        rp::ClipPick basic;
        basic.choice = rp::ClipChoice::Basic;
        const rp::ClipPickResult p = rp::plan_clip_pick(m, basic);
        json e{{"clips", r.names.size()}, {"kept", p.kept}, {"note", p.note}, {"joints", r.joints}, {"models", r.models},
               {"examples", r.examples}};
        if (has(a, "names")) {
            e["names"] = r.names;
            json kept = json::array();
            for (size_t i = 0; i < r.names.size(); ++i) if (p.keep[i]) kept.push_back(r.names[i]);
            e["keptNames"] = std::move(kept);
        }
        list.push_back(std::move(e));
    }
    emit({{"ok", true}, {"models", models}, {"failed", failed}, {"modelsWithMany", many}, {"rigs", rigs.size()}, {"list", list}});
}

// sniff-census (2026-12-21): this program's answer for every entry -- the shared
// identify_payload() on the entry's own bytes -- beside the answer of the browser's
// catalogue for the same entry, read from the index (db::load_catalog_inputs() and
// classify_rows(), exactly what the category tree is built from). Counts the entries
// whose type, container, fact, category and extension agree, the pairs that differ and
// a few base ids of each.
//
// "kind": from the bytes alone. "kindWithLinks": told what the index knows from other
// entries (a string table's language, a font's glyph pages, a rig an animation set
// uses), which no single payload holds.
//
// --stride N reads every Nth texture and every Nth packfile of each container (they are
// most of the archive, and the old and new answers agree on them); every other type is
// always read. --offset / --count take a slice of the base ids; --jobs worker threads.
void cmd_sniff_census(const Args& a) {
    namespace db = castlemist::db;
    open_index(a);
    if (!db::is_open()) fail("no index DB: pass --index");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const json* tpl = identity_template(a, true);
    const size_t stride = std::max<size_t>(1, has(a, "stride") ? to_u64(a.at("stride")) : 1);
    const size_t offset = has(a, "offset") ? to_u64(a.at("offset")) : 0;
    const size_t count = has(a, "count") ? to_u64(a.at("count")) : SIZE_MAX;
    const size_t max_examples = has(a, "examples") ? to_u64(a.at("examples")) : 5;
    const size_t jobs = std::clamp<size_t>(has(a, "jobs") ? to_u64(a.at("jobs")) : 4, 1, 32);
    const auto started = std::chrono::steady_clock::now();

    // The catalogue's answer, as the browser builds it.
    std::vector<db::CatalogInput> rows;
    if (const char* what = db::load_catalog_inputs(rows)) fail(std::string("the index could not be read (") + what + ")");
    std::vector<uint8_t> rig_animated;
    const std::vector<db::Kind> kinds =
        db::classify_rows(rows, db::clue_revision_of(db::status().clue_provenance), &rig_animated);

    // Which rows are read: the slice, and of textures and packfiles every stride-th.
    std::vector<uint32_t> picked;
    std::map<std::string, size_t> seen, read_by_type, index_by_type;
    for (size_t r = 0; r < rows.size(); ++r) {
        const db::CatalogInput& e = rows[r];
        ++index_by_type[e.type];
        if (r < offset || r - offset >= count) continue;
        if (e.base_id == 0 || e.base_id - 1 >= dat.mft_data_list.size()) continue;
        if (e.type == "texture" || e.type == "packfile") {
            if (seen[e.type + "/" + e.container]++ % stride != 0) continue;
        }
        ++read_by_type[e.type];
        picked.push_back(static_cast<uint32_t>(r));
    }

    struct Pairs {
        std::map<std::string, size_t> n;
        std::map<std::string, std::vector<uint32_t>> examples;
        void add(const std::string& key, uint32_t base, size_t cap) {
            ++n[key];
            std::vector<uint32_t>& ex = examples[key];
            if (ex.size() < cap) ex.push_back(base);
        }
        void merge(const Pairs& o, size_t cap) {
            for (const auto& [k, v] : o.n) n[k] += v;
            for (const auto& [k, v] : o.examples) {
                std::vector<uint32_t>& ex = examples[k];
                ex.insert(ex.end(), v.begin(), v.end());
                std::sort(ex.begin(), ex.end());
                if (ex.size() > cap) ex.resize(cap);
            }
        }
        json to_json() const {
            json out = json::array();
            for (const auto& [k, v] : n) out.push_back({{"pair", k}, {"count", v}, {"baseIds", examples.at(k)}});
            return out;
        }
    };
    struct Tally {
        size_t read = 0, failed = 0, type_same = 0, container_same = 0, fact_same = 0, kind_same = 0,
               kind_links_same = 0, ext_same = 0, facts_unread = 0, preview_audio = 0;
        Pairs type, container, fact, kind, kind_links, ext;
        std::map<std::string, size_t> extensions;
        std::vector<uint32_t> failed_ids;
    };
    std::vector<Tally> tallies(jobs);
    std::atomic<size_t> next{0};
    const std::string path = dat.file_info.file_path;
    auto work = [&](Tally& t) {
        for (size_t i = next.fetch_add(1); i < picked.size(); i = next.fetch_add(1)) {
            const db::CatalogInput& want = rows[picked[i]];
            const db::Kind want_kind = kinds[picked[i]];
            const MftData& e = dat.mft_data_list[want.base_id - 1];
            std::vector<uint8_t> data;
            try {
                data = decompress_entry(read_entry_bytes(path, e), e.compression_flag);
            } catch (...) {
                ++t.failed;
                if (t.failed_ids.size() < max_examples) t.failed_ids.push_back(want.base_id);
                continue;
            }
            ++t.read;
            const bool templated = want.type == "packfile" || data.size() < 12 || (data[0] == 'P' && data[1] == 'F');
            const auto got = castlemist::extract::identify_payload(data, templated ? tpl : nullptr);
            // The same, told what other entries say of this one.
            castlemist::extract::EntryContext ctx;
            ctx.glyphs = want.glyphs;
            ctx.rig_has_animation_set = rig_animated[picked[i]] != 0;
            static const char* const kLanguages[] = {"en", "ko", "fr", "de", "es", "zh"};
            if (want.type == "strs")
                for (int l = 0; l < 6; ++l)
                    if (want.fact == kLanguages[l]) ctx.language = l;
            const auto linked = castlemist::extract::identify_payload(data, templated ? tpl : nullptr, ctx);

            const uint32_t base = want.base_id;
            auto cmp = [&](const std::string& mine, const std::string& theirs, size_t& same, Pairs& pairs) {
                if (mine == theirs) ++same;
                else pairs.add("cli " + (mine.empty() ? std::string("-") : mine) + " | index " + (theirs.empty() ? std::string("-") : theirs), base, max_examples);
            };
            cmp(got.input.type, want.type, t.type_same, t.type);
            cmp(got.input.container, want.container, t.container_same, t.container);
            // A string table's fact is its language, which comes from the text-pack manifest.
            cmp(want.type == "strs" ? linked.input.fact : got.input.fact, want.fact, t.fact_same, t.fact);
            cmp(got.category, db::kind_path(want_kind), t.kind_same, t.kind);
            cmp(linked.category, db::kind_path(want_kind), t.kind_links_same, t.kind_links);
            // The index row carries the magic only where the catalogue reads it.
            db::CatalogInput named = want;
            if (named.magic.empty()) named.magic = got.input.magic;
            cmp(got.extension, db::file_extension(named), t.ext_same, t.ext);
            ++t.extensions[got.extension];
            if (got.facts_wanted && !got.facts_read) ++t.facts_unread;
            if (!got.preview_audio.empty()) ++t.preview_audio;
        }
    };
    std::vector<std::thread> threads;
    for (size_t j = 1; j < jobs; ++j) threads.emplace_back(work, std::ref(tallies[j]));
    work(tallies[0]);
    for (std::thread& th : threads) th.join();
    Tally all;
    for (const Tally& t : tallies) {
        all.read += t.read; all.failed += t.failed; all.type_same += t.type_same;
        all.container_same += t.container_same; all.fact_same += t.fact_same; all.kind_same += t.kind_same;
        all.kind_links_same += t.kind_links_same; all.ext_same += t.ext_same; all.facts_unread += t.facts_unread;
        all.preview_audio += t.preview_audio;
        all.type.merge(t.type, max_examples); all.container.merge(t.container, max_examples);
        all.fact.merge(t.fact, max_examples); all.kind.merge(t.kind, max_examples);
        all.kind_links.merge(t.kind_links, max_examples); all.ext.merge(t.ext, max_examples);
        for (const auto& [k, v] : t.extensions) all.extensions[k] += v;
        all.failed_ids.insert(all.failed_ids.end(), t.failed_ids.begin(), t.failed_ids.end());
    }
    auto side = [&](size_t same, const Pairs& pairs) {
        return json{{"same", same}, {"differ", all.read - same}, {"pairs", pairs.to_json()}};
    };
    json j;
    j["ok"] = true;
    j["indexEntries"] = rows.size();
    j["indexByType"] = index_by_type;
    j["stride"] = stride;
    j["picked"] = picked.size();
    j["pickedByType"] = read_by_type;
    j["read"] = all.read;
    j["readFailed"] = all.failed;
    j["readFailedBaseIds"] = all.failed_ids;
    j["template"] = tpl != nullptr;
    j["type"] = side(all.type_same, all.type);
    j["container"] = side(all.container_same, all.container);
    j["fact"] = side(all.fact_same, all.fact);
    j["kind"] = side(all.kind_same, all.kind);
    j["kindWithLinks"] = side(all.kind_links_same, all.kind_links);
    j["extension"] = side(all.ext_same, all.ext);
    j["extensions"] = all.extensions;
    j["factsUnread"] = all.facts_unread;
    j["previewAudio"] = all.preview_audio;
    j["seconds"] = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    emit(j);
}

// morph-census --dat D [--template T --index I --offset N --count N]: every model with blend shapes
// (ModelMeshData*.morphTargets) and every banked clip with morphTrackGroups, whose vector tracks are the
// shapes' curves: their names come from the clip's Granny blob, or from its own file for a streamed clip.
void cmd_morph_census(const Args& a) {
    namespace mdl = castlemist::model;
    std::filesystem::path tpl_path = has(a, "template") ? std::filesystem::path(utf8_arg("--template"))
        : castlemist::character::find_castlemist_root(exe_dir()) / "dumps" / "packfile" / "gw2_packfile.json";
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path.string());
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "MODL", 0, false, false, 1000000);
    std::sort(bases.begin(), bases.end());
    const size_t offset = has(a, "offset") ? to_u64(a.at("offset")) : 0;
    const size_t count = has(a, "count") ? to_u64(a.at("count")) : bases.size();
    const size_t end = offset >= bases.size() ? offset : offset + std::min(count, bases.size() - offset);

    size_t models = 0, failed = 0, withGeometry = 0, meshes = 0, targets = 0, clips = 0, clipsWithGroups = 0;
    std::map<uint16_t, size_t> versions;
    std::map<std::string, size_t> targetNames, trackNames;
    json shaped = json::array(), animated = json::array();
    for (size_t i = offset; i < end; ++i) {
        const uint32_t b = bases[i];
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        const MftData& e = dat.mft_data_list[b - 1];
        std::vector<uint8_t> data;
        std::vector<mdl::Extractor::MeshMorphs> found;
        mdl::AnimBankExtras bank;
        uint16_t version = 0;
        try {
            data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag);
            if (data.size() < 16 || data[0] != 'P' || data[1] != 'F' || tag_at(data, 8) != "MODL") continue;
            mdl::Extractor ex(data, tpl);
            found = ex.meshMorphs(&version);
            bank = ex.parseAnimBankExtras();
        } catch (...) { ++failed; continue; }
        ++models;
        const std::vector<uint32_t> fids = get_by_file_id(dat, b);
        const uint32_t fid = fids.empty() ? 0 : *std::min_element(fids.begin(), fids.end());
        if (!found.empty()) { ++withGeometry; ++versions[version]; }
        json rows = json::array();
        for (const auto& m : found) {
            ++meshes;
            if (!m.declared) continue;
            json list = json::array();
            for (const auto& t : m.targets) {
                ++targets;
                const std::string name = t.name.empty() ? mdl::labelName64(t.token) : t.name;
                ++targetNames[name];
                float longest = 0;
                for (const auto& v : t.positions)
                    longest = std::max(longest, std::sqrt(v.v[0] * v.v[0] + v.v[1] * v.v[1] + v.v[2] * v.v[2]));
                list.push_back({{"name", name}, {"token", t.token}, {"positions", t.positions.size()},
                                {"normals", t.normals.size()}, {"dropped", t.dropped}, {"longest", longest}});
            }
            rows.push_back({{"mesh", m.sourceIndex}, {"meshName", mdl::labelName64(m.meshToken)}, {"flags", m.flags},
                            {"vertices", m.vertexCount}, {"declared", m.declared}, {"targets", std::move(list)}});
        }
        if (!rows.empty()) shaped.push_back({{"fileId", fid}, {"baseId", b}, {"version", version}, {"meshes", std::move(rows)}});

        clips += bank.clips.size();
        if (std::none_of(bank.clips.begin(), bank.clips.end(), [](const auto& c) { return c.morphTrackGroups != 0; })) continue;
        json moved = json::array();
        std::vector<mdl::AnimClip> curves;
        try { curves = mdl::Extractor(data, tpl).extract().anim.clips; } catch (...) {}
        for (size_t k = 0; k < bank.clips.size(); ++k) {
            const mdl::AnimClipExtras& c = bank.clips[k];
            if (!c.morphTrackGroups) continue;
            ++clipsWithGroups;
            std::set<std::string> names;
            std::string clipName;
            bool decoded = false;
            if (curves.size() == bank.clips.size()) {
                castlemist::granny::Anim g;
                if (curves[k].lodFileId && (curves[k].rawGranny.empty() || curves[k].lodOnly)) {
                    try {
                        const std::vector<uint8_t> own = bytes_by_fileid(dat, curves[k].lodFileId);
                        const auto one = mdl::Extractor(own, tpl).extract().anim.clips;
                        if (!one.empty()) g = castlemist::granny::decodeClip(one.front());
                    } catch (...) {}
                } else if (!curves[k].rawGranny.empty()) {
                    g = castlemist::granny::decodeClip(curves[k]);
                }
                decoded = g.valid;
                clipName = g.name;
                for (const auto& t : g.vectorTracks)
                    if (std::find(c.morphGroups.begin(), c.morphGroups.end(), t.group) != c.morphGroups.end()) names.insert(t.name);
            }
            for (const std::string& n : names) ++trackNames[n];
            moved.push_back({{"clip", k}, {"token", mdl::labelName64(c.token)}, {"name", clipName}, {"decoded", decoded},
                             {"groups", c.morphGroups}, {"tracks", names}});
        }
        animated.push_back({{"fileId", fid}, {"baseId", b}, {"clips", std::move(moved)}});
    }
    json vj = json::object();
    for (const auto& [v, n] : versions) vj[std::to_string(v)] = n;
    emit({{"ok", true}, {"modlEntries", end - std::min(bases.size(), offset)}, {"models", models}, {"failed", failed},
          {"modelsWithGeometry", withGeometry}, {"meshes", meshes}, {"geometryVersions", vj},
          {"modelsWithTargets", shaped.size()}, {"targets", targets}, {"targetNames", targetNames},
          {"clips", clips}, {"clipsWithMorphGroups", clipsWithGroups}, {"filesWithMorphGroups", animated.size()},
          {"trackNames", trackNames}, {"shaped", std::move(shaped)}, {"animated", std::move(animated)}});
}

// fvf-census --dat D [--template T --index I --offset N --count N --examples N]: every vertex buffer of every
// MODL entry (from the index DB): GEOM meshes and clothData proxy meshes, undecoded
// (Extractor::vertexBuffers). Counts each FVF bit, the buffers that set bits 24-31 (only 27 has a decoder,
// docs/research/vertex-fvf.md §4.3 and §8), and whether each buffer's byte length fits describeFvf's stride:
// vertexCount * stride for a mesh, a whole multiple for cloth (which declares no count). Buffers with any of
// bits 24-31 are listed whole (fileId, implied stride); every distinct FVF is listed with its counts.
void cmd_fvf_census(const Args& a) {
    std::filesystem::path tpl_path = has(a, "template") ? std::filesystem::path(utf8_arg("--template"))
        : castlemist::character::find_castlemist_root(exe_dir()) / "dumps" / "packfile" / "gw2_packfile.json";
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path.string());
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "MODL", 0, false, false, 1000000);
    std::sort(bases.begin(), bases.end());
    const size_t offset = has(a, "offset") ? to_u64(a.at("offset")) : 0;
    const size_t count = has(a, "count") ? to_u64(a.at("count")) : bases.size();
    // Saturate: a huge --count must not wrap offset + count and silently scan nothing.
    const size_t end = offset >= bases.size() ? offset : offset + std::min(count, bases.size() - offset);
    const size_t maxEx = has(a, "examples") ? to_u64(a.at("examples")) : 4;
    auto hex = [](uint32_t v) { char b[16]; std::snprintf(b, sizeof b, "0x%08x", v); return std::string(b); };
    struct Side { size_t buffers = 0, fit = 0, misfit = 0, empty = 0; std::array<size_t, 32> bits{}; };
    Side geo, cloth;
    struct FvfStats { size_t buffers = 0, cloth = 0, misfit = 0; int stride = 0; std::vector<uint32_t> examples; };
    std::map<uint32_t, FvfStats> fvfs;
    json high = json::array(), misfits = json::array();
    size_t models = 0, failed = 0, withBuffers = 0, highBuffers = 0;
    for (size_t i = offset; i < end; ++i) {
        const uint32_t b = bases[i];
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        const MftData& e = dat.mft_data_list[b - 1];
        std::vector<uint8_t> data;
        try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); }
        catch (...) { ++failed; continue; }
        if (data.size() < 16 || data[0] != 'P' || data[1] != 'F' || tag_at(data, 8) != "MODL") continue;
        std::vector<castlemist::model::Extractor::VertexBufferInfo> vbs;
        try { vbs = castlemist::model::Extractor(data, tpl).vertexBuffers(); } catch (...) { ++failed; continue; }
        ++models;
        if (vbs.empty()) continue;
        ++withBuffers;
        std::vector<uint32_t> fids = get_by_file_id(dat, b);
        const uint32_t fid = fids.empty() ? 0 : *std::min_element(fids.begin(), fids.end());
        for (const auto& v : vbs) {
            Side& s = v.cloth ? cloth : geo;
            ++s.buffers;
            for (int k = 0; k < 32; ++k) s.bits[k] += (v.fvf >> k) & 1u;
            int stride = 0;
            (void)castlemist::model::describeFvf(v.fvf, &stride);
            bool fit;
            if (v.cloth) fit = stride > 0 && v.bytes % (uint32_t)stride == 0;
            else fit = stride > 0 && (uint64_t)v.vertexCount * (uint32_t)stride == v.bytes;
            if (!v.bytes) ++s.empty;
            else if (fit) ++s.fit;
            else ++s.misfit;
            FvfStats& f = fvfs[v.fvf];
            ++f.buffers;
            f.cloth += v.cloth;
            f.stride = stride;
            if (v.bytes && !fit) ++f.misfit;
            if (f.examples.size() < maxEx && (f.examples.empty() || f.examples.back() != fid)) f.examples.push_back(fid);
            json row = {{"fileId", fid}, {"baseId", b}, {"cloth", v.cloth}, {"index", v.index}, {"fvf", hex(v.fvf)},
                        {"vertexCount", v.vertexCount}, {"bytes", v.bytes}, {"describeStride", stride}};
            if (v.vertexCount) {
                row["impliedStride"] = v.bytes / v.vertexCount;
                row["remainder"] = v.bytes % v.vertexCount;
            }
            if (v.fvf & 0xFF000000u) {
                ++highBuffers;
                high.push_back(row);
            } else if (v.bytes && !fit && misfits.size() < 64) {
                misfits.push_back(row);
            }
        }
    }
    auto side = [&](const Side& s) {
        json bits = json::object();
        for (int k = 0; k < 32; ++k) if (s.bits[k]) bits[std::to_string(k)] = s.bits[k];
        json hb = json::object();
        for (int k = 24; k < 32; ++k) hb[std::to_string(k)] = s.bits[k];
        return json{{"buffers", s.buffers}, {"strideFits", s.fit}, {"strideMisfits", s.misfit},
                    {"emptyBuffers", s.empty}, {"bitCounts", bits}, {"highBits", hb}};
    };
    json fj = json::object();
    for (const auto& [fvf, f] : fvfs)
        fj[hex(fvf)] = {{"buffers", f.buffers}, {"cloth", f.cloth}, {"describeStride", f.stride},
                        {"strideMisfits", f.misfit}, {"examples", f.examples}};
    emit({{"ok", true}, {"modlEntries", end - std::min(bases.size(), offset)},
          {"models", models}, {"modelsWithBuffers", withBuffers}, {"failed", failed},
          {"geoset", side(geo)}, {"cloth", side(cloth)}, {"buffersWithBits24to31", highBuffers},
          {"distinctFvfs", fvfs.size()}, {"fvfs", std::move(fj)}, {"highBitBuffers", std::move(high)},
          {"misfitExamples", std::move(misfits)}});
}

// terrain-census --dat D [--template T --index I --value V --examples N]: every mapc entry's terrain (parseTerrain,
// build_terrain): its highest stored height and how many samples sit exactly there, and how many sit exactly at V
// (default 10000, the height rustbrowser reads as a hole). Samples are counted once on the de-tiled grid (chunks
// share their edges). For the samples at V: how many touch a tile build_terrain cuts as a hole, and how many hole
// tiles have a corner at V (docs/research/gw2-terrain-to-unity.md §1.1, §1.6). Also the chunks and maps per
// chunkFlags value (chunkFlagChunks, chunkFlagMaps; per map: chunkFlags), the hole rule's only input.
void cmd_terrain_census(const Args& a) {
    namespace cw = castlemist::world;
    std::filesystem::path tpl_path = has(a, "template") ? std::filesystem::path(utf8_arg("--template"))
        : castlemist::character::find_castlemist_root(exe_dir()) / "dumps" / "packfile" / "gw2_packfile.json";
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path.string());
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    float value = 10000.0f;
    if (has(a, "value")) {
        try { value = std::stof(a.at("value")); } catch (const std::exception&) { fail("--value must be a number"); }
    }
    std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "mapc", 0, false, false, 1000000);
    std::sort(bases.begin(), bases.end());
    json rows = json::array();
    size_t maps = 0, withTerrain = 0, failed = 0, mapsAtValue = 0, mapsMaxAtValue = 0, mapsMaxAboveValue = 0;
    float overallMax = -std::numeric_limits<float>::infinity();
    uint64_t atValue = 0, atValueTouchingHoles = 0, holeTiles = 0, holeTilesWithValueCorner = 0;
    // chunkFlags over the dat: the client skips drawing a chunk with bit 2 and gives one with bit 4 no
    // collider, so the census counts the chunks and maps per value (a value with only one of the two bits
    // would be a chunk that is drawn but not solid, or solid but not drawn).
    std::map<uint32_t, uint64_t> flagChunks, flagMaps;
    for (uint32_t b : bases) {
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        const MftData& e = dat.mft_data_list[b - 1];
        std::vector<uint8_t> data;
        try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); }
        catch (...) { ++failed; continue; }
        ++maps;
        cw::Terrain T;
        try {
            std::vector<std::string> warnings;
            T = cw::build_terrain(castlemist::model::Extractor(data, tpl).parseTerrain(), warnings);
        } catch (...) { ++failed; continue; }
        if (!T.present || T.chunks.empty() || T.chunks[0].samples < 2) continue;
        ++withTerrain;
        const int seg = T.chunks[0].samples - 1, NX = seg * T.chunksX + 1, NY = seg * T.chunksY + 1;
        auto height = [&](int I, int J) {
            const cw::TerrainChunk& c = T.chunks[(size_t)std::min(J / seg, T.chunksY - 1) * T.chunksX +
                                                 std::min(I / seg, T.chunksX - 1)];
            return c.heights[(size_t)(J - c.cy * seg) * (seg + 1) + (I - c.cx * seg)];
        };
        auto hole = [&](int I, int J) {
            return cw::terrain_tile_is_hole(T.chunks[(size_t)(J / seg) * T.chunksX + I / seg], I % seg, J % seg);
        };
        std::map<uint32_t, uint64_t> mapFlags;
        for (uint32_t f : T.chunkFlags) ++mapFlags[f];
        bool anyCut = false;
        json mf = json::object();
        for (const auto& [f, n] : mapFlags) {
            flagChunks[f] += n;
            ++flagMaps[f];
            mf[std::to_string(f)] = n;
            anyCut = anyCut || (f & 6u) != 0;
        }
        float hi = -std::numeric_limits<float>::infinity();
        uint64_t atHi = 0, atV = 0, touching = 0, holes = 0, holesV = 0;
        for (int J = 0; J < NY; ++J)
            for (int I = 0; I < NX; ++I) {
                const float h = height(I, J);
                if (h > hi) { hi = h; atHi = 0; }
                atHi += h == hi;
                if (h != value) continue;
                ++atV;
                bool t = false;
                for (int tj = J - 1; tj <= J; ++tj)
                    for (int ti = I - 1; ti <= I; ++ti)
                        t = t || (ti >= 0 && tj >= 0 && ti < NX - 1 && tj < NY - 1 && hole(ti, tj));
                touching += t;
            }
        for (int J = 0; J + 1 < NY; ++J)
            for (int I = 0; I + 1 < NX; ++I) {
                if (!hole(I, J)) continue;
                ++holes;
                holesV += height(I, J) == value || height(I + 1, J) == value || height(I, J + 1) == value ||
                          height(I + 1, J + 1) == value;
            }
        atValue += atV;
        atValueTouchingHoles += touching;
        holeTiles += holes;
        holeTilesWithValueCorner += holesV;
        mapsAtValue += atV > 0;
        mapsMaxAtValue += hi == value;
        mapsMaxAboveValue += hi > value;   // a map whose own terrain goes past the value
        overallMax = std::max(overallMax, hi);
        if (atV || holes || anyCut) {
            std::vector<uint32_t> fids = get_by_file_id(dat, b);
            rows.push_back({{"fileId", fids.empty() ? 0u : *std::min_element(fids.begin(), fids.end())},
                            {"baseId", b}, {"samples", (uint64_t)NX * NY}, {"max", hi}, {"atMax", atHi},
                            {"atValue", atV}, {"atValueTouchingHoles", touching}, {"holeTiles", holes},
                            {"holeTilesWithValueCorner", holesV}, {"chunkFlags", std::move(mf)}});
        }
    }
    json fc = json::object(), fm = json::object();
    for (const auto& [f, n] : flagChunks) fc[std::to_string(f)] = n;
    for (const auto& [f, n] : flagMaps) fm[std::to_string(f)] = n;
    emit({{"ok", true}, {"value", value}, {"maps", maps}, {"withTerrain", withTerrain}, {"failed", failed},
          {"mapsAtValue", mapsAtValue}, {"mapsWhoseMaxIsValue", mapsMaxAtValue},
          {"mapsWhoseMaxIsAboveValue", mapsMaxAboveValue}, {"overallMax", withTerrain ? overallMax : 0.0f}, {"atValue", atValue},
          {"atValueTouchingHoles", atValueTouchingHoles}, {"holeTiles", holeTiles},
          {"holeTilesWithValueCorner", holeTilesWithValueCorner}, {"chunkFlagChunks", std::move(fc)},
          {"chunkFlagMaps", std::move(fm)}, {"perMap", std::move(rows)}});
}

// map-overrides --dat D [--template T --index I --examples N --map M]: what every map puts on the objects it places, or
// has for itself, that changes how they look: prp2's textures, constants, permutation, colour, layers; zon2's
// layer material, tints and permutations; dcal; shor. Per kind: how many maps, placements and models have it, and
// for the kinds that name something in the model, how many reach it (docs/research/gw2-map-overrides.md).
void cmd_map_overrides(const Args& a) {
    namespace cm = castlemist::model;
    namespace cw = castlemist::world;
    std::filesystem::path tpl_path = has(a, "template") ? std::filesystem::path(utf8_arg("--template"))
        : castlemist::character::find_castlemist_root(exe_dir()) / "dumps" / "packfile" / "gw2_packfile.json";
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path.string());
    json tpl; try { tin >> tpl; } catch (const std::exception& ex) { fail(std::string("template JSON error: ") + ex.what()); }
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const size_t examples = has(a, "examples") ? id_arg(a, "examples") : 12;
    const uint32_t only = has(a, "map") ? id_arg(a, "map") : 0;   // one map's fileId

    auto bytes_of_file = [&](uint32_t fileId) -> std::vector<uint8_t> {
        const uint32_t b = get_by_base_id(dat, fileId);
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) return {};
        const MftData& e = dat.mft_data_list[b - 1];
        try { return decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); } catch (...) { return {}; }
    };
    struct ModelInfo { bool ok = false; std::vector<uint64_t> permutations; std::map<uint64_t, cm::Model> sets; bool modelColor = false, colorRead = false; };
    std::map<uint32_t, ModelInfo> models;
    auto model_of = [&](uint32_t fileId, uint64_t permutation) -> std::pair<ModelInfo*, const cm::Model*> {
        ModelInfo& mi = models[fileId];
        auto it = mi.sets.find(permutation);
        if (it == mi.sets.end()) {
            cm::Model m;
            try {
                const std::vector<uint8_t> d = bytes_of_file(fileId);
                if (!d.empty()) { m = cm::Extractor(d, tpl).extractMaterials(permutation); mi.ok = !m.materials.empty(); }
            } catch (...) {}
            if (permutation == 0) mi.permutations = m.permutations;
            it = mi.sets.emplace(permutation, std::move(m)).first;
        }
        return {&mi, &it->second};
    };
    std::map<std::pair<uint32_t, uint64_t>, bool> amatColor;   // (AMAT, material token) -> its picked shaders read ModelColor
    auto reads_model_color = [&](uint32_t fileId) {
        auto [mi, m] = model_of(fileId, 0);
        if (mi->colorRead) return mi->modelColor;
        mi->colorRead = true;
        for (const cm::Material& mat : m->materials) {
            if (!mat.materialFile) continue;
            auto [it, fresh] = amatColor.try_emplace({mat.materialFile, mat.token}, false);
            if (fresh) try {
                const std::vector<uint8_t> d = bytes_of_file(mat.materialFile);
                if (!d.empty()) {
                    const cm::AmatSet s = cm::Extractor(d, tpl).extractAmat(mat.token);
                    static constexpr std::string_view kName = "ModelColor";   // in the bgfx blob's uniform table
                    for (int i : {s.vsIndex, s.psIndex, s.transVsIndex, s.transPsIndex})
                        if (i >= 0 && static_cast<size_t>(i) < s.shaders.size()) {
                            const std::vector<uint8_t>& x = s.shaders[static_cast<size_t>(i)].dxbc;
                            it->second = it->second || std::search(x.begin(), x.end(), kName.begin(), kName.end()) != x.end();
                        }
                }
            } catch (...) {}
            mi->modelColor = mi->modelColor || it->second;
        }
        return mi->modelColor;
    };

    struct Kind { std::set<uint32_t> maps; std::map<uint32_t, uint64_t> models; uint64_t uses = 0; std::map<uint32_t, uint64_t> perMap; };
    std::map<std::string, Kind> kinds;
    uint32_t map = 0;
    auto add = [&](const std::string& kind, uint32_t model, uint64_t n = 1) {
        if (!n) return;
        Kind& k = kinds[kind];
        k.maps.insert(map); k.uses += n; k.perMap[map] += n;
        if (model) k.models[model] += n;
    };
    auto count_json = [](const auto& m) { json j = json::object(); for (const auto& [k, n] : m) j[k] = n; return j; };
    std::map<std::string, uint64_t> permNames, zonePermNames, decalAmats, decalKinds, shoreAmats, zoneMaterials, constantNames, flagBits, sortLayers, propBytes, colours, slotMisses;
    std::map<std::string, std::set<uint32_t>> missModels;
    std::map<uint32_t, std::map<std::pair<uint32_t, uint64_t>, uint64_t>> placedOf;   // model -> (map, clip) -> placements
    json permRows = json::array();
    std::set<std::tuple<uint32_t, uint32_t, uint64_t>> permSeen;
    auto diff_of = [&](uint32_t fileId, uint64_t token) {   // how the named set differs from the first
        const auto [mi, named] = model_of(fileId, token);
        const cm::Model* base = model_of(fileId, 0).second;
        json d{{"model", fileId}, {"name", cm::labelName64(token)}, {"found", named->permutation == token}, {"first", base->permutations.empty() ? "" : cm::labelName64(base->permutations[0])},
               {"materials", {base->materials.size(), named->materials.size()}}};
        size_t amat = 0, tex = 0, konst = 0;
        for (size_t i = 0; i < std::min(base->materials.size(), named->materials.size()); ++i) {
            const cm::Material &x = base->materials[i], &y = named->materials[i];
            amat += x.materialFile != y.materialFile;
            tex += x.textureFileIds() != y.textureFileIds();
            konst += !std::equal(x.constants.begin(), x.constants.end(), y.constants.begin(), y.constants.end(),
                                 [](const auto& p, const auto& q) { return p.name == q.name && std::equal(std::begin(p.value), std::end(p.value), std::begin(q.value)); });
        }
        d["otherAmat"] = amat; d["otherTextures"] = tex; d["otherConstants"] = konst;
        return d;
    };

    std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "mapc", 0, false, false, 1000000);
    std::sort(bases.begin(), bases.end());
    size_t maps = 0, failed = 0;
    uint64_t placements = 0;
    for (uint32_t b : bases) {
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        const MftData& e = dat.mft_data_list[b - 1];
        std::vector<uint8_t> data;
        try { data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); }
        catch (...) { ++failed; continue; }
        const std::vector<uint32_t> fids = get_by_file_id(dat, b);
        map = fids.empty() ? 0u : *std::min_element(fids.begin(), fids.end());
        if (only && map != only) continue;
        ++maps;
        try {
            cm::Extractor ex(data, tpl);
            std::set<uint64_t> layered;
            for (const auto& [g, ids] : ex.parseMapLayers().props)   // a value with bit 31 set is no layer id (MapLayers.cs)
                if (g && std::any_of(ids.begin(), ids.end(), [](uint32_t id) { return !(id >> 31); })) layered.insert(g);
            uint64_t baseGuid = 0; bool baseColour = false;
            for (const auto& p : ex.parseMapProps()) {
                ++placements;
                add("placement", p.fileId);
                ++placedOf[p.fileId][{map, p.animSequence}];
                const bool colour = std::any_of(p.color, p.color + 4, [](uint8_t c) { return c != 0x80; }) && std::any_of(p.color, p.color + 4, [](uint8_t c) { return c != 0; });
                if (p.group == "propInstanceArray") {
                    if (!p.guid || p.guid != baseGuid) { baseGuid = p.guid; baseColour = colour; }   // the base comes first
                    else if (baseColour) add("colour of the instances' base", p.fileId);
                }
                if (colour) {
                    add("colour", p.fileId);
                    if (reads_model_color(p.fileId)) {
                        add("colour, a shader reads it", p.fileId);
                        char hex[9];
                        std::snprintf(hex, sizeof hex, "%02x%02x%02x%02x", p.color[0], p.color[1], p.color[2], p.color[3]);
                        ++colours[std::to_string(p.fileId) + " " + hex];
                    }
                }
                if (p.guid && layered.count(p.guid)) add("layers (festival, story)", p.fileId);
                if (cm::Extractor::MapProp q = p; q.flags & 0x10000 && (q.lod1 || q.lod2)) add("LOD distances", p.fileId);
                if (p.animSequence) add("clip", p.fileId);
                if (p.sortLayer) { add("sortLayer", p.fileId); ++sortLayers[std::to_string(p.sortLayer)]; }
                if (p.byteValue) { add("byte", p.fileId); ++propBytes[std::to_string(p.byteValue)]; }
                if (p.layerMask) add("layerMask", p.fileId);
                for (int k = 0; k < 32; ++k) if (p.flags >> k & 1) ++flagBits[std::to_string(k)];
                if (p.permutation) {
                    add("permutation", p.fileId);
                    ++permNames[cm::labelName64(p.permutation)];
                    if (permSeen.insert({map, p.fileId, p.permutation}).second) { json d = diff_of(p.fileId, p.permutation); d["map"] = map; permRows.push_back(std::move(d)); }
                }
                if (std::any_of(p.blit, p.blit + 8, [](uint32_t f) { return f != 0; })) {
                    add("textures", p.fileId);
                    const cm::Model* m = model_of(p.fileId, 0).second;
                    bool hit = false, same = false, amats = false;
                    for (const cm::Material& mat : m->materials)
                        for (const cm::MatTexture& t : mat.textures)
                            if (t.blitId) {
                                const std::string n = cm::detokenizeName64(t.blitId);
                                for (int k = 0; k < 7; ++k)
                                    if (n == cw::kPropBlitSlots[k] && p.blit[k]) (p.blit[k] == t.fileId ? same : hit) = true;
                            }
                    if (hit) {
                        add("textures, a slot takes one", p.fileId);
                        // The same file in a texture entry without a slot name: does it change too?
                        for (const cm::Material& mat : m->materials)
                            for (const cm::MatTexture& t : mat.textures)
                                if (t.blitId && !amats)
                                    for (const cm::Material& o : m->materials)
                                        for (const cm::MatTexture& u : o.textures) amats = amats || (!u.blitId && u.fileId == t.fileId && u.fileId);
                        if (amats) add("textures, the model has the same file outside a slot", p.fileId);
                    } else {
                        add(same ? "textures, the model's own again" : "textures, no slot for them", p.fileId);
                        if (!same) {   // the slots it fills and the names the model has
                            std::string s;
                            for (int k = 0; k < 7; ++k) if (p.blit[k]) s += (s.empty() ? "" : "+") + std::string(cw::kPropBlitSlots[k]);
                            std::set<std::string> has;
                            for (const cm::Material& mat : m->materials) for (const cm::MatTexture& t : mat.textures) if (t.blitId) has.insert(cm::labelName64(t.blitId));
                            s += " / model:";
                            for (const std::string& n : has) s += " " + n;
                            if (m->permutations.size() > 1) s += " (more permutations)";
                            ++slotMisses[s];
                            if (missModels[s].size() < 5) missModels[s].insert(p.fileId);
                        }
                    }
                }
                if (!p.constants.empty()) {
                    add("constants", p.fileId);
                    for (const auto& c : p.constants) ++constantNames[cm::decodeToken23(c.token)];
                }
            }
            const auto z = ex.parseZon2();
            for (const auto& d : z.defs)
                for (const auto& L : d.layers) {
                    const uint32_t m0 = L.models.empty() ? 0 : L.models[0].fileId;
                    add("zone layer", m0);
                    if (L.materialFileId) { add("zone layer material", m0); ++zoneMaterials[std::to_string(L.materialFileId)]; }
                    bool hsl = false, off = false;
                    for (const auto& r : L.hslRanges) hsl = hsl || r[0] || r[1];
                    if (hsl) add("zone layer hslRanges", m0);
                    auto model = [&](const auto& M) {
                        off = off || M.hslOffset[0] || M.hslOffset[1] || M.hslOffset[2];
                        if (M.permutation) {
                            add("zone model permutation", M.fileId);
                            ++zonePermNames[cm::labelName64(M.permutation)];
                            if (permSeen.insert({map, M.fileId, M.permutation}).second) { json q = diff_of(M.fileId, M.permutation); q["map"] = map; q["zone"] = true; permRows.push_back(std::move(q)); }
                        }
                    };
                    for (const auto& M : L.models) model(M);
                    if (L.hasSubModel) { add("zone layer subModel", L.subModel.fileId); model(L.subModel); }
                    if (off) add("zone layer hslOffset", m0);
                }
            for (const auto& d : ex.parseMapDecals().decals) {
                add("decal", 0);
                if (!d.propIds.empty()) add("decal, on props", 0);
                if (!d.positions.empty()) add("decal, with its own mesh", 0);
                if (!d.constants.empty()) add("decal, with constants", 0);
                if (d.animTranslation[0] || d.animTranslation[1] || d.animRotation || d.animScaleSpeed[0] || d.animScaleSpeed[1]) add("decal, moving texture", 0);
                ++decalAmats[std::to_string(d.material)];
                ++decalKinds["projection " + std::to_string(d.projection) + " flags " + std::to_string(d.flags)];
            }
            for (const auto& c : ex.parseShore().chains) { add("shore strip", 0); ++shoreAmats[std::to_string(c.materialFileId)]; }
        } catch (const std::exception&) { ++failed; }
    }
    // The parts of the placed models: far stand-ins beside the real meshes, meshes a clip's keys hide, cloth.
    {
        std::string tplError;
        if (!castlemist::tpl::load_from_file(need(a, "template"), tplError)) fail(tplError);
        std::vector<uint32_t> ids;
        for (const auto& [id, _] : placedOf) ids.push_back(id);
        std::atomic<size_t> next{0};
        std::mutex mu;
        std::vector<std::thread> pool;
        for (int w = 0; w < 8; ++w)
            pool.emplace_back([&] {
                for (size_t i; (i = next.fetch_add(1)) < ids.size();) {
                    const uint32_t id = ids[i];
                    const auto& placed = placedOf.at(id);
                    bool ordinary = false, standIn = false, vis = false, cloth = false;
                    try {
                        const std::vector<uint8_t> d = bytes_of_file(id);
                        if (d.empty()) continue;
                        cm::Extractor ex(d, tpl);
                        for (const cm::GeosetRaw& g : ex.extractGeosetsRaw()) {
                            const bool s = castlemist::extract::mesh_flags_lod_proxy(g.flags);
                            (s ? standIn : ordinary) = true;
                            vis = vis || (!s && g.visBone);
                        }
                    } catch (...) { continue; }
                    std::map<uint64_t, bool> hides;   // clip -> some real mesh is hidden at its start
                    {
                        std::shared_ptr<ModelPreview> pv;
                        try { pv = load_model_by_fileid(dat, id, ModelLoadOptions{false, false}); } catch (...) {}
                        if (!pv) continue;
                        cloth = !pv->clothPieces.empty();
                        castlemist::extract::PartVisibility parts;
                        for (const ModelMeshCPU& m : pv->meshes) parts.add(0, m.visBone, castlemist::extract::mesh_is_lod_proxy(m));
                        parts.set_clips(pv->animClipVis, castlemist::extract::rest_visibility_clip(pv->animClips.size(), [&](size_t c) { return pv->animClips[c].name; }));
                        for (const auto& [key, n] : placed) {
                            if (hides.count(key.second)) continue;
                            parts.update(castlemist::world::resolve_prop_clip(pv->animClipTokens, key.second), 0.0f);
                            bool h = false;
                            for (size_t m = 0; m < pv->meshes.size(); ++m) h = h || (!parts.shown(m) && !castlemist::extract::mesh_is_lod_proxy(pv->meshes[m]));
                            hides[key.second] = h;
                        }
                    }
                    const std::lock_guard<std::mutex> lock(mu);
                    for (const auto& [key, n] : placed) {
                        map = key.first;
                        if (ordinary && standIn) add("model with a far stand-in beside its meshes", id, n);
                        if (cloth) add("model with cloth", id, n);
                        if (!ordinary && !standIn) add(cloth ? "model of cloth only" : "model with no mesh (effects, sounds)", id, n);
                        if (vis) add("model with parts a clip shows and hides", id, n);
                        if (const auto h = hides.find(key.second); h != hides.end() && h->second) add("a part is hidden at the start of its clip", id, n);
                    }
                }
            });
        for (std::thread& t : pool) t.join();
    }
    json kj = json::object();
    for (const auto& [name, k] : kinds) {
        std::vector<std::pair<uint64_t, uint32_t>> top;
        for (const auto& [m, n] : k.perMap) top.push_back({n, m});
        std::sort(top.rbegin(), top.rend());
        json t = json::array();
        for (size_t i = 0; i < top.size() && i < examples; ++i) t.push_back({top[i].second, top[i].first});
        std::vector<std::pair<uint64_t, uint32_t>> byUse;
        for (const auto& [m, n] : k.models) byUse.push_back({n, m});
        std::sort(byUse.rbegin(), byUse.rend());
        json tm = json::array();
        for (size_t i = 0; i < byUse.size() && i < examples; ++i) tm.push_back({byUse[i].second, byUse[i].first});
        kj[name] = {{"maps", k.maps.size()}, {"uses", k.uses}, {"models", k.models.size()}, {"topMaps", std::move(t)}, {"topModels", std::move(tm)}};
    }
    emit({{"ok", true}, {"maps", maps}, {"failed", failed}, {"placements", placements}, {"kinds", std::move(kj)},
          {"permutationNames", count_json(permNames)}, {"zonePermutationNames", count_json(zonePermNames)}, {"permutations", std::move(permRows)},
          {"zoneMaterials", count_json(zoneMaterials)}, {"decalMaterials", count_json(decalAmats)}, {"decalKinds", count_json(decalKinds)},
          {"shoreMaterials", count_json(shoreAmats)}, {"constantNames", count_json(constantNames)}, {"flagBits", count_json(flagBits)},
          {"sortLayers", count_json(sortLayers)}, {"propBytes", count_json(propBytes)}, {"colours", count_json(colours)}, {"slotMisses", count_json(slotMisses)}, {"slotMissModels", count_json(missModels)}});
}

/// The colour layers of a material file in one line: "0 | 2 by 2.a:2a 6.r:a | up 7 by 7.a:2a", or why there are none.
std::string layer_rule_text(const MaterialBlendWords::Word& w) {
    if (!w.layers) return "not read";
    if (!w.layers->why.empty()) return "- " + w.layers->why;
    std::string s;
    for (const auto& l : w.layers->layers) {
        s += (s.empty() ? "" : " | ") + std::string(l.facing ? "up " : "") + std::to_string(l.texture);
        for (size_t i = 0; i < l.weight.size(); ++i)
            s += (i ? " " : " by ") + std::to_string(l.weight[i].texture) + "." + "rgba"[l.weight[i].channel] + ":" + castlemist::extract::layer_curve_name(l.weight[i].curve);
        for (const std::string& c : l.scale) s += " " + c;
        for (const std::string& c : l.tints) s += " tint " + c + (l.gain > 1 ? "x2" : "");
        for (const auto& t : l.times) s += " x2 " + std::to_string(t.texture) + (t.fade.empty() ? "" : "(" + t.fade + ")");
        if (l.modelColor) s += " x ModelColor";
    }
    for (const auto& [t, by] : w.layers->uvScale) s += " (uv " + std::to_string(t) + " x " + by + ")";
    return s;
}

// map-layers --dat D [--template T --index I --map M]: the texture slots of every material on the objects the maps place,
// one row per (AMAT, slots): placements, models, maps, how much surface they cover, and the colour layer the Map Window
// and the exports lay over the first texture (docs/research/gw2-map-layers.md).
void cmd_map_layers(const Args& a) {
    namespace cm = castlemist::model;
    namespace eg = castlemist::exportgltf;
    std::string tplError;
    if (has(a, "template") && !castlemist::tpl::load_from_file(utf8_arg("--template"), tplError)) fail(tplError);
    const auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) fail("no template: pass --template");
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const uint32_t only = has(a, "map") ? id_arg(a, "map") : 0;   // one map's fileId

    struct Placed { uint64_t n = 0; double scale2 = 0; std::set<uint32_t> maps; };
    std::map<std::pair<uint32_t, uint64_t>, Placed> placed;   // (model, permutation)
    size_t maps = 0, failed = 0;
    uint64_t placements = 0;
    for (uint32_t b : castlemist::db::query_base_ids("", "mapc", 0, false, false, 1000000)) {
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        const std::vector<uint32_t> fids = get_by_file_id(dat, b);
        const uint32_t map = fids.empty() ? 0u : *std::min_element(fids.begin(), fids.end());
        if (only && map != only) continue;
        ++maps;
        try {
            const MftData& e = dat.mft_data_list[b - 1];
            const std::vector<uint8_t> data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag);
            for (const auto& p : cm::Extractor(data, *tpl).parseMapProps()) {
                Placed& x = placed[{p.fileId, p.permutation}];
                ++x.n; ++placements;
                x.scale2 += static_cast<double>(p.scale) * p.scale;
                x.maps.insert(map);
            }
        } catch (const std::exception&) { ++failed; }
    }

    struct Row { uint64_t uses = 0; double area = 0; std::set<uint32_t> models, maps; std::map<uint32_t, double> top; json layer; };
    std::map<std::pair<uint32_t, std::string>, Row> rows;
    std::vector<std::pair<std::pair<uint32_t, uint64_t>, const Placed*>> work;
    for (const auto& [k, v] : placed) work.push_back({k, &v});
    std::atomic<size_t> next{0};
    std::mutex mu;
    MaterialBlendWords words;
    std::vector<std::thread> pool;
    for (int w = 0; w < 8; ++w)
        pool.emplace_back([&] {
            for (size_t i; (i = next.fetch_add(1)) < work.size();) {
                const auto& [key, pl] = work[i];
                std::shared_ptr<ModelPreview> pv;
                ModelLoadOptions o{false, false};
                o.permutation = key.second;
                o.blendWords = &words;
                try { pv = load_model_by_fileid(dat, key.first, o); } catch (...) {}
                if (!pv) continue;
                std::vector<double> area(pv->materials.size(), 0.0);
                for (const ModelMeshCPU& m : pv->meshes) {
                    if (m.materialIndex >= area.size() || castlemist::extract::mesh_is_lod_proxy(m)) continue;
                    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
                        const GVertex *p = &m.vertices[m.indices[t]], *q = &m.vertices[m.indices[t + 1]], *r = &m.vertices[m.indices[t + 2]];
                        const double u[3] = {q->px - p->px, q->py - p->py, q->pz - p->pz}, v[3] = {r->px - p->px, r->py - p->py, r->pz - p->pz};
                        const double c[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                        area[m.materialIndex] += 0.5 * std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
                    }
                }
                std::map<std::pair<uint32_t, std::string>, std::pair<double, json>> mine;
                for (size_t k = 0; k < area.size(); ++k) {
                    if (!(area[k] > 0) || !std::isfinite(area[k])) continue;
                    const ModelMaterialCPU& mat = pv->materials[k];
                    std::string slots = mat.diffuseTex >= 0 ? "diffuse" + std::to_string(mat.diffuseUv) : "";
                    for (const auto& x : mat.extraTextures) slots += (slots.empty() ? "" : " ") + (x.role.empty() ? "?" : x.role) + std::to_string(x.uvIndex);
                    auto& r = mine[{mat.materialFile, slots}];
                    r.first += area[k];
                    if (!r.second.is_null()) continue;
                    const eg::ProfileMatch pm = eg::profile_match(mat, mat.blendWord.value_or(0));
                    r.second = {{"profile", pm.p->name}, {"how", eg::profile_how_name(pm.how)}, {"decalMode", eg::profile_field_value(*pm.p, "decalMode")},
                                {"decalMask", pm.p->decalMaskRole}, {"projector", pm.p->projectorRole}, {"interior", pm.p->interiorRole},
                                {"layers", layer_rule_text(words.get(dat, mat.materialFile, 0))}, {"used", !mat.colorLayers.empty()},
                                {"blends", mat.blendWord && ((*mat.blendWord >> 12) & 0xffffu)}};
                }
                const std::lock_guard<std::mutex> lock(mu);
                for (auto& [k, v] : mine) {
                    Row& r = rows[k];
                    r.uses += pl->n;
                    r.area += v.first * pl->scale2;
                    r.models.insert(key.first);
                    r.maps.insert(pl->maps.begin(), pl->maps.end());
                    r.top[key.first] += v.first * pl->scale2;
                    if (r.layer.is_null()) r.layer = std::move(v.second);
                }
            }
        });
    for (std::thread& t : pool) t.join();
    json out = json::array();
    for (auto& [k, r] : rows) {
        std::vector<std::pair<double, uint32_t>> top;
        for (const auto& [id, x] : r.top) top.push_back({x, id});
        std::sort(top.rbegin(), top.rend());
        json t = json::array();
        for (size_t i = 0; i < top.size() && i < 5; ++i) t.push_back(top[i].second);
        out.push_back({{"amat", k.first}, {"slots", k.second}, {"uses", r.uses}, {"area", r.area}, {"models", r.models.size()},
                       {"maps", r.maps.size()}, {"topModels", std::move(t)}, {"rule", std::move(r.layer)}});
    }
    emit({{"ok", true}, {"maps", maps}, {"failed", failed}, {"placements", placements}, {"materials", std::move(out)}});
}

// fx-sim --dat D --file-id N [--template T --seconds 4 --dt 0.0166667 --seed 1 --frames K --rest-pose]: runs the reference
// particle sim (fxsim) on a model's baked effects; prints its stats, the approximations it ran
// with, and the particles of the last K steps.
void cmd_fx_sim(const Args& a) {
    namespace fs = castlemist::fxsim;
    const float seconds = has(a, "seconds") ? static_cast<float>(to_number(a.at("seconds"))) : 4.0f;
    const float dt = has(a, "dt") ? static_cast<float>(to_number(a.at("dt"))) : 1.0f / 60.0f;
    const uint32_t seed = has(a, "seed") ? static_cast<uint32_t>(to_u64(a.at("seed"))) : 1u;
    const size_t keep = has(a, "frames") ? to_u64(a.at("frames")) : 0;
    if (!(dt > 0) || !(seconds >= 0) || !std::isfinite(dt) || !std::isfinite(seconds))
        fail("--dt must be a finite number > 0 and --seconds a finite number >= 0");
    if (has(a, "template")) {  // models need it; without --template the usual locations are tried
        std::string err;
        if (!castlemist::tpl::load_from_file(utf8_arg("--template"), err)) fail("template: " + err);
    }
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const uint32_t fid = id_arg(a, "file-id");
    std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, fid, false);
    if (!m) model_not_loaded(fid);
    // --rest-pose: emitters on bones the "zeropose" clip hides spawn nothing (what the app previews show)
    fs::SimInput in = fs::make_input(*m, has(a, "rest-pose") ? fs::Bones::AtRest : fs::Bones::AllVisible);
    fs::Sim sim(in, seed);
    const size_t steps = static_cast<size_t>(std::lround(seconds / dt));
    json frames = json::array();
    double simMs = 0;   // the steps alone, for before / after timings
    size_t peakLive = 0;
    for (size_t i = 0; i < steps; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        sim.step(dt);
        simMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        peakLive = std::max(peakLive, sim.frame().particles.size());
        if (i + keep < steps) continue;
        json ps = json::array();
        for (const fs::Particle& p : sim.frame().particles)
            ps.push_back({{"e", p.emitter}, {"pos", {p.pos.x, p.pos.y, p.pos.z}}, {"vel", {p.vel.x, p.vel.y, p.vel.z}}, {"age", p.age},
                          {"size", {p.size[0], p.size[1]}}, {"rgba", {p.colour[0], p.colour[1], p.colour[2], p.colour[3]}},
                          {"rot", p.rotation}, {"uv", {p.uv[0], p.uv[1], p.uv[2], p.uv[3]}}});
        frames.push_back({{"time", sim.frame().time}, {"particles", std::move(ps)}});
    }
    json info = json::array();
    std::vector<castlemist::granny::PoseBone> poseBones(m->joints.size());
    for (size_t i = 0; i < m->joints.size(); ++i) {
        poseBones[i].parent = m->joints[i].parent;
        poseBones[i].localPos = m->joints[i].localPos;
        poseBones[i].localQuat = m->joints[i].localQuat;
        poseBones[i].localScale = m->joints[i].localScale;
    }
    std::vector<castlemist::granny::PoseXform> bindPose;
    castlemist::granny::composePose(poseBones, nullptr, 0, bindPose);
    for (const fs::EmitterIn& ei : in.emitters) {
        const ParticleEmitterCPU& e = ei.e;
        info.push_back({{"cloud", ei.cloud}, {"alignmentType", e.alignmentType},
                        {"alignmentCase", castlemist::fx::plane_alignment_case(e.alignmentType)},
                        {"flags", e.flags}, {"emitterFlags", e.emitterFlags}, {"spawnShape", e.spawnShape},
                        {"scaleInitial", {{e.scaleInitial[0][0], e.scaleInitial[0][1]}, {e.scaleInitial[1][0], e.scaleInitial[1][1]}}},
                        {"scaleChange", {{e.scaleChange[0][0], e.scaleChange[0][1]}, {e.scaleChange[1][0], e.scaleChange[1][1]}}},
                        {"hasTransform", e.hasTransform}, {"joint", std::vector<float>(ei.joint, ei.joint + 9)},
                        {"origin", {ei.origin.x, ei.origin.y, ei.origin.z}}, {"spawnRadius", {e.spawnRadius[0], e.spawnRadius[1]}}});
        json& last = info.back();
        last["boneJoint"] = e.boneJoint;
        last["lifetime"] = {e.lifetime[0], e.lifetime[1]};
        for (const char* k : {"velocity", "acceleration"}) {
            const float (*v)[2] = k[0] == 'v' ? e.velocity : e.acceleration;
            last[k] = json::array();
            for (int r = 0; r < 4; ++r) last[k].push_back({v[r][0], v[r][1]});
        }
        if (e.hasTransform) last["transform"] = std::vector<float>(e.transform, e.transform + 12);
        if (ei.cloud >= 0 && static_cast<size_t>(ei.cloud) < in.clouds.size()) {
            const ParticleCloudCPU& c = in.clouds[static_cast<size_t>(ei.cloud)];
            last["cloudBoneJoint"] = c.boneJoint;
            if (c.boneJoint >= 0 && static_cast<size_t>(c.boneJoint) < bindPose.size())
                last["cloudJoint"] = std::vector<float>(bindPose[static_cast<size_t>(c.boneJoint)].lin,
                                                        bindPose[static_cast<size_t>(c.boneJoint)].lin + 9);
            last["cloudVelocity"] = {c.velocity[0], c.velocity[1], c.velocity[2]};
            last["cloudAcceleration"] = {c.acceleration[0], c.acceleration[1], c.acceleration[2]};
        }
    }
    emit({{"ok", true}, {"fileId", fid}, {"emitters", in.emitters.size()}, {"emitterInfo", info}, {"warnings", in.warnings},
          {"simMs", simMs}, {"peakLive", peakLive}, {"restClip", in.restClip},
          {"approximations", sim.approximations()}, {"stats", fs::stats_json(sim.stats())}, {"frames", frames}});
}

// npc-folder --dat D --id N [--look K] [--hide-under-armor] --out DIR [--fbx [--blender exe]]: one NPC's body (its model,
// or a race-body NPC dressed from look K) as a world-model folder DIR/models/<model>/ - glb,
// materials.json, _particles.json and _fxstats.json in the world's frame, as a world export
// writes a model - so the Unity world importer (materials, ParticleEffects) reads it unchanged.
void cmd_npc_folder(const Args& a) {
    namespace fs = std::filesystem;
    const uint32_t id = id_arg(a, "id");   // before the catalogue loads (R8-6)
    castlemist::npc::Catalogue cat = ensure_npc(a);
    const castlemist::npc::NpcRecord* n = cat.find(id);
    if (!n) fail("no npc with id " + std::to_string(id));
    if (has(a, "template")) {
        std::string err;
        if (!castlemist::tpl::load_from_file(utf8_arg("--template"), err)) fail("template: " + err);
    }
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const size_t look = has(a, "look") ? static_cast<size_t>(to_u64(a.at("look"))) : 0;
    castlemist::npc::NpcModel nm = castlemist::npc::npc_model(dat, *n, look, !has(a, "hide-under-armor"));
    if (!nm.model) fail("npc " + std::to_string(id) + " has no body to export");
    const uint32_t key = n->model ? n->model : 0x80000000u + id;   // a dressed body has no model fileId
    const std::string name = n->model ? std::to_string(n->model) : "npc" + std::to_string(id);
    const fs::path out = fs::u8path(utf8_arg("--out").empty() ? need(a, "out") : utf8_arg("--out"));
    const fs::path folder = out / "models" / name;
    fs::create_directories(folder);
    castlemist::exportgltf::VrchatFolderOptions vo;
    vo.gltf.rootMatrix = castlemist::exportgltf::map_to_gltf_root(1.0);
    vo.gltf.uv1CopyToUv4 = true;
    vo.gltf.vertexColors = true;
    vo.gltf.exportLods = true;
    const std::u8string dir = folder.u8string();
    auto r = castlemist::exportgltf::write_vrchat_folder(*nm.model, std::string(dir.begin(), dir.end()), name, key, vo);
    if (!r.ok) fail(r.error.empty() ? std::string("export failed") : r.error);
    bool ok = true;
    json meshNotes = json::array();
    for (const auto& em : nm.model->emitters) {
        if (!em.hasMesh || !em.meshFileId) continue;
        const fs::path mesh = folder / (std::to_string(em.meshFileId) + ".glb");
        if (fs::exists(mesh)) continue;
        if (auto mm = load_model_by_fileid(dat, em.meshFileId)) {
            const std::u8string mp = mesh.u8string();
            auto mr = castlemist::exportgltf::export_model_gltf(*mm, std::string(mp.begin(), mp.end()),
                                                                {.rootRotation = castlemist::exportgltf::kHangingRoot});
            r.missingTextures.insert(r.missingTextures.end(), mr.missingTextures.begin(), mr.missingTextures.end());
            if (!mr.ok) {
                ok = false;
                meshNotes.push_back("emitter mesh " + std::to_string(em.meshFileId) + " failed: " + mr.error);
            }
        }
    }
    json fbx = nullptr;
    if (has(a, "fbx")) {
        std::string log;
        const bool fbxOk = castlemist::ripper::convert_folder_to_fbx(std::string(dir.begin(), dir.end()), log,
                                                                     has(a, "blender") ? a.at("blender") : std::string());
        fbx = {{"ok", fbxOk}, {"log_tail", log.size() > 400 ? log.substr(log.size() - 400) : log}};
        ok = ok && fbxOk;
    }
    json files = json::array();
    for (const auto& f : fs::directory_iterator(folder)) files.push_back(f.path().filename().string());
    json notes = nm.notes;
    for (const auto& n : meshNotes) notes.push_back(n);
    json report{{"ok", ok}, {"npc", id}, {"folder", folder.generic_string()}, {"clips", nm.model->animClips.size()},
                {"emitters", nm.model->emitters.size()}, {"notes", notes}, {"files", files}, {"fbx", fbx}};
    castlemist::exportgltf::add_texture_issues(report, r.missingTextures);
    emit(report);
    if (!ok) std::exit(1);
}

// npc-anim-scan --dat D [--template T]: for every distinct NPC body model, what links it to others:
// its animation-bank imports, external skeleton, joint count and texture fileIds (research: a
// mini and its full-size NPC share a skeleton, a bank or textures).
void cmd_npc_anim_scan(const Args& a) {
    castlemist::npc::Catalogue cat = ensure_npc(a);
    std::filesystem::path tpl_path = has(a, "template") ? std::filesystem::path(utf8_arg("--template"))
        : castlemist::character::find_castlemist_root(exe_dir()) / "dumps" / "packfile" / "gw2_packfile.json";
    std::ifstream tin(tpl_path, std::ios::binary);
    if (!tin) fail("cannot open template: " + tpl_path.string());
    json tpl; tin >> tpl;
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::set<uint32_t> models;
    for (const auto& n : cat.npcs) if (n.model) models.insert(n.model);
    json out = json::array();
    for (uint32_t fid : models) {
        const uint32_t b = get_by_base_id(dat, fid);
        if (!b || b - 1 >= dat.mft_data_list.size()) continue;
        const MftData& e = dat.mft_data_list[b - 1];
        try {
            std::vector<uint8_t> data = decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag);
            if (data.size() < 16 || data[0] != 'P' || data[1] != 'F') continue;
            castlemist::model::Model m = castlemist::model::Extractor(data, tpl).extract();
            json imports = json::array();
            for (const auto& im : m.anim.imports) imports.push_back(im.fileId);
            std::set<uint32_t> tex;
            for (const auto& mat : m.materials)
                for (const auto& t : mat.textures) if (t.fileId) tex.insert(t.fileId);
            size_t tris = 0;
            for (const auto& mesh : m.meshes) tris += mesh.indices.size() / 3;
            const castlemist::fxsim::ModelFeatures f = castlemist::fxsim::summarize(m);
            out.push_back({{"model", fid}, {"imports", imports}, {"skeleton", m.skeleton.externalRef},
                           {"joints", m.skeleton.bones.size()}, {"meshes", m.meshes.size()}, {"triangles", tris},
                           {"clouds", f.clouds}, {"emitters", f.emitters}, {"streaks", f.streaks},
                           {"lights", f.lights}, {"bolts", f.lightning},
                           {"textures", std::vector<uint32_t>(tex.begin(), tex.end())}});
        } catch (...) {
        }
    }
    emit({{"ok", true}, {"models", out}});
}

// The NPC catalogue: --model F (body model fileId), --race R, --limit N (default 100).
void cmd_npc_list(const Args& a) {
    castlemist::npc::Catalogue cat = ensure_npc(a);
    const size_t limit = has(a, "limit") ? static_cast<size_t>(to_u64(a.at("limit"))) : 100;
    const bool by_model = has(a, "model");
    const uint32_t model = by_model ? id_arg(a, "model") : 0;
    const std::string race = has(a, "race") ? a.at("race") : std::string();
    json npcs = json::array();
    for (const auto& n : cat.npcs) {
        if (npcs.size() >= limit) break;
        if (by_model && n.model != model) continue;
        // "charr" is both of them; the data says charrmale and charrfemale.
        if (has(a, "race") && !same_word(n.race, race) && !same_word(n.race, race + "male") &&
            !same_word(n.race, race + "female"))
            continue;
        npcs.push_back(npc_json(n));
    }
    const castlemist::npc::Coverage c = cat.coverage();
    emit({{"ok", true},
          {"coverage", {{"npcs", c.npcs}, {"with_model", c.with_model}, {"with_race", c.with_race},
                        {"with_weapons", c.with_weapons}, {"with_skills", c.with_skills}}},
          {"warnings", cat.warnings}, {"npcs", npcs}});
}

// One NPC, plus its body model's animation clips (needs --dat).
void cmd_npc_show(const Args& a) {
    const uint32_t id = id_arg(a, "id");   // before the catalogue loads (R8-6)
    castlemist::npc::Catalogue cat = ensure_npc(a);
    const castlemist::npc::NpcRecord* n = cat.find(id);
    if (!n) fail("no npc with id " + std::to_string(id));
    json j = npc_json(*n);
    json clips = json::array();
    if (n->model && !has(a, "dat")) {
        j["clips_note"] = "pass --dat to list clips";
    } else if (n->model) {
        Gw2Dat dat;
        load_cli_dat(dat, a.at("dat"));
        if (auto pv = load_model_by_fileid(dat, n->model))
            for (const auto& c : pv->animClips)
                clips.push_back({{"name", c.name}, {"group", castlemist::npc::clip_group(c.name)},
                                 {"prefix", castlemist::npc::clip_prefix(c.name)}, {"duration", c.duration}});
    }
    // The first look (or --look N) mapped onto Character Ripper inputs.
    if (!n->looks.empty() && !has(a, "dat")) {
        j["assembly"] = {{"error", "pass --dat to map the look"}};
    } else if (!n->looks.empty()) {
        Gw2Dat dat;
        load_cli_dat(dat, a.at("dat"));
        const size_t li = has(a, "look") ? static_cast<size_t>(to_u64(a.at("look"))) : 0;
        if (auto comp = castlemist::ripper::load_composite(dat)) {
            std::string why;
            if (auto as = castlemist::npc::npc_assembly(*n, li, *comp, &why)) {
                json pieces = json::array();
                for (const auto& p : as->manifest.pieces)
                    pieces.push_back({{"slot", p.slot}, {"token", castlemist::npc::decode_token(p.skin_token)}});
                j["assembly"] = {{"look", li}, {"race", as->manifest.race}, {"gender", as->manifest.gender},
                                 {"pieces", pieces}, {"face", as->options.face}, {"hair", as->options.hair},
                                 {"ears", as->options.ears}, {"beard", as->options.beard}, {"skin_style", as->options.skin_style},
                                 {"skinTint", as->options.skin_tint ? json::array({as->options.skin_tint->brightness, as->options.skin_tint->contrast,
                                                                                   as->options.skin_tint->hue, as->options.skin_tint->saturation,
                                                                                   as->options.skin_tint->lightness}) : json()},
                                 {"physique", as->options.physique}, {"notes", as->notes}};
            } else {
                j["assembly"] = {{"look", li}, {"error", why}};
            }
        } else {
            j["assembly"] = {{"error", "no Composite in the dat"}};
        }
    }
    j["ok"] = true;
    if (!j.contains("clips_note")) j["clips"] = clips;
    emit(j);
}

// Export one NPC (--id N) to --out-dir D: body.glb (race-body NPCs dressed from look --look N, default 0), weapon_<slot>.glb, manifest.json (needs --dat).
void cmd_npc_export(const Args& a) {
    const uint32_t id = id_arg(a, "id");   // before the catalogue loads (R8-6)
    castlemist::npc::Catalogue cat = ensure_npc(a);
    need(a, "out-dir");
    const castlemist::npc::NpcRecord* n = cat.find(id);
    if (!n) fail("no npc with id " + std::to_string(id));
    castlemist::npc::ExportOptions opt;
    opt.hide_covered_body = has(a, "hide-under-armor");
    if (has(a, "look")) opt.look = static_cast<size_t>(to_u64(a.at("look")));
    if (!n->looks.empty() && opt.look >= n->looks.size())
        fail("npc " + std::to_string(id) + " has " + std::to_string(n->looks.size()) + " look(s); --look " +
             std::to_string(opt.look) + " is out of range");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    castlemist::npc::ExportResult r =
        castlemist::npc::export_npc(dat, *n, std::filesystem::path(utf8_arg("--out-dir")), opt);
    json report{{"ok", r.ok}, {"folder", r.folder.generic_string()}, {"files", r.files}, {"notes", r.notes}};
    castlemist::exportgltf::add_texture_issues(report, r.missingTextures);
    emit(report);
    if (!r.ok) std::exit(1);
}

// What the NPC catalogue's "Open model" shows: the body model, or a race-body NPC dressed from look --look (default 0).
void cmd_npc_model(const Args& a) {
    const uint32_t id = id_arg(a, "id");   // before the catalogue loads (R8-6)
    castlemist::npc::Catalogue cat = ensure_npc(a);
    const castlemist::npc::NpcRecord* n = cat.find(id);
    if (!n) fail("no npc with id " + std::to_string(id));
    const size_t look = has(a, "look") ? static_cast<size_t>(to_u64(a.at("look"))) : 0;
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    castlemist::npc::NpcModel m = castlemist::npc::npc_model(dat, *n, look);
    json out = {{"ok", m.model != nullptr}, {"notes", m.notes}};
    if (m.model) {
        size_t verts = 0;
        for (const auto& mesh : m.model->meshes) verts += mesh.vertices.size();
        out["meshes"] = m.model->meshes.size();
        out["vertices"] = verts;
        out["textures"] = m.model->textures.size();
        out["joints"] = m.model->joints.size();
        out["clips"] = m.model->animClips.size();
    }
    emit(out);
    if (!m.model) std::exit(1);
}

// Research: one model's rig and animations, by --file-id (works for skeleton-only files too).
// --material-anims adds each clip's uvAnims / constAnims sampled over it and each material's
// uvAnimBindings (clip_material_anim.h).
void cmd_clips(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const uint32_t fid = id_arg(a, "file-id");
    std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, fid);
    if (!m) model_not_loaded(fid);
    json names = json::array();
    for (const auto& c : m->animClips) {
        json e{{"name", c.name}, {"duration", c.duration}};
        if (has(a, "placement")) {   // track group 0's InitialPlacement / AccumulationFlags (granny_anim.hpp)
            e["placementFlags"] = c.placementFlags;
            e["placementPos"] = {c.placementPos[0], c.placementPos[1], c.placementPos[2]};
            e["placementQuat"] = {c.placementQuat[0], c.placementQuat[1], c.placementQuat[2], c.placementQuat[3]};
            e["accumulationFlags"] = c.accumulationFlags;
            e["loopTranslation"] = {c.loopTranslation[0], c.loopTranslation[1], c.loopTranslation[2]};
        }
        if (has(a, "material-anims")) {   // the clip's uvAnims / matConstAnims, sampled at 0, 1/4 .. 1 of it
            const size_t ci = names.size();
            // Read as the renderers read it (extract::sample_clip_track): a spline that ends
            // before its clip holds its last knot's value there instead of extrapolating.
            auto samples = [&](bool hasTrack, const castlemist::granny::Curve& cv, const float* init) {
                json out = json::array();
                for (int q = 0; q <= 4; ++q) {
                    const float t = c.duration * static_cast<float>(q) / 4.0f;
                    float v[4];
                    castlemist::extract::sample_clip_track(hasTrack, cv, init, t, v);
                    out.push_back({t, v[0], v[1], v[2], v[3]});
                }
                return out;
            };
            json uvs = json::array(), consts = json::array();
            if (ci < m->animClipUvs.size())
                for (const auto& u : m->animClipUvs[ci])
                    uvs.push_back({{"uvAnimId", u.uvAnimId}, {"type", u.type},
                                   {"initial", {u.initial[0], u.initial[1], u.initial[2], u.initial[3]}},
                                   {"track", u.hasTrack}, {"dim", u.curve.dim},
                                   {"samples", samples(u.hasTrack, u.curve, u.initial)}});
            if (ci < m->animClipConsts.size())
                for (const auto& k : m->animClipConsts[ci])
                    consts.push_back({{"materialId", k.materialId},
                                      {"constant", castlemist::model::decodeToken23(k.constToken)},
                                      {"initial", {k.initial[0], k.initial[1], k.initial[2], k.initial[3]}},
                                      {"track", k.hasTrack}, {"dim", k.curve.dim},
                                      {"samples", samples(k.hasTrack, k.curve, k.initial)}});
            e["uvAnims"] = std::move(uvs);
            e["constAnims"] = std::move(consts);
        }
        names.push_back(e);
    }
    json out{{"ok", true}, {"joints", m->joints.size()}, {"meshes", m->meshes.size()}, {"clips", m->animClips.size()},
             {"clip_tokens", m->animationTokens.size()},
             {"imports", m->animationImports}, {"animation_model_ref", m->animationModelRef},
             {"external_skeleton", m->externalSkeletonRef}, {"clip_names", names}};
    // Only with --material-anims: a caller can tell the report was asked for by the key.
    if (has(a, "material-anims")) {
        json matAnims = json::array();
        for (const auto& mt : m->materials) {
            json b = json::array();
            for (const auto& x : mt.uvAnimBindings) {
                // The bound UV set's extent over this material's meshes: where its texels sit at
                // rest. Missing (null, "vertices": 0) when no mesh of the material has a vertex,
                // or when the set is past UV7, which no TexTransform reaches (the renderers skip it).
                const bool reachable = x.uvIndex < castlemist::extract::kClipUvSets;
                float lo[2] = {0, 0}, hi[2] = {0, 0};
                size_t measured = 0;
                for (const auto& me : m->meshes) {
                    if (!reachable) break;
                    if (me.materialIndex >= m->materials.size() || m->materials[me.materialIndex].index != mt.index) continue;
                    for (const auto& v : me.vertices) {
                        const float uu = x.uvIndex == 0 ? v.u : v.uv1[x.uvIndex - 1][0];
                        const float vv = x.uvIndex == 0 ? v.v : v.uv1[x.uvIndex - 1][1];
                        if (measured++ == 0) { lo[0] = hi[0] = uu; lo[1] = hi[1] = vv; continue; }
                        lo[0] = std::min(lo[0], uu); hi[0] = std::max(hi[0], uu);
                        lo[1] = std::min(lo[1], vv); hi[1] = std::max(hi[1], vv);
                    }
                }
                json e{{"uv", x.uvIndex}, {"uvAnimId", x.uvAnimId}, {"vertices", measured}};
                e["uRange"] = measured ? json{lo[0], hi[0]} : json(nullptr);
                e["vRange"] = measured ? json{lo[1], hi[1]} : json(nullptr);
                if (!reachable) e["outOfRange"] = true;
                b.push_back(std::move(e));
            }
            matAnims.push_back({{"index", mt.index}, {"materialId", mt.materialId}, {"uvAnimBindings", std::move(b)}});
        }
        out["materialUvAnims"] = std::move(matAnims);
    }
    emit(out);
}

// Names the minipet characters from the public GW2 API (/v2/minis; goes online, no key) and re-saves the cache.
void cmd_npc_names(const Args& a) {
    namespace npc = castlemist::npc;
    npc::Catalogue cat = ensure_npc(a);
    if (cat.npcs.empty()) fail("no npc catalogue; build it first");
    const std::vector<uint32_t> ids = npc::minipet_ids(cat);
    castlemist::character::WinHttpClient http;
    castlemist::character::Gw2Api api(http, "");
    const size_t named = npc::apply_names(cat, api.names("minis", ids));
    std::filesystem::path cache = npc_cache_path(a);
    if (!npc::save(cat, cache)) fail("could not write " + cache.string());
    emit({{"ok", true}, {"minipets", ids.size()}, {"named", named}});
}

// What uses a file: the content objects that list --file-id (or --base-id's
// fileIds) as an asset, each with its chat link and the items that grant it.
// gameText is the name in the game's own text; professions and picture (a specialization's) as content_professions.h. --names adds display names from the public GW2 API (goes online, no key).
// similar <base id>: the models like one model (extract/model_similar.h), from the index alone.
void cmd_similar(const Args& a) {
    namespace ex = castlemist::extract;
    if (!has(a, "base-id")) fail("give the model's base id: gw2dat_cli similar 226317");
    const uint32_t base = id_arg(a, "base-id");
    const size_t max = has(a, "max") ? static_cast<size_t>(to_u64(a.at("max"))) : 50;
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index: pass --index, a complete one of this archive");
    // Without --dat the index answers for the archive it was made from.
    if (!has(a, "dat")) castlemist::db::bind_archive(castlemist::db::connection_state().revision);
    const ex::SimilarAnswer r = ex::similar_models(base, max);
    if (r.state != ex::SimilarAnswer::Ready) fail(r.why);
    json models = json::array(), found = json::object();
    for (int k = 0; k < ex::kSimilarKinds; ++k)
        found[ex::similar_word(static_cast<ex::SimilarKind>(k))] = r.found[static_cast<size_t>(k)];
    for (const ex::SimilarModel& m : r.models)
        models.push_back({{"baseId", m.base_id}, {"fileId", m.file_id}, {"kind", ex::similar_word(m.kind)},
                          {"text", ex::similar_text(m)}, {"older", m.older}, {"meshes", m.meshes},
                          {"sharedMeshes", m.shared_meshes}, {"points", std::round(double(m.points) * 100) / 100},
                          {"spread", std::round(double(m.spread) * 1000) / 1000}});
    emit({{"ok", true}, {"baseId", base}, {"total", r.total}, {"found", found}, {"models", models}});
}

void cmd_users(const Args& a) {  // --sample-type T: the first few files of type T instead
    namespace cmap = castlemist::cmap;
    // Ids first (R8-6): a malformed one fails before the content map is read.
    const bool byContent = has(a, "content-type");
    const uint32_t contentType = byContent ? id_arg(a, "content-type") : 0;
    const uint32_t contentId = byContent ? id_arg(a, "content-id") : 0;
    const uint32_t sampleType = has(a, "sample-type") ? id_arg(a, "sample-type") : 0;
    ensure_cmap(a);
    if (!cmap::built()) fail("no content map: pass --cmap, or --dat with an index DB");
    if (byContent) {  // the reverse: the files one content object uses
        json files = json::array();
        for (uint32_t f : cmap::resolve_all(contentType, contentId))
            files.push_back(f);
        emit({{"ok", true}, {"fileIds", files}});
        return;
    }
    std::vector<uint32_t> fids;
    if (has(a, "file-id")) fids.push_back(id_arg(a, "file-id"));
    if (has(a, "base-id")) {
        Gw2Dat dat;
        load_cli_dat(dat, need(a, "dat"));
        fids = get_by_file_id(dat, id_arg(a, "base-id"));
    }
    if (has(a, "sample-type")) {
        // Research aid: the first fileIds (by id) used by objects of one content type.
        const uint32_t type = sampleType;
        for (uint32_t f = 1; f < 4000000 && fids.size() < 8; ++f)
            for (const cmap::ContentRef& r : cmap::users_of(f))
                if (r.type == type) { fids.push_back(f); break; }
    }
    if (fids.empty()) fail("pass --file-id N, --sample-type T, or --base-id N with --dat");

    std::vector<cmap::ContentRef> refs;
    for (uint32_t f : fids)
        for (const cmap::ContentRef& r : cmap::users_of(f)) {
            refs.push_back(r);
            for (const cmap::ContentRef& g : cmap::granted_by(r.type, r.id)) refs.push_back(g);
        }
    std::map<uint32_t, std::map<uint32_t, std::string>> names;  // type -> id -> name
    if (has(a, "names")) {
        castlemist::character::WinHttpClient http;
        castlemist::character::Gw2Api api(http, "");
        std::map<uint32_t, std::vector<uint32_t>> want;
        for (const cmap::ContentRef& r : refs)
            if (cmap::content_kind(r.type)) want[r.type].push_back(r.id);
        for (auto& [type, ids] : want) {
            std::sort(ids.begin(), ids.end());
            ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
            names[type] = api.names(cmap::content_kind(type)->api, ids);
        }
    }
    const auto texts = cmap::text_names();
    const auto professions = cmap::professions();
    auto describe_ref = [&](const cmap::ContentRef& r) {
        const cmap::ContentKind* k = cmap::content_kind(r.type);
        const char* kind = cmap::named_kind(r.type);
        json j{{"type", r.type}, {"kind", kind ? kind : ""}, {"id", r.id}};
        if (const std::string& text = texts->name(r.type, r.id); !text.empty()) j["gameText"] = text;
        if (const uint16_t mask = professions->of(r.type, r.id)) {
            json list = json::array();
            for (size_t i = 0; i < cmap::kProfessions.size(); ++i)
                if (mask >> i & 1) list.push_back(cmap::kProfessions[i]);
            j["professions"] = std::move(list);
        }
        if (k && k->chat_header) j["chatLink"] = castlemist::chat::encode_id(k->chat_header, r.id);
        auto t = names.find(r.type);
        if (t != names.end() && t->second.count(r.id)) j["name"] = t->second[r.id];
        return j;
    };
    json users = json::array();
    for (uint32_t f : fids)
        for (const cmap::ContentRef& r : cmap::users_of(f)) {
            json j = describe_ref(r);
            j["fileId"] = f;
            if (const cmap::ImageRole role = professions->role(f); r.type == cmap::kSpecializationType && role != cmap::ImageRole::None)
                j["picture"] = role == cmap::ImageRole::Icon ? "icon" : "background";
            json g = json::array();
            for (const cmap::ContentRef& x : cmap::granted_by(r.type, r.id)) g.push_back(describe_ref(x));
            if (!g.empty()) j["grantedBy"] = g;
            users.push_back(j);
        }
    json names_by_file = json::array();   // gadgets, creatures, map markers...
    for (uint32_t f : fids)
        for (const auto& n : texts->of_file(f))
            names_by_file.push_back({{"fileId", f}, {"kind", cmap::named_kind(n.type)}, {"name", texts->text(n)}, {"objects", n.objects}});
    json out{{"ok", true}, {"fileIds", fids}, {"users", users}};
    if (!names_by_file.empty()) out["fileNames"] = std::move(names_by_file);
    emit(out);
}

// Colour palettes from the content map: all of them (id, base, size), or one
// palette's colours (--id N) with their first material's shift.
void cmd_palette(const Args& a) {
    const bool one = has(a, "id");
    const uint32_t want = one ? id_arg(a, "id") : 0;   // before the content map is read (R8-6)
    ensure_cmap(a);
    json out = json::array();
    auto shift_json = [](const castlemist::cmap::ColorShift& s) {
        return json{{"brightness", s.brightness}, {"contrast", s.contrast}, {"hue", s.hue},
                    {"saturation", s.saturation}, {"lightness", s.lightness}};
    };
    for (uint32_t id = 0; id < 4096; ++id) {
        if (one && id != want) continue;
        const castlemist::cmap::Palette* p = castlemist::cmap::palette(id);
        if (!p) continue;
        json pj{{"id", id}, {"base", {p->base[0], p->base[1], p->base[2]}}, {"count", p->colors.size()}};
        if (has(a, "id")) {
            json colors = json::array();
            for (const auto& c : p->colors) {
                json mats = json::array();
                for (const auto& m : c.materials) mats.push_back(shift_json(m));
                colors.push_back({{"id", c.id}, {"shift", c.materials.empty() ? json() : shift_json(c.materials[0])},
                                  {"materials", mats}});
            }
            pj["colors"] = colors;
        }
        out.push_back(pj);
    }
    emit({{"ok", true}, {"palettes", out}});
}

// Read the bounded list once so both candidate passes use the same labels.
std::vector<std::string> read_namespace_word_list() {
    const auto arg = utf8_arg("--word-list");
    const auto path = std::filesystem::path(std::u8string(arg.begin(), arg.end()));
    std::ifstream list(path);
    if (!list) fail("cannot open --word-list");

    std::vector<std::string> labels;
    char line[129];
    constexpr size_t kMaxWordListLines = 100'000;
    while (labels.size() < kMaxWordListLines && list.getline(line, sizeof line)) {
        // getline counts the consumed newline, unless this is the last unterminated line.
        const size_t length = static_cast<size_t>(list.gcount()) - (list.eof() ? 0 : 1);
        if (std::string_view(line, length).find('\0') != std::string_view::npos)
            fail("--word-list contains an unreadable or overlong line");
        labels.emplace_back(line, length);
    }
    if (list.bad() || (list.fail() && list.gcount() != 0))
        fail("--word-list contains an unreadable or overlong line");
    if (labels.size() == kMaxWordListLines && list.peek() != std::char_traits<char>::eof())
        fail("--word-list exceeds 100,000 lines");
    return labels;
}

std::string lower_ascii(std::string_view text) {
    std::string out(text);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return out;
}

// content --objects: every content object with its type, folder and name
// (castlemist::cschema::ContentObjectIndex), filtered by --type, --name and --folder.
// @p words is the candidate list of --guess-names, null without it. A guessed name is one
// 30-bit match among words * objects tries: it is marked and never counted as proven.
void content_objects(const Args& a, const std::function<std::vector<uint8_t>(uint32_t)>& read_pack,
                     const std::vector<uint8_t>& root, const castlemist::cschema::ContentMetadata& metadata,
                     const castlemist::extract::NamespaceCandidates* words, bool known_names) {
    namespace cs = castlemist::cschema;
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point from) {
        return std::chrono::duration<double, std::milli>(Clock::now() - from).count();
    };
    const auto& namespaces = *metadata.namespaces;
    const std::span<const cs::ContentTypeInfo> types = metadata.type_infos
        ? std::span<const cs::ContentTypeInfo>(*metadata.type_infos) : std::span<const cs::ContentTypeInfo>{};
    if (types.empty()) fail("cannot read cntc root type table");

    std::optional<uint32_t> want_type;
    if (has(a, "type")) {
        const std::string text = a.at("type");
        if (!text.empty() && text.find_first_not_of("0123456789") == std::string::npos) {
            want_type = id_arg(a, "type");
        } else {
            for (uint32_t t = 0; t < types.size() && !want_type; ++t) {
                const char* label = cs::known_content_type_name(t);
                if (label && lower_ascii(label) == lower_ascii(text)) want_type = t;
            }
            if (!want_type) fail("--type: no content type is called \"" + text + "\" (give its number)");
        }
    }
    const std::string want_name = has(a, "name") ? lower_ascii(a.at("name")) : std::string();
    const std::string want_folder = has(a, "folder") ? lower_ascii(a.at("folder")) : std::string();
    const bool proven_only = has(a, "proven");
    const uint32_t limit = has(a, "limit") ? id_arg(a, "limit") : 1000;  // 0: no limit

    auto started = Clock::now();
    struct Packed {
        uint32_t file_id;
        std::vector<cs::ContentObjectRow> rows;
    };
    std::vector<Packed> packs;
    size_t total = 0;
    cs::walk_content_packs(root, metadata, read_pack, [&](cs::ContentPackRows&& pack) {
        total += pack.rows.size();
        packs.push_back({pack.file_id, std::move(pack.rows)});
    });
    const double read_ms = ms(started);

    started = Clock::now();
    const cs::ContentObjectIndex index(namespaces, known_names ? cs::known_object_table() : std::string_view{});
    const double index_ms = ms(started);
    if (index.names().refused()) fail("the shipped object name table does not parse");

    // --guess-names: a candidate word whose hash is an object's stored code.
    std::unordered_map<std::string, std::string> guesses;
    size_t ambiguous_guesses = 0;
    if (words) {
        std::unordered_set<std::string> twice;
        for (const auto& word : words->words()) {
            const std::u16string code16 = cs::mangle_name(word);
            std::string code(code16.begin(), code16.end());
            const auto [it, inserted] = guesses.try_emplace(std::move(code), word.begin(), word.end());
            if (!inserted && it->second != std::string(word.begin(), word.end())) twice.insert(it->first);
        }
        ambiguous_guesses = twice.size();
        for (const auto& code : twice) guesses.erase(code);
    }

    struct TypeCount {
        size_t objects = 0, stored = 0, proven = 0;
    };
    std::map<uint32_t, TypeCount> per_type;
    std::unordered_set<uint64_t> stored_pairs;
    size_t stored = 0, proven = 0, in_proven_folder = 0, guessed = 0, matched = 0;
    json listed = json::array();
    started = Clock::now();
    for (const auto& pack : packs) {
        for (const auto& row : pack.rows) {
            cs::ContentObjectLabel label = index.label(row);
            bool guess = false;
            if (!label.name_proven && !row.name_code.empty() && words) {
                if (const auto it = guesses.find(row.name_code); it != guesses.end()) {
                    label.name = it->second;
                    guess = true;
                }
            }
            auto& count = per_type[row.type];
            ++count.objects;
            count.stored += !row.name_code.empty();
            count.proven += label.name_proven;
            stored += !row.name_code.empty();
            proven += label.name_proven;
            guessed += guess;
            in_proven_folder += label.folder_proven;
            if (words && !row.name_code.empty()) {
                uint64_t pair = row.namespace_index;
                for (const char c : row.name_code) pair = pair * 128 + static_cast<unsigned char>(c);
                stored_pairs.insert(pair);
            }
            if (want_type && row.type != *want_type) continue;
            if (proven_only && !label.name_proven) continue;
            if (!want_name.empty() && lower_ascii(label.name).find(want_name) == std::string::npos) continue;
            if (!want_folder.empty() && lower_ascii(label.folder).find(want_folder) == std::string::npos) continue;
            ++matched;
            if (limit != 0 && listed.size() >= limit) continue;
            json entry = {{"type", row.type}, {"folder", label.folder}, {"folder_proven", label.folder_proven},
                          {"name", label.name}, {"name_proven", label.name_proven},
                          {"pack", pack.file_id}, {"offset", row.offset}};
            if (const char* type_name = cs::known_content_type_name(row.type)) entry["type_name"] = type_name;
            if (guess) entry["name_guess"] = true;
            if (!row.name_code.empty()) entry["code"] = row.name_code;
            if (row.uid) entry["uid"] = *row.uid;
            if (row.data_id) entry["data_id"] = *row.data_id;
            listed.push_back(std::move(entry));
        }
    }
    const double label_ms = ms(started);

    json type_rows = json::array();
    for (const auto& [type, count] : per_type) {
        json entry = {{"type", type}, {"objects", count.objects}, {"stored_names", count.stored},
                      {"proven_names", count.proven}};
        if (const char* type_name = cs::known_content_type_name(type)) entry["type_name"] = type_name;
        type_rows.push_back(std::move(entry));
    }
    json out = {{"ok", true},
                {"summary", {{"packs", packs.size()}, {"objects", total}, {"stored_names", stored},
                             {"proven_names", proven}, {"objects_in_proven_folders", in_proven_folder},
                             {"table_names", index.names().size()}, {"proven_folders", index.proven_folders()},
                             {"matched", matched}, {"listed", listed.size()},
                             {"truncated", matched > listed.size()}}},
                {"timing_ms", {{"read_objects", read_ms}, {"build_index", index_ms}, {"label_and_filter", label_ms}}},
                {"types", std::move(type_rows)},
                {"objects", std::move(listed)}};
    if (words) {
        out["name_guesses"] = {{"candidates", words->words().size()}, {"guessed_names", guessed},
                               {"ambiguous_codes", ambiguous_guesses},
                               {"candidate_limit_reached", words->limited()},
                               {"expected_incidental_matches",
                                static_cast<double>(words->words().size()) * stored_pairs.size() * 0x1p-30}};
    }
    emit(out);
}

// Namespace inspection needs only the archive's fileId map, not an index or the API.
void cmd_content(const Args& a) {
    namespace cs = castlemist::cschema;
    namespace ex = castlemist::extract;
    const bool objects = has(a, "objects");
    if (!has(a, "namespaces") && !objects) fail("content requires --namespaces or --objects");
    if (has(a, "namespaces") && objects) fail("content takes --namespaces or --objects, not both");
    const bool verify = has(a, "verify-names");
    const bool guess = has(a, "guess-names");
    const bool word_list = has(a, "word-list");
    const bool variants = !has(a, "literal-words");
    const bool custom_budget = has(a, "max-name-attempts");
    const bool known_names = !has(a, "no-known-names");
    if (objects && (verify || custom_budget)) fail("--verify-names and --max-name-attempts go with --namespaces");
    if (!objects && (guess || has(a, "type") || has(a, "name") || has(a, "folder") || has(a, "proven") ||
                     has(a, "limit")))
        fail("--type, --name, --folder, --proven, --limit and --guess-names go with --objects");
    if (objects && !guess && (word_list || !variants || has(a, "name-source")))
        fail("name source options require --guess-names");
    if (!objects && !verify && (word_list || !variants || custom_budget || !known_names || has(a, "name-source")))
        fail("name source options require --verify-names");
    const std::string source = has(a, "name-source") ? a.at("name-source") : "combined";
    const bool combined = source == "combined";
    if (!combined && source != "schema" && source != "name-guess" &&
        source != "devtools" && source != "strings" && source != "word-list") {
        fail("--name-source must be combined, schema, name-guess, devtools, strings or word-list");
    }
    if (source == "word-list" && !word_list) fail("--name-source word-list requires --word-list");
    if (word_list && !combined && source != "word-list")
        fail("--word-list requires --name-source combined or word-list");
    const uint32_t budget = custom_budget ? id_arg(a, "max-name-attempts") : 12'000'000;
    if (budget == 0 || budget > 32'000'000)
        fail("--max-name-attempts must be between 1 and 32000000");

    const auto labels = word_list ? read_namespace_word_list() : std::vector<std::string>{};

    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const auto read_pack = [&](uint32_t file_id) -> std::vector<uint8_t> {
        const uint32_t base = get_by_base_id(dat, file_id);
        if (base == 0 || base > dat.mft_data_list.size()) return {};
        const auto& row = dat.mft_data_list[base - 1];
        return castlemist::cntc::decompress_cntc(
            read_entry_bytes(dat.file_info.file_path, row), row.compression_flag != 0);
    };
    const auto root = read_pack(cs::CONTENT_ROOT_FILE_ID);
    const auto metadata = cs::parse_content_metadata(root);
    if (!metadata || !metadata->namespaces || metadata->namespaces->empty())
        fail("cannot read cntc root namespace table");
    const auto& namespaces = *metadata->namespaces;

    json stats;
    cs::NamespaceVerification verified;
    ex::NamespaceCandidates words;
    if (verify || guess) {
        const auto add_words = [&] {
            if (combined || source == "schema") {
                ex::add_namespace_schema_words(words, metadata->type_infos
                    ? std::span<const cs::ContentTypeInfo>(*metadata->type_infos)
                    : std::span<const cs::ContentTypeInfo>{});
            }
            if (combined || source == "name-guess") ex::add_namespace_guess_words(words);
            if (combined || source == "devtools") words.add_devtool_words();
            for (const auto& label : labels) {
                if (words.limited()) break;
                words.add(label);
            }
            if (combined || source == "strings") {
                // Sample the datastore's contiguous fileIds until a pack is missing,
                // unusable or the candidate or pack cap is reached.
                constexpr uint32_t kMaxPacks = 64;
                for (uint32_t offset = 0; offset < kMaxPacks && !words.limited(); ++offset) {
                    const auto bytes = offset == 0 ? std::vector<uint8_t>{}
                                                   : read_pack(cs::CONTENT_ROOT_FILE_ID + offset);
                    const auto strings =
                        cs::parse_content_strings(offset == 0 ? root : bytes, 40'000, 129);
                    if (!strings) break;
                    ex::add_namespace_string_words(words, *strings);
                }
            }
        };
        add_words();
        if (variants && !words.limited()) {
            words.begin_variants();
            add_words();
        }
    }
    if (objects) {
        content_objects(a, read_pack, root, *metadata, guess ? &words : nullptr, known_names);
        return;
    }
    if (verify) {
        verified = cs::verify_namespace_names(namespaces, u"Gw2", words.words(), budget,
                                              known_names ? cs::known_namespace_table() : std::string_view{});
        stats = {{"source", source}, {"variants", variants}, {"candidates", words.words().size()},
                 {"attempts", verified.attempts}, {"max_attempts", budget},
                 {"ambiguous_rows", verified.ambiguous_rows},
                 {"known_names", verified.known_names},
                 {"known_table_refused", verified.known_table_refused},
                 {"expected_incidental_matches", verified.expected_incidental_matches},
                 {"candidate_limit_reached", words.limited() || verified.candidate_limit_reached},
                 {"attempt_budget_limited", verified.attempt_budget_limited},
                 {"name_length_limited", verified.name_length_limited}};
    }

    const auto utf8 = [](std::u16string_view value) -> std::string {
        if (value.empty()) return {};
        const std::wstring wide(value.begin(), value.end());
        const int count = static_cast<int>(wide.size());
        const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), count, nullptr, 0, nullptr, nullptr);
        std::string result(size, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), count, result.data(), size, nullptr, nullptr);
        return result;
    };
    json rows = json::array();
    for (size_t i = 0; i < namespaces.size(); ++i) {
        const auto& row = namespaces[i];
        json entry = {{"index", i}, {"code", utf8(row.name_code)}, {"domain", row.domain},
                      {"parent_index", row.parent_index ? json(*row.parent_index) : json(nullptr)}};
        if (verify) {
            entry["hash_verified_name"] = utf8(verified.names[i]);
            entry["has_verified_child"] = verified.has_verified_child[i];
        }
        rows.push_back(std::move(entry));
    }
    json out = {{"ok", true}, {"namespaces", std::move(rows)}};
    if (verify) out["hash_verification"] = std::move(stats);
    emit(out);
}


// Research aid: every content pack (cntc), decompressed, as <out-dir>/cntc_<baseId>.bin, and
// <out-dir>/cntc_manifest.json: what it prints, each pack's baseId, fileId and bytes. Packs that do not
// decompress or parse are kept (0 bytes or their bytes): cross-pack refs count every slot in fileId order,
// and --packs-dir needs the fileIds to order them as the dat does (R5).
// R6 SFX1: every pack is published atomically with each open, write, flush and close checked, and the
// manifest last (skillfx::write_cntc_dump). Any failure exits non-zero and leaves no manifest, so
// --packs-dir refuses the folder instead of reading an old manifest beside new or stale packs.
void cmd_cntc_dump(const Args& a) {
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB (build it in castlemist, or pass --index)");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const std::filesystem::path dir = utf8_arg("--out-dir");
    std::vector<uint32_t> bases;
    for (uint32_t b : castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000))
        if (b != 0 && b - 1 < dat.mft_data_list.size()) bases.push_back(b);
    size_t at = 0;
    json out;
    try {
        out = castlemist::skillfx::write_cntc_dump(dir, [&](castlemist::skillfx::CntcDumpPack& p) {
            if (at >= bases.size()) return false;
            const uint32_t b = bases[at++];
            const MftData& e = dat.mft_data_list[b - 1];
            // As load_cntc_packs reads it: a stream that does not decompress is 0 bytes, never an abort (R5).
            p.bytes = castlemist::cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e),
                                                        e.compression_flag != 0);
            std::vector<uint32_t> f = get_by_file_id(dat, b);
            p.base_id = b;
            p.file_id = f.empty() ? 0 : *std::min_element(f.begin(), f.end());
            return true;
        });
    } catch (const std::exception& ex) {
        fail(std::string("cntc-dump: ") + ex.what() + " (no cntc_manifest.json was published)");
    }
    emit(out);
}

// Every content pack (cntc) of the dat, parsed and ordered for cross-pack refs (needs the index DB).
castlemist::cntc::PackSet load_cntc_packs(Gw2Dat& dat) {
    namespace nd = castlemist::cntc;
    nd::PackSet set;
    for (uint32_t b : castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000)) {
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        const MftData& e = dat.mft_data_list[b - 1];
        std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, e);
        std::vector<uint8_t> bytes = nd::decompress_cntc(raw, e.compression_flag != 0);
        std::vector<uint32_t> f = get_by_file_id(dat, b);
        const uint32_t fid = f.empty() ? 0 : *std::min_element(f.begin(), f.end());
        std::optional<nd::Pack> p = bytes.empty() ? std::nullopt : nd::parse_pack(bytes, b, fid);
        if (!p) {
            if (!fid) continue;
            nd::Pack placeholder;  // keep the slot: external refs count packs in fileId order
            placeholder.base_id = b;
            placeholder.file_id = fid;
            p = std::move(placeholder);
        }
        set.packs.push_back(std::move(*p));
    }
    set.finish();
    return set;
}

// Research aid: the content graph around one object. From --content-type T --content-id N
// (dataId) it follows every local/external pointer breadth-first to --depth D (default 3),
// printing each object reached with its string slots and its file slots (fileId + container).
// fx-census --what effects --dat D: every type-183 effect object, per kind: the client class,
// object sizes, file containers, ref target types, examples, and per 4-byte field (offset 44..
// min(size, --max-offset 256)) the distinct values seen and the commonest ones.
void cmd_effect_census(const Args& a) {
    namespace nd = castlemist::cntc;
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const nd::PackSet set = load_cntc_packs(dat);
    const uint32_t maxOff = has(a, "max-offset") ? static_cast<uint32_t>(to_u64(a.at("max-offset"))) : 256;
    struct KindStats {
        size_t count = 0;
        std::vector<uint32_t> sizes;
        std::map<std::string, size_t> files, refTargets;
        json examples = json::array();
        std::map<uint32_t, std::map<uint32_t, size_t>> fields;   // offset -> value -> count
    };
    std::map<uint32_t, KindStats> kinds;
    const std::vector<uint32_t>& refs = set.shared_file_refs();
    const castlemist::db::ContainerTable containers = castlemist::db::load_containers();
    for (size_t pi = 0; pi < set.packs.size(); ++pi) {
        const nd::Pack& p = set.packs[pi];
        for (const nd::Object& o : p.objects) {
            if (o.type != castlemist::skillfx::kEffectType) continue;
            KindStats& k = kinds[o.data_id];
            ++k.count;
            const uint32_t size = o.end - o.begin;
            k.sizes.push_back(size);
            for (const auto& [field, idx] : o.files) {
                const uint32_t fid = idx < refs.size() ? refs[idx] : 0;
                const uint32_t b = fid ? get_by_base_id(dat, fid) : 0;
                const std::string c = b ? containers[b] : std::string();
                ++k.files["+" + std::to_string(field) + " " + (c.empty() ? "?" : c)];
            }
            for (const nd::Ref& r : o.refs) {
                auto [tp, to] = set.resolve(pi, r);
                ++k.refTargets["+" + std::to_string(r.field) + " type " + (to ? std::to_string(to->type) : std::string("?"))];
            }
            for (uint32_t off = 44; off + 4 <= size && off < maxOff; off += 4) ++k.fields[off][p.u32(o, off)];
            if (k.examples.size() < 6)
                k.examples.push_back({{"uid", p.u32(o, 20)}, {"codename", castlemist::skillfx::codename(o)},
                                      {"pack", p.file_id}, {"size", size}});
        }
    }
    json out = json::object();
    for (auto& [kind, k] : kinds) {
        std::sort(k.sizes.begin(), k.sizes.end());
        json fields = json::object();
        for (const auto& [off, vals] : k.fields) {
            std::vector<std::pair<size_t, uint32_t>> top;
            for (const auto& [v, n] : vals) top.push_back({n, v});
            std::sort(top.rbegin(), top.rend());
            json t = json::array();
            for (size_t q = 0; q < top.size() && q < 4; ++q) t.push_back({top[q].second, top[q].first});
            fields[std::to_string(off)] = {{"distinct", vals.size()}, {"top", t}};
        }
        out[std::to_string(kind)] = {
            {"class", castlemist::skillfx::effect_class_name(castlemist::skillfx::effect_class_of_kind(kind))},
            {"count", k.count}, {"size", {k.sizes.front(), k.sizes[k.sizes.size() / 2], k.sizes.back()}},
            {"files", k.files}, {"refs", k.refTargets}, {"examples", k.examples}, {"fields", fields}};
    }
    emit({{"ok", true}, {"kinds", out}});
}

// --reverse also lists the objects that point AT the root; --prefix P lists a codename namespace instead.
void cmd_cgraph(const Args& a) {
    namespace nd = castlemist::cntc;
    // Ids first (R8-6): a malformed one fails before the index or the dat is opened.
    const bool no_root = has(a, "prefix") || has(a, "files") || has(a, "find") || has(a, "hex-of") || has(a, "hex-type");
    const uint32_t root_type = no_root ? 0 : id_arg(a, "content-type");
    const uint32_t root_id = no_root ? 0 : id_arg(a, "content-id");
    const uint32_t want_type = has(a, "hex-type") ? id_arg(a, "hex-type") : 0;
    const std::vector<uint32_t> want_files = has(a, "files") ? id_list(a.at("files"), "--files") : std::vector<uint32_t>();
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB (build it in castlemist, or pass --index)");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const int max_depth = has(a, "depth") ? static_cast<int>(to_u64(a.at("depth"))) : 3;
    const size_t max_nodes = has(a, "max") ? to_u64(a.at("max")) : 300;

    nd::PackSet set = load_cntc_packs(dat);
    const std::vector<uint32_t>& refs = set.shared_file_refs();

    auto container = [&](uint32_t fid) {
        const uint32_t b = get_by_base_id(dat, fid);
        return b ? castlemist::db::lookup(b).container : std::string();
    };
    auto node_json = [&](size_t pi, const nd::Object& o) {
        json files = json::array();
        for (const auto& [field, idx] : o.files) {
            const uint32_t fid = idx < refs.size() ? refs[idx] : 0;
            files.push_back({{"field", field}, {"fileId", fid}, {"container", fid ? container(fid) : ""}});
        }
        json strings = json::array();
        for (const auto& [field, s] : o.strings) strings.push_back({{"field", field}, {"s", s}});
        json j{{"pack", set.packs[pi].base_id}, {"offset", o.begin}, {"type", o.type},
               {"dataId", o.data_id}, {"uid", set.packs[pi].u32(o, 20)}, {"size", o.end - o.begin},
               {"files", files}, {"strings", strings}};
        if (!o.code_name.empty()) j[o.name_from_owner ? "partOf" : "codeName"] = o.code_name;
        return j;
    };
    auto pack_index = [&](const nd::Pack* p) { return static_cast<size_t>(p - set.packs.data()); };

    // --find HEX: every object whose bytes contain that byte string (e.g. an object's
    // uid or GUID, little-endian hex), with the field offset of each hit.
    // --hex-of CODENAME: the first 64 bytes of the object carrying that string.
    // --hex-type T: the same for every object of content type T.
    // --len N widens either dump past 64 bytes (capped at the object's end). Pointers
    // inside an object are offsets into its pack's content, so `offset` locates them.
    if (has(a, "hex-of") || has(a, "hex-type")) {
        const bool by_type = has(a, "hex-type");
        const std::string want = by_type ? std::string() : a.at("hex-of");
        const uint64_t hex_len = has(a, "len") ? to_u64(a.at("len")) : 64;
        auto matches = [&](const nd::Object& o) {
            if (by_type) return o.type == want_type;
            return o.carries(want);
        };
        json found = json::array();
        for (size_t pi = 0; pi < set.packs.size(); ++pi)
            for (const nd::Object& o : set.packs[pi].objects)
                if (matches(o)) {
                    std::string hex;
                    char b[4];
                    for (uint32_t i = o.begin; i < o.end && i < o.begin + hex_len; ++i) {
                        std::snprintf(b, sizeof b, "%02x", set.packs[pi].content[i]);
                        hex += b;
                    }
                    json j = node_json(pi, o);
                    j["hex"] = hex;
                    found.push_back(std::move(j));
                }
        emit({{"ok", true}, {"objects", found}});
        return;
    }
    if (has(a, "find")) {
        const std::string h = a.at("find");
        std::vector<uint8_t> needle;
        for (size_t i = 0; i + 1 < h.size(); i += 2) needle.push_back(static_cast<uint8_t>(std::stoul(h.substr(i, 2), nullptr, 16)));
        if (needle.empty()) fail("--find needs hex bytes");
        json found = json::array();
        for (size_t pi = 0; pi < set.packs.size(); ++pi) {
            const std::vector<uint8_t>& c = set.packs[pi].content;
            for (auto it = std::search(c.begin(), c.end(), needle.begin(), needle.end()); it != c.end();
                 it = std::search(it + 1, c.end(), needle.begin(), needle.end())) {
                const uint32_t at = static_cast<uint32_t>(it - c.begin());
                const auto& objs = set.packs[pi].objects;
                auto o = std::upper_bound(objs.begin(), objs.end(), at,
                                          [](uint32_t v, const nd::Object& x) { return v < x.begin; });
                if (o == objs.begin()) continue;
                --o;
                json j = node_json(pi, *o);
                j["hitField"] = at - o->begin;
                j.erase("files");
                found.push_back(std::move(j));
                if (found.size() >= 200) break;
            }
        }
        emit({{"ok", true}, {"hits", found}});
        return;
    }

    // --files A,B,...: every object with one of those fileIds in a file slot. Unlike
    // `users` (the content map, keyed by type+dataId) this also sees type-183 effect
    // objects, whose dataIds repeat.
    if (has(a, "files")) {
        const std::set<uint32_t> want(want_files.begin(), want_files.end());
        json found = json::array();
        for (size_t pi = 0; pi < set.packs.size(); ++pi)
            for (const nd::Object& o : set.packs[pi].objects)
                for (const auto& [field, idx] : o.files)
                    if (idx < refs.size() && want.count(refs[idx])) {
                        found.push_back(node_json(pi, o));
                        break;
                    }
        emit({{"ok", true}, {"objects", found}});
        return;
    }

    // --prefix P: every object whose code name or string starts with P (a codename
    // namespace, e.g. "Bp5rI."), each with the objects its refs land on directly.
    if (has(a, "prefix")) {
        const std::string prefix = a.at("prefix");
        // target -> {pack, source, field}, built once for --reverse.
        std::unordered_map<const nd::Object*, std::vector<std::tuple<size_t, const nd::Object*, uint32_t>>> pointed_at;
        if (has(a, "reverse"))
            for (size_t qi = 0; qi < set.packs.size(); ++qi)
                for (const nd::Object& q : set.packs[qi].objects)
                    for (const nd::Ref& r : q.refs)
                        if (const nd::Object* to = set.resolve(qi, r).second) pointed_at[to].emplace_back(qi, &q, r.field);
        json found = json::array();
        for (size_t pi = 0; pi < set.packs.size(); ++pi)
            for (const nd::Object& o : set.packs[pi].objects) {
                if (!o.carries(prefix, true)) continue;
                json j = node_json(pi, o);
                json out_refs = json::array();
                for (const nd::Ref& r : o.refs) {
                    auto [tp, to] = set.resolve(pi, r);
                    if (!tp || !to) continue;
                    json t = node_json(pack_index(tp), *to);
                    t["field"] = r.field;
                    out_refs.push_back(std::move(t));
                }
                j["refs"] = out_refs;
                if (has(a, "reverse")) {  // objects pointing at this one
                    json users = json::array();
                    auto it = pointed_at.find(&o);
                    if (it != pointed_at.end())
                        for (const auto& [qi, q, field] : it->second) {
                            json u = node_json(qi, *q);
                            u["field"] = field;
                            u.erase("files");
                            users.push_back(std::move(u));
                        }
                    j["users"] = users;
                }
                found.push_back(std::move(j));
            }
        emit({{"ok", true}, {"packs", set.packs.size()}, {"objects", found}});
        return;
    }

    // Root: first object of the type with that dataId.
    size_t root_pack = SIZE_MAX;
    const nd::Object* root = nullptr;
    for (size_t pi = 0; pi < set.packs.size() && !root; ++pi)
        for (const nd::Object& o : set.packs[pi].objects)
            if (o.type == root_type && o.data_id == root_id) {
                root_pack = pi;
                root = &o;
                break;
            }
    if (!root) fail("no object of type " + std::to_string(root_type) + " with dataId " + std::to_string(root_id));

    struct Item {
        size_t pack;
        const nd::Object* obj;
        int depth;
        json via;
    };
    std::set<std::pair<size_t, uint32_t>> seen{{root_pack, root->begin}};
    std::deque<Item> queue{{root_pack, root, 0, nullptr}};
    json nodes = json::array();
    while (!queue.empty() && nodes.size() < max_nodes) {
        Item it = std::move(queue.front());
        queue.pop_front();
        json j = node_json(it.pack, *it.obj);
        j["depth"] = it.depth;
        if (!it.via.is_null()) j["via"] = it.via;
        nodes.push_back(std::move(j));
        if (it.depth >= max_depth) continue;
        for (const nd::Ref& r : it.obj->refs) {
            auto [tp, to] = set.resolve(it.pack, r);
            if (!tp || !to) continue;
            const size_t tpi = pack_index(tp);
            if (!seen.insert({tpi, to->begin}).second) continue;
            queue.push_back({tpi, to, it.depth + 1,
                             json{{"fromType", it.obj->type}, {"fromDataId", it.obj->data_id}, {"field", r.field},
                                  {"external", r.external}}});
        }
    }
    json out{{"ok", true}, {"packs", set.packs.size()}, {"nodes", nodes}};
    if (has(a, "reverse")) {
        json users = json::array();
        for (size_t pi = 0; pi < set.packs.size(); ++pi)
            for (const nd::Object& o : set.packs[pi].objects)
                for (const nd::Ref& r : o.refs) {
                    auto [tp, to] = set.resolve(pi, r);
                    if (to == root) {
                        json j = node_json(pi, o);
                        j["field"] = r.field;
                        users.push_back(std::move(j));
                        break;
                    }
                }
        out["users"] = users;
    }
    emit(out);
}

// ---- skill effects (skillfx): a codename namespace's skills and their effects, paired from
// arcdps logs the user recorded (castlemist only reads the files). Shared by evtc-pairs and
// skillfx-export: --dat --index --seed A,B (skill ids of the namespace) [--logs DIR]
// [--ei EffectGUIDs.cs] [--elite 62] [--template gw2_packfile.json]; skillfx-export also [--fbx [--blender exe]].
// skillfx-export --profession NAME (2026-11-04, instead of --seed): every spec of the profession, its
// skills from the API (core + elite specs), log pairings by any player of the profession, sounds too.
// skillfx-export --pairings off|validate|apply (G1-T1, 2026-12-04): the dat's native links are the export;
// logs are optional. See kSkillFxHelp (skillfx-export --help) and docs/using-castlemist.md.
const char* const kSkillFxHelp =
    "gw2dat_cli skillfx-export --dat Gw2.dat [--index DB] (--seed A,B | --profession NAME) --out DIR\n"
    "    [--pairings off|validate|apply] [--logs DIR | --pairings-file FILE] [--report FILE]\n"
    "    [--ei EffectGUIDs.cs] [--elite 62] [--template gw2_packfile.json] [--extra-asset SKILL:MODEL,...]\n"
    "    [--fbx [--blender EXE]]\n"
    "  Exports a skill set's skills with the effects the dat links natively (source content/buff/asset,\n"
    "  provenance [\"native\"]). ArcDPS logs are optional:\n"
    "  --pairings off       native only (default without --logs / --pairings-file). Logs are not read: the\n"
    "                       export equals a run without them (no paired effects, no log skill names).\n"
    "  --pairings validate  native export unchanged, plus a report (--report, default\n"
    "                       <out>/pairings_report.json, written atomically): each log pairing classed\n"
    "                       agrees / conflicts / out-of-scope (only skills outside the export link it) /\n"
    "                       log-only (no skill of the dat links it), the share of the export's native\n"
    "                       links the logs confirm, the logs' unpaired GUIDs, and effects the logs saw\n"
    "                       that the dat lacks. Needs --logs or --pairings-file.\n"
    "  --pairings apply     merges the pairings (source \"arcdps\"; provenance \"arcdps\" from --logs,\n"
    "                       \"pairings-file\" from --pairings-file), as before 2026-12-04.\n"
    "  Compatibility: --logs (or --pairings-file) without --pairings means apply, as skillfx-export always did.\n"
    "  --pairings-file FILE  a stored, reviewed table: the JSON `gw2dat_cli evtc-pairs ... --logs DIR` prints\n"
    "                       (pairs with \"guid\"; tables printed before 2026-12-04 lack it: regenerate them).\n"
    "                       Every value is checked; a bad one fails before the dat loads. A table without\n"
    "                       \"observed_effects\" (pairs only) validates with log_effects_complete false.\n"
    "  --dry-run            print how the pairings resolve (mode, source, table counts) and stop before\n"
    "                       the dat loads.\n"
    "  --packs-dir DIR      instead of --dat / --index (not with either): content packs as cntc-dump\n"
    "                       writes them (cntc_<baseId>.bin plus cntc_manifest.json, whose fileIds order\n"
    "                       them as the dat does). Offline: no GW2 API, no models or sounds (research and\n"
    "                       the data-free tests; not with --profession).\n"
    "gw2dat_cli evtc-pairs  same inputs; prints the log pairings (always reads --logs) as such a table,\n"
    "                       or writes it to --out FILE (UTF-8; prefer it to a PowerShell > redirect).\n";

struct SkillFxRun {
    Gw2Dat dat;
    castlemist::cntc::PackSet packs;
    castlemist::skillfx::SkillSet set;
    // The pairings with the logs' skill names (they name the tome chapters), observed GUIDs and the
    // provenance tag, from the logs or a stored table: carried whole into resolve_pairings.
    castlemist::skillfx::PairingsInput in;
    std::map<castlemist::skillfx::Guid, std::string> ei;
    std::function<std::string(uint32_t)> container;
    std::optional<castlemist::skillfx::ProfessionSet> prof;  // --profession
    std::map<uint32_t, json> api;                             // --profession: the API's skill objects
    castlemist::skillfx::PairingsMode mode = castlemist::skillfx::PairingsMode::Off;  // skillfx-export --pairings
    bool offline = false;  // --packs-dir: no dat (no models or sounds), no GW2 API
};

// --packs-dir: cntc-dump's decompressed packs (cntc_<baseId>.bin) placed as load_cntc_packs places them from
// the dat. R5: cross-pack refs count packs in fileId order, which base ids need not follow, so the fileIds
// come from cntc-dump's cntc_manifest.json (its printed JSON). The manifest must account for every pack file
// with its size; a pack that does not parse keeps its slot when it has a fileId, as from the dat.
castlemist::cntc::PackSet load_packs_dir(const std::filesystem::path& dir) {
    namespace nd = castlemist::cntc;
    const std::filesystem::path mpath = dir / "cntc_manifest.json";
    std::ifstream min(mpath, std::ios::binary);
    if (!min)
        fail("--packs-dir: no cntc_manifest.json (cntc-dump writes it: the packs' fileIds order cross-pack refs)");
    json m;
    try {
        m = json::parse(min);
    } catch (const std::exception& ex) {
        fail(std::string("--packs-dir: cntc_manifest.json: ") + ex.what());
    }
    if (!m.is_object() || !m.contains("packs") || !m["packs"].is_array())
        fail("--packs-dir: cntc_manifest.json: no \"packs\" array");
    auto u32_of = [](const json& e, const char* k, size_t i) {
        if (!e.contains(k) || !e[k].is_number_unsigned() || e[k].get<uint64_t>() > 0xffffffffull)
            fail("--packs-dir: cntc_manifest.json: pack " + std::to_string(i) + ": \"" + k + "\" is not a u32");
        return e[k].get<uint32_t>();
    };
    std::set<uint32_t> bases, fids;
    nd::PackSet set;
    for (size_t i = 0; i < m["packs"].size(); ++i) {
        const json& e = m["packs"][i];
        if (!e.is_object()) fail("--packs-dir: cntc_manifest.json: pack " + std::to_string(i) + " is not an object");
        const uint32_t base = u32_of(e, "baseId", i), fid = u32_of(e, "fileId", i), size = u32_of(e, "bytes", i);
        const std::string name = "cntc_" + std::to_string(base) + ".bin";
        if (!base) fail("--packs-dir: cntc_manifest.json: pack " + std::to_string(i) + " has baseId 0");
        if (!bases.insert(base).second) fail("--packs-dir: cntc_manifest.json: baseId " + std::to_string(base) + " twice");
        if (fid && !fids.insert(fid).second) fail("--packs-dir: cntc_manifest.json: fileId " + std::to_string(fid) + " twice");
        std::ifstream in(dir / name, std::ios::binary);
        if (!in) fail("--packs-dir: " + name + " is in cntc_manifest.json but missing");
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (bytes.size() != size)
            fail("--packs-dir: " + name + " has " + std::to_string(bytes.size()) + " bytes, cntc_manifest.json says " +
                 std::to_string(size));
        std::optional<nd::Pack> pk = bytes.empty() ? std::nullopt : nd::parse_pack(bytes, base, fid);
        if (!pk) {
            if (!fid) continue;
            if (!bytes.empty()) std::fprintf(stderr, "--packs-dir: %s is not a content pack; its slot is kept\n", name.c_str());
            nd::Pack placeholder;  // as load_cntc_packs: the slot still counts
            placeholder.base_id = base;
            placeholder.file_id = fid;
            pk = std::move(placeholder);
        }
        set.packs.push_back(std::move(*pk));
    }
    std::error_code ec;
    for (const auto& f : std::filesystem::directory_iterator(dir, ec)) {
        const std::string name = f.path().filename().string();
        if (name.size() <= 9 || name.rfind("cntc_", 0) != 0 || name.substr(name.size() - 4) != ".bin") continue;
        // R6 SFX2: every u32 name, ten digits included. A name that is not the canonical spelling of a
        // listed baseId (leading zeros: "cntc_007.bin") is not the file the manifest names, so it is stray.
        const std::string digits = name.substr(5, name.size() - 9);
        if (digits.size() > 10 || digits.find_first_not_of("0123456789") != std::string::npos) continue;
        const unsigned long long v = std::stoull(digits);
        if (v > 0xffffffffull) continue;  // past u32: no manifest entry can name it
        if (!bases.count(static_cast<uint32_t>(v)) || std::to_string(v) != digits)
            fail("--packs-dir: " + name + " is not in cntc_manifest.json");
    }
    if (ec) fail("--packs-dir: " + ec.message());
    if (set.packs.empty()) fail("--packs-dir: cntc_manifest.json lists no content pack");
    set.finish();
    return set;
}

const char* pairings_mode_name(castlemist::skillfx::PairingsMode m) {
    return m == castlemist::skillfx::PairingsMode::Off ? "off" : m == castlemist::skillfx::PairingsMode::Validate ? "validate" : "apply";
}

// --profession: each spec's seed skills from the API (/v2/professions, /v2/skills, /v2/specializations).
std::vector<castlemist::skillfx::SpecSeeds> profession_specs(const std::string& name, std::map<uint32_t, json>& api,
                                                             uint32_t& code) {
    namespace sfx = castlemist::skillfx;
    castlemist::character::WinHttpClient http;
    castlemist::character::Gw2Api gw2(http, "");
    // Null-safe reads: the API has null entries (e.g. a weapon's unset specialization).
    auto num = [](const json& j, const char* k) -> uint32_t {
        return j.is_object() && j.contains(k) && j[k].is_number_unsigned() ? j[k].get<uint32_t>() : 0u;
    };
    auto arr = [](const json& j, const char* k) {
        return j.is_object() && j.contains(k) && j[k].is_array() ? j[k] : json::array();
    };
    const json prof = json::parse(gw2.raw("/v2/professions/" + name + "?v=latest"));
    if (!prof.is_object()) throw std::runtime_error("/v2/professions/" + name + ": not an object");
    code = num(prof, "code");
    std::set<uint32_t> ids;
    std::map<uint32_t, uint32_t> weapon_spec;  // weapon skill -> the weapon's specialization
    for (const json& sk : arr(prof, "skills")) ids.insert(num(sk, "id"));
    if (prof.contains("weapons") && prof["weapons"].is_object())
        for (const auto& [w, wj] : prof["weapons"].items())
            for (const json& sk : arr(wj, "skills")) {
                ids.insert(num(sk, "id"));
                weapon_spec[num(sk, "id")] = num(wj, "specialization");
            }
    ids.erase(0);
    std::vector<uint32_t> v(ids.begin(), ids.end());
    for (size_t i = 0; i < v.size(); i += 150) {
        std::string q;
        for (size_t k = i; k < v.size() && k < i + 150; ++k) q += (q.empty() ? "" : ",") + std::to_string(v[k]);
        for (const json& o : json::parse(gw2.raw("/v2/skills?ids=" + q)))
            if (num(o, "id")) api[num(o, "id")] = o;
    }
    std::string spec_ids;
    for (const json& sp : arr(prof, "specializations"))
        if (sp.is_number_unsigned()) spec_ids += (spec_ids.empty() ? "" : ",") + std::to_string(sp.get<uint32_t>());
    std::vector<sfx::SpecSeeds> specs{{0, "Core", false, {}}};
    for (const json& sp : json::parse(gw2.raw("/v2/specializations?ids=" + spec_ids)))
        if (sp.is_object() && sp.value("elite", false) && sp.contains("name") && sp["name"].is_string())
            specs.push_back({num(sp, "id"), sp["name"].get<std::string>(), true, {}});
    for (uint32_t id : v) {
        uint32_t spec = 0;
        if (auto it = api.find(id); it != api.end()) spec = num(it->second, "specialization");
        if (!spec && weapon_spec.count(id)) spec = weapon_spec[id];
        for (sfx::SpecSeeds& sp : specs)
            if (sp.id == spec) sp.seeds.push_back(id);
    }
    return specs;
}

// for_export: skillfx-export's --pairings rules (evtc-pairs always reads --logs).
void skillfx_prepare(const Args& a, SkillFxRun& run, bool for_export = false) {
    namespace sfx = castlemist::skillfx;
    // R5: one source; a leftover --packs-dir must not silently drop an explicit dat or index.
    if (has(a, "packs-dir") && (has(a, "dat") || has(a, "index")))
        fail("--packs-dir replaces --dat and --index; pass one source");
    const bool file = has(a, "pairings-file");
    bool read_logs = has(a, "logs");
    if (for_export) {
        sfx::PairingsPlan plan;
        try {
            plan = sfx::plan_pairings(has(a, "pairings") ? std::optional<std::string>(a.at("pairings")) : std::nullopt,
                                      read_logs, file);
        } catch (const std::exception& ex) {
            fail(ex.what());
        }
        run.mode = plan.mode;
        if (plan.ignored) std::fprintf(stderr, "--pairings off: --logs / --pairings-file ignored\n");
        read_logs = plan.read_logs;
    } else if (file) {
        fail("evtc-pairs reads --logs; --pairings-file is for skillfx-export");
    }
    // The stored table first: a bad one fails before the dat loads.
    std::optional<sfx::PairingsInput> table;
    if (for_export && file && run.mode != sfx::PairingsMode::Off) {
        const std::string path = utf8_arg("--pairings-file").empty() ? a.at("pairings-file") : utf8_arg("--pairings-file");
        try {
            table = sfx::read_pairings_file(std::filesystem::path(std::u8string(path.begin(), path.end())));
        } catch (const std::exception& ex) {
            fail(std::string("--pairings-file: ") + ex.what());
        }
    }
    if (for_export && has(a, "dry-run")) {  // the routing, checkable without a dat (tests/CMakeLists.txt)
        json plan{{"ok", true}, {"dry_run", true}, {"pairings", pairings_mode_name(run.mode)},
                  {"source", table ? "pairings-file" : read_logs ? "logs" : "none"}};
        if (table)
            plan["table"] = {{"pairs", table->pairs.size()}, {"log_names", table->log_names.size()},
                             {"observed_effects", table->log_effects.size()},
                             {"observed_effects_complete", table->log_effects_complete}, {"origin", table->origin}};
        emit(plan);
        std::exit(0);
    }
    // Ids first (R8-6): the skill seeds and the elite specialization, before anything is loaded.
    const std::vector<uint32_t> seeds = has(a, "profession") ? std::vector<uint32_t>() : id_list(need(a, "seed"), "--seed");
    const uint32_t elite = has(a, "elite") ? id_arg(a, "elite") : 62;
    if (has(a, "packs-dir")) {  // R3: the real command flow on content packs from files (tests/CMakeLists.txt)
        if (has(a, "profession")) fail("--profession reads the GW2 API; --packs-dir is offline");
        const std::string dir = utf8_arg("--packs-dir").empty() ? a.at("packs-dir") : utf8_arg("--packs-dir");
        run.packs = load_packs_dir(std::filesystem::path(std::u8string(dir.begin(), dir.end())));
        run.container = [](uint32_t) { return std::string(); };
        run.offline = true;
    } else {
        open_index(a);
        if (!castlemist::db::is_open()) fail("no index DB (build it in castlemist, or pass --index)");
        if (has(a, "template")) {  // models need it; without --template the usual locations are tried
            std::string err;
            if (!castlemist::tpl::load_from_file(utf8_arg("--template"), err)) fail("template: " + err);
        }
        load_cli_dat(run.dat, need(a, "dat"));
        run.packs = load_cntc_packs(run.dat);
        run.container = [&dat = run.dat, containers = castlemist::db::load_containers()](uint32_t fid) {
            const uint32_t b = get_by_base_id(dat, fid);
            return b ? containers[b] : std::string();
        };
    }
    uint32_t prof_code = 0;
    if (has(a, "profession")) {
        std::vector<sfx::SpecSeeds> specs;
        try {
            specs = profession_specs(a.at("profession"), run.api, prof_code);
        } catch (const std::exception& ex) {
            fail(std::string("--profession needs the GW2 API: ") + ex.what());
        }
        run.prof = sfx::build_profession_set(run.packs, a.at("profession"), specs, run.container);
        for (const sfx::SkillSet& set : run.prof->sets)
            if (run.set.skill_namespace.empty()) run.set.skill_namespace = set.skill_namespace;
        if (run.set.skill_namespace.empty()) fail("no skill of the profession found in the content packs");
    } else {
        run.set = sfx::build_skill_set(run.packs, seeds, run.container);
        if (run.set.skill_namespace.empty()) fail("no skill of --seed found in the content packs");
    }

    std::vector<sfx::EvtcLog> logs;
    if (read_logs)
        for (const auto& f : std::filesystem::directory_iterator(std::filesystem::u8path(utf8_arg("--logs")))) {
            const std::string ext = f.path().extension().string();
            if (ext != ".evtc" && ext != ".zevtc") continue;
            std::ifstream in(f.path(), std::ios::binary);
            std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (auto log = sfx::read_evtc(bytes)) logs.push_back(std::move(*log));
            else std::fprintf(stderr, "skipped (not an arcdps log): %s\n", f.path().string().c_str());
        }
    for (const sfx::EvtcLog& log : logs)
        for (const auto& [content_id, g] : sfx::effect_guids(log)) run.in.log_effects.insert(g);
    for (const sfx::EvtcLog& log : logs)
        for (const auto& [id, name] : log.skills)
            if (!name.empty() && name.find_first_not_of("0123456789") != std::string::npos)
                run.in.log_names.emplace(static_cast<uint32_t>(id), name);
    std::set<uint32_t> markers;
    for (const sfx::SkillEntry& e : run.set.skills) markers.insert(e.id);
    if (run.prof)
        for (const sfx::SkillSet& set : run.prof->sets)
            for (const sfx::SkillEntry& e : set.skills) markers.insert(e.id);
    run.in.pairs = run.prof ? sfx::pair_effects_for_profession(logs, prof_code, markers)
                            : sfx::pair_effects(logs, elite, markers);
    if (table) run.in = std::move(*table);  // a stored table instead of the logs: pairs, names, observed set, origin
    if (has(a, "ei")) {
        std::ifstream cs(std::filesystem::u8path(utf8_arg("--ei")));
        run.ei = sfx::read_ei_guids(cs);
    }
}

// The pairings the logs give, with each effect's codename and model.
void cmd_evtc_pairs(const Args& a) {
    namespace sfx = castlemist::skillfx;
    if (has(a, "help")) {
        std::fputs(kSkillFxHelp, stdout);
        return;
    }
    SkillFxRun run;
    skillfx_prepare(a, run);
    // R1: pairs, the logs' names of the set's skills and every GUID the logs saw (observed_effects), so
    // skillfx-export --pairings-file validates as the raw logs do. sfx::pairings_table is unit-tested.
    std::vector<const sfx::SkillSet*> sets{&run.set};
    if (run.prof)
        for (const sfx::SkillSet& set : run.prof->sets) sets.push_back(&set);
    const json result = sfx::pairings_table(run.in, sets, sfx::effect_index(run.packs), run.packs, run.container, run.ei);
    // --out FILE: the table as UTF-8 (a PowerShell > redirect may write UTF-16), for skillfx-export --pairings-file.
    const std::string out_arg = utf8_arg("--out").empty() ? (has(a, "out") ? a.at("out") : std::string()) : utf8_arg("--out");
    if (out_arg.empty()) {
        emit(result);
        return;
    }
    try {
        sfx::write_json_atomic(std::filesystem::path(std::u8string(out_arg.begin(), out_arg.end())), result);
    } catch (const std::exception& ex) {
        fail(ex.what());
    }
    emit({{"ok", true}, {"out", out_arg}, {"pairs", result["pairs"].size()}, {"observed_effects", result["observed_effects"].size()}});
}

// Exports every skill of the namespace with its effects (see castlemist/skillfx/export.h).
void cmd_skillfx_export(const Args& a) {
    namespace sfx = castlemist::skillfx;
    namespace fs = std::filesystem;
    if (has(a, "help")) {
        std::fputs(kSkillFxHelp, stdout);
        return;
    }
    // --extra-asset SKILL:MODEL[,...]: both ids parsed before anything is loaded (R8-6).
    std::vector<std::pair<uint32_t, uint32_t>> extras;
    if (has(a, "extra-asset")) {
        std::stringstream ss(a.at("extra-asset"));
        for (std::string item; std::getline(ss, item, ',');) {
            const size_t c = item.find(':');
            if (c == std::string::npos) continue;
            extras.emplace_back(parse_id(item.substr(0, c), "--extra-asset skill"),
                                parse_id(item.substr(c + 1), "--extra-asset model"));
        }
    }
    SkillFxRun run;
    skillfx_prepare(a, run, true);
    std::vector<uint32_t> ids;
    for (const sfx::SkillEntry& e : run.set.skills) ids.push_back(e.id);
    if (run.prof) {
        ids.clear();
        for (const sfx::SkillSet& set : run.prof->sets)
            for (const sfx::SkillEntry& e : set.skills) ids.push_back(e.id);
    }
    std::map<uint32_t, std::string> api_names;  // API names win over the logs' (apply only: resolve_pairings)
    if (!run.offline) {  // --packs-dir: no network
        try {
            castlemist::character::WinHttpClient http;
            castlemist::character::Gw2Api api(http, "");
            for (auto& [id, name] : api.names("skills", ids))
                if (!name.empty()) api_names[id] = name;
        } catch (const std::exception& ex) {
            std::fprintf(stderr, "no API names (%s); labels come from the logs and codenames\n", ex.what());
        }
    }
    // G1-T1: off / validate export the native links only; apply merges the pairings.
    const auto fx_index = sfx::effect_index(run.packs);
    // Validate: classify against every skill of the dat, so a link outside the export is not an orphan (R1).
    std::optional<sfx::NativeOwners> owners;
    if (run.mode == sfx::PairingsMode::Validate) owners = sfx::native_owners(run.packs, run.container);
    const sfx::NativeOwners* dat_owners = owners ? &*owners : nullptr;
    const json report = run.prof ? sfx::resolve_pairings(*run.prof, run.mode, run.in, fx_index, run.packs, run.container, api_names, run.ei, dat_owners)
                                 : sfx::resolve_pairings(run.set, run.mode, run.in, fx_index, run.packs, run.container, api_names, run.ei, dat_owners);

    // Decompressed dat bytes by fileId (empty when missing): sound scripts and their audio.
    auto read_fid = [&](uint32_t fid) -> std::vector<uint8_t> {
        if (run.offline) return {};
        const uint32_t b = get_by_base_id(run.dat, fid);
        if (!b || b - 1 >= run.dat.mft_data_list.size()) return {};
        try {
            const MftData& e = run.dat.mft_data_list[b - 1];
            return decompress_entry(read_entry_bytes(run.dat.file_info.file_path, e), e.compression_flag);
        } catch (...) {
            return {};
        }
    };
    const auto tpl = castlemist::tpl::get_or_auto_load();
    auto u8s = [](const fs::path& p) {
        const std::u8string d = p.u8string();
        return std::string(d.begin(), d.end());
    };
    // One effect's AMSP sound script: sounds/<id>/<id>_sounds.json + sounds/<id>/sounds/<file>.<ext>.
    sfx::SoundExporter export_sound = [&](uint32_t script, const fs::path& folder) -> std::string {
        if (!tpl) return "no struct template";
        ModelPreview holder;  // write_model_sounds reads the script id off a model; this one has no clips
        holder.soundScript = script;
        std::vector<std::string> warn;
        fs::create_directories(folder);
        if (castlemist::exportgltf::write_model_sounds(holder, read_fid, *tpl, u8s(folder), std::to_string(script), warn)
                .empty())
            return warn.empty() ? std::string("no sounds in the script") : warn.front();
        return {};
    };

    // One model -> .glb (+ particle sidecar), and every mesh-particle emitter's mesh beside it.
    // One model as a world export writes it (exportgltf world_folder.cpp's export_one_model):
    // models/<id>/<id>.glb + materials.json + <id>_particles.json in the world's frame, so the
    // Unity world importer's ParticleEffects and materials read it unchanged. Mesh-particle
    // emitters' meshes go beside it as <meshFileId>.glb.
    auto export_one = [&](uint32_t model, const fs::path& folder) -> std::string {
        if (run.offline) return "no dat (--packs-dir)";
        ModelLoadOptions one;
        one.clothMeshes = true;
        std::shared_ptr<ModelPreview> m = load_model_by_fileid(run.dat, model, one);
        if (!m) return "model did not load";
        castlemist::exportgltf::append_cloth_meshes(*m);   // the wave mask, as in a world
        castlemist::exportgltf::VrchatFolderOptions vo;
        vo.gltf.rootMatrix = castlemist::exportgltf::map_to_gltf_root(1.0);
        vo.gltf.uv1CopyToUv4 = true;
        vo.gltf.vertexColors = true;
        vo.gltf.exportLods = true;
        const std::string id = std::to_string(model);
        const std::u8string dir = folder.u8string();
        auto r = castlemist::exportgltf::write_vrchat_folder(*m, std::string(dir.begin(), dir.end()), id, model, vo);
        if (!r.ok) return r.error.empty() ? std::string("export failed") : r.error;
        if (m->soundScript && tpl) {  // the model's own sound script (clip markers) beside it, as world exports do
            std::vector<std::string> warn;
            castlemist::exportgltf::write_model_sounds(*m, read_fid, *tpl, std::string(dir.begin(), dir.end()), id, warn);
        }
        for (const auto& em : m->emitters) {
            if (!em.hasMesh || !em.meshFileId) continue;
            const fs::path mesh = folder / (std::to_string(em.meshFileId) + ".glb");
            if (fs::exists(mesh)) continue;
            if (auto mm = load_model_by_fileid(run.dat, em.meshFileId)) castlemist::exportgltf::export_model_gltf(*mm, mesh.string(), {.rootRotation = castlemist::exportgltf::kHangingRoot});
        }
        return {};
    };
    // --extra-asset SKILL:MODEL[,...] (2026-11-06): a summon the content graph does not reach from its skill, added as
    // a type-199 asset (Healing Seed 12440's planted seed, model 59984: gadget records 1482168 / 1489560 point at its
    // pulse skills 12451 / 12452, nothing points back at them).
    {
        for (const auto& [skill, model] : extras) {
            auto add = [&](std::vector<sfx::SkillEntry>& skills) {
                for (sfx::SkillEntry& e : skills)
                    if (e.id == skill) {
                        sfx::Asset as;
                        as.type = 199;
                        as.model = model;
                        as.codename = "extra." + std::to_string(model);
                        e.links.assets.push_back(as);
                    }
            };
            add(run.set.skills);
            if (run.prof) for (sfx::SkillSet& set : run.prof->sets) add(set.skills);
        }
    }
    const fs::path out = fs::u8path(utf8_arg("--out").empty() ? need(a, "out") : utf8_arg("--out"));
    // 2026-11-06: a skill set (a race's skills) gets the API's skill objects too (the HUD reads slot, name, icon)
    std::map<uint32_t, json> set_api;
    if (!run.prof && !ids.empty() && !run.offline) {
        try {
            castlemist::character::WinHttpClient http;
            castlemist::character::Gw2Api api(http, "");
            for (size_t i = 0; i < ids.size(); i += 150) {
                std::string q;
                for (size_t k = i; k < ids.size() && k < i + 150; ++k) q += (q.empty() ? "" : ",") + std::to_string(ids[k]);
                for (const json& o : json::parse(api.raw("/v2/skills?ids=" + q)))
                    if (o.is_object() && o.contains("id") && o["id"].is_number_unsigned()) set_api[o["id"].get<uint32_t>()] = o;
            }
        } catch (const std::exception& ex) {
            std::fprintf(stderr, "no API skill objects (%s)\n", ex.what());
        }
    }
    json report_out = nullptr;
    if (run.mode == sfx::PairingsMode::Validate) {  // before the models: a long export cannot leave an old report
        const std::string rp = utf8_arg("--report").empty() ? (has(a, "report") ? a.at("report") : std::string())
                                                            : utf8_arg("--report");
        const fs::path report_path = rp.empty() ? out / "pairings_report.json" : fs::path(std::u8string(rp.begin(), rp.end()));
        try {
            sfx::write_json_atomic(report_path, report);
        } catch (const std::exception& ex) {
            fail(std::string("pairings report: ") + ex.what());
        }
        report_out = {{"path", u8s(report_path)}, {"summary", report["summary"]}};
    }
    sfx::ExportReport rep = run.prof ? sfx::export_profession(*run.prof, out, export_one, export_sound, run.api)
                                     : sfx::export_skill_set(run.set, out, export_one, export_sound, &set_api);
    // --fbx: every .glb to an .fbx beside it with Blender (castlemist_world.py --to-fbx), as world-fbx.
    json fbx = nullptr;
    if (has(a, "fbx")) {
        std::string log;
        const std::u8string dir = out.u8string();
        const bool ok = castlemist::ripper::convert_folder_to_fbx(std::string(dir.begin(), dir.end()), log,
                                                              has(a, "blender") ? a.at("blender") : std::string());
        fbx = {{"ok", ok}, {"log_tail", log.size() > 400 ? log.substr(log.size() - 400) : log}};
    }
    emit({{"ok", true}, {"skill_namespace", run.set.skill_namespace}, {"effect_namespace", run.set.effect_namespace},
          {"skills", rep.skills}, {"models", rep.models}, {"sounds", rep.sounds}, {"failed", rep.failed},
          {"pairs", run.in.pairs.size()}, {"pairings", pairings_mode_name(run.mode)},
          {"pairings_report", report_out}, {"unlinked", run.prof ? run.prof->unlinked.size() : run.set.unlinked.size()},
          {"notes", rep.notes}, {"fbx", fbx}});
}

// KEY1: `keys` -- where the saved API keys live and their names (never a key), importing a plain
// api_keys.json into the protected store when there is none yet; --delete-plain deletes the plain
// file once the protected store holds all of its keys. Nothing is deleted without that flag.
void cmd_keys(const Args& a) {
    namespace ch = castlemist::character;
    const ch::KeyPaths paths = ch::default_key_paths(has(a, "plain-keys"));
    const ch::ImportResult r = ch::import_plain_keys(paths);
    if (r.outcome == ch::ImportResult::Outcome::Failed)
        fail("could not move the API keys into protected storage: " + r.error);
    bool deleted = false;
    if (has(a, "delete-plain")) {
        std::string err;
        std::string why;
        // R12: a lookup error is not "absent"; delete_plain_key_file then refuses with the reason.
        const bool was_there = ch::detail::key_file_presence(paths.plain_file, why) != ch::detail::KeyFilePresence::Absent;
        if (!ch::delete_plain_key_file(paths, &err)) fail(err);
        deleted = was_there;
    } else if (const std::string notice = ch::key_migration_notice(paths, r, "`gw2dat_cli keys --delete-plain`");
               !notice.empty()) {
        std::fprintf(stderr, "notice: %s\n", notice.c_str());
    }
    ch::KeyStore ks;   // wipes its keys when it goes
    std::string err;
    if (!ch::load_keys(ks, paths, &err)) fail(err);
    json names = json::array();
    for (const ch::ApiKey& k : ks.list()) names.push_back(k.name);
    json plain_present = nullptr;   // R12: null when the lookup failed (neither there nor gone)
    {
        std::string why;
        const ch::detail::KeyFilePresence pr = ch::detail::key_file_presence(paths.plain_file, why);
        if (pr != ch::detail::KeyFilePresence::Unknown) plain_present = pr == ch::detail::KeyFilePresence::Present;
    }
    const auto u8 = [](const std::filesystem::path& p) {
        const std::u8string s = p.u8string();
        return std::string(s.begin(), s.end());
    };
    emit({{"ok", true},
          {"mode", paths.plain_mode ? "plain" : "protected"},
          {"store", u8(paths.active())},
          {"plain_file", u8(paths.plain_file)},
          {"plain_file_present", plain_present},
          {"imported", r.outcome == ch::ImportResult::Outcome::Imported ? r.keys : 0},
          {"deleted_plain", deleted},
          {"names", names}});
}

// T09b-F04: the key comes from --key-name, --key-stdin or GW2_API_KEY; --key still works but
// warns. R10: @p flags were taken out of the command line before the general argument table was
// built (so `a` never holds the key), and @p env_key, GW2_API_KEY taken out of the environment by
// main(), reaches only this command; both are wiped when they go (resolve_api_key wipes env_key).
void cmd_character(const Args& a, castlemist::character::KeyFlags flags, std::optional<std::string> env_key) {
    namespace ch = castlemist::character;
    ch::ResolvedKey rk = ch::resolve_api_key(
        flags, std::move(env_key), std::cin,
        [&a](const std::string& name, std::string& err) -> std::optional<std::string> {
            // KEY1: the protected store (a plain api_keys.json is imported into it first), or the
            // plain file with --plain-keys / CASTLEMIST_PLAIN_KEYS=1.
            std::string notice;
            std::optional<std::string> key = ch::saved_key(name, ch::default_key_paths(has(a, "plain-keys")), err, &notice);
            if (!notice.empty()) std::fprintf(stderr, "notice: %s\n", notice.c_str());
            return key;
        });
    if (flags.key) ch::secure_wipe(*flags.key);
    if (!rk.warning.empty()) std::fprintf(stderr, "warning: %s\n", rk.warning.c_str());
    if (!rk.error.empty()) fail(rk.error);

    ch::WinHttpClient http;
    ch::Gw2Api api(http, std::move(rk.key));   // the only copy from here on, wiped with `api`
    std::vector<std::string> missing = ch::missing_scopes(api.token_info());
    if (!missing.empty()) {
        std::string list;
        for (const std::string& m : missing) list += (list.empty() ? "" : ", ") + m;
        fail("API key is missing scopes: " + list);
    }

    if (!has(a, "character")) {
        json j;
        j["ok"] = true;
        j["characters"] = api.character_names();
        emit(j);
        return;
    }

    ensure_cmap(a);  // not fatal: without it pieces say no_content_map

    std::optional<int> tab;
    if (has(a, "tab")) tab = static_cast<int>(to_u64(a.at("tab")));
    ch::CmapAssetLookup assets;
    ch::FetchResult r = ch::fetch_character(api, utf8_arg("--character"), tab, assets);
    if (!r.infusions.empty()) {
        const std::string why = has(a, "dat") ? castlemist::ripper::show_worn_infusion(r.manifest, r.infusions, utf8_arg("--dat")) : "no --dat";
        if (!why.empty()) std::fprintf(stderr, "warning: the infusion the character wears was not read: %s\n", why.c_str());
    }
    json manifest = ch::manifest_to_json(r.manifest);

    if (has(a, "out")) {
        // R10: replaced whole (core/write_atomic.h): a retry that fails leaves the previous manifest.
        std::string why;
        if (!castlemist::core::write_atomic(std::filesystem::path(utf8_arg("--out")), manifest.dump(2) + '\n', why))
            fail("cannot write " + a.at("out") + ": " + why);
    }
    json tabs = json::array();
    for (const ch::TabSummary& t : r.tabs) tabs.push_back({{"id", t.tab}, {"name", t.name}, {"active", t.is_active}});
    json j;
    j["ok"] = true;
    j["cmap"] = castlemist::cmap::built();
    j["tabs"] = tabs;
    j["manifest"] = manifest;
    emit(j);
}

// An export's best-effort warnings (Q35): "warnings" in the result, and each on stderr.
void warn(json& j, const std::vector<std::string>& warnings) {
    if (warnings.empty()) return;
    j["warnings"] = warnings;
    for (const std::string& w : warnings) std::fprintf(stderr, "warning: %s\n", w.c_str());
}

// A manifest (raw, or `character`'s own output) from --manifest.
castlemist::character::CharacterManifest read_manifest(const Args& a) {
    std::ifstream f(std::filesystem::path(utf8_arg("--manifest")), std::ios::binary);
    if (!f) fail("cannot read manifest: " + need(a, "manifest"));
    json mj = json::parse(f, nullptr, false);
    if (mj.is_discarded()) fail("manifest is not JSON");
    if (mj.contains("manifest")) mj = mj["manifest"];
    return castlemist::character::manifest_from_json(mj);
}

// A manifest saved before a back item's own dyes were in it: from the content map
// (rebuilt when its file is an older format). Nothing to do when it has them.
// A back item that lists several models also needs the map, for the one of this race and sex.
void add_missing_back_dyes(const Args& a, castlemist::character::CharacterManifest& m) {
    for (const auto& p : m.pieces)
        if (p.slot == "Backpack" && p.skin_id && (p.dyes.empty() || p.file_ids.size() > 1)) {
            ensure_cmap(a);
            castlemist::character::add_back_dyes(m, castlemist::character::CmapAssetLookup{});
            return;
        }
}

// --dress NAME [--dress-file F]: a look the Character Ripper's Dress up page saved for this character.
void put_on_look(const Args& a, castlemist::character::CharacterManifest& m) {
    namespace ch = castlemist::character;
    if (!has(a, "dress")) {
        if (has(a, "dress-file")) fail("--dress-file needs --dress");
        return;
    }
    const std::string name = utf8_arg("--dress");
    const std::filesystem::path file = has(a, "dress-file") ? std::filesystem::path(utf8_arg("--dress-file")) : ch::default_dress_file();
    ch::DressStore store;
    std::string error;
    if (!store.load(file, &error)) fail(error);
    const std::optional<ch::DressLook> look = store.get(m.name, name);
    if (!look) fail("no look called \"" + name + "\" for this character in " + file.string());
    ensure_cmap(a);
    if (!castlemist::cmap::built()) fail("--dress needs the content map: pass --index or --cmap");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const auto comp = castlemist::ripper::load_composite(dat, &error);
    if (!comp) fail(error);
    const auto skins = castlemist::armor::read_skin_names(exe_dir() / "content_names.tsv");
    castlemist::armor::Dressed worn = castlemist::armor::dress(
        m, *look, castlemist::armor::dress_source(&*comp, [&skins](uint32_t type, uint32_t id) {
            const auto it = type == castlemist::cmap::CONTENT_TYPE_SKIN ? skins.find(id) : skins.end();
            return it == skins.end() ? std::string() : it->second;
        }), name);
    for (const std::string& note : worn.notes) std::cerr << "warning: " << note << "\n";
    m = std::move(worn.manifest);
}

// --infusion ID, or the look's: its name for the report.
void put_on_infusion(const Args& a, castlemist::character::CharacterManifest& m) {
    if (has(a, "infusion")) {
        m.infusion = id_arg(a, "infusion");
        m.infusion_name.clear();
    }
    if (!m.infusion || !m.infusion_name.empty()) return;
    ensure_cmap(a);
    const auto names = castlemist::cmap::text_names();
    if (!names) return;
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const auto table = castlemist::infusion::table_of(dat);
    if (const castlemist::infusion::Infusion* i = table->find(m.infusion))
        m.infusion_name = castlemist::infusion::shared_name(*i, [&](uint32_t id) { return names->name(castlemist::cmap::CONTENT_TYPE_ITEM, id); });
}

// --outfit ID [--no-outfit-helm]: over the armor, as the game wears one. The API does not say which is on.
void put_on_outfit(const Args& a, castlemist::character::CharacterManifest& m) {
    put_on_look(a, m);
    put_on_infusion(a, m);
    if (!has(a, "outfit")) {
        if (has(a, "no-outfit-helm")) fail("--no-outfit-helm needs --outfit");
        return;
    }
    const uint32_t id = id_arg(a, "outfit");
    ensure_cmap(a);
    if (!castlemist::cmap::built()) fail("--outfit needs the content map: pass --index or --cmap");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::string error;
    const auto comp = castlemist::ripper::load_composite(dat, &error);
    if (!comp) fail(error);
    const auto pieces = castlemist::character::outfit_pieces(id, *comp, m.race + m.gender, castlemist::character::CmapAssetLookup{});
    if (pieces.empty()) fail("outfit " + std::to_string(id) + " is unknown, or not made for " + m.race + " " + m.gender);
    castlemist::character::wear_outfit(m, pieces, !has(a, "no-outfit-helm"));
}

void cmd_character_assemble(const Args& a) {
    namespace rp = castlemist::ripper;
    // The mode first (R3): a combination that cannot export fails here, before the manifest,
    // the look store, the content map, the index or the dat is opened.
    const bool research = has(a, "research");
    const bool animations = has(a, "animations") || has(a, "clips");
    const bool combined = has(a, "combined") || research;
    const bool record_identity = has(a, "record-identity");
    // Every piece file carries the whole rig, so clips would be copied into each one.
    if (animations && !combined) fail("--animations needs --combined (or --research)");
    if (has(a, "hide-under-armor") && (!combined || research))
        fail("--hide-under-armor needs --combined, and --research always keeps the whole body");
    if (record_identity && !research) fail("--record-identity needs --research");
    if (research) {  // R6 BR3: the sidecar and its lock derive from the stem; only a .glb pairs with them
        std::string tail = has(a, "out") && a.at("out").size() >= 4 ? a.at("out").substr(a.at("out").size() - 4) : "";
        for (char& ch : tail) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (tail != ".glb") fail("--research writes a .glb: --out must end in .glb");
    }
    const std::string clips = has(a, "clips") ? a.at("clips") : std::string("all");
    std::vector<std::string> clip_prefixes;
    if (animations && clips != "all" && clips != "locomotion") {
        std::stringstream ss(clips);
        for (std::string t; std::getline(ss, t, ',');)
            if (!t.empty()) clip_prefixes.push_back(t);
        if (clip_prefixes.empty()) fail("--clips wants all, locomotion or name prefixes");
    }
    if (has(a, "weapons") && a.at("weapons") != "stowed" && a.at("weapons") != "hands" && a.at("weapons") != "none")
        fail("--weapons must be stowed, hands or none");

    const auto beard = beard_arg(a);
    castlemist::character::CharacterManifest m = read_manifest(a);
    rp::AssemblyOptions opt;
    if (has(a, "weapons")) {
        const std::string w = a.at("weapons");
        if (w == "stowed") opt.weapons = rp::WeaponPlacement::Stowed;
        else if (w == "hands") opt.weapons = rp::WeaponPlacement::Hands;
        else if (w == "none") opt.weapons = rp::WeaponPlacement::None;
        else fail("--weapons must be stowed, hands or none");
    }
    // The character's saved look (character_looks.json), then any overrides.
    namespace ch = castlemist::character;
    ch::CharacterLook look;
    bool saved = false;
    if (!has(a, "no-look")) {
        ch::LookStore store;
        std::string err;
        if (store.load(ch::default_look_file(), &err))
            if (auto l = store.get(m.name)) look = *l, saved = true;
    }
    if (has(a, "face")) look.face = static_cast<int>(to_u64(a.at("face")));
    if (has(a, "hair")) look.hair = static_cast<int>(to_u64(a.at("hair")));
    if (beard) look.beard = *beard;
    if (has(a, "skin-color")) look.skin_color = id_arg(a, "skin-color");
    if (has(a, "hair-color")) look.hair_color = id_arg(a, "hair-color");
    if (has(a, "hair-color2")) look.hair_color2 = id_arg(a, "hair-color2");
    if (has(a, "ears")) look.ears = static_cast<int>(to_u64(a.at("ears")));
    if (has(a, "eye-color")) look.eye_color = id_arg(a, "eye-color");
    if (has(a, "pattern")) look.pattern = to_int(a.at("pattern"));
    if (has(a, "pattern-color")) look.pattern_color = id_arg(a, "pattern-color");
    if (has(a, "glow-color")) look.glow_color = id_arg(a, "glow-color");
    if (has(a, "glow-intensity")) look.glow_intensity = static_cast<float>(to_number(a.at("glow-intensity")));
    if (has(a, "physique")) look.physique = to_int(a.at("physique"));
    if (has(a, "sliders")) {  // "Cheeks=1,Jaw Width=0.86,..."
        std::stringstream ss(a.at("sliders"));
        std::string item;
        while (std::getline(ss, item, ',')) {
            const size_t eq = item.find('=');
            if (eq == std::string::npos) fail("--sliders wants Name=value,...: " + item);
            std::string name = item.substr(0, eq);
            while (!name.empty() && name.front() == ' ') name.erase(name.begin());
            look.sliders[name] = static_cast<float>(to_number(item.substr(eq + 1)));
        }
    }
    opt.metres = has(a, "metres");
    opt.aquatic = has(a, "aquatic");
    opt.hide_covered_body = has(a, "hide-under-armor");
    open_index(a);
    opt.face_morphs = !has(a, "no-morphs");
    if (look.skin_color || look.hair_color || look.hair_color2 || look.eye_color || look.pattern_color ||
        look.glow_color)
        ensure_cmap(a);  // the palettes
    add_missing_back_dyes(a, m);
    put_on_outfit(a, m);
    rp::apply_look(opt, look, m.race, m.gender);
    if (look.skin_color && !opt.skin_tint) fail("skin colour " + std::to_string(look.skin_color) + " is not in the " + m.race + " skin palette (or the content map is missing)");
    if (look.hair_color && !opt.hair_tint) fail("hair colour " + std::to_string(look.hair_color) + " is not in the " + m.race + " hair palette (or the content map is missing)");
    // --research (G2-T10): one combined file, the rig as the dat has it (no VRChat
    // preparation, folding, pruning or renaming), physique off unless --physique
    // is given, and <out stem>.research.json beside it (castlemist_research.py reads both).
    if (research) {
        opt.research = true;
        opt.research_identity = record_identity;
        if (!has(a, "physique")) opt.physique = -1;
    }
    // --animations [--clips all|locomotion|<prefix,...>] [--stance u,w,g]: the race's clips
    // on the combined character. locomotion = the clips the race's animation machine plays for
    // each --stance (ripper/animator.h); prefixes = every clip whose name starts with one.
    // Research plans the machine whatever --clips keeps: each clip's stance and loop come from
    // the plan and the emote table (research_clip_playback), never from the selection.
    json animator;
    if (animations) {
        opt.animations = true;
        opt.clip_prefixes = clip_prefixes;
        if (clips == "locomotion" || research) {
            Gw2Dat dat;
            load_cli_dat(dat, need(a, "dat"));
            std::string stances = has(a, "stance") ? a.at("stance") : std::string("u");
            stances.erase(std::remove(stances.begin(), stances.end(), ','), stances.end());
            rp::CharacterAnimator an = rp::plan_character_animator(dat, m.race + m.gender, stances, opt.metres);
            if (clips == "locomotion") {
                if (!an.ok) fail(an.error);
                // R6 BR4: research also keeps each transition's flag-preferred variant, the clip
                // its metadata describes; the ordinary export keeps the plan's own selection.
                opt.clip_select = research ? an.researchClipSelect : an.clipSelect;
            }
            if (research && an.ok) {
                opt.clip_uses = std::move(an.uses);
                for (char c : stances)
                    if (c >= 'a' && c <= 'z' && opt.clip_uses_stances.find(c) == std::string::npos) opt.clip_uses_stances += c;
            } else if (research) {
                opt.clip_uses_unavailable = "no animator plan: " + an.error;
            }
            if (an.ok) animator = std::move(an.json);
        }
    }
    const json look_json = {{"saved", saved}, {"face", look.face}, {"hair", look.hair}, {"beard", look.beard},
                 {"skin_color", look.skin_color},
                 {"hair_color", look.hair_color}, {"hair_color2", look.hair_color2}, {"ears", look.ears},
                 {"eye_color", look.eye_color}, {"pattern", look.pattern}, {"pattern_color", look.pattern_color},
                 {"glow_color", look.glow_color}, {"glow_intensity", look.glow_intensity}, {"physique", look.physique}, {"sliders", look.sliders}};
    if (research) {  // into the one sidecar assemble_character writes: settings, look, plan; no paths
        std::map<std::string, std::string> args(a.begin(), a.end());
        for (const char* f : {"manifest", "dat", "out", "index", "cmap"})  // UTF-8, for the base names
            if (has(a, f)) args[f] = utf8_arg((std::string("--") + f).c_str());
        opt.research_source = {{"cli", rp::research_cli_record(args, record_identity)},
                               {"look", rp::research_look_record(look, saved)}};  // free text projected
        if (!animator.is_null()) opt.research_source["animator"] = animator;
    }
    // Default: a folder with body.glb + one file per piece; --combined: one file.
    rp::AssemblyReport rep = combined ? rp::assemble_character(m, need(a, "dat"), utf8_arg("--out"), opt)
                                      : rp::assemble_character_separate(m, need(a, "dat"), utf8_arg("--out"), opt);
    if (!rep.ok) fail(rep.error);
    const std::string sidecar = research ? rp::research_sidecar_path(utf8_arg("--out")) : std::string();
    json parts = json::array();
    for (const rp::AssemblyPart& p : rep.parts)
        parts.push_back({{"part", p.name}, {"status", p.status}, {"reason", p.reason}, {"mesh", p.mesh},
                         {"file", p.file}, {"covered_by", p.covered_by}});
    json j;
    j["ok"] = true;
    j["joints"] = rep.joints;
    j["weapons"] = rp::to_string(opt.weapons);
    j["mode"] = combined ? "combined" : "separate";
    j["look"] = look_json;
    j["parts"] = parts;
    if (animations) j["clips"] = rep.clips.size();
    if (research) j["research"] = sidecar;
    warn(j, rep.warnings);
    emit(j);
}

// VRChat avatar: character-vrchat --manifest m --dat d --out <dir> [--weapons
// stowed|hands|none (default none)] [--blender <blender.exe>] -- the saved look,
// one combined model in metres with humanoid bone names, face keys and
// visemes; Blender (found or given) turns it into an .fbx for Unity.
// --animator [--stance u,w,g]: also the race's GW2 locomotion (ripper/animator.h):
// the clips its animation machine plays for each stance, and <name>.animator.json
// beside the .fbx for the Unity menu Castlemist > Character > Build GW2 Animator.
void cmd_character_vrchat(const Args& a) {
    namespace rp = castlemist::ripper;
    namespace ch = castlemist::character;
    ch::CharacterManifest m = read_manifest(a);
    rp::AssemblyOptions opt;
    opt.weapons = rp::WeaponPlacement::None;
    if (has(a, "weapons")) {
        const std::string w = a.at("weapons");
        opt.weapons = w == "stowed" ? rp::WeaponPlacement::Stowed : w == "hands" ? rp::WeaponPlacement::Hands
                                                                                  : rp::WeaponPlacement::None;
    }
    open_index(a);
    ch::LookStore store;
    std::string err;
    ch::CharacterLook look;
    if (store.load(ch::default_look_file(), &err)) look = store.get(m.name).value_or(ch::CharacterLook{});
    ensure_cmap(a);
    add_missing_back_dyes(a, m);
    put_on_outfit(a, m);
    rp::apply_look(opt, look, m.race, m.gender);
    json animator;
    size_t an_clips = 0;
    if (has(a, "animator")) {
        Gw2Dat dat;
        load_cli_dat(dat, need(a, "dat"));
        std::string stances = has(a, "stance") ? a.at("stance") : std::string("u");
        stances.erase(std::remove(stances.begin(), stances.end(), ','), stances.end());
        std::vector<std::string> extra;  // --extra-clips umm,uma: more clips by name prefix (e.g. the rider's mounted set)
        if (has(a, "extra-clips")) {
            std::stringstream ss(a.at("extra-clips"));
            for (std::string t; std::getline(ss, t, ',');) if (!t.empty()) extra.push_back(t);
        }
        rp::CharacterAnimator an = rp::plan_character_animator(dat, m.race + m.gender, stances, true, extra);
        if (!an.ok) fail(an.error);
        opt.animations = true;
        opt.clip_select = an.clipSelect;
        an_clips = an.clipSelect.size();
        animator = std::move(an.json);
    }
    rp::VrchatOptions vo;
    if (has(a, "blender")) vo.blender_exe = utf8_arg("--blender");
    rp::VrchatReport r = rp::export_vrchat(m, need(a, "dat"), utf8_arg("--out"), opt, vo);
    if (!r.ok) fail(r.error);
    json out{{"ok", true}, {"glb", r.glb}, {"fbx", r.fbx}, {"notes", r.notes}, {"blender", r.blender},
             {"joints", r.joints}, {"physbone_chains", r.physbone_chains}};
    warn(out, r.assembly.warnings);
    if (!animator.is_null()) {
        const std::string path = r.glb.substr(0, r.glb.size() - std::string(".glb").size()) + ".animator.json";
        const std::string text = animator.dump(1);
        write_out(std::filesystem::u8path(path), text.data(), text.size(), path);
        out["animator"] = path;
        json per = json::array();
        for (const json& st : animator["stances"])
            per.push_back({{"stance", st["stance"]}, {"states", st["states"].size()}, {"clips", st["clips"].size()},
                           {"missing", st["missing"]}, {"extras", st["extras"]}});
        out["animator_stances"] = per;
        out["animator_clips"] = an_clips;
    }
    emit(out);
}

// ---- armor sets (castlemist::armor) ----

json armor_piece_json(const castlemist::armor::Piece& p) {
    char token[24];
    std::snprintf(token, sizeof token, "0x%llX", static_cast<unsigned long long>(p.token));
    json j{{"skin", p.skin_id}, {"name", p.name}, {"code", p.code}, {"token", p.token ? json(token) : json()},
           {"model", p.token != 0}, {"default_dyes", p.default_dyes}};
    if (p.races) j["only_races"] = castlemist::armor::race_bit_names(p.races);
    return j;
}

// One set; `pieces`: each slot's piece and alternates too.
json armor_set_json(const castlemist::armor::ArmorSet& s, bool pieces) {
    namespace ar = castlemist::armor;
    json j{{"key", s.key}, {"name", s.display_name}, {"code", s.code}, {"weight", ar::weight_name(s.weight)},
           {"pieces", s.land_pieces()}, {"complete", s.complete()}, {"found_by", ar::found_names(s.found_by)}};
    if (!s.other_names.empty()) j["other_names"] = s.other_names;
    if (!s.boxes.empty()) j["boxes"] = s.boxes;
    if (!s.lists.empty()) j["unlock_lists"] = s.lists;
    if (!s.achievements.empty()) j["achievements"] = s.achievements;
    json also = json::array();
    for (const ar::AlsoIn& a : s.also_in) also.push_back({{"weight", ar::weight_name(a.weight)}, {"key", a.key}});
    if (!also.empty()) j["also_in"] = also;
    json same_box = json::array();
    for (const ar::AlsoIn& a : s.same_box) same_box.push_back({{"weight", ar::weight_name(a.weight)}, {"key", a.key}});
    if (!same_box.empty()) j["same_box"] = same_box;
    json variants = json::array();
    for (const ar::Variant& v : s.variants) {
        json e{{"name", v.name}, {"skins", v.skins}};
        if (v.races) e["races"] = ar::race_bit_names(v.races);
        variants.push_back(std::move(e));
    }
    if (!variants.empty()) j["variants"] = variants;
    if (!s.races.empty() || s.race_limited) {
        j["races"] = s.races;
        j["race_limited"] = s.race_limited;
    }
    if (pieces) {
        json slots = json::array();
        for (const ar::SetSlot& sl : s.slots) {
            json e = armor_piece_json(sl.primary);
            e["slot"] = ar::slot_name(sl.slot);
            json alts = json::array();
            for (const ar::Piece& p : sl.alternates) alts.push_back(armor_piece_json(p));
            if (!alts.empty()) e["alternates"] = alts;
            slots.push_back(std::move(e));
        }
        j["slots"] = slots;
    }
    return j;
}

// The armor set catalogue from the content map (built from --dat when the cache is missing or
// old) and the game names (--names, else content_names.tsv beside the exe). `timing` gets the
// milliseconds each step took.
castlemist::armor::Catalogue armor_catalogue(const Args& a, json& timing) {
    namespace ar = castlemist::armor;
    using clock = std::chrono::steady_clock;
    auto ms = [](clock::time_point from) {
        return std::chrono::duration<double, std::milli>(clock::now() - from).count();
    };
    auto t0 = clock::now();
    ensure_cmap(a);
    if (!castlemist::cmap::built()) fail("no content map: pass --cmap, or --dat with an index DB");
    timing["content_map_ms"] = ms(t0);
    if (castlemist::cmap::armor_skins().empty())
        fail("the content map has no armor skins: it is from another game build (pass --dat and --index to rebuild it)");
    const std::filesystem::path names = has(a, "names") ? std::filesystem::path(utf8_arg("--names"))
                                                         : exe_dir() / "content_names.tsv";
    t0 = clock::now();
    ar::Inputs in = ar::inputs_from_content_map(ar::read_skin_names(names));
    timing["inputs_ms"] = ms(t0);
    timing["named_skins"] = in.names.size();
    t0 = clock::now();
    ar::Catalogue cat = ar::group(in);
    timing["grouping_ms"] = ms(t0);
    return cat;
}

// --set KEY [--weight W]: the set with that key, else the best set with that name or code. A
// key names one weight, so --weight with a key of another weight is an error, not ignored.
const castlemist::armor::ArmorSet& armor_set_arg(const castlemist::armor::Catalogue& cat, const Args& a) {
    namespace ar = castlemist::armor;
    const std::string key = utf8_arg("--set");
    if (key.empty()) fail("missing required argument --set");
    const uint8_t weight = has(a, "weight") ? ar::weight_from_name(a.at("weight")) : 0xFF;
    if (has(a, "weight") && weight == 0xFF) fail("--weight must be light, medium, heavy or clothing");
    const ar::ArmorSet* set = cat.find(key);
    if (set && weight != 0xFF && set->weight != weight)
        fail("the set " + key + " is " + ar::weight_name(set->weight) + ", not " + ar::weight_name(weight) +
             ": leave --weight out, or give the set's name");
    if (!set) set = cat.find_named(key, weight);
    if (!set) fail("no armor set with the key or name " + key);
    return *set;
}

// armor-sets [--dat D --index DB] [--cmap F] [--names TSV] [--weight W] [--complete] [--filter TEXT]
// [--min-pieces N] [--found WAY] [--set KEY] [--races] [--pieces]: the armor sets (castlemist::armor).
void cmd_armor_sets(const Args& a) {
    namespace ar = castlemist::armor;
    ar::Filter f;
    if (has(a, "weight")) {
        const uint8_t w = ar::weight_from_name(a.at("weight"));
        if (w == 0xFF) fail("--weight must be light, medium, heavy or clothing");
        f.weights = 1u << w;
    }
    f.complete_only = has(a, "complete");
    if (has(a, "filter")) f.text = utf8_arg("--filter");
    if (has(a, "min-pieces")) f.min_pieces = static_cast<int>(to_u64(a.at("min-pieces")));
    if (has(a, "found")) {
        const std::string w = a.at("found");
        f.found_by = w == "name" ? ar::FoundName : w == "internal" ? ar::FoundInternalName : w == "box" ? ar::FoundBox
                     : w == "list" ? ar::FoundUnlockList : w == "achievement" ? ar::FoundAchievement : 0u;
        if (!f.found_by) fail("--found must be name, internal, box, list or achievement");
    }
    json timing = json::object();
    ar::Catalogue cat = armor_catalogue(a, timing);
    if (has(a, "races")) {  // which races have every piece: needs the Composite
        Gw2Dat dat;
        load_cli_dat(dat, need(a, "dat"));
        open_index(a);
        std::string err;
        auto comp = castlemist::ripper::load_composite(dat, &err);
        if (!comp) fail("no Composite in the dat: " + err);
        ar::mark_races(cat, *comp);
    }
    json out{{"ok", true}, {"armor_skins", cat.skins}, {"ungrouped_skins", cat.ungrouped},
             {"outfit_skins", cat.outfit_skins}, {"timing", timing}};
    if (has(a, "set")) {
        out["set"] = armor_set_json(armor_set_arg(cat, a), true);
        emit(out);
        return;
    }
    const std::vector<const ar::ArmorSet*> shown = ar::filter(cat, f);
    json counts{{"groups", cat.sets.size()}, {"shown", shown.size()}};
    size_t complete = 0, partial = 0, by_way[5] = {};
    std::array<size_t, 4> complete_by_weight{};
    for (const ar::ArmorSet* s : shown) {
        if (s->complete()) ++complete, ++complete_by_weight[s->weight];
        else ++partial;
        for (int b = 0; b < 5; ++b) by_way[b] += (s->found_by >> b) & 1;
    }
    counts["complete"] = complete;
    counts["partial"] = partial;
    counts["complete_by_weight"] = {{"Clothing", complete_by_weight[0]}, {"Light", complete_by_weight[1]},
                                    {"Medium", complete_by_weight[2]}, {"Heavy", complete_by_weight[3]}};
    counts["found_by"] = {{"Name", by_way[0]}, {"Internal", by_way[1]}, {"Box", by_way[2]}, {"List", by_way[3]},
                          {"Achievement", by_way[4]}};
    out["counts"] = counts;
    json sets = json::array();
    for (const ar::ArmorSet* s : shown) sets.push_back(armor_set_json(*s, has(a, "pieces")));
    out["sets"] = sets;
    emit(out);
}

// armor-set-export --set KEY [--weight W] [--variant NAME] --race R --gender G [--physique N] [--dye a,b,c,d
// [--dye-material M]] [--piece Slot=skin,...] [--look-of NAME [--looks FILE]] [--aquatic]
// (--glb FILE | --pieces DIR | --vrchat DIR [--blender exe]): one armor set on a race body,
// through the Character Ripper's exports. The body is the race's first face and hair unless
// --look-of names a character with a saved look.
void cmd_armor_set_export(const Args& a) {
    namespace ar = castlemist::armor;
    namespace rp = castlemist::ripper;
    namespace ch = castlemist::character;
    // The request first: a bad flag fails before the dat or the content map is opened.
    const int modes = int{has(a, "glb")} + int{has(a, "pieces")} + int{has(a, "vrchat")};
    if (modes != 1) fail("give one of --glb <file>, --pieces <dir> or --vrchat <dir>");
    ar::SetRequest req;
    req.race = ar::race_name(need(a, "race"));
    req.gender = ar::gender_name(need(a, "gender"));
    if (req.race.empty()) fail("--race must be asura, charr, human, norn or sylvari");
    if (req.gender.empty()) fail("--gender must be male or female");
    if (has(a, "physique")) req.physique = to_int(a.at("physique"));
    req.aquatic = has(a, "aquatic");
    if (has(a, "dye")) {  // four dye colour ids; a missing or empty one is Dye Remover
        int material = ar::kDyeMaterialAuto;  // each piece's own material for the channel
        if (has(a, "dye-material") && a.at("dye-material") != "auto") {
            for (int i = 0; i < 4; ++i)
                if (a.at("dye-material") == rp::kDyeMaterials[i]) material = i;
            if (material < 0) fail("--dye-material must be auto, cloth, leather, metal or fur");
        }
        std::array<ar::SetDye, 4> dyes{};
        std::stringstream ss(a.at("dye"));
        size_t n = 0;
        for (std::string t; std::getline(ss, t, ',');) {
            if (n >= 4) fail("--dye takes at most four colour ids");
            dyes[n++] = {t.empty() ? rp::kDyeRemover : parse_id(t, "--dye"), material};
        }
        for (; n < 4; ++n) dyes[n] = {rp::kDyeRemover, material};
        req.dyes = dyes;
    } else if (has(a, "dye-material")) {
        fail("--dye-material needs --dye");
    }
    if (has(a, "piece")) {  // "Helm=152,Coat=131": an alternate for a slot
        std::stringstream ss(a.at("piece"));
        for (std::string t; std::getline(ss, t, ',');) {
            const size_t eq = t.find('=');
            uint8_t slot = 0xFF;
            for (uint8_t i = 0; i < ar::kSlotCount; ++i)
                if (eq != std::string::npos && t.substr(0, eq) == ar::slot_name(i)) slot = i;
            if (slot == 0xFF) fail("--piece wants Slot=skin,...: " + t);
            req.choices[slot] = parse_id(t.substr(eq + 1), "--piece");
        }
    }
    bool saved = false;
    if (has(a, "look-of")) {
        ch::LookStore store;
        std::string err;
        const std::filesystem::path file = has(a, "looks") ? std::filesystem::path(utf8_arg("--looks")) : ch::default_look_file();
        if (!store.load(file, &err)) fail("cannot read the saved looks: " + err);
        req.look = ar::saved_look(store, {utf8_arg("--look-of")});
        if (!req.look) fail("no saved look for " + a.at("look-of"));
        saved = true;
    } else if (has(a, "looks")) {
        fail("--looks needs --look-of");
    }

    if (has(a, "template")) {  // else the template found beside the exe (tpl::auto_load)
        std::string err;
        if (!castlemist::tpl::load_from_file(utf8_arg("--template"), err)) fail("template: " + err);
    }
    json timing = json::object();
    const ar::Catalogue cat = armor_catalogue(a, timing);
    const ar::ArmorSet* set = &armor_set_arg(cat, a);
    // A set with several names: --variant, else the name given as --set ("Sheepskin").
    if (has(a, "variant")) {
        req.variant = utf8_arg("--variant");
        if (!set->variant(req.variant)) {
            std::string names;
            for (const ar::Variant& v : set->variants) names += (names.empty() ? "" : ", ") + v.name;
            fail(names.empty() ? set->label() + " has one name only: leave --variant out"
                               : "--variant must be one of: " + names);
        }
    } else if (const ar::Variant* v = set->variant(utf8_arg("--set"))) {
        req.variant = v->name;
    }

    const std::string dat_path = need(a, "dat");
    open_index(a);
    std::optional<castlemist::composite::Composite> comp;
    {
        Gw2Dat dat;
        load_cli_dat(dat, dat_path);
        std::string err;
        comp = rp::load_composite(dat, &err);
        if (!comp) fail("no Composite in the dat: " + err);
    }
    ar::SetAssembly as = ar::set_assembly(*set, req, &*comp);
    if (as.manifest.pieces.empty())
        fail("no piece of " + set->label() + " is made for " + req.race + " " + req.gender);

    json pieces = json::array();
    for (const ch::ManifestPiece& p : as.manifest.pieces) {
        json dyes = json::array(), materials = json::array();
        for (const ch::ManifestDye& d : p.dyes) dyes.push_back(d.color_id), materials.push_back(d.material);
        pieces.push_back({{"slot", p.slot}, {"skin", p.skin_id}, {"name", p.skin_name}, {"dyes", dyes},
                          {"dye_materials", materials},
                          {"model", ar::piece_model(*comp, req.race + req.gender, p.skin_token)}});
    }
    json out{{"set", armor_set_json(*set, false)}, {"name", as.manifest.name}, {"race", req.race}, {"gender", req.gender},
             {"look", saved ? "saved" : "default"}, {"physique", as.options.physique}, {"pieces", pieces},
             {"missing", as.missing}, {"timing", timing}};
    if (!as.variant.empty()) out["variant"] = as.variant;
    auto parts_json = [](const rp::AssemblyReport& rep) {
        json parts = json::array();
        for (const rp::AssemblyPart& p : rep.parts)
            parts.push_back({{"part", p.name}, {"status", p.status}, {"reason", p.reason}, {"mesh", p.mesh}, {"file", p.file}});
        return parts;
    };
    if (has(a, "vrchat")) {
        rp::VrchatOptions vo;
        if (has(a, "blender")) vo.blender_exe = utf8_arg("--blender");
        rp::VrchatReport r = rp::export_vrchat(as.manifest, dat_path, utf8_arg("--vrchat"), as.options, vo);
        if (!r.ok) fail(r.error);
        out["mode"] = "vrchat";
        out["glb"] = r.glb;
        out["fbx"] = r.fbx;
        out["blender"] = r.blender;
        out["parts"] = parts_json(r.assembly);
        warn(out, r.assembly.warnings);
    } else {
        const bool combined = has(a, "glb");
        const std::string path = utf8_arg(combined ? "--glb" : "--pieces");
        std::vector<std::string> covered;  // the body meshes kept under the armor
        rp::AssemblyReport rep = combined ? ar::export_set_glb(as, dat_path, path, &covered)
                                          : rp::assemble_character_separate(as.manifest, dat_path, path, as.options);
        if (!rep.ok) fail(rep.error);
        if (!covered.empty()) {
            std::string names;
            for (const std::string& n : covered) names += (names.empty() ? "" : ", ") + n;
            out["covered_body"] = covered;
            out["note"] = "The body under the armor is still in the file (" + names +
                          "). A viewer without UV discard shows that skin through the armor: hide those meshes there.";
        }
        out["mode"] = combined ? "combined" : "pieces";
        out[combined ? "glb" : "folder"] = path;
        out["joints"] = rep.joints;
        out["parts"] = parts_json(rep);
        warn(out, rep.warnings);
    }
    out["ok"] = true;
    emit(out);
}

// A race's Composite appearance entries by piece type (0-3 bare body, 5 face,
// 6 hair, 7 ears, 8-14 armor, others listed as found): token, meshes, textures.
void cmd_composite_types(const Args& a) {
    namespace rp = castlemist::ripper;
    using castlemist::npc::decode_token;
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::string error;
    auto comp = rp::load_composite(dat, &error);
    if (!comp) fail(error);
    const auto* r = comp->race(race_arg(a) + gender_arg(a));
    if (!r) fail("no such race");
    const int only = has(a, "type") ? static_cast<int>(to_u64(a.at("type"))) : -1;
    std::map<int, json> by_type;
    for (const auto& [token, f] : r->file_data) {
        json& t = by_type[f.type];
        if (t.is_null()) t = json{{"count", 0}, {"entries", json::array()}};
        t["count"] = t["count"].get<int>() + 1;
        if (only < 0 ? t["entries"].size() < 3 : f.type == only)
            t["entries"].push_back({{"token", token}, {"mesh", f.mesh_base}, {"overlap", f.mesh_overlap},
                                    {"texture", f.texture_base}, {"normal", f.texture_normal},
                                    {"flags", f.flags}, {"anim_role_override", f.anim_role_override},
                                    {"masks", f.mask_dye}, {"cut", f.mask_cut}, {"hide", f.hide_flags},
                                    {"skin_flags", f.skin_flags}, {"blit_set", f.blit_set}});
    }
    json types = json::object();
    for (auto& [type, t] : by_type) types[std::to_string(type)] = std::move(t);
    json styles = json::array();
    for (const auto& s : r->skin_styles) styles.push_back(s);
    auto presets_json = [](const std::vector<castlemist::composite::BoneScalePreset>& ps) {
        json out = json::array();
        for (const auto& p : ps) {
            json groups = json::array();
            for (const auto& g : p.groups) {
                json subs = json::array();
                for (const auto& s : g.subs)
                    subs.push_back({{"bone", s.bone}, {"flag", s.flag}, {"max", s.max}, {"min", s.min}, {"values", s.values}});
                groups.push_back({{"token", g.token}, {"weight", g.weight}, {"subs", subs}});
            }
            json morph_weights = json::array();
            for (const auto& m : p.morph_weights)
                morph_weights.push_back({{"token", m.name}, {"name", decode_token(m.name)}, {"value", m.value}});
            out.push_back({{"groups", groups}, {"second", p.morph_weights.size()}, {"morph_weights", morph_weights}});
        }
        return out;
    };
    json variants = json::array();
    for (size_t i = 0; i < r->variants.size() && i < 3; ++i) {
        const auto& v = r->variants[i];
        json comps = json::array();
        for (const auto& c : v.components) comps.push_back(c.token);
        variants.push_back({{"token", v.token}, {"name", castlemist::npc::decode_token(v.token)},
                            {"components", comps}, {"boneScaleIndex", v.bone_scale_index},
                            {"skinStyle", v.skin_style}});
    }
    json anim_overrides = json::array();
    for (const auto& anim : r->anim_overrides)
        anim_overrides.push_back({{"token", anim.anim_role}, {"role", decode_token(anim.anim_role)}, {"file_id", anim.file_id}});
    emit({{"ok", true}, {"types", types}, {"skin_styles", styles}, {"physiques", presets_json(r->body_bone_scales)},
          {"face_presets", presets_json(r->face_bone_scales)}, {"variants", r->variants.size()},
          {"variant_samples", variants}, {"skeleton_file", r->skeleton_file},
          {"name_token", r->name_token}, {"base_head_token", r->base_head_token},
          {"race_flags", r->flags}, {"race_type", r->type}, {"beards", r->beards},
          {"palettes", {{"eyes", r->eye_color_palette}, {"hair", r->hair_color_palette},
                        {"skin", r->skin_color_palette}, {"pattern", r->skin_pattern_palette}}},
          {"body_bone_scale_files", r->body_bone_scale_files}, {"anim_overrides", anim_overrides}});
}

// Research: where a Composite token lives, by --name (its decoded spelling): every race whose file data,
// faces, hair or ears hold it, plus the race's variantRefRace.
// ---- NPC voice lines (2026-11-02): the text manifest, the voice map, captured keys, the audio. ----

/// The decompressed bytes of the entry that holds @p fileId.
std::vector<uint8_t> bytes_by_fileid(Gw2Dat& dat, uint32_t fileId) {
    uint32_t base = get_by_base_id(dat, fileId);
    if (base == 0 || base - 1 >= dat.mft_data_list.size()) fail("no entry for fileId " + std::to_string(fileId));
    const MftData& e = dat.mft_data_list[base - 1];
    return decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag);
}

/// txtv: every {textId, voiceId}, in file order, through the browser's checked reader (castlemist::txtv::read;
/// review R46b M7: a declared count the chunk cannot hold is refused, never read past the pairs).
std::vector<castlemist::txtv::TextVoice> read_text_voices(Gw2Dat& dat, uint32_t fileId) {
    std::vector<uint8_t> d = bytes_by_fileid(dat, fileId);
    std::vector<castlemist::txtv::TextVoice> out;
    if (!castlemist::txtv::read(d, out)) fail("fileId " + std::to_string(fileId) + " is not a txtv voice map that reads");
    return out;
}

// text-base --dat D [--file-id 110865] --out strs_textbase.csv: "fileId,baseTextId" for every language's strs
// files (txtm: strs file j holds textIds j*stringsPerFile ..), the table castlemist::skeys decrypts with.
void cmd_text_base(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const uint32_t fid = has(a, "file-id") ? id_arg(a, "file-id") : 110865;
    std::vector<uint8_t> d = bytes_by_fileid(dat, fid);
    castlemist::core::PackfileReader r; size_t root;
    if (!castlemist::core::open_chunk(d, "txtm", r, root)) fail("not a txtm text manifest");
    const uint32_t per = r.u32(root);
    size_t langs; uint32_t nl = r.array(root + 4, langs);
    std::ofstream of(need(a, "out"));
    of << "fileId,baseTextId\n";
    size_t rows = 0;
    // One language (default English): the reverse lookup textId -> strs file must not mix them.
    const std::string want = has(a, "lang") ? a.at("lang") : std::string("English");
    json names = json::array();
    for (uint32_t l = 0; l < nl; ++l) {
        const std::string name = std::filesystem::path(castlemist::core::language_name(l)).string();
        names.push_back(name);
        if (name != want) continue;
        size_t fn; uint32_t nf = r.array(langs + size_t(l) * r.array_ptr_size(), fn);
        for (uint32_t j = 0; j < nf; ++j)
            if (uint32_t f = r.fileref(fn + size_t(j) * r.pointer_size())) { of << f << "," << uint64_t(j) * per << "\n"; ++rows; }
    }
    of.close();
    if (!of) fail("cannot write output file: " + need(a, "out"));
    emit({{"ok", true}, {"stringsPerFile", per}, {"languages", names}, {"rows", rows}});
}

// text-voices --dat D [--file-id 198300] --out voices.csv: the whole txtv as "textId,voiceId".
void cmd_text_voices(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    auto v = read_text_voices(dat, has(a, "file-id") ? id_arg(a, "file-id") : 198300);
    std::ofstream of(need(a, "out"));
    of << "textId,voiceId\n";
    for (const auto& r : v) of << r.text_id << "," << r.voice_id << "\n";
    of.close();
    if (!of) fail("cannot write output file: " + need(a, "out"));
    emit({{"ok", true}, {"rows", v.size()}});
}

// text-lines --dat D --keys textkeys.csv --textbase strs_textbase.csv [--voices-file-id 198300] [--around N]:
// for every captured textId (and N either side of it), its voiceId and decrypted English text.
void cmd_text_lines(const Args& a) {
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const castlemist::skeys::PairLoad loaded = castlemist::skeys::load_keys_and_textbase(
        std::filesystem::u8path(need(a, "keys")).wstring(), std::filesystem::u8path(need(a, "textbase")).wstring());
    if (loaded.keys < 0) fail("cannot read the keys");
    if (loaded.textbase < 0) fail("cannot read the textbase");
    auto voices = read_text_voices(dat, has(a, "voices-file-id") ? id_arg(a, "voices-file-id") : 198300);
    std::unordered_map<uint32_t, uint32_t> voice;
    for (const auto& r : voices) voice[r.text_id] = r.voice_id;
    const long around = has(a, "around") ? static_cast<long>(to_u64(a.at("around"))) : 0;
    std::set<uint32_t> ids;
    {
        std::ifstream in(need(a, "keys"));
        std::string line;
        while (std::getline(in, line)) {
            if (line.empty() || !std::isdigit(static_cast<unsigned char>(line[0]))) continue;
            long t = std::stol(line.substr(0, line.find(',')));
            for (long k = t - around; k <= t + around; ++k) if (k > 0) ids.insert(static_cast<uint32_t>(k));
        }
    }
    std::unordered_map<uint32_t, std::vector<uint8_t>> cache;
    json rows = json::array();
    const castlemist::skeys::Snapshot tables = castlemist::skeys::snapshot();   // file, base and text agree (R46b M6)
    for (uint32_t t : ids) {
        std::wstring text;
        const castlemist::skeys::TextLocation loc = castlemist::skeys::locate_textid(tables, t);
        if (uint32_t f = loc.file_id) {
            const long long base = loc.base;
            auto it = cache.find(f);
            if (it == cache.end()) {
                std::vector<uint8_t> b;
                try { b = bytes_by_fileid(dat, f); } catch (...) {}
                it = cache.emplace(f, std::move(b)).first;
            }
            if (base >= 0 && t >= base && it->second.size() >= 4)
                text = castlemist::skeys::decode_record_text(tables, it->second.data(), it->second.size(), base, uint32_t(t - base));
        }
        auto vi = voice.find(t);
        rows.push_back({{"textId", t}, {"voiceId", vi != voice.end() ? json(vi->second) : json()}, {"text", std::filesystem::path(text).string()}});
    }
    emit({{"ok", true}, {"lines", rows}});
}

/// A spoken line's audio by its txtv voiceId (2026-11-02): the voice bank index (ABIX, BankIndexData; the
/// 49317-entry one, fileId 184691) lists per language one bank per ten voices, its entry voiceId / 10 a filename
/// (self-relative pointer to a fileref); the bank (ABNK / BKCK, BankFileData V0..V2) is read by
/// castlemist::audio::findVoice, the same walk the browser lists the bank's voices from, so the two agree on
/// what each voice holds (review R46 M3). Language 0 is English.
struct VoiceBank {
    uint32_t bank = 0;                     // the bank's fileId; 0 when the index names none
    bool local = false;                    // the bank's bytes were read from this dat
    std::vector<uint8_t> bytes;
    castlemist::audio::VoiceLookup voice;  // what the bank says about the voice
};
VoiceBank voice_audio(Gw2Dat& dat, uint32_t voiceId, uint32_t indexFileId, uint32_t language) {
    namespace au = castlemist::audio;
    VoiceBank v;
    std::vector<uint8_t> idx = bytes_by_fileid(dat, indexFileId);
    // Every level is read inside the BIDX chunk (review R46b, adjacent to M7), through the reader the browser's
    // summary uses too (review R46c).
    au::BankIndex ix;
    std::string why;
    if (!au::openBankIndex(idx.data(), idx.size(), ix, why)) {
        fail(why.rfind("the bank index", 0) == 0 ? why : "not a readable BIDX bank index: " + why);
    }
    uint32_t nb = 0;
    size_t names = 0;
    if (!au::bankIndexList(ix, language, nb, names, why)) fail(why);
    if (voiceId / 10 >= nb) return v;
    uint32_t bank = 0;
    if (!au::bankIndexFileId(ix, names, voiceId / 10, bank))
        fail("the bank index's entry for voice " + std::to_string(voiceId) + " points outside its BIDX chunk");
    v.bank = bank;
    if (!v.bank) return v;                                           // no bank for these ten voices
    try { v.bytes = bytes_by_fileid(dat, v.bank); v.local = true; } catch (...) { return v; }
    v.voice = castlemist::audio::findVoice(v.bytes.data(), v.bytes.size(), voiceId);
    return v;
}

// voice-export --dat D --voice-id N --out <stem> [--index-file-id 184691] [--language 0]: the spoken line's audio as
// <stem>.<mp3|mp2|mp1|ogg|wav|flac>, from its voice bank (voice_audio). Each failure says which it is: no bank for the
// voice, a bank that is not local, a bank whose slot table does not read, a voice the bank does not hold, or a
// voice whose slot holds no whole audio file (with the browser's reason: likely encrypted, unsupported or
// unreadable). A whole WAV / FLAC is written and reported "export only", as the browser lists it.
void cmd_voice_export(const Args& a) {
    namespace au = castlemist::audio;
    const uint32_t vid = id_arg(a, "voice-id");   // before the dat loads (R8-6)
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const VoiceBank v = voice_audio(dat, vid, has(a, "index-file-id") ? id_arg(a, "index-file-id") : 184691,
                                    has(a, "language") ? static_cast<uint32_t>(to_u64(a.at("language"))) : 0);
    const std::string voice = "voice " + std::to_string(vid), bank = "bank " + std::to_string(v.bank);
    if (!v.bank) fail(voice + ": the bank index names no bank for it");
    if (!v.local) fail(voice + ": " + bank + " is not in this dat");
    if (v.voice.result == au::VoiceLookup::BankUnreadable)
        fail(voice + ": " + bank + "'s slot table could not be read (" + v.voice.error + ")");
    if (v.voice.result == au::VoiceLookup::NotInBank) fail(voice + ": not in " + bank);
    const au::BankEntry& e = v.voice.entry;
    if (e.state != au::BankEntry::Audio) fail(voice + " (" + bank + "): not playable: " + au::bankEntryStatus(e));
    // A whole, validated file (walkBank): written whatever its codec. Like the browser, say whether the player
    // decodes it: "export only" for WAV / FLAC (review R46b M5a), and a probe for MP3 / Ogg Vorbis, whose failure
    // is its own diagnostic ("decode": "failed").
    const char* ext = au::fileExtension(e.codec);
    const std::string out = need(a, "out") + ext;
    write_out(out, v.bytes.data() + e.audioOff, e.audioLen, out);
    const bool playable = au::playableCodec(e.codec);
    const char* decode = !playable ? "not tried"
                       : castlemist::snd::probe(v.bytes.data() + e.audioOff, e.audioLen).ok ? "ok" : "failed";
    json files = json::array();
    files.push_back({{"file", out}, {"codec", au::codecName(e.codec)}, {"bytes", e.audioLen}, {"slot", e.slot}, {"offset", e.audioOff},
                     {"playable", playable}, {"status", au::bankEntryStatus(e)}, {"decode", decode}});
    emit({{"ok", true}, {"bank", v.bank}, {"files", files}});
}

// ---- audio-bank-census (EXT1 row 3, 2026-12-16) ----
// audio-bank-census --dat D --index DB [--limit N] [--examples K] [--decode 0|1] [--voices-file-id 198300]
//                   [--asnd 1] [--banks 0]:
// every ABNK the index lists, walked by struct (castlemist::audio::walkBank) and, side by side, by the old
// MP3 frame scan (extractByFrameScan; for a bank the walk cannot read, also what the validated fallback,
// recoverClips, keeps of it). Only codecs the player decodes are probed; a whole WAV / FLAC is counted export-only
// (decode_not_tried_export_only, export_only_<codec>). One JSON object: bank and slot counts per state and codec, the flags
// and ASND format byte against the state, proofs that each playable span is in bounds, disjoint and a
// complete MP3 frame chain / Ogg page chain that decodes (snd::probe) to the stored length, the clip
// counts before and after, and example banks whose boundaries changed. --asnd 1 also compares every ASND
// (--banks 0 skips the banks).
namespace {

/// The MP3 frame chain from b[0]: frames walked, and where it stopped (an ID3v2 tag is skipped first).
struct Mp3Chain { size_t frames = 0; size_t end = 0; };
Mp3Chain mp3_chain(const uint8_t* b, size_t n) {
    Mp3Chain c;
    size_t i = 0;
    if (n >= 10 && b[0] == 'I' && b[1] == 'D' && b[2] == '3')
        i = 10 + ((size_t(b[6] & 0x7F) << 21) | (size_t(b[7] & 0x7F) << 14) | (size_t(b[8] & 0x7F) << 7) | size_t(b[9] & 0x7F));
    while (i + 4 <= n) {
        const size_t l = castlemist::audio::detail::mp3FrameLen(b, n, i);
        if (!l) break;
        i += l; ++c.frames;
    }
    c.end = i;
    return c;
}

/// The Ogg page chain from b[0]: pages walked, where it stopped, and whether the last page is end-of-stream.
struct OggChain { size_t pages = 0; size_t end = 0; bool eos = false; };
OggChain ogg_chain(const uint8_t* b, size_t n) {
    OggChain c;
    size_t i = 0;
    while (i + 27 <= n && std::memcmp(b + i, "OggS", 4) == 0) {
        const size_t segs = b[i + 26];
        if (i + 27 + segs > n) break;
        size_t body = 0;
        for (size_t k = 0; k < segs; ++k) body += b[i + 27 + k];
        const size_t next = i + 27 + segs + body;
        if (next > n) break;
        c.eos = (b[i + 5] & 4) != 0;
        i = next; ++c.pages;
    }
    c.end = i;
    return c;
}

double byte_entropy(const uint8_t* b, size_t n) {
    if (!n) return 0;
    size_t h[256] = {};
    for (size_t i = 0; i < n; ++i) ++h[b[i]];
    double e = 0;
    for (size_t k : h) if (k) { const double p = double(k) / double(n); e -= p * std::log2(p); }
    return e;
}

} // namespace

void cmd_audio_bank_census(const Args& a) {
    namespace au = castlemist::audio;
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    const size_t limit = has(a, "limit") ? to_u64(a.at("limit")) : 0;
    const size_t maxExamples = has(a, "examples") ? to_u64(a.at("examples")) : 8;
    const bool decode = !has(a, "decode") || a.at("decode") != "0";
    std::unordered_map<uint32_t, uint32_t> voiceText;   // voiceId -> textId
    try {
        for (const auto& r : read_text_voices(dat, has(a, "voices-file-id") ? id_arg(a, "voices-file-id") : 198300)) voiceText[r.voice_id] = r.text_id;
    } catch (const std::exception&) {}

    std::map<std::string, size_t> c;                     // named counters
    std::map<std::string, size_t> fallbackWhy, unreadableWhy, unsupportedWhy, flagsByState, formatByCodec, versions;
    std::map<long, size_t> oldMinusNew;                  // per bank: old clip count - new playable count
    json examples = json::array(), worst = json::array();
    double maxLenErr = 0, sumLenErr = 0; size_t nLenErr = 0;
    double minEncEntropy = 9, sumEncEntropy = 0; size_t nEnc = 0;
    double minAudioEntropy = 9;

    std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "ABNK", 0, false, false, 1000000);
    if (limit && bases.size() > limit) bases.resize(limit);
    if (has(a, "banks") && a.at("banks") == "0") bases.clear();   // --banks 0: the ASND pass only
    c["index_banks"] = bases.size();
    size_t done = 0;
    for (uint32_t b : bases) {
        if (++done % 2000 == 0) std::cerr << done << "/" << bases.size() << std::endl;
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) { ++c["banks_missing_in_dat"]; continue; }
        std::vector<uint8_t> d;
        try { d = decompress_entry(read_entry_bytes(dat.file_info.file_path, dat.mft_data_list[b - 1]), dat.mft_data_list[b - 1].compression_flag); }
        catch (...) { ++c["banks_read_error"]; continue; }
        if (d.size() < 12 || d[0] != 'P' || d[1] != 'F' || std::memcmp(d.data() + 8, "ABNK", 4) != 0) { ++c["banks_not_abnk_now"]; continue; }
        ++c["banks"];

        const std::vector<au::Clip> old = au::extractByFrameScan(d.data(), d.size());
        c["old_clips"] += old.size();
        c["old_clips_ogg_or_other"] += static_cast<size_t>(std::count_if(old.begin(), old.end(), [](const au::Clip& k) { return k.codec != au::CODEC_MP3; }));
        const au::BankWalk w = au::walkBank(d.data(), d.size());
        if (!w.ok) {
            // extract() falls back to the scan for these, and keeps only the whole files it finds (recoverClips,
            // review R46c M5a): the raw scan's count against what the fallback actually offers.
            const size_t recovered = au::recoverClips(d.data(), d.size()).size();
            ++c["banks_fallback"]; ++fallbackWhy[w.error];
            c["fallback_raw_scan_clips"] += old.size();
            c["fallback_recovered_clips"] += recovered;
            c["new_clips"] += recovered;
            continue;
        }
        ++c["banks_struct"];
        ++versions["BKCK v" + std::to_string(w.version) + (w.pointerSize == 8 ? " 64-bit" : " 32-bit")];

        // Slot spans: in bounds (walkBank guarantees it), ordered and disjoint.
        std::vector<std::pair<size_t, size_t>> spans;
        uint32_t bankGroup = UINT32_MAX; bool groupOk = true, slotOk = true;
        size_t playable = 0, encrypted = 0, filled = 0;   // playable: whole audio files (export-only ones too)
        json bankAudio = json::array();
        for (const au::BankEntry& e : w.entries) {
            ++c["slots"];
            ++c[std::string("slots_") + au::bankEntryStateName(e.state)];
            ++flagsByState[std::string(au::bankEntryStateName(e.state)) + " flags=0x" + [&] { char h[16]; std::snprintf(h, 16, "%x", e.flags); return std::string(h); }()];
            if (e.state == au::BankEntry::Empty) { if (e.voiceId) ++c["empty_slots_with_voiceId"]; continue; }
            ++filled;   // every state but Empty (review R46b L4: unsupported and unreadable slots count too)
            if (e.flags) ++c[std::string("flagged_slots_offset_") + (e.offset != 0.0f ? "nonzero" : "zero")];
            else if (e.offset != 0.0f) ++c["unflagged_slots_offset_nonzero"];
            spans.emplace_back(e.dataOff, e.dataOff + e.dataLen);
            if (bankGroup == UINT32_MAX) bankGroup = e.voiceId / 10;
            if (e.voiceId / 10 != bankGroup) groupOk = false;
            if (e.voiceId % 10 != e.slot) slotOk = false;
            if (e.voiceId == 0) ++c["filled_slots_voiceId_0"];
            if (voiceText.count(e.voiceId)) ++c["filled_slots_voiceId_in_txtv"];
            if (e.state == au::BankEntry::Unreadable) { ++unreadableWhy[e.note]; continue; }
            if (e.state == au::BankEntry::Unsupported) { ++unsupportedWhy[e.note]; continue; }
            if (e.state == au::BankEntry::Audio && !e.note.empty()) ++c["audio_slots_" + e.note];
            au::AsndInfo ai;
            au::parseAsnd(d.data() + e.dataOff, e.dataLen, ai);
            ++formatByCodec[std::string(e.state == au::BankEntry::Audio ? au::codecName(e.codec) : "encrypted") + " format=" + std::to_string(ai.format)];
            if (ai.otherLen) {
                ++c[std::string("slots_with_otherData_") + au::bankEntryStateName(e.state)];
                const uint8_t* od = d.data() + e.dataOff + ai.otherOff;
                const bool pfModl = ai.otherLen >= 12 && od[0] == 'P' && od[1] == 'F' && std::memcmp(od + 8, "MODL", 4) == 0;
                ++c[std::string("otherData_") + (pfModl ? (od[2] & 4 ? "PF_v5_MODL" : "PF_v1_MODL") : "other") + "_" + au::bankEntryStateName(e.state)];
            }
            if (std::fabs(ai.length - e.length) > 1e-4f) ++c["slots_bank_length_ne_asnd_length"];
            const uint8_t* s = d.data() + e.audioOff;
            if (e.state == au::BankEntry::Encrypted) {
                ++encrypted;
                if (au::codecAt(s, e.audioLen) != au::CODEC_UNKNOWN) ++c["encrypted_with_lone_signature_at_0"];
                const double h = byte_entropy(s, e.audioLen);
                minEncEntropy = std::min(minEncEntropy, h); sumEncEntropy += h; ++nEnc;
                size_t at = 0;
                if (au::findAudioStart(s, e.audioLen, 0, at) != au::CODEC_UNKNOWN && at < 64) ++c["encrypted_with_signature_within_64B"];
                // Old-scan clips that started inside this encrypted span: garbage the old split produced.
                for (const au::Clip& k : old) if (k.offset >= e.audioOff && k.offset < e.audioOff + e.audioLen) ++c["old_clips_inside_encrypted_spans"];
                continue;
            }
            ++playable;
            ++c[std::string("audio_") + au::codecName(e.codec)];
            if (!au::playableCodec(e.codec)) ++c["audio_export_only"];
            minAudioEntropy = std::min(minAudioEntropy, byte_entropy(s, e.audioLen));
            // Chain proof: the stream starts at the span start and ends exactly at the span end.
            if (au::isMpeg(e.codec)) {
                const Mp3Chain ch = mp3_chain(s, e.audioLen);
                const size_t tail = e.audioLen - std::min(ch.end, e.audioLen);
                if (ch.end == e.audioLen) ++c["mp3_chain_exact"];
                else if (ch.end > e.audioLen) ++c["mp3_chain_last_frame_truncated"];
                else { ++c["mp3_chain_stops_early"]; c["mp3_chain_early_tail_bytes"] += tail; c["mp3_chain_early_tail_max"] = std::max(c["mp3_chain_early_tail_max"], tail); }
            } else if (e.codec == au::CODEC_OGG) {
                const OggChain ch = ogg_chain(s, e.audioLen);
                if (ch.end == e.audioLen) ++c["ogg_chain_exact"]; else ++c["ogg_chain_not_exact"];
                if (ch.eos) ++c["ogg_last_page_eos"];
            }
            // The player re-runs extract() on the clip: it must come back whole.
            const std::vector<au::Clip> again = au::extract(s, e.audioLen);
            if (again.size() == 1 && again[0].data.size() == e.audioLen) ++c["reextract_whole"]; else ++c["reextract_changed"];
            // Did the old scan find exactly this span?
            bool same = false;
            for (const au::Clip& k : old) if (k.offset == e.audioOff && k.data.size() == e.audioLen) same = true;
            ++c[same ? "spans_matching_old_clip" : "spans_not_matching_old_clip"];
            if (!same) {
                // How the old scan cut it: same end but a later start (the dropped-start case), or otherwise.
                bool laterStartSameEnd = false;
                for (const au::Clip& k : old)
                    if (k.offset > e.audioOff && k.offset < e.audioOff + e.audioLen && k.offset + k.data.size() == e.audioOff + e.audioLen)
                        laterStartSameEnd = true;
                ++c[laterStartSameEnd ? "changed_spans_old_started_later_same_end" : "changed_spans_other"];
                if (laterStartSameEnd)
                    for (const au::Clip& k : old)
                        if (k.offset > e.audioOff && k.offset < e.audioOff + e.audioLen && k.offset + k.data.size() == e.audioOff + e.audioLen) {
                            const size_t lost = k.offset - e.audioOff;
                            if (!c.count("changed_spans_dropped_bytes_min") || lost < c["changed_spans_dropped_bytes_min"]) c["changed_spans_dropped_bytes_min"] = lost;
                            c["changed_spans_dropped_bytes_max"] = std::max(c["changed_spans_dropped_bytes_max"], lost);
                        }
            }
            // Recorded before decoding: the bank's boundary comparison below must see every span,
            // decodable or not (review R46 L4).
            bankAudio.push_back({{"voiceId", e.voiceId}, {"codec", au::codecName(e.codec)}, {"offset", e.audioOff}, {"bytes", e.audioLen}, {"length_s", e.length}});
            // Only a codec the player decodes is probed: a whole WAV / FLAC is export-only, not a decode failure
            // (review R46c).
            if (decode && !au::playableCodec(e.codec)) ++c["decode_not_tried_export_only"];
            if (decode && au::playableCodec(e.codec)) {
                const castlemist::snd::ClipInfo info = castlemist::snd::probe(s, e.audioLen);
                if (!info.ok) { ++c["decode_failed"]; continue; }
                ++c["decode_ok"];
                // `length` may include the start `offset` (seen: decoded = length - offset).
                const double errL = std::fabs(info.seconds - double(e.length));
                const double errLO = std::fabs(info.seconds - double(e.length - e.offset));
                const double err = std::min(errL, errLO);
                maxLenErr = std::max(maxLenErr, err); sumLenErr += err; ++nLenErr;
                if (e.offset != 0.0f) ++c[errLO < errL ? "offset_slots_decoded_eq_length_minus_offset" : "offset_slots_decoded_eq_length"];
                if (err > 0.1) ++c["decode_length_off_by_more_than_0.1s"];
                if (err > 0.1 && worst.size() < maxExamples)
                    worst.push_back({{"baseId", b}, {"voiceId", e.voiceId}, {"codec", au::codecName(e.codec)}, {"stored_s", e.length},
                                     {"offset_s", e.offset}, {"decoded_s", info.seconds}});
            }
        }
        for (size_t k = 1; k < spans.size(); ++k) if (spans[k].first < spans[k - 1].first) { ++c["banks_slot_data_not_in_slot_order"]; break; }
        std::sort(spans.begin(), spans.end());
        for (size_t k = 1; k < spans.size(); ++k) if (spans[k].first < spans[k - 1].second) { ++c["banks_with_overlapping_slots"]; break; }
        if (!groupOk) ++c["banks_voiceIds_span_several_tens"];
        if (!slotOk) ++c["banks_slot_ne_voiceId_mod_10"];
        if (filled == 0) ++c["banks_no_filled_slot"];
        else if (encrypted == filled) ++c["banks_all_encrypted"];
        else if (playable == 0) ++c["banks_no_audio_slot"];   // filled, but none of it whole audio nor all encrypted
        c["new_clips"] += playable;
        c["new_encrypted_listed"] += encrypted;
        for (const au::Clip& k : old) {
            bool inAudio = false;
            for (const au::BankEntry& e : w.entries)
                if (e.state == au::BankEntry::Audio && k.offset >= e.audioOff && k.offset < e.audioOff + e.audioLen) inAudio = true;
            if (!inAudio) ++c["old_clips_outside_every_audio_span"];
        }
        const long diff = long(old.size()) - long(playable);
        ++oldMinusNew[diff];
        if (diff != 0) ++c["banks_clip_count_changed"];
        // Boundaries changed: a different count, or a playable span the old scan did not cut exactly.
        bool changed = diff != 0;
        for (const json& j : bankAudio) {
            bool same = false;
            for (const au::Clip& k : old) if (k.offset == j["offset"].get<size_t>() && k.data.size() == j["bytes"].get<size_t>()) same = true;
            if (!same) changed = true;
        }
        if (changed) {
            ++c["banks_boundaries_changed"];
            if (examples.size() < maxExamples || diff != 0) {
                json oldj = json::array();
                for (const au::Clip& k : old) oldj.push_back({{"codec", au::codecName(k.codec)}, {"offset", k.offset}, {"bytes", k.data.size()}});
                std::vector<uint32_t> f = get_by_file_id(dat, b);
                examples.push_back({{"baseId", b}, {"fileId", f.empty() ? 0u : *std::min_element(f.begin(), f.end())},
                                    {"encrypted_slots", encrypted}, {"new", bankAudio}, {"old", oldj}});
            }
        }
    }

    json out = {{"ok", true}, {"counts", c}, {"fallback_reasons", fallbackWhy}, {"unreadable_reasons", unreadableWhy}, {"unsupported_reasons", unsupportedWhy},
                {"bank_versions", versions}, {"flags_by_state", flagsByState}, {"asnd_format_by_codec", formatByCodec},
                {"txtv_voices", voiceText.size()}, {"examples_boundaries_changed", examples}, {"worst_length_mismatch", worst}};
    json hist = json::object();
    for (auto& [k, v] : oldMinusNew) hist[std::to_string(k)] = v;
    out["banks_by_old_minus_new_clips"] = hist;
    out["decode_length_abs_error_s"] = {{"max", maxLenErr}, {"mean", nLenErr ? sumLenErr / double(nLenErr) : 0.0}, {"n", nLenErr}};
    out["entropy_bits_per_byte"] = {{"encrypted_min", nEnc ? minEncEntropy : 0.0}, {"encrypted_mean", nEnc ? sumEncEntropy / double(nEnc) : 0.0},
                                    {"playable_min", minAudioEntropy}};

    // Every standalone ASND as well: the struct read against the old scan.
    if (has(a, "asnd") && a.at("asnd") != "0") {
        std::map<std::string, size_t> s;
        std::vector<uint32_t> ab = castlemist::db::query_base_ids("", "ASND", 0, false, false, 1000000);
        if (limit && ab.size() > limit) ab.resize(limit);
        json ex = json::array();
        for (uint32_t b : ab) {
            if (b == 0 || b - 1 >= dat.mft_data_list.size()) { ++s["missing_in_dat"]; continue; }
            std::vector<uint8_t> d;
            try { d = decompress_entry(read_entry_bytes(dat.file_info.file_path, dat.mft_data_list[b - 1]), dat.mft_data_list[b - 1].compression_flag); }
            catch (...) { ++s["read_error"]; continue; }
            if (d.size() < 12 || d[0] != 'P' || d[1] != 'F' || std::memcmp(d.data() + 8, "ASND", 4) != 0) { ++s["not_asnd_now"]; continue; }
            ++s["asnd"];
            au::AsndInfo ai; std::string why;
            const std::vector<au::Clip> old = au::extractByFrameScan(d.data(), d.size());
            if (!au::parseAsnd(d.data(), d.size(), ai, &why)) {
                ++s["struct_failed: " + why];
                s["struct_failed_raw_scan_clips"] += old.size();
                s["struct_failed_recovered_clips"] += au::recoverClips(d.data(), d.size()).size();   // review R46c M5a
                continue;
            }
            ++s["ASND v" + std::to_string(ai.version)];
            if (!ai.dataLen) { ++s["no_audioData"]; continue; }
            if (ai.otherLen) ++s["with_otherData"];
            if (ai.check.kind == au::AudioCheck::Unsupported) { ++s["unsupported: " + ai.check.note]; continue; }
            if (ai.check.kind == au::AudioCheck::Encrypted) {
                ++s["encrypted"];
                if (!old.empty()) { ++s["encrypted_but_old_scan_found_clips"]; s["old_garbage_clips"] += old.size(); }
                continue;
            }
            if (ai.check.pad) ++s["audio_after_zero_padding"];
            ++s[std::string("audio_") + au::codecName(ai.codec)];
            const uint8_t* sp = d.data() + ai.audioOff;
            if (au::isMpeg(ai.codec)) {
                const Mp3Chain ch = mp3_chain(sp, ai.audioLen);
                ++s[ch.end == ai.audioLen ? "mp3_chain_exact" : ch.end > ai.audioLen ? "mp3_chain_last_frame_truncated" : "mp3_chain_stops_early"];
            } else if (ai.codec == au::CODEC_OGG) {
                const OggChain ch = ogg_chain(sp, ai.audioLen);
                ++s[ch.end == ai.audioLen ? "ogg_chain_exact" : "ogg_chain_not_exact"];
                if (ch.eos) ++s["ogg_last_page_eos"];
            }
            const std::vector<au::Clip> again = au::extract(sp, ai.audioLen);
            ++s[again.size() == 1 && again[0].data.size() == ai.audioLen ? "reextract_whole" : "reextract_changed"];
            if (decode && !au::playableCodec(ai.codec)) ++s[std::string("export_only_") + au::codecName(ai.codec)];   // review R46c
            if (decode && au::playableCodec(ai.codec)) {
                const castlemist::snd::ClipInfo info = castlemist::snd::probe(sp, ai.audioLen);
                if (!info.ok) {
                    ++s[std::string("decode_failed_") + au::codecName(ai.codec)];
                    const Mp3Chain ch = mp3_chain(sp, ai.audioLen);
                    ex.push_back({{"baseId", b}, {"decode_failed", true}, {"codec", au::codecName(ai.codec)}, {"audioData", {ai.audioOff, ai.audioLen}},
                                  {"mp3_frames", ch.frames}, {"stored_s", ai.length}, {"old_clips", old.size()}});
                }
                else {
                    ++s[std::string("decode_ok_") + au::codecName(ai.codec)];
                    const double err = std::min(std::fabs(info.seconds - double(ai.length)), std::fabs(info.seconds - double(ai.length - ai.offset)));
                    if (err > 0.1) {
                        ++s[std::string("decode_length_off_by_more_than_0.1s_") + au::codecName(ai.codec)];
                        if (ex.size() < 2 * maxExamples)
                            ex.push_back({{"baseId", b}, {"length_mismatch", true}, {"codec", au::codecName(ai.codec)}, {"stored_s", ai.length},
                                          {"offset_s", ai.offset}, {"decoded_s", info.seconds}});
                    }
                }
            }
            if (old.empty()) {
                ++s["old_scan_found_nothing"];
                ex.push_back({{"baseId", b}, {"old_found_nothing", true}, {"codec", au::codecName(ai.codec)}, {"audioData", {ai.audioOff, ai.audioLen}},
                              {"mp3_frames", mp3_chain(sp, ai.audioLen).frames}, {"stored_s", ai.length}});
                continue;
            }
            if (old.size() > 1) ++s["old_scan_split_into_several"];
            const au::Clip& o = old.front();
            const bool sameStart = o.offset == ai.audioOff, sameEnd = o.offset + o.data.size() == ai.audioOff + ai.audioLen;
            ++s[sameStart && sameEnd ? "old_first_clip_identical" : sameStart ? "old_first_clip_same_start_other_end" : "old_first_clip_other_start"];
            if (sameStart && !sameEnd && o.offset + o.data.size() > ai.audioOff + ai.audioLen) ++s["old_clip_ran_past_audioData"];
            if (!(sameStart && sameEnd) && ex.size() < maxExamples)
                ex.push_back({{"baseId", b}, {"codec", au::codecName(ai.codec)}, {"struct", {ai.audioOff, ai.audioLen}}, {"old", {o.offset, o.data.size()}},
                              {"old_clips", old.size()}, {"otherData", ai.otherLen}});
        }
        out["asnd"] = s;
        out["asnd_examples_changed"] = ex;
    }
    emit(out);
}

void cmd_composite_find(const Args& a) {
    namespace rp = castlemist::ripper;
    using castlemist::npc::decode_token;
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::string error;
    auto comp = rp::load_composite(dat, &error);
    if (!comp) fail(error);
    const std::string name = need(a, "name");
    // "madprince*": every token starting with "madprince".
    const bool prefix = !name.empty() && name.back() == '*';
    const std::string stem = prefix ? name.substr(0, name.size() - 1) : name;
    auto match = [&](uint64_t t) { const std::string d = decode_token(t); return prefix ? d.rfind(stem, 0) == 0 : d == name; };
    json hits = json::array(), refs = json::object();
    for (const auto& r : comp->races) {
        refs[r.name] = r.variant_ref_race ? decode_token(r.variant_ref_race) : std::string();
        for (const auto& [token, fd] : r.file_data)
            if (match(token))
                hits.push_back({{"race", r.name}, {"in", "file_data"}, {"type", static_cast<int>(fd.type)},
                                {"mesh", fd.mesh_base}, {"token", std::to_string(token)}, {"name", decode_token(token)},
                                {"texture", fd.texture_base}, {"normal", fd.texture_normal}, {"cut", fd.mask_cut},
                                {"flags", fd.flags}, {"animRoleOverride", fd.anim_role_override},
                                {"dyeMasks", {fd.mask_dye[0], fd.mask_dye[1], fd.mask_dye[2], fd.mask_dye[3]}},
                                {"dyeFlags", fd.dye_flags}, {"hideFlags", fd.hide_flags}, {"skinFlags", fd.skin_flags},
                                {"blitSet", fd.blit_set}});
        auto list = [&](const std::vector<uint64_t>& v, const char* in) {
            for (size_t i = 0; i < v.size(); ++i)
                if (match(v[i])) hits.push_back({{"race", r.name}, {"in", in}, {"index", i}, {"name", decode_token(v[i])}});
        };
        list(r.faces, "faces");
        list(r.hair_styles, "hair_styles");
        list(r.ears, "ears");
        list(r.beards, "beards");
    }
    json sets = json::array();   // the blit sets the hits use (index: name, size, rects)
    for (size_t i = 0; i < comp->blit_sets.size(); ++i) {
        const auto& bs = comp->blit_sets[i];
        json rs = json::array();
        for (const auto& r : bs.rects) rs.push_back({r.x0, r.y0, r.x1, r.y1});
        sets.push_back({{"index", i}, {"name", bs.name}, {"size", {bs.width, bs.height}}, {"rects", rs}, {"rectIndex", bs.rect_index}});
    }
    emit({{"ok", true}, {"hits", hits}, {"variant_ref_race", refs}, {"blitSets", sets}});
}

// Research (like animmach): every variant colour of a race as raw byte tuples
// [brightness, contrast, hue, saturation, lightness], labelled by role. The
// measurement of npc/look.h's byte->DyeShift mapping ran over this output.
void cmd_composite_colors(const Args& a) {
    namespace rp = castlemist::ripper;
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::string error;
    auto comp = rp::load_composite(dat, &error);
    if (!comp) fail(error);
    const auto* r = comp->race(race_arg(a) + gender_arg(a));
    if (!r) fail("no such race");
    auto col = [](const castlemist::composite::VariantColor& c) {
        return json::array({c.brightness, c.contrast, c.hue, c.saturation, c.lightness});
    };
    json variants = json::array();
    for (const auto& v : r->variants) {
        json comps = json::array();
        for (const auto& c : v.components) {
            json cj = json::array();
            for (const auto& k : c.colors) cj.push_back(col(k));
            comps.push_back({{"token", castlemist::npc::decode_token(c.token)}, {"colors", cj}});
        }
        variants.push_back({{"token", castlemist::npc::decode_token(v.token)}, {"components", comps},
                            {"bone_scale_index", v.bone_scale_index}, {"skin_index", v.skin_index},
                            {"skin_style", v.skin_style},
                            {"eye", col(v.eye)}, {"hair", col(v.hair)}, {"hair2", col(v.hair2)},
                            {"pattern", col(v.pattern)}, {"skin", col(v.skin)}});
    }
    emit({{"ok", true}, {"race", r->name}, {"variants", variants}});
}

// The infusions that show, and what each does on this race and sex.
json infusions_json(Gw2Dat& dat, const std::string& race, const std::string& gender) {
    namespace in = castlemist::infusion;
    json out = json::array();
    const auto table = in::table_of(dat);
    const auto names = castlemist::cmap::text_names();
    const int r = in::race_index(race);
    const bool male = gender == "Male";
    for (const in::Infusion& i : table->list) {
        const in::Effects& e = i.effects(r, male);
        json tints = json::array(), swaps = json::array(), models = json::array();
        const auto roles = [](const in::Filter& f) {
            json only = json::array(), skip = json::array();
            for (uint64_t t : f.only) only.push_back(castlemist::model::labelName64(t));
            for (uint64_t t : f.skip) skip.push_back(castlemist::model::labelName64(t));
            return json{{"only", only}, {"not", skip}};
        };
        for (const in::Tint& t : e.tints) {
            char hex[12];
            std::snprintf(hex, sizeof hex, "%08X", t.argb);
            tints.push_back({{"on", roles(t.on)}, {"op", static_cast<uint32_t>(t.op)}, {"argb", hex}, {"priority", t.priority}});
        }
        for (const in::Swap& s : e.swaps)
            swaps.push_back({{"on", roles(s.on)}, {"amat", s.amat}, {"textures", s.textures.size()},
                             {"constants", s.constants.size()}, {"priority", s.priority}});
        for (const in::Attached& m : e.attached)
            models.push_back({{"at", castlemist::model::labelName64(m.at)}, {"model", m.model}});
        out.push_back({{"item", i.item}, {"items", i.items}, {"icon", i.icon},
                       {"name", in::shared_name(i, [&](uint32_t id) { return names ? names->name(35, id) : std::string(); })},
                       {"tints", tints}, {"swaps", swaps}, {"models", models}});
    }
    return out;
}

// What a race can look like: face / hair style counts and its skin and hair
// palettes with swatch colours (needs the content map for the colours).
void cmd_look_options(const Args& a) {
    namespace rp = castlemist::ripper;
    const std::string race = race_arg(a), gender = gender_arg(a);
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    open_index(a);
    ensure_cmap(a);
    json j{{"ok", true}, {"race", race}, {"gender", gender}};
    if (auto comp = rp::load_composite(dat))
        if (const auto* r = comp->race(race + gender)) {
            j["faces"] = r->faces.size();
            j["hair_styles"] = r->hair_styles.size();
        } else {
            fail("no such race");
        }
    const rp::RacePalettes pal = rp::race_palettes(race, gender);
    auto palette_json = [](uint32_t uid) {
        json colors = json::array();
        if (const castlemist::cmap::Palette* p = castlemist::cmap::palette(uid))
            for (const auto& c : p->colors) {
                auto rgb = rp::swatch_rgb(*p, c);
                char hex[8];
                std::snprintf(hex, sizeof hex, "%02X%02X%02X", rgb[0], rgb[1], rgb[2]);
                colors.push_back({{"id", c.id}, {"rgb", hex}, {"name", rp::color_name(c.id)}});
            }
        return json{{"palette", uid}, {"colors", colors}};
    };
    j["infusions"] = infusions_json(dat, race, gender);
    j["skin"] = palette_json(pal.skin);
    j["hair_colors"] = palette_json(pal.hair);
    j["eye_colors"] = palette_json(pal.eye);
    if (pal.pattern) j["pattern_colors"] = palette_json(pal.pattern);
    if (pal.glow) j["glow_colors"] = palette_json(pal.glow);
    if (pal.accessory) j["accessory_colors"] = palette_json(pal.accessory);
    emit(j);
}

// Picker thumbnails, as PNGs plus one contact sheet: look-thumbs --manifest m
// --dat d --kind face|hair|ears|pattern --out dir [--size 128] (the character's
// saved look supplies the colours).
void cmd_look_thumbs(const Args& a) {
    namespace rp = castlemist::ripper;
    namespace ch = castlemist::character;
    ch::CharacterManifest m = read_manifest(a);
    const std::string kind = need(a, "kind");
    const int size = has(a, "size") ? to_int(a.at("size")) : 128;
    open_index(a);
    ensure_cmap(a);
    ch::LookStore store;
    std::string err;
    store.load(ch::default_look_file(), &err);
    const ch::CharacterLook look = store.get(m.name).value_or(ch::CharacterLook{});
    rp::AssemblyOptions opt;
    rp::apply_look(opt, look, m.race, m.gender);
    std::vector<rp::ImageRgba> imgs;
    if (kind == "pattern") {
        const rp::RacePalettes pal = rp::race_palettes(m.race, m.gender);
        auto rgb_of = [](uint32_t palette, uint32_t id, std::array<uint8_t, 3> fallback) {
            if (const castlemist::cmap::Palette* p = castlemist::cmap::palette(palette))
                for (const auto& c : p->colors)
                    if (c.id == id) return rp::swatch_rgb(*p, c);
            return fallback;
        };
        imgs = rp::pattern_thumbnails(m, need(a, "dat"), rgb_of(pal.skin, look.skin_color, {200, 170, 130}),
                                      rgb_of(pal.pattern, look.pattern_color, {40, 80, 40}), size, &err);
    } else {
        const rp::LookPart part = kind == "face" ? rp::LookPart::Face : kind == "hair" ? rp::LookPart::Hair
                                : kind == "ears" ? rp::LookPart::Ears : (fail("--kind must be face, hair, ears or pattern"), rp::LookPart::Face);
        imgs = rp::look_thumbnails(m, need(a, "dat"), part, opt, size, &err);
    }
    if (imgs.empty()) fail(err.empty() ? "no options" : err);
    const std::filesystem::path dir = utf8_arg("--out");
    std::filesystem::create_directories(dir);
    const int cols = 8, cw = imgs[0].w, chh = imgs[0].h;
    const int rows = static_cast<int>((imgs.size() + cols - 1) / cols);
    std::vector<uint8_t> sheet(static_cast<size_t>(cols * cw) * rows * chh * 4, 0);
    for (size_t i = 0; i < imgs.size(); ++i) {
        const auto& im = imgs[i];
        const std::string png = (dir / (kind + "_" + std::to_string(i + 1) + ".png")).string();
        if (!stbi_write_png(png.c_str(), im.w, im.h, 4, im.px.data(), im.w * 4)) fail("cannot write " + png);
        const int ox = static_cast<int>(i % cols) * cw, oy = static_cast<int>(i / cols) * chh;
        for (int y = 0; y < im.h; ++y)
            std::copy_n(im.px.data() + static_cast<size_t>(y) * im.w * 4, im.w * 4,
                        sheet.data() + (static_cast<size_t>(oy + y) * cols * cw + ox) * 4);
    }
    const std::string sheet_png = (dir / (kind + "_sheet.png")).string();
    if (!stbi_write_png(sheet_png.c_str(), cols * cw, rows * chh, 4, sheet.data(), cols * cw * 4)) fail("cannot write " + sheet_png);
    emit({{"ok", true}, {"count", imgs.size()}, {"sheet", sheet_png}});
}

// Saves a character's look: look-set --character NAME [--face N] [--hair N]
// [--skin-color ID] [--hair-color ID] [--hair-color2 ID] (unset fields keep
// their saved value); --remove forgets it.
void cmd_look_set(const Args& a) {
    namespace ch = castlemist::character;
    const std::string name = need(a, "character");
    const auto beard = beard_arg(a);
    ch::LookStore store;
    std::string err;
    if (!store.load(ch::default_look_file(), &err)) fail(err);
    if (has(a, "remove")) {
        store.remove(name);
    } else {
        ch::CharacterLook look = store.get(name).value_or(ch::CharacterLook{});
        if (has(a, "face")) look.face = static_cast<int>(to_u64(a.at("face")));
        if (has(a, "hair")) look.hair = static_cast<int>(to_u64(a.at("hair")));
        if (beard) look.beard = *beard;
        if (has(a, "skin-color")) look.skin_color = id_arg(a, "skin-color");
        if (has(a, "hair-color")) look.hair_color = id_arg(a, "hair-color");
        if (has(a, "hair-color2")) look.hair_color2 = id_arg(a, "hair-color2");
        if (has(a, "ears")) look.ears = static_cast<int>(to_u64(a.at("ears")));
        if (has(a, "eye-color")) look.eye_color = id_arg(a, "eye-color");
        if (has(a, "pattern")) look.pattern = to_int(a.at("pattern"));
        if (has(a, "pattern-color")) look.pattern_color = id_arg(a, "pattern-color");
        if (has(a, "glow-color")) look.glow_color = id_arg(a, "glow-color");
        if (has(a, "glow-intensity")) look.glow_intensity = static_cast<float>(to_number(a.at("glow-intensity")));
        if (has(a, "physique")) look.physique = to_int(a.at("physique"));
        if (has(a, "sliders")) {  // "Cheeks=1,Jaw Width=0.86,..."
            std::stringstream ss(a.at("sliders"));
            std::string item;
            while (std::getline(ss, item, ',')) {
                const size_t eq = item.find('=');
                if (eq == std::string::npos) fail("--sliders wants Name=value,...: " + item);
                std::string name = item.substr(0, eq);
                while (!name.empty() && name.front() == ' ') name.erase(name.begin());
                look.sliders[name] = static_cast<float>(to_number(item.substr(eq + 1)));
            }
        }
        store.set(name, look);
    }
    if (!store.save(ch::default_look_file(), &err)) fail(err);
    json j{{"ok", true}, {"file", ch::default_look_file().string()}};
    if (auto l = store.get(name))
        j["look"] = {{"face", (*l).face}, {"hair", (*l).hair}, {"beard", (*l).beard}, {"skin_color", (*l).skin_color},
                 {"hair_color", (*l).hair_color}, {"hair_color2", (*l).hair_color2}, {"ears", (*l).ears},
                 {"eye_color", (*l).eye_color}, {"pattern", (*l).pattern}, {"pattern_color", (*l).pattern_color},
                 {"glow_color", (*l).glow_color}, {"glow_intensity", (*l).glow_intensity}, {"physique", (*l).physique}, {"sliders", (*l).sliders}};
    emit(j);
}

void cmd_character_export(const Args& a) {
    namespace ch = castlemist::character;
    std::ifstream f(std::filesystem::path(utf8_arg("--manifest")), std::ios::binary);
    if (!f) fail("cannot read manifest: " + need(a, "manifest"));
    json mj = json::parse(f, nullptr, false);
    if (mj.is_discarded()) fail("manifest is not JSON");
    if (mj.contains("manifest")) mj = mj["manifest"];  // accept `character`'s own output too
    ch::CharacterManifest m = ch::manifest_from_json(mj);
    open_index(a);
    add_missing_back_dyes(a, m);
    put_on_outfit(a, m);
    castlemist::ripper::CharacterExportReport rep =
        castlemist::ripper::export_character(m, need(a, "dat"), utf8_arg("--out").empty() ? need(a, "out") : utf8_arg("--out"));
    if (!rep.error.empty()) fail(rep.error);
    json pieces = json::array();
    for (const auto& [slot, r] : rep.pieces)
        pieces.push_back({{"slot", slot}, {"status", r.status}, {"file", r.glb_path}, {"reason", r.reason}});
    json j;
    j["ok"] = true;
    j["exported"] = rep.exported();
    j["pieces"] = pieces;
    if (!rep.note.empty()) warn(j, {rep.note});
    emit(j);
}

/// world --dat <dat> --file-id <map> --template <json> [--out summary.json] [--scatter-water-test]
/// --scatter-water-test (WP07): load the water before the zone scatter (load_world LoadWorldOptions).
void cmd_world(const Args& a) {
    // --props ids first (R8-6): a malformed one fails before the template or the dat is read.
    const std::vector<uint32_t> propIds = has(a, "props") ? id_list(a.at("props"), "--props") : std::vector<uint32_t>();
    std::string tplError;
    if (!castlemist::tpl::load_from_file(need(a, "template"), tplError)) fail(tplError);
    const json& tpl = *castlemist::tpl::get();
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const uint32_t fileId = id_arg(a, "file-id");
    castlemist::world::LoadWorldOptions lwo;
    lwo.scatterWaterTest = has(a, "scatter-water-test");
    const castlemist::world::WorldScene scene = castlemist::world::load_world(dat, fileId, tpl, lwo);
    json j = castlemist::world::world_summary(scene);
    // --model-ids: every distinct prop model's fileId (2026-10-25, surveying a map's models).
    if (has(a, "model-ids")) {
        json ids = json::array();
        for (const auto& m : scene.models) ids.push_back(m.fileId);
        j["modelIds"] = ids;
    }
    // --props <fileId,...>: every placement of those models -- prop index (the world export's
    // "<model>_<prop>" object names), map-space matrix and the clip it plays -- so a model the
    // export skipped can be placed by hand.
    if (has(a, "props")) {
        const std::set<uint32_t> want(propIds.begin(), propIds.end());
        std::map<uint32_t, std::shared_ptr<ModelPreview>> loaded;
        json list = json::array();
        for (size_t pi = 0; pi < scene.props.size(); ++pi) {
            const auto& p = scene.props[pi];
            if (p.model >= scene.models.size() || !want.count(scene.models[p.model].fileId)) continue;
            const uint32_t mid = scene.models[p.model].fileId;
            if (!loaded.count(mid)) loaded[mid] = load_model_by_fileid(dat, mid, false);
            const auto& m = loaded[mid];
            json clip = nullptr;
            if (m && p.animSequence) {
                const int c = castlemist::world::resolve_prop_clip(m->animClipTokens, p.animSequence);
                if (c >= 0 && static_cast<size_t>(c) < m->animClips.size()) clip = m->animClips[static_cast<size_t>(c)].name;
            }
            list.push_back({{"prop", pi}, {"fileId", mid}, {"group", p.group},
                            {"m", std::vector<float>(p.world, p.world + 16)}, {"clip", clip}});
        }
        j["placements"] = list;
    }
    // --env-presets: every lighting preset of dataGlobal (slot 0 day, 1 night, 2 alternate) as the
    // manifest's environment.lights / shadowInfluence / backlight would be for it.
    if (has(a, "env-presets")) {
        json presets = json::array();
        for (int k = 0; k < static_cast<int>(scene.environment.sky.lighting.size()); ++k) {
            const json env = castlemist::exportgltf::world_environment_json(scene.environment.sky, k, nullptr);
            presets.push_back({{"slot", k}, {"lights", env.value("lights", json::array())},
                               {"shadowInfluence", env.value("shadowInfluence", json(nullptr))},
                               {"backlight", env.value("backlight", json(nullptr))}});
        }
        j["envPresets"] = presets;
        j["envPresetUsed"] = scene.environment.light.presetIndex;
        j["light"] = castlemist::exportgltf::world_light_json(scene.environment.light);   // the manifest's
        const json used = castlemist::exportgltf::world_environment_json(scene.environment.sky,
                                                                         scene.environment.light.presetIndex, nullptr);
        j["environmentLights"] = {{"preset", used.value("preset", 0)}, {"lights", used.value("lights", json::array())},
                                  {"shadowInfluence", used.value("shadowInfluence", json(nullptr))},
                                  {"backlight", used.value("backlight", json(nullptr))}};
    }
    // --particle-fields: the environment's ambient particle fields and cutouts, as the world
    // export's manifest writes them (environment.particleFields; textures via `texture`).
    if (has(a, "particle-fields")) {
        const json env = castlemist::exportgltf::world_environment_json(scene.environment.sky, 0, nullptr);
        j["particleFields"] = env.is_object() ? env.value("particleFields", json::array()) : json::array();
        j["particleFieldCutouts"] = env.is_object() ? env.value("particleFieldCutouts", json::array()) : json::array();
    }
    j["ok"] = true;
    if (has(a, "out")) {
        const std::string text = to_text(j, 2);
        write_out(a.at("out"), text.data(), text.size(), a.at("out"));
    }
    emit(j);
}

/// The maps' names in @p language (format/map_names.h). English comes from map_names.tsv beside the program
/// (the app's own file, of this archive's revision) or is read and kept there; needs the index to read.
castlemist::format::MapNames cli_map_names(const Args& a, Gw2Dat& dat, uint32_t language, std::string& error) {
    namespace fmt = castlemist::format;
    const std::string revision = cli_revision(a);
    const std::filesystem::path cache = exe_dir() / "map_names.tsv";
    if (language == 0) {
        std::ifstream in(cache, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        fmt::MapNames kept = fmt::parse_map_names(text, revision);
        if (!kept.empty() && kept.string_keys >= castlemist::skeys::key_count()) return kept;
    }
    open_index(a);
    if (!castlemist::db::is_open()) {
        error = "map names need a complete index of this archive (--index)";
        return {};
    }
    std::map<uint32_t, uint32_t> packs;   // lowest file id -> base id: the packs' own order
    for (uint32_t b : castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000)) {
        if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
        const std::vector<uint32_t> f = get_by_file_id(dat, b);
        if (!f.empty()) packs.emplace(*std::min_element(f.begin(), f.end()), b);
    }
    fmt::ContentMapDirectory maps;
    for (const auto& [file, b] : packs) {
        const MftData& e = dat.mft_data_list[b - 1];
        maps.add_pack(castlemist::cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0));
    }
    maps.finish();
    const auto file_bytes = [&](uint32_t file) -> std::vector<uint8_t> {
        const uint32_t b = get_by_base_id(dat, file);
        if (!b || b - 1 >= dat.mft_data_list.size()) return {};
        const MftData& e = dat.mft_data_list[b - 1];
        return decompress_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag);
    };
    fmt::MapNames names = fmt::name_maps(maps, fmt::read_text_manifest(file_bytes(fmt::kTextManifestFile)), language, file_bytes, &error);
    std::string why;   // not kept: read again next time
    if (language == 0 && !names.empty() && !revision.empty())
        castlemist::core::write_atomic(cache, fmt::map_names_text(names, revision), why);
    return names;
}

/// maps: every map with its id, map file, name and type.
void cmd_maps(const Args& a) {
    namespace fmt = castlemist::format;
    static const std::vector<std::pair<std::string, uint32_t>> kLanguages = {{"en", 0}, {"fr", 2}, {"de", 3}, {"es", 4}, {"zh", 5}};
    uint32_t language = 0;
    if (has(a, "lang")) {
        const auto it = std::find_if(kLanguages.begin(), kLanguages.end(), [&](const auto& l) { return l.first == a.at("lang"); });
        if (it == kLanguages.end()) fail("--lang must be en, fr, de, es or zh");
        language = it->second;
    }
    const uint32_t only_file = has(a, "file-id") ? id_arg(a, "file-id") : 0;
    const auto lower = [](std::string s) {
        for (char& c : s)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        return s;
    };
    const std::string find = has(a, "name") ? lower(utf8_arg("--name")) : std::string();
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::string error;
    const fmt::MapNames names = cli_map_names(a, dat, language, error);
    if (names.empty()) fail(error.empty() ? "the map names did not read" : error);
    json rows = json::array();
    size_t named = 0;
    for (const fmt::MapName& m : names.maps()) {
        if (only_file && m.file_id != only_file) continue;
        if (!find.empty() && lower(m.name).find(find) == std::string::npos && lower(m.codename).find(find) == std::string::npos) continue;
        const std::string type = m.type <= 0xfe ? fmt::map_type_name(static_cast<uint8_t>(m.type)) : "";
        if (!m.name.empty()) ++named;
        rows.push_back({{"mapId", m.map_id}, {"fileId", m.file_id ? json(m.file_id) : json(nullptr)},
                        {"name", m.name.empty() ? json(nullptr) : json(m.name)},
                        {"type", m.type == 0xff ? json(nullptr) : json(m.type)},
                        {"typeName", type.empty() ? json(nullptr) : json(type)},
                        {"codename", m.codename.empty() ? json(nullptr) : json(m.codename)}});
    }
    emit({{"ok", true}, {"count", rows.size()}, {"named", named}, {"maps", std::move(rows)}});
}

/// WP13: the map's content objects (cntc type 45 whose file slots list @p fileId), read once: from the content
/// packs (index DB: every field offset, so fields 56 / 64 give the ambience AMSPs) or, without an index DB, from
/// the content map (dataIds and files in object order only). Never fails the export: a warning instead.
void read_map_def(const Args& a, Gw2Dat& dat, const castlemist::world::WorldScene& scene, castlemist::world::MapDef& out) {
    const uint32_t fileId = scene.mapFileId;
    namespace nd = castlemist::cntc;
    constexpr uint32_t kMapType = 45;
    open_index(a);
    if (castlemist::db::is_open()) {
        castlemist::world::read_map_content(load_cntc_packs(dat), scene, out);
    } else {
        ensure_cmap(a);
        if (!castlemist::cmap::built()) {
            out.warnings.push_back("mapdef: no index DB and no content map (pass --cmap <content_map.bin> or --index); "
                                   "map.apiMapIds comes from --api-map-id only, no ambience fallback");
            return;
        }
        for (const castlemist::cmap::ContentRef& r : castlemist::cmap::users_of(fileId)) {
            if (r.type != kMapType) continue;
            castlemist::world::MapDefObject m;
            m.dataId = r.id;
            for (uint32_t f : castlemist::cmap::resolve_all(r.type, r.id)) m.files.emplace_back(0, f);
            out.objects.push_back(std::move(m));
        }
        out.source = "contentMap";
        out.warnings.push_back("mapdef: no index DB, read from the content map: no field offsets, so no fields 56 / 64 "
                               "ambience fallback");
    }
    std::sort(out.objects.begin(), out.objects.end(), [](const auto& x, const auto& y) { return x.dataId < y.dataId; });
    if (out.objects.empty())
        out.warnings.push_back("mapdef: no map content object (cntc type 45) names file " + std::to_string(fileId) +
                               "; map.apiMapIds comes from --api-map-id only");
}

/// map-sounds --dat D --template T [--file-id <map>] [--index <db>]: research aid. With a map: the
/// prop sounds the content packs (type 108) bind to its props and the weather sounds (type 266) its env
/// audio tokens name. Without: every script a type-108 object names, with how many objects name it. Each
/// script is listed with its sounds (name, loopMode, files, replay delay) and its handlers (name, byteCode).
void cmd_map_sounds(const Args& a) {
    namespace nd = castlemist::cntc;
    namespace cm = castlemist::model;
    std::string tplError;
    if (!castlemist::tpl::load_from_file(need(a, "template"), tplError)) fail(tplError);
    const json& tpl = *castlemist::tpl::get();
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    open_index(a);
    if (!castlemist::db::is_open()) fail("no index DB: pass --index");
    const nd::PackSet set = load_cntc_packs(dat);
    std::map<uint32_t, size_t> uses;   // script -> objects / emitters
    json j;
    if (has(a, "file-id")) {
        castlemist::world::WorldScene scene = castlemist::world::load_world(dat, id_arg(a, "file-id"), tpl, {});
        castlemist::world::read_map_content(set, scene, scene.mapDef);
        const auto em = castlemist::world::prop_sound_emitters(scene);
        std::set<uint32_t> props;
        std::map<uint32_t, std::map<uint32_t, size_t>> models;   // script -> model fileId -> emitters
        for (const auto& e : em) {
            ++uses[e.script];
            props.insert(e.prop);
            const auto& p = scene.props[e.prop];
            ++models[e.script][p.model < scene.models.size() ? scene.models[p.model].fileId : 0];
        }
        json weather = json::array();
        for (const auto& b : scene.extras.spawns.blocks)
            for (uint64_t t : b.audio) {
                if (!t) continue;
                weather.push_back({{"block", b.kind}, {"index", b.index}, {"token", cm::detokenizeName64(t)},
                                   {"script", castlemist::world::weather_sound_script(scene.mapDef, t)}});
            }
        json mj = json::object();
        for (const auto& [s, mm] : models) { json o = json::object(); for (const auto& [f, n] : mm) o[std::to_string(f)] = n; mj[std::to_string(s)] = o; }
        j = {{"map", scene.mapFileId}, {"props", scene.props.size()}, {"bindings", scene.mapDef.propSounds.size()},
             {"emitters", em.size()}, {"propsWithSound", props.size()}, {"weather", weather}, {"modelsByScript", mj},
             {"mapObjects", scene.mapDef.objects.size()}};
    } else {
        const std::vector<uint32_t>& refs = set.shared_file_refs();
        size_t objects = 0;
        for (const nd::Pack& p : set.packs)
            for (const nd::Object& o : p.objects) {
                if (o.type != castlemist::world::kPropSoundType) continue;
                ++objects;
                for (const auto& [f, idx] : o.files)
                    if (f == 40 && idx < refs.size()) ++uses[refs[idx]];
            }
        j = {{"objects", objects}};
    }
    json scripts = json::array();
    for (const auto& [script, n] : uses) {
        json sj = {{"script", script}, {"uses", n}};
        try {
            const auto bytes = castlemist::world::read_file_bytes(dat, script);
            if (!bytes) { sj["missing"] = true; scripts.push_back(sj); continue; }
            cm::Extractor ex(*bytes, tpl);
            const cm::SoundScript ss = ex.parseSoundScript();
            const auto links = cm::Extractor(*bytes, tpl).parseScriptLinks();
            json sounds = json::array(), handlers = json::array(), triggers = json::array();
            for (const auto& m : ss.sounds)
                sounds.push_back({{"name", cm::detokenizeName64(m.name)}, {"category", cm::detokenizeName64(m.category)},
                                  {"loopMode", m.loopMode}, {"loopCount", m.loopCount}, {"files", m.files.size()},
                                  {"replay", {m.replayDelay[0], m.replayDelay[1]}}, {"initial", {m.initialDelay[0], m.initialDelay[1]}},
                                  {"playback", m.playbackMode}, {"iterate", m.fileIterateMode}, {"flags", m.flags},
                                  {"att", m.hasAttenuation}, {"repeatTime", {m.repeatTime.min, m.repeatTime.max}},
                                  {"repeatCount", {m.repeatCount.min, m.repeatCount.max}},
                                  {"volume", {m.volume.value, m.volume.type, m.volume.randomMin, m.volume.randomMax}},
                                  {"pitch", {m.pitch.value, m.pitch.type, m.pitch.randomMin, m.pitch.randomMax}},
                                  {"attType", m.attenuationVolume.type}, {"attValue", m.attenuationVolume.value},
                                  {"env", m.attenuationVolume.hasEnvelope
                                              ? json{{"in", m.attenuationVolume.envelope.inputType},
                                                     {"scale", {m.attenuationVolume.envelope.inputScale, m.attenuationVolume.envelope.inputOffset,
                                                                m.attenuationVolume.envelope.outputScale, m.attenuationVolume.envelope.outputOffset}},
                                                     {"points", m.attenuationVolume.envelope.points}}
                                              : json(nullptr)}});
            for (const auto& [name, code] : links.handlerCode) {
                std::string hex;
                char b[4];
                for (uint8_t c : code) { std::snprintf(b, sizeof b, "%02x", c); hex += b; }
                handlers.push_back({{"name", cm::detokenizeName64(name)}, {"code", hex}});
            }
            for (const auto& t : ss.triggers) {
                json mk = json::array();
                for (const auto& k : t.markers) mk.push_back({{"cue", cm::detokenizeName64(k.cue)}, {"time", k.time}, {"type", k.type}});
                triggers.push_back({{"name", cm::detokenizeName64(t.name)}, {"markers", mk}});
            }
            sj["sounds"] = sounds; sj["handlers"] = handlers; sj["triggers"] = triggers;
            sj["refs"] = links.scriptRefs.size();
        } catch (const std::exception& e) { sj["error"] = e.what(); }
        scripts.push_back(sj);
    }
    j["scripts"] = scripts;
    j["ok"] = true;
    emit(j);
}

/// The --homestead layout, read and checked before anything else; nothing without the option.
std::optional<castlemist::world::HomesteadPlan> cli_homestead_read(const Args& a) {
    if (!has(a, "homestead")) {
        if (has(a, "homestead-only")) fail("--homestead-only needs --homestead <layout.xml>");
        if (has(a, "homestead-name")) fail("--homestead-name needs --homestead <layout.xml>");
        return std::nullopt;
    }
    const std::string path = utf8_arg("--homestead");
    std::optional<castlemist::world::HomesteadPlan> plan(std::in_place);
    std::string why;
    if (!castlemist::world::read_homestead_plan(std::filesystem::path(std::u8string(path.begin(), path.end())), *plan, why))
        fail("--homestead: " + why);
    return plan;
}

/// Finds the layout's models and places it in @p scene, alone with --homestead-only. Returns what was placed, in words.
std::string cli_homestead_place(const Args& a, Gw2Dat& dat, uint32_t fileId, castlemist::world::HomesteadPlan& plan,
                                castlemist::world::WorldScene& scene) {
    ensure_cmap(a);
    if (!castlemist::cmap::built()) fail("--homestead needs the content map: pass --index or --cmap");
    if (has(a, "homestead-only")) castlemist::world::clear_for_layer(scene);
    castlemist::world::resolve_homestead(dat, plan);
    if (plan.mapFileId && get_by_base_id(dat, plan.mapFileId) != get_by_base_id(dat, fileId))
        scene.warnings.push_back("homestead: the layout is for map file " + std::to_string(plan.mapFileId) + ", not " +
                                 std::to_string(fileId) + "; it is placed as the file says");
    return castlemist::world::homestead_summary(castlemist::world::place_homestead(plan, scene));
}

/// world-export --dat <dat> --file-id <map> --template <json> --out <file.glb>
///              [--no-terrain] [--no-props] [--collision] [--no-textures]
///              [--animations] [--scale <s>] [--threads <n>] [--homestead <layout.xml> [--homestead-only]]
/// Task 10: --out-dir writes the whole export folder through export_world_folder.
///   --out-dir <dir> [--texels-per-chunk 64|128|256|512|1024] [--max-texture <n>]
///   [--region cx0,cy0,cx1,cy1] [--cell-max-chunks <n>] [--cell-max-tris <n>]
///   [--cell-max-texture-mb <mb>] [--no-sky] [--sky-approx] [--stars-3d] [--no-collision] [--overwrite]
///   [--foliage off|colliders|all] [--no-unity-terrain] [--no-sounds] [--no-map-sounds] [--threads <n>] [--no-fbx] [--blender <exe>]
///   [--scatter-water-test] [--api-map-id <id>[,<id>...]] [--audio-settings <amsp>] [--no-map-def]
/// WP13: --api-map-id adds GW2 API map ids to manifest map.apiMapIds (after the content objects' dataIds);
/// --audio-settings names the global audio settings AMSP (default 184774, the 11-10 patch's; 0 = no music);
/// --no-map-def skips the map content object read (about 30 s: every content pack).
/// --scatter-water-test (WP07, default off): load the water before the zone scatter so the scatter's water
/// test (pack flag 0x1000, UNPROVEN) runs; the manifest's settings.scatterWaterTest records it.
/// --foliage (world-foliage spec D7, default all): which zone instances become
/// foliage/<cell>.bin records -- none, the collider trees only, or every one the
/// world build made.
/// --no-unity-terrain (world-foliage spec D7): no terrain/ tiles and no
/// unityTerrain block (the Unity importer's Terrain mode then has nothing to build).
/// Task 11: then, unless --no-fbx, ripper::convert_world_to_fbx (Blender found, or
/// --blender <exe>); its result is the report's "fbx" block. Blender missing or
/// failing leaves the export ok, with fbx.ok false and the folder valid.
/// --homestead <layout.xml> [--homestead-only] [--homestead-name <s>] [--cmap <content_map.bin>]:
/// a homestead decoration layout (the game's Decorations export XML) placed as
/// props of group "homestead" (world/homestead.h); --homestead-only makes the
/// folder a layer (no terrain, map props, collision, water, lights or sky) for an
/// existing export of the same map, and homestead.json lists each placed prop's
/// decoration id, name and payload text.
/// export.log is written by this function AFTER export_world_folder returns, so
/// manifest.json stays the last file the library writes (spec: Output folder).
void cmd_world_export_folder(const Args& a, std::optional<castlemist::world::HomesteadPlan> homestead) {
    namespace eg = castlemist::exportgltf;
    // Ids first (R8-6): the API map ids and the audio-settings file id, before anything is read or written.
    const std::vector<uint32_t> apiMapIds =
        has(a, "api-map-id") ? id_list(a.at("api-map-id"), "--api-map-id") : std::vector<uint32_t>();
    const uint32_t audioSettings = has(a, "audio-settings") ? id_arg(a, "audio-settings") : 184774u;
    auto intFlag = [&](const char* k, int def) {
        if (!has(a, k)) return def;
        try {
            size_t pos = 0; const std::string& v = a.at(k);
            int r = std::stoi(v, &pos);
            if (pos != v.size()) throw std::invalid_argument(v);
            return r;
        } catch (const std::exception&) { fail(std::string("--") + k + " must be an integer"); }
        return def;
    };
    eg::WorldFolderOptions opts;
    opts.texelsPerChunk = intFlag("texels-per-chunk", opts.texelsPerChunk);
    const int tpc = opts.texelsPerChunk;
    if (tpc != 64 && tpc != 128 && tpc != 256 && tpc != 512 && tpc != 1024)
        fail("--texels-per-chunk must be one of 64, 128, 256, 512, 1024");
    opts.maxTextureSize = intFlag("max-texture", opts.maxTextureSize);
    const int mt = opts.maxTextureSize;
    if (mt < 64 || mt > 4096 || (mt & (mt - 1)) != 0) fail("--max-texture must be a power of two from 64 to 4096");
    if (has(a, "region")) {
        int v[4]; size_t pos = 0; const std::string& r = a.at("region");
        try {
            for (int i = 0; i < 4; ++i) {
                size_t used = 0;
                v[i] = std::stoi(r.substr(pos), &used);
                pos += used;
                if (i < 3) { if (pos >= r.size() || r[pos] != ',') throw std::invalid_argument(r); ++pos; }
            }
            if (pos != r.size()) throw std::invalid_argument(r);
        } catch (const std::exception&) { fail("--region must be four integers: cx0,cy0,cx1,cy1"); }
        if (v[0] < 0 || v[1] < 0 || v[2] < v[0] || v[3] < v[1])
            fail("--region needs 0 <= cx0 <= cx1 and 0 <= cy0 <= cy1 (inclusive chunk coordinates)");
        opts.region.cx0 = v[0]; opts.region.cy0 = v[1]; opts.region.cx1 = v[2]; opts.region.cy1 = v[3];
    }
    opts.budget.maxChunks = intFlag("cell-max-chunks", opts.budget.maxChunks);
    if (has(a, "cell-max-tris")) opts.budget.maxTriangles = to_u64(a.at("cell-max-tris"));
    if (has(a, "cell-max-texture-mb")) opts.budget.maxTextureMB = to_number(a.at("cell-max-texture-mb"));
    if (opts.budget.maxChunks < 1) fail("--cell-max-chunks must be at least 1");
    opts.sky = !has(a, "no-sky");
    opts.skyApproximate = has(a, "sky-approx");   // the approximate sky, off by default
    opts.stars3d = has(a, "stars-3d");            // the stars live instead of baked, off by default
    opts.collision = !has(a, "no-collision");
    opts.overwrite = has(a, "overwrite");
    opts.unityTerrain = !has(a, "no-unity-terrain");
    opts.sounds = !has(a, "no-sounds");   // models' sound scripts and audio (sound_export.h)
    opts.mapSounds = !has(a, "no-map-sounds");   // Prop and weather sounds (map_sound_export.h)
    if (has(a, "foliage")) {   // world-foliage spec D7: zone foliage records, default all
        const std::string& f = a.at("foliage");
        if (f == "off") opts.foliage = eg::FoliageExport::Off;
        else if (f == "colliders") opts.foliage = eg::FoliageExport::Colliders;
        else if (f == "all") opts.foliage = eg::FoliageExport::All;
        else fail("--foliage must be off, colliders or all");
    }
    if (has(a, "threads")) opts.threads = static_cast<int>(to_u64(a.at("threads")));
    const bool fbx = !has(a, "no-fbx") && !has(a, "materials-only");   // Step 4: Blender --to-fbx (Task 11)
    // WP04: apply the audit-gated derived fields to default-profile materials (off by default; the
    // derived profile is always recorded in shaderFacts.derivedProfile).
    eg::set_use_derived_profiles(has(a, "derived-profiles"));
    if (has(a, "materials-only")) opts.sky = false;   // no sky inputs needed

    const std::string tpl_path = need(a, "template");
    std::string tplErr;
    if (!castlemist::tpl::load_from_file(tpl_path, tplErr)) fail("cannot load template: " + tplErr);
    const json& tpl = *castlemist::tpl::get();
    const std::string dir = utf8_arg("--out-dir");
    const uint32_t fileId = id_arg(a, "file-id");

    auto t0 = std::chrono::steady_clock::now();
    auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    std::string logText;
    auto progress = [&](const std::string& m) {
        char buf[32]; std::snprintf(buf, sizeof buf, "[%7.1fs] ", secs());
        const std::string line = buf + m;
        std::fprintf(stderr, "%s\n", line.c_str()); std::fflush(stderr);
        logText += line + "\n";
    };

    Gw2Dat dat;
    progress("loading dat");
    load_cli_dat(dat, need(a, "dat"));
    progress("loading world " + std::to_string(fileId));
    castlemist::world::LoadWorldOptions lwo;
    lwo.scatterWaterTest = has(a, "scatter-water-test");   // WP07, default off
    castlemist::world::WorldScene scene = castlemist::world::load_world(dat, fileId, tpl, lwo);
    progress("world: " + std::to_string(scene.models.size()) + " models, " + std::to_string(scene.props.size()) + " props");
    // WP13: the map content objects (one read), the CLI's API map ids and the audio settings AMSP.
    if (!has(a, "no-map-def") && !has(a, "materials-only") && !has(a, "homestead-only")) {
        progress("map content objects");
        read_map_def(a, dat, scene, scene.mapDef);
        progress("map content objects: " + std::to_string(scene.mapDef.objects.size()) + " (" +
                 (scene.mapDef.source.empty() ? std::string("not read") : scene.mapDef.source) + ")");
        std::string why;
        const castlemist::format::MapNames names = cli_map_names(a, dat, 0, why);
        scene.mapName = names.file_name(fileId);
        if (!scene.mapName.empty()) scene.mapNameId = names.by_file(fileId).front()->map_id;
        progress("map name: " + (scene.mapName.empty() ? (why.empty() ? std::string("none") : why) : scene.mapName));
    }
    scene.mapDef.cliApiMapIds.insert(scene.mapDef.cliApiMapIds.end(), apiMapIds.begin(), apiMapIds.end());
    if (scene.mapDef.objects.empty() && !scene.mapDef.cliApiMapIds.empty())
        scene.mapDef.warnings.push_back("mapdef: map.apiMapIds from --api-map-id only");
    for (const std::string& w : scene.mapDef.warnings) scene.warnings.push_back(w);
    scene.audioSettingsScript = audioSettings;
    // --homestead: the layout's decorations as props, group "homestead". --homestead-only drops the map's own terrain / props /
    // collision / water / lights / sky so the folder is a layer for an existing map export.
    json homesteadJson;
    if (homestead) {
        const bool only = has(a, "homestead-only");
        if (only) {
            scene.environment.cubemaps = {};   // WP07: a layer writes no cube files / cubemaps block
            scene.extras = {};                 // WP13: nor decals, interest points, areas, audio or spawns
            scene.mapDef = {};
            scene.audioSettingsScript = 0;
            opts.sky = false;
            opts.collision = false;
            opts.unityTerrain = false;
            opts.foliage = eg::FoliageExport::Off;
        }
        const size_t first = only ? 0 : scene.props.size();
        progress("homestead: " + cli_homestead_place(a, dat, fileId, *homestead, scene));
        homesteadJson = castlemist::world::homestead_json(*homestead, fileId, first, only,
                                                          has(a, "homestead-name") ? utf8_arg("--homestead-name") : std::string());
    }
    std::optional<castlemist::exportgltf::sky::SkyInputs> skyIn;
    if (opts.sky) {
        try {
            auto bytes = castlemist::world::read_file_bytes(dat, fileId);
            if (bytes)
                skyIn = castlemist::exportgltf::sky::load_sky_inputs(dat, *bytes, tpl, fileId, opts.skyApproximate);
        } catch (const std::exception& ex) { progress(std::string("sky inputs unavailable: ") + ex.what()); }
    }
    auto src = eg::make_dat_model_source(dat);
    // WP04 --materials-only: models' materials.json + the textures they name, into a side folder, for an
    // in-place material refresh of the export --materials-target (read only); nothing else is written.
    if (has(a, "materials-only")) {
        const std::string target = utf8_arg("--materials-target").empty() ? need(a, "materials-target")
                                                                           : utf8_arg("--materials-target");
        progress("materials-only: re-exporting the materials of " + target + " to " + dir);
        eg::WorldFolderReport rep = eg::export_world_materials(scene, *src, dir, opts, target);
        progress(rep.ok ? "materials-only finished: " + std::to_string(rep.modelsWritten) + " models, " +
                              std::to_string(rep.materialsOnlyCountMismatches) + " material-count mismatches"
                        : "materials-only FAILED: " + rep.error);
        json j = eg::report_json(rep);
        j["materialsOnly"] = {{"target", target}, {"models", rep.materialsOnlyModels},
                              {"materialCountMismatches", rep.materialsOnlyCountMismatches},
                              {"derivedProfiles", eg::use_derived_profiles()}};
        if (rep.ok) {
            std::ofstream lf(std::filesystem::path(std::u8string(dir.begin(), dir.end())) / "export.log", std::ios::binary);
            if (lf) lf << logText << j.dump(2) << '\n';
        }
        emit(j);
        if (!rep.ok) std::exit(1);
        return;
    }
    progress("exporting to " + dir);
    eg::WorldFolderReport rep = eg::export_world_folder(scene, *src, skyIn ? &*skyIn : nullptr, dir, opts);
    progress(rep.ok ? "export finished: " + std::to_string(rep.cells) + " cells, " + std::to_string(rep.modelsWritten) + " models"
                    : "export FAILED: " + rep.error);
    json j = eg::report_json(rep);
    if (rep.ok && fbx) {
        // Step 4 (spec "Front end" 9): every .glb to .fbx in one Blender session, then
        // the manifest's fbx fields. A Blender failure leaves the folder valid.
        progress("blender --to-fbx");
        const auto tf = std::chrono::steady_clock::now();
        std::string log;
        size_t set = 0;
        const bool ok = castlemist::ripper::convert_world_to_fbx(dir, log, has(a, "blender") ? a.at("blender") : std::string(), &set);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - tf).count();
        j["fbx"] = {{"ok", ok}, {"log", log}, {"fbxSet", set}, {"seconds", s}};
        if (!ok) j["fbx"]["note"] = castlemist::ripper::kWorldFbxAdvice;
        progress(ok ? "fbx finished: " + std::to_string(set) + " files" : "fbx FAILED: " + log);
    } else if (rep.ok) {
        j["fbx"] = {{"ok", false}, {"log", "skipped (--no-fbx)"}, {"fbxSet", 0},
                    {"note", castlemist::ripper::kWorldFbxAdvice}};
    }
    if (rep.ok && !homesteadJson.is_null() && !castlemist::world::write_homestead_json(dir, homesteadJson))
        fail("cannot write homestead.json");
    if (rep.ok) {
        // After the manifest on purpose: the manifest is the last file the export writes.
        std::ofstream lf(std::filesystem::path(std::u8string(dir.begin(), dir.end())) / "export.log", std::ios::binary);
        if (lf) lf << logText << j.dump(2) << "\n";
        else std::fprintf(stderr, "warning: cannot write export.log\n");
    }
    emit(j);
    if (!rep.ok) std::exit(1);
}

/// world-fbx --dir <exportDir> [--blender <blender.exe>] -- the export folder's
/// Blender step alone (ripper::convert_world_to_fbx): every .glb to .fbx in one
/// session, then the manifest's fbx fields. Exit 1 when Blender failed or is missing.
void cmd_world_fbx(const Args& a) {
    const std::string dir = utf8_arg("--dir").empty() ? need(a, "dir") : utf8_arg("--dir");
    const auto t0 = std::chrono::steady_clock::now();
    std::string log;
    size_t set = 0;
    const bool ok = castlemist::ripper::convert_world_to_fbx(dir, log, has(a, "blender") ? a.at("blender") : std::string(), &set);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    emit({{"ok", ok}, {"log", log}, {"fbxSet", set}, {"seconds", s}});
    if (!ok) std::exit(1);
}

/// terrain-splats --dat <dat> --file-id <map> --template <json> --out-dir <dir>
///                [--texels-per-chunk 32..512] [--max-texture <n>]
/// The map's terrain painting as tiling ground layers + per-tile blend weights
/// (exportgltf/world_splats.h): layers.json, layer_*_color/height/normal.png,
/// splat_<tile>_L<layer>.png. Nothing else of the map is written.
void cmd_terrain_splats(const Args& a) {
    namespace eg = castlemist::exportgltf;
    eg::TerrainSplatOptions opts;
    if (has(a, "texels-per-chunk")) opts.texelsPerChunk = static_cast<int>(to_u64(a.at("texels-per-chunk")));
    if (opts.texelsPerChunk < 32 || opts.texelsPerChunk > 512 || (opts.texelsPerChunk & (opts.texelsPerChunk - 1)) != 0)
        fail("--texels-per-chunk must be a power of two from 32 to 512");
    if (has(a, "max-texture")) opts.maxTextureSize = static_cast<int>(to_u64(a.at("max-texture")));
    if (opts.maxTextureSize < 64 || opts.maxTextureSize > 4096 || (opts.maxTextureSize & (opts.maxTextureSize - 1)) != 0)
        fail("--max-texture must be a power of two from 64 to 4096");
    const std::string tpl_path = need(a, "template");
    std::string tplErr;
    if (!castlemist::tpl::load_from_file(tpl_path, tplErr)) fail("cannot load template: " + tplErr);
    const json& tpl = *castlemist::tpl::get();
    const std::string dir = utf8_arg("--out-dir").empty() ? need(a, "out-dir") : utf8_arg("--out-dir");
    const uint32_t fileId = id_arg(a, "file-id");
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    castlemist::world::WorldScene scene = castlemist::world::load_world(dat, fileId, tpl);
    auto src = eg::make_dat_model_source(dat);
    const eg::TerrainSplatReport rep = eg::export_terrain_splats(scene, *src, dir, opts);
    json out{{"ok", rep.ok}, {"map", fileId}, {"dir", dir}, {"layers", rep.layers}, {"tiles", rep.tiles},
             {"weightImages", rep.weightImages}, {"warnings", rep.warnings}};
    if (!rep.ok) out["error"] = rep.error;
    std::cout << out.dump() << std::endl;
    if (!rep.ok) std::exit(1);
}

void cmd_world_export(const Args& a) {
    namespace eg = castlemist::exportgltf;
    const bool hasOut = has(a, "out") || !utf8_arg("--out").empty();
    const bool hasDir = has(a, "out-dir") || !utf8_arg("--out-dir").empty();
    if (hasOut == hasDir) fail("give exactly one of --out <file.glb> or --out-dir <dir>");
    std::optional<castlemist::world::HomesteadPlan> homestead = cli_homestead_read(a);
    if (hasDir) return cmd_world_export_folder(a, std::move(homestead));
    if (homestead && has(a, "homestead-name")) fail("--homestead-name needs --out-dir (a single .glb holds no homestead.json)");
    const std::string tpl_path = need(a, "template");
    std::string tplErr;
    // The prop models are built against the active template (tpl::get_or_auto_load).
    if (!castlemist::tpl::load_from_file(tpl_path, tplErr)) fail("cannot load template: " + tplErr);
    const json& tpl = *castlemist::tpl::get();
    const std::string out = utf8_arg("--out").empty() ? need(a, "out") : utf8_arg("--out");
    const uint32_t fileId = id_arg(a, "file-id");

    eg::WorldExportOptions opt;
    opt.terrain = !has(a, "no-terrain");
    opt.props = !has(a, "no-props");
    opt.collision = has(a, "collision");
    opt.textures = !has(a, "no-textures");
    opt.animations = has(a, "animations");
    if (has(a, "scale")) opt.rootScale = to_number(a.at("scale"));
    if (!(opt.rootScale > 0)) fail("--scale must be positive");

    auto t0 = std::chrono::steady_clock::now();
    auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    // Progress goes to stderr, one line each, flushed: stdout stays the JSON report.
    std::mutex logMu;
    auto log = [&](const char* fmt, auto... args) {
        std::lock_guard<std::mutex> lk(logMu);
        std::fprintf(stderr, "[%7.1fs] ", secs());
        std::fprintf(stderr, fmt, args...);
        std::fputc('\n', stderr);
        std::fflush(stderr);
    };

    log("[dat] opening %s", need(a, "dat").c_str());
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    log("[world] loading map %u", fileId);
    castlemist::world::WorldScene scene = castlemist::world::load_world(dat, fileId, tpl);
    if (homestead) log("[homestead] %s", cli_homestead_place(a, dat, fileId, *homestead, scene).c_str());
    const double tWorld = secs();
    log("[world] map %u loaded: %zu terrain chunks, %zu props, %zu distinct models, %zu collision instances, %zu warnings",
        fileId, scene.terrain.chunks.size(), scene.props.size(), scene.models.size(),
        scene.collision.instances.size(), scene.warnings.size());

    // Load each distinct prop model once, in parallel against the one parsed
    // dat (read-only lookups).
    std::vector<std::shared_ptr<ModelPreview>> models(scene.models.size());
    size_t loaded = 0;
    if (opt.props && !scene.models.empty()) {
        unsigned n = has(a, "threads") ? static_cast<unsigned>(to_u64(a.at("threads")))
                                       : std::max(1u, std::thread::hardware_concurrency());
        n = std::max(1u, std::min<unsigned>(n, static_cast<unsigned>(scene.models.size())));
        log("[models] loading %zu models on %u threads", models.size(), n);
        std::atomic<size_t> next{0}, finished{0};
        const size_t step = std::max<size_t>(1, models.size() / 20);
        std::vector<std::thread> pool;
        for (unsigned t = 0; t < n; ++t)
            pool.emplace_back([&] {
                for (size_t i; (i = next.fetch_add(1)) < models.size();) {
                    try {
                        ModelLoadOptions mo{};
                        mo.wantGame = false;
                        mo.permutation = scene.models[i].permutation;
                        models[i] = load_model_by_fileid(dat, scene.models[i].fileId, mo);
                    } catch (const std::exception&) {
                        models[i] = nullptr;  // counted as not loaded below
                    }
                    const size_t f = finished.fetch_add(1) + 1;
                    if (f % step == 0 || f == models.size()) log("[models] %zu/%zu loaded", f, models.size());
                }
            });
        for (auto& th : pool) th.join();
        for (const auto& m : models) loaded += m != nullptr;
        log("[models] done: %zu loaded, %zu failed", loaded, models.size() - loaded);
    }
    const double tModels = secs();

    opt.progress = [&](const char* stage, size_t done, size_t total) {
        if (std::strcmp(stage, "save") == 0)
            log("[write] saving %.1f MB to %s", static_cast<double>(total) / (1024.0 * 1024.0), out.c_str());
        else
            log("[write] %s %zu/%zu", stage, done, total);
    };

    eg::WorldExportReport rep = eg::export_world_gltf(scene, models, out, opt);
    if (rep.ok) log("[done] wrote %s", rep.glbPath.c_str());
    else log("[failed] %s", rep.error.c_str());
    json j;
    j["ok"] = rep.ok;
    if (!rep.ok) j["error"] = rep.error;
    j["glb"] = rep.glbPath;
    j["map"] = fileId;
    j["terrainChunks"] = rep.terrainChunks;
    j["models"] = {{"distinct", scene.models.size()}, {"loaded", loaded}, {"written", rep.modelsWritten}};
    j["props"] = {{"placed", scene.props.size()}, {"written", rep.propsWritten}, {"skipped", rep.propsSkipped}};
    j["collisionInstances"] = rep.collisionInstances;
    j["frame"] = "glTF: +Y up, +X east, -Z north; map units x scale";
    j["scale"] = opt.rootScale;
    j["seconds"] = {{"world", tWorld}, {"models", tModels - tWorld}, {"total", secs()}};
    std::error_code ec;
    if (rep.ok) j["bytes"] = std::filesystem::file_size(std::filesystem::path(std::u8string(out.begin(), out.end())), ec);
    j["exportWarnings"] = rep.warnings;
    j["worldWarnings"] = scene.warnings;
    emit(j);
    if (!rep.ok) std::exit(1);
}

// ---- WP04: the material harness's audits (shader_profiles.h derive_profile / diff_profiles) ------------------

/// One AMAT's recipe the way the tabled audit reads it: extractAmat(token) (0 = the engine's default token),
/// the opaque colour effect (the blended one when there is no opaque), no MODL. Roles: texture index 0 is
/// labelled "diffuse" as a stand-in (WP01's convention; NOT asserted), every other role is unknown.
std::shared_ptr<const castlemist::extract::ShaderRecipe> wp04_amat_recipe(Gw2Dat& dat, const json& tpl, uint32_t amat,
                                                                          uint64_t token, std::string& error,
                                                                          bool* opaque = nullptr) {
    const auto bytes = castlemist::world::read_file_bytes(dat, amat);
    if (!bytes || bytes->empty()) { error = "not read"; return nullptr; }
    if (bytes->size() < 12 || (*bytes)[0] != 'P' || (*bytes)[1] != 'F' || std::memcmp(bytes->data() + 8, "AMAT", 4) != 0) {
        error = "not an AMAT";
        return nullptr;
    }
    castlemist::model::AmatSet set = castlemist::model::Extractor(*bytes, tpl).extractAmat(token);
    if (!set.error.empty()) { error = set.error; return nullptr; }
    int vs = set.vsIndex, ps = set.psIndex;
    uint64_t rs = set.renderState;
    uint32_t pf = set.passFlags;
    bool blended = false;
    if (ps < 0 && set.hasTrans) {
        vs = set.transVsIndex; ps = set.transPsIndex; rs = set.transRenderState; pf = set.transPassFlags; blended = true;
    }
    if (opaque) *opaque = !blended;
    return castlemist::extract::build_shader_recipe(set, vs, ps, {"diffuse"}, {}, rs, pf, blended);
}

json wp04_field_rows(const std::vector<castlemist::exportgltf::FieldDiff>& diffs, json& notDerivable) {
    namespace eg = castlemist::exportgltf;
    json rows = json::array();
    notDerivable = json::array();
    for (const auto& d : diffs) {
        if (d.kind == eg::FieldDiff::Kind::NotDerivable) { notDerivable.push_back(d.field); continue; }
        rows.push_back({{"field", d.field}, {"kind", eg::field_diff_kind_name(d.kind)}, {"table", d.table},
                        {"derived", d.derived}});
    }
    return rows;
}

/// amat-recipe --dat <dat> --template <json> --file-id <AMAT> [--token T]
/// One AMAT's shaderFacts (as materials.json writes them, without a model: texture index 0 stands in for the
/// diffuse), its derived profile, and the field-by-field diff against its hand-table row (when it has one).
/// (--asm, D3DDisassemble for humans, is not implemented: the exporter stays CPU-only and DLL-free.)
void cmd_amat_recipe(const Args& a) {
    namespace eg = castlemist::exportgltf;
    const std::string tpl_path = need(a, "template");
    std::string tplErr;
    if (!castlemist::tpl::load_from_file(tpl_path, tplErr)) fail("cannot load template: " + tplErr);
    const json& tpl = *castlemist::tpl::get();
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const uint32_t amat = id_arg(a, "file-id");
    const uint64_t token = has(a, "token") ? to_u64(a.at("token")) : 0;
    std::string err;
    const auto r = wp04_amat_recipe(dat, tpl, amat, token, err);
    if (!r) fail("AMAT " + std::to_string(amat) + ": " + err);
    const eg::DerivedProfile d = eg::derive_profile(*r);
    ModelMaterialCPU probe;
    probe.materialFile = amat;
    const eg::ProfileMatch pm = eg::profile_match(probe, 0);
    json j{{"ok", true}, {"amat", amat}, {"token", token}, {"shaderFacts", castlemist::extract::shader_facts_json(*r)},
           {"rolesNote", "no MODL: texture index 0 is labelled diffuse as a stand-in, other roles unknown"},
           {"derivedProfile", eg::derived_profile_json(d, *pm.p, eg::table_env_scalar(*pm.p, amat))}};
    if (pm.how == eg::ProfileMatch::How::ById) {
        json nd;
        j["table"] = {{"profile", pm.p->name}, {"tier", eg::profile_source_name(pm.source)},
                      {"aliasOf", pm.aliasOf ? json(pm.aliasOf) : json()}};
        j["fields"] = wp04_field_rows(eg::diff_profiles(*pm.p, d, eg::table_env_scalar(*pm.p, amat)), nd);
        j["notDerivable"] = nd;
    }
    emit(j);
}

/// amat-hashes --dat <dat> --template <json> --ids-file <file> [--out <file.jsonl>]
/// WP08 (twin table): for each AMAT id in the file (whitespace or comma separated), the default-token
/// recipe's psHash / psNormHash / psIndex, one JSONL row per id ({amat, error} when it does not read).
/// tools/world/amat_twins.py joins these with the map exports' shader facts.
void cmd_amat_hashes(const Args& a) {
    const std::string tpl_path = need(a, "template");
    std::string tplErr;
    if (!castlemist::tpl::load_from_file(tpl_path, tplErr)) fail("cannot load template: " + tplErr);
    const json& tpl = *castlemist::tpl::get();
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::ifstream in(need(a, "ids-file"), std::ios::binary);
    if (!in) fail("cannot read " + a.at("ids-file"));
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    for (char& c : text) if (c == ',') c = ' ';
    std::stringstream ss(text);
    std::ofstream outFile;
    if (has(a, "out")) {
        outFile.open(a.at("out"), std::ios::binary);
        if (!outFile) fail("cannot write " + a.at("out"));
    }
    std::set<uint32_t> seen;
    size_t n = 0, failed = 0;
    uint64_t id64;
    while (ss >> id64) {
        const uint32_t id = static_cast<uint32_t>(id64);
        if (!seen.insert(id).second) continue;
        json j{{"amat", id}};
        std::string err;
        std::shared_ptr<const castlemist::extract::ShaderRecipe> r;
        try { r = wp04_amat_recipe(dat, tpl, id, 0, err); }
        catch (const std::exception& ex) { err = ex.what(); }
        ++n;
        if (!r) { ++failed; j["error"] = err; }
        else {
            char h[17];
            std::snprintf(h, sizeof h, "%016llx", static_cast<unsigned long long>(r->psHash));
            j["psHash"] = h;
            std::snprintf(h, sizeof h, "%016llx", static_cast<unsigned long long>(r->psNormHash));
            j["psNormHash"] = h;
            j["psIndex"] = r->psIndex;
        }
        // the exporter profile its id takes from the hand table (null: none, the trait or default path)
        ModelMaterialCPU probe;
        probe.materialFile = id;
        const castlemist::exportgltf::ProfileMatch pm = castlemist::exportgltf::profile_match(probe, 0);
        j["profile"] = pm.how == castlemist::exportgltf::ProfileMatch::How::ById ? json(pm.p->name) : json();
        const std::string line = j.dump(-1, ' ', false, json::error_handler_t::replace);
        if (outFile) outFile << line << '\n';
        else std::cout << line << '\n';
    }
    emit(json{{"done", true}, {"amats", n}, {"failed", failed}});
}

/// amat-recipe-audit --dat <dat> --template <json> [--out <file.jsonl>]
/// Every AMAT of the hand table (profile_table_rows) whose blobs castlemist's own dat reader gets:
/// extractAmat(0), the recipe without a MODL (texture index 0 as the diffuse stand-in), derive_profile and
/// diff_profiles against the row. One JSONL row per AMAT {amat, source, refAmat, profile, psIndex,
/// decoded, error, fields[], notDerivable[]}; a final {"done"} line with the per-tier per-field counts.
void cmd_amat_recipe_audit(const Args& a) {
    namespace eg = castlemist::exportgltf;
    const std::string tpl_path = need(a, "template");
    std::string tplErr;
    if (!castlemist::tpl::load_from_file(tpl_path, tplErr)) fail("cannot load template: " + tplErr);
    const json& tpl = *castlemist::tpl::get();
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::ofstream outFile;
    if (has(a, "out")) {
        outFile.open(a.at("out"), std::ios::binary);
        if (!outFile) fail("cannot write " + a.at("out"));
    }
    std::set<uint32_t> seen;
    std::map<std::string, std::map<std::string, std::map<std::string, size_t>>> tally;   // tier -> field -> kind -> n
    size_t amats = 0, failed = 0;
    for (const eg::ProfileRow& row : eg::profile_table_rows())
        for (uint32_t id : row.amats) {
            if (!seen.insert(id).second) continue;   // the first row is the one profile_for returns
            eg::ProfileSource src;
            uint32_t ref = 0;
            eg::profile_source_of(id, src, ref);
            ModelMaterialCPU probe;
            probe.materialFile = id;
            const eg::ProfileMatch pm = eg::profile_match(probe, 0);
            json j{{"amat", id}, {"source", eg::profile_source_name(src)}, {"refAmat", ref ? json(ref) : json()},
                   {"profile", pm.p->name}};
            std::string err;
            std::shared_ptr<const castlemist::extract::ShaderRecipe> r;
            try { r = wp04_amat_recipe(dat, tpl, id, 0, err); }
            catch (const std::exception& ex) { err = ex.what(); }
            ++amats;
            if (!r) {
                ++failed;
                j["error"] = err;
            } else {
                j["psIndex"] = r->psIndex;
                j["decoded"] = r->decoded;
                j["psHash"] = r->psHash;
                const eg::DerivedProfile d = eg::derive_profile(*r);
                const auto diffs = eg::diff_profiles(*pm.p, d, eg::table_env_scalar(*pm.p, id));
                json nd;
                j["fields"] = wp04_field_rows(diffs, nd);
                j["notDerivable"] = nd;
                for (const auto& df : diffs) ++tally[eg::profile_source_name(src)][df.field][eg::field_diff_kind_name(df.kind)];
            }
            const std::string line = j.dump(-1, ' ', false, json::error_handler_t::replace);
            if (outFile) outFile << line << '\n';
            else std::cout << line << '\n';
            if (amats % 100 == 0) { std::fprintf(stderr, "amat-recipe-audit: %zu AMATs\n", amats); std::fflush(stderr); }
        }
    json done{{"done", true}, {"amats", amats}, {"failed", failed}, {"tally", tally}};
    if (outFile) outFile << done.dump() << '\n';
    emit(done);
}

/// profile-audit --dat <dat> --template <json> --map-dir <world export> [--out <file.jsonl>] [--threads N]
/// The materials of an existing world export (read only), each model re-loaded from the dat with its game
/// shaders (real MODL tokens and texture roles): per material {model, material, name, amat, tokenMatched,
/// psIndex, how, source, refAmat, profile, profileJson, triangles, fields[], notDerivable[], derived} --
/// fields against the hand row (or, for a default match, against the default profile), `derived` the
/// derived profile's known fields. profileJson is materials.json's profile: a mismatch with `profile`
/// means the export predates the current table.
void cmd_profile_audit(const Args& a) {
    namespace eg = castlemist::exportgltf;
    namespace fs = std::filesystem;
    const std::string tpl_path = need(a, "template");
    std::string tplErr;
    if (!castlemist::tpl::load_from_file(tpl_path, tplErr)) fail("cannot load template: " + tplErr);
    const std::string mapDir = utf8_arg("--map-dir").empty() ? need(a, "map-dir") : utf8_arg("--map-dir");
    const fs::path md(std::u8string(mapDir.begin(), mapDir.end()));
    json man;
    {
        std::ifstream in(md / "manifest.json", std::ios::binary);
        if (!in) fail("cannot read " + mapDir + "/manifest.json");
        man = json::parse(in, nullptr, false);
        if (man.is_discarded()) fail("manifest.json does not parse");
    }
    struct Job { uint32_t fileId; fs::path materials; };
    std::vector<Job> jobs;
    for (const json& m : man.value("models", json::array()))
        if (m.contains("materials") && m["materials"].is_string()) {
            const std::string rel = m["materials"].get<std::string>();
            jobs.push_back({m.value("fileId", 0u), md / fs::path(std::u8string(rel.begin(), rel.end()))});
        }
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    std::ofstream outFile;
    if (has(a, "out")) {
        outFile.open(a.at("out"), std::ios::binary);
        if (!outFile) fail("cannot write " + a.at("out"));
    }
    unsigned n = has(a, "threads") ? static_cast<unsigned>(to_u64(a.at("threads"))) : std::max(1u, std::thread::hardware_concurrency());
    n = std::max(1u, std::min<unsigned>(n, static_cast<unsigned>(std::max<size_t>(1, jobs.size()))));
    std::vector<std::vector<std::string>> lines(jobs.size());
    std::atomic<size_t> next{0}, finished{0};
    std::atomic<size_t> failedModels{0};
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < n; ++t)
        pool.emplace_back([&] {
            for (size_t k; (k = next.fetch_add(1)) < jobs.size();) {
                const Job& job = jobs[k];
                json mj;
                if (std::ifstream in(job.materials, std::ios::binary); in) mj = json::parse(in, nullptr, false);
                std::shared_ptr<ModelPreview> m;
                try { m = load_model_by_fileid(dat, job.fileId, ModelLoadOptions{true, false}); } catch (...) { m = nullptr; }
                if (!m) {
                    ++failedModels;
                    lines[k].push_back(json{{"model", job.fileId}, {"error", "model did not load"}}.dump());
                } else {
                    std::vector<size_t> tris(m->materials.size(), 0);
                    for (const auto& mesh : m->meshes)
                        if (mesh.materialIndex < tris.size()) tris[mesh.materialIndex] += mesh.indices.size() / 3;
                    const json* entries = mj.is_object() && mj.contains("materials") ? &mj["materials"] : nullptr;
                    for (size_t i = 0; i < m->materials.size(); ++i) {
                        const ModelMaterialCPU& mat = m->materials[i];
                        const eg::ProfileMatch pm = eg::profile_match(mat, mat.renderState);
                        const bool tabled = pm.how == eg::ProfileMatch::How::ById || pm.how == eg::ProfileMatch::How::ByTrait;
                        json j{{"model", job.fileId}, {"material", i}, {"name", !mat.materialName.empty() ? mat.materialName : "Mat_" + std::to_string(mat.materialFile)},
                               {"amat", mat.materialFile}, {"how", eg::profile_how_name(pm.how)},
                               {"source", tabled ? json(eg::profile_source_name(pm.source)) : json()},
                               {"refAmat", pm.aliasOf ? json(pm.aliasOf) : json()}, {"profile", pm.p->name},
                               {"triangles", tris[i]}, {"hasRenderState", mat.hasRenderState},
                               {"shaderDiscards", mat.shaderDiscards}};
                        if (entries && i < entries->size()) {
                            const json& e = (*entries)[i];
                            j["profileJson"] = e.value("profile", std::string());
                            j["key"] = e.value("key", std::string());
                        }
                        if (mat.recipe) {
                            const auto& r = *mat.recipe;
                            j["tokenMatched"] = r.effect.tokenMatched;
                            j["psIndex"] = r.psIndex;
                            j["decoded"] = r.decoded;
                            j["diffuseAlpha"] = r.alpha.diffuseAlpha;
                            j["unhandled"] = r.unhandled;
                            const eg::DerivedProfile d = eg::derive_profile(r);
                            json nd;
                            j["fields"] = wp04_field_rows(eg::diff_profiles(*pm.p, d, eg::table_env_scalar(*pm.p, mat.materialFile)), nd);
                            j["notDerivable"] = nd;
                            json dk = json::object();
                            for (const auto& f : d.known)
                                dk[f] = f == "envScalar" ? json(d.envScalar ? "true" : "false")
                                                         : json(eg::profile_field_value(d.profile, f));
                            j["derived"] = std::move(dk);
                            json ev = json::object();
                            for (const auto& [f, e] : d.evidence) ev[f] = e;
                            j["evidence"] = std::move(ev);
                        } else {
                            j["decoded"] = false;
                        }
                        lines[k].push_back(j.dump(-1, ' ', false, json::error_handler_t::replace));
                    }
                }
                const size_t f = finished.fetch_add(1) + 1;
                if (f % 50 == 0 || f == jobs.size()) { std::fprintf(stderr, "profile-audit: %zu/%zu models\n", f, jobs.size()); std::fflush(stderr); }
            }
        });
    for (auto& th : pool) th.join();
    size_t materials = 0;
    for (const auto& ls : lines)
        for (const auto& l : ls) {
            ++materials;
            if (outFile) outFile << l << '\n';
            else std::cout << l << '\n';
        }
    json done{{"done", true}, {"map", man.contains("map") ? man["map"].value("fileId", 0u) : 0u}, {"models", jobs.size()},
              {"failedModels", failedModels.load()}, {"materials", materials}};
    if (outFile) outFile << done.dump() << '\n';
    emit(done);
}

} // namespace

// --help: the command list and the notes a script that reads this JSON needs. "commands" and
// "environment" are the command-line reference (castlemist/core/cli_reference.h), the table the
// app's Help > Command-line reference shows; with a command before --help, "commands" holds that
// command alone and "usage" is its synopsis.
[[noreturn]] void print_help(const char* command = nullptr) {
    namespace ref = castlemist::cli;
    json commands = json::array();
    std::string usage = "gw2dat_cli <command> [--flags]; \"commands\" lists every command with its flags, as do "
                        "Help > Command-line reference in the app and docs/using-castlemist.md";
    const bool one = command && ref::has_dispatch_word("gw2dat_cli", command);
    for (const ref::Command& c : ref::commands()) {
        if (one) {
            const std::string_view name = c.name;
            const std::string_view word = command;
            if (std::string_view(c.program) != "gw2dat_cli" || name.substr(0, word.size()) != word ||
                (name.size() > word.size() && name[word.size()] != ' '))
                continue;
        }
        commands.push_back(json::parse(ref::command_json(c)));
    }
    if (one && commands.size() == 1) usage = commands[0]["usage"].get<std::string>();
    emit({{"ok", true},
          {"usage", usage},
          {"commands", commands},
          {"environment", json::parse(ref::env_hooks_json())},
          {"content", "gw2dat_cli content --dat <Gw2.dat> --namespaces [--verify-names] "
                      "[--name-source <source>] [--word-list <file>] [--literal-words] "
                      "[--max-name-attempts <N>] [--no-known-names] | gw2dat_cli content --dat <Gw2.dat> "
                      "--objects [--type <N|label>] [--name <text>] [--folder <text>] [--proven] "
                      "[--limit <N>] [--guess-names] [--no-known-names]"},
          {"cinematic-tracks", "gw2dat_cli cinematic-tracks --dat <Gw2.dat> "
                               "(--file-id N | --base-id N | --index N) [--details]"},
          {"gen-template", "gw2dat_cli gen-template --exe <Gw2-64.exe> --out <gw2_packfile.json>"},
          {"star-field", "gw2dat_cli star-field --dat <Gw2.dat> (--file-id N | --base-id N | --index N) [--out <stars.glb>]"},
          {"history", "gw2dat_cli history <record|list|events|backfill> [--history DB] [--index DB] "
                      "[--cmap BIN] [--since REV] [--observed-at YYYY-MM-DDTHH:MM:SSZ]"},
          {"whats-new", "gw2dat_cli whats-new [--index DB | --history DB] [--update N] [--change new|changed|gone] "
                        "[--category NAME] [--cmap BIN] [--out JSON]"},
          {"ids", "fileId, baseId and --index arguments are decimal digits only, at most 4294967295; "
                  "anything else is an error (no wrap-around). baseId is 1-based (0 is never valid) and "
                  "its entry is MFT row baseId - 1; --index is that 0-based row; a fileId maps to a baseId "
                  "through the file-id table."},
          {"notes",
           json::array({"MIGRATION 2026-12-04 (contract K2) lookup: \"mftIndex\" is now the 0-based MFT row "
                        "(baseId - 1), the value --index takes; before, it repeated baseId. A client that "
                        "subtracted 1 from it now reads the previous entry: stop subtracting. A miss is null, "
                        "not 0, and 0 is a valid row (baseId 1). Where a baseId is meant, read \"baseId\".",
                        "lookup --file-id: \"found\" is true when the fileId is in the file-id table. "
                        "\"found\": true with \"mftIndex\": null means the table names a baseId that has no "
                        "MFT row in this archive: nothing can be extracted for it.",
                        "lookup --base-id: \"fileIds\" lists the fileIds that map to the baseId (may be "
                        "empty) and \"mftIndex\" is its row, null when the archive has no such row.",
                        "resolve: asBaseId reads MFT row id - 1, asFileId reads the row of the fileId's "
                        "baseId; each reports the \"mftIndex\" it read."})}});
    std::exit(0);
}

namespace {

// --unity-project <project> [--unity-name <name>] [--replace] on model-export, world-export (folder
// mode), character-vrchat and npc-folder: the export goes into the Unity project's
// Assets/Castlemist_Exports/<Models|NPCs|Avatars>/<name>/ (a world into map_<id>_<name>/ at the
// top), laid out as the Unity package reads it, exactly where and how the app's "Export to Unity
// project" writes it (exportgltf/unity_project.h: the project check, safe names, never outside that
// folder, a staging folder then a commit that updates only the files Castlemist wrote and nobody
// changed; a world never written over). The model, NPC and avatar exports are the app's own
// (ripper/unity_export.h, npc/unity_folder.h), .fbx included.
//
// unity_plan: plans the folder (reads --unity-project and --unity-name, which all four commands
// list). A folder holding Castlemist's earlier export of the same thing is reused only with
// @p replace (the command's --replace; a world is never reused). Nothing is written until the
// export's own claim.
castlemist::exportgltf::UnityTarget unity_plan(const Args& a, castlemist::exportgltf::UnityKind kind,
                                               const std::string& name, const std::string& world_prefix,
                                               const std::string& source, bool replace) {
    namespace eg = castlemist::exportgltf;
    std::string project = utf8_arg("--unity-project");
    if (project.empty()) project = a.at("unity-project");
    if (project.empty() || project == "true") fail("--unity-project needs the Unity project's folder");
    const std::string asked = has(a, "unity-name") ? utf8_arg("--unity-name") : std::string();
    const std::string chosen = world_prefix + (asked.empty() ? name : asked);
    const eg::UnityTarget t =
        eg::plan_unity_export(std::filesystem::path(std::u8string(project.begin(), project.end())), kind, chosen, source);
    if (!t.ok) fail(t.why);
    if (t.exists && !replace)
        fail(t.assetsPath + " already holds Castlemist's export of this. Add --replace to update the files Castlemist "
             "made there (files you changed stay), or pick another name with --unity-name.");
    std::cerr << "unity: " << (t.exists ? "replacing " : "writing ") << t.assetsPath << std::endl;
    return t;
}

/// The report of a Unity export: where, what was written and kept, and the message the app shows.
json unity_report(const castlemist::exportgltf::UnityExportSummary& s) {
    const std::u8string f8 = s.folder.u8string();
    json j{{"ok", s.ok},           {"assets", s.assetsPath}, {"folder", std::string(f8.begin(), f8.end())},
           {"replaced", s.replaced}, {"renamed", s.renamed}, {"written", s.written},
           {"kept", s.kept},       {"fbx", s.fbx},           {"missingTextures", s.missingTextures},
           {"message", castlemist::exportgltf::unity_export_message(s)}};
    if (!s.ok) j["error"] = s.error;
    if (!s.fbx) j["fbxWhy"] = s.fbxWhy;
    if (s.kind == castlemist::exportgltf::UnityKind::Avatar) {
        j["animator"] = s.animator;
        if (!s.animator) j["animatorWhy"] = s.animatorWhy;
    }
    return j;
}

/// model-export --unity-project: the loaded (and dyed) model through the app's Unity model export
/// (Models/model_<id>/: <name>.glb, <name>.fbx, materials.json, Textures/); --sounds go in the same folder.
castlemist::exportgltf::UnityTarget model_unity_plan(const Args& a) {
    if (has(a, "out-dir")) fail("give --unity-project or --out-dir, not both");
    const uint32_t fileId = id_arg(a, "file-id");
    return unity_plan(a, castlemist::exportgltf::UnityKind::Model, "model_" + std::to_string(fileId), "",
                      "model " + std::to_string(fileId), has(a, "replace"));
}

void model_export_unity(const Args& a, const castlemist::exportgltf::UnityTarget& t, Gw2Dat& dat, ModelPreview& m,
                        uint32_t fileId, const json& dyed) {
    namespace eg = castlemist::exportgltf;
    castlemist::ripper::VrchatOptions vo;
    if (has(a, "blender")) vo.blender_exe = utf8_arg("--blender");
    if (has(a, "clips") && !castlemist::ripper::parse_clip_pick(a.at("clips"), vo.clips))
        fail("--clips wants auto, none, basic, all or clip names");
    vo.clips_hint = kClipsHint;
    json sounds;
    std::vector<std::string> sw;
    auto extra = [&](const std::filesystem::path& folder) {
        if (!has(a, "sounds")) return;
        if (has(a, "sound-script")) m.soundScript = id_arg(a, "sound-script");
        // The sound file names clips: only those the .fbx has.
        castlemist::ripper::keep_clips(m, castlemist::ripper::plan_clip_pick(m, vo.clips).keep);
        auto readFile = [&](uint32_t f) { try { return bytes_by_fileid(dat, f); } catch (...) { return std::vector<uint8_t>{}; } };
        const std::u8string f8 = folder.u8string();
        sounds = eg::write_model_sounds(m, readFile, *castlemist::tpl::get(), std::string(f8.begin(), f8.end()),
                                        std::to_string(fileId), sw);
    };
    castlemist::ripper::VrchatModelReport r;
    const eg::UnityExportSummary s = castlemist::ripper::export_unity_model(m, t, fileId, vo, extra, &r);
    json j = unity_report(s);
    j["warnings"] = r.warnings;
    j["clips"] = r.clips;
    j["clipsTotal"] = r.clipsTotal;
    j["clipNote"] = r.clipNote;
    eg::add_texture_issues(j, r.missingTextures);
    if (!dyed.empty()) j["dyes"] = dyed;
    if (has(a, "sounds")) {
        j["sounds"] = sounds;
        j["soundScript"] = m.soundScript;
        j["soundWarnings"] = sw;
    }
    emit(j);
    if (!s.ok) std::exit(1);
}

// world-export --unity-project: the world's folder is claimed new (exclusively) and --out-dir points
// at it, then the command runs as usual. After it, unity_world_commit writes the folder's marker; a
// failed export (fail() exits) removes the folder it claimed, and only that.
struct UnityWorldRun {
    castlemist::exportgltf::UnityTarget target;
    castlemist::exportgltf::UnityClaim claim;
    bool active = false, committed = false;
};
UnityWorldRun g_unity_world;

Args& unity_point_out(Args& a, const std::filesystem::path& folder, const std::string& flag) {
    const std::u8string f8 = folder.u8string();
    const std::string dir(f8.begin(), f8.end());
    a[flag] = dir;
    g_utf8_arg_override["--" + flag] = dir;
    return a;
}

Args& cmd_unity_world_export(Args& a) {
    if (!has(a, "unity-project")) return a;
    if (has(a, "out-dir") || has(a, "out")) fail("give --unity-project or --out / --out-dir, not both");
    if (has(a, "overwrite")) fail("--unity-project never writes over a world: the next export gets a new name");
    namespace eg = castlemist::exportgltf;
    const uint32_t id = id_arg(a, "file-id");
    // The folder is called as the app calls it: with the map's name when it can be read.
    std::string folder = "map_" + std::to_string(id);
    if (has(a, "dat")) {
        Gw2Dat dat;
        load_cli_dat(dat, a.at("dat"));
        std::string why;
        folder = castlemist::format::map_folder_name(cli_map_names(a, dat, 0, why), id);
    }
    g_unity_world.target =
        unity_plan(a, eg::UnityKind::World, "World", folder + "_", "world " + std::to_string(id), false);
    g_unity_world.claim = eg::claim_unity_target(g_unity_world.target);
    if (!g_unity_world.claim.ok) fail(g_unity_world.claim.why);
    g_unity_world.active = true;
    std::atexit([] {
        if (g_unity_world.active && !g_unity_world.committed)
            castlemist::exportgltf::abandon_unity_export(g_unity_world.target, g_unity_world.claim);
    });
    return unity_point_out(a, g_unity_world.target.folder, "out-dir");
}

void unity_world_commit() {
    if (!g_unity_world.active) return;
    const castlemist::exportgltf::UnityCommit c =
        castlemist::exportgltf::commit_unity_export(g_unity_world.target, g_unity_world.claim);
    g_unity_world.committed = true;   // the export finished: its folder stays either way
    std::cerr << "unity: " << (c.ok ? "wrote " + std::to_string(c.written.size()) + " files in " : "no marker in ")
              << g_unity_world.target.assetsPath << (c.ok ? std::string() : ": " + c.why) << std::endl;
}

// character-vrchat --unity-project P --manifest m.json --dat Gw2.dat [--stance u,w,g] [--weapons ...]
// [--blender exe]: the app's avatar export (Avatars/<name>/: .fbx, .avatar.json, .animator.json).
void cmd_character_vrchat_unity(const Args& a) {
    namespace rp = castlemist::ripper;
    namespace ch = castlemist::character;
    namespace eg = castlemist::exportgltf;
    if (has(a, "out")) fail("give --unity-project or --out, not both");
    ch::CharacterManifest m = read_manifest(a);
    const std::string dat = need(a, "dat");
    const eg::UnityTarget t = unity_plan(a, eg::UnityKind::Avatar, m.name, "", "avatar " + m.name, has(a, "replace"));
    rp::AssemblyOptions opt;
    opt.weapons = rp::WeaponPlacement::None;
    if (has(a, "weapons")) {
        const std::string w = a.at("weapons");
        opt.weapons = w == "stowed" ? rp::WeaponPlacement::Stowed : w == "hands" ? rp::WeaponPlacement::Hands
                                                                                  : rp::WeaponPlacement::None;
    }
    open_index(a);
    ch::LookStore store;
    std::string err;
    ch::CharacterLook look;
    if (store.load(ch::default_look_file(), &err)) look = store.get(m.name).value_or(ch::CharacterLook{});
    ensure_cmap(a);
    add_missing_back_dyes(a, m);
    put_on_outfit(a, m);
    rp::apply_look(opt, look, m.race, m.gender);
    rp::VrchatOptions vo;
    if (has(a, "blender")) vo.blender_exe = utf8_arg("--blender");
    const std::string stances = has(a, "stance") ? a.at("stance") : std::string(rp::kAvatarStances);
    rp::AvatarExportReport r;
    const eg::UnityExportSummary s = rp::export_unity_avatar(m, dat, t, opt, vo, stances, &r);
    json j = unity_report(s);
    j["joints"] = r.vrchat.joints;
    j["physbone_chains"] = r.vrchat.physbone_chains;
    j["animator_clips"] = r.animator_clips;
    j["animator_stances"] = r.animator_stances;
    warn(j, r.vrchat.assembly.warnings);
    emit(j);
    if (!s.ok) std::exit(1);
}

// npc-folder --unity-project P --id N [--look K] [--no-fbx] [--blender exe]: the NPC as the Unity
// importer's model folder in P/Assets/Castlemist_Exports/NPCs/<id>_<codename>/ (npc/unity_folder.h:
// the app's own export), with its .fbx unless --no-fbx; the report adds the message the app shows.
void cmd_npc_folder_unity(const Args& a) {
    namespace eg = castlemist::exportgltf;
    if (has(a, "out")) fail("give --unity-project or --out, not both");
    const uint32_t id = id_arg(a, "id");   // before the catalogue loads (R8-6)
    castlemist::npc::Catalogue cat = ensure_npc(a);
    const castlemist::npc::NpcRecord* n = cat.find(id);
    if (!n) fail("no npc with id " + std::to_string(id));
    if (has(a, "template")) {
        std::string err;
        if (!castlemist::tpl::load_from_file(utf8_arg("--template"), err)) fail("template: " + err);
    }
    const size_t look = has(a, "look") ? static_cast<size_t>(to_u64(a.at("look"))) : 0;
    Gw2Dat dat;
    load_cli_dat(dat, need(a, "dat"));
    const eg::UnityTarget t = unity_plan(a, eg::UnityKind::Npc, castlemist::npc::export_folder_name(*n), "",
                                         castlemist::npc::unity_npc_source(*n, look), has(a, "replace"));
    castlemist::npc::UnityFolderResult r;
    eg::UnityExportSummary s = castlemist::npc::export_npc_unity(
        dat, *n, look, t, !has(a, "no-fbx"), has(a, "blender") ? a.at("blender") : std::string(), nullptr, &r,
        !has(a, "hide-under-armor"));
    if (has(a, "no-fbx") && !s.fbx) s.fbxWhy = "--no-fbx";
    json j = unity_report(s);
    j["npc"] = id;
    j["clips"] = r.clips;
    j["emitters"] = r.emitters;
    j["notes"] = r.notes;
    j["warnings"] = r.warnings.size();
    j["fbxLog"] = r.fbxLog.size() > 400 ? r.fbxLog.substr(r.fbxLog.size() - 400) : r.fbxLog;
    emit(j);
    if (!s.ok) std::exit(1);
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 2) {
        // R12: compared in place, never copied: a legacy `--key VALUE` is still in argv here, and a
        // std::string copy of it would outlive the wipe after take_key_flags.
        const char* first = argv[1];
        if (std::strcmp(first, "--help") == 0 || std::strcmp(first, "-h") == 0 || std::strcmp(first, "help") == 0)
            print_help();
        for (int i = 2; i < argc; ++i)
            if (std::strcmp(argv[i], "--help") == 0) print_help(first);
    }
    if (argc < 2) {
        std::string names;
        for (const castlemist::cli::Command& c : castlemist::cli::commands()) {
            if (std::string_view(c.program) != "gw2dat_cli") continue;
            const std::string word = std::string(c.name).substr(0, std::string_view(c.name).find(' '));
            if (("|" + names + "|").find("|" + word + "|") != std::string::npos) continue;
            names += (names.empty() ? "" : "|") + word;
        }
        fail("usage: gw2dat_cli <" + names + "> [--flags] (gw2dat_cli --help, or <command> --help, lists the flags)");
    }
    std::string cmd = argv[1];
    // The command-line reference is the list of commands: one it does not have is refused here,
    // before anything is read (tests/test_cli_reference.cpp keeps the table and the dispatch
    // below the same).
    if (!castlemist::cli::has_dispatch_word("gw2dat_cli", cmd)) fail("unknown command: " + cmd);
    // T09b-F04 / R10: GW2_API_KEY leaves the environment before any command runs, so no child
    // process (Blender from npc-folder, skillfx-export, character-vrchat) inherits it; only
    // `character` keeps the value, every other command wipes it here.
    std::optional<std::string> env_key = castlemist::character::take_env_secret(castlemist::character::kApiKeyEnv);
    if (cmd != "character" && env_key) {
        castlemist::character::secure_wipe(*env_key);
        env_key.reset();
    }
    // R10: the key flags come out of argv first (each at most once, with its value), so the
    // general table below never holds a key.
    castlemist::character::KeyFlags key_flags;
    std::string key_error;
    const std::vector<char*> rest = castlemist::character::take_key_flags(argc, argv, 2, key_flags, key_error);
    if (!key_error.empty()) {
        if (env_key) castlemist::character::secure_wipe(*env_key);
        fail(key_error);
    }
    if (const std::string bad = bare_switch_error(rest); !bad.empty()) {
        if (env_key) castlemist::character::secure_wipe(*env_key);
        key_flags.clear();
        fail(bad);
    }
    Args a = parse_args(rest);
    if (cmd == "similar" && !rest.empty() && std::strncmp(rest[0], "--", 2) != 0) a["base-id"] = rest[0];   // its one bare word
    if (cmd != "character" && (key_flags.key || key_flags.key_stdin || key_flags.key_name)) {
        if (env_key) castlemist::character::secure_wipe(*env_key);
        key_flags.clear();
        fail(cmd + " takes no API key flag (--key, --key-stdin, --key-name are for character)");
    }
    try {
        if (cmd == "info") cmd_info(a);
        else if (cmd == "list") cmd_list(a);
        else if (cmd == "history") cmd_history(rest, a);
        else if (cmd == "whats-new") cmd_whats_new(a);
        else if (cmd == "lookup") cmd_lookup(a);
        else if (cmd == "manifests") cmd_manifests(a);
        else if (cmd == "extract") cmd_extract(a);
        else if (cmd == "check-decoders") cmd_check_decoders(a);
        else if (cmd == "cinematic-tracks") cmd_cinematic_tracks(a);
        else if (cmd == "texture") cmd_texture(a);
        else if (cmd == "texbatch") cmd_texbatch(a);
        else if (cmd == "modelscan") cmd_modelscan(a);
        else if (cmd == "parse") cmd_parse(a);
        else if (cmd == "collision-manifest") cmd_collision_manifest(a);
        else if (cmd == "gen-template") cmd_gen_template(a);
        else if (cmd == "sniff") cmd_sniff(a);
        else if (cmd == "star-field") cmd_star_field(a);
        else if (cmd == "audio-extract") cmd_audio_extract(a);
        else if (cmd == "music-list") cmd_music_list(a);
        else if (cmd == "resolve") cmd_resolve(a);
        else if (cmd == "model") cmd_model(a);
        else if (cmd == "amatscan") cmd_amatscan(a);
        else if (cmd == "model-export") cmd_model_export(a);
        else if (cmd == "skel") cmd_skel(a);
        else if (cmd == "map") cmd_map(a);
        else if (cmd == "maps") cmd_maps(a);
        else if (cmd == "skybox") cmd_skybox(a);
        else if (cmd == "world") cmd_world(a);
        else if (cmd == "world-export") { cmd_world_export(cmd_unity_world_export(a)); unity_world_commit(); }
        else if (cmd == "terrain-splats") cmd_terrain_splats(a);
        else if (cmd == "world-fbx") cmd_world_fbx(a);
        else if (cmd == "scanpf") cmd_scanpf(a);
        else if (cmd == "soundscan") cmd_soundscan(a);
        else if (cmd == "amsp-token") cmd_amsp_token(a);
        else if (cmd == "map-sounds") cmd_map_sounds(a);
        else if (cmd == "scancloth") cmd_scancloth(a);
        else if (cmd == "scananim") cmd_scananim(a);
        else if (cmd == "amat") cmd_amat(a);
        else if (cmd == "amat-census") cmd_amat_census(a);
        else if (cmd == "amat-recipe") cmd_amat_recipe(a);
        else if (cmd == "amat-recipe-audit") cmd_amat_recipe_audit(a);
        else if (cmd == "amat-hashes") cmd_amat_hashes(a);
        else if (cmd == "profile-audit") cmd_profile_audit(a);
        else if (cmd == "effscan") cmd_effscan(a);
        else if (cmd == "fx-sim") cmd_fx_sim(a);
        else if (cmd == "fx-census") (has(a, "what") && a.at("what") == "effects") ? cmd_effect_census(a) : cmd_fx_census(a);
        else if (cmd == "fvf-census") cmd_fvf_census(a);
        else if (cmd == "sniff-census") cmd_sniff_census(a);
        else if (cmd == "morph-census") cmd_morph_census(a);
        else if (cmd == "cloth-census") cmd_cloth_census(a);
        else if (cmd == "humanoid-census") cmd_humanoid_census(a);
        else if (cmd == "clip-census") cmd_clip_census(a);
        else if (cmd == "terrain-census") cmd_terrain_census(a);
        else if (cmd == "map-overrides") cmd_map_overrides(a);
        else if (cmd == "map-layers") cmd_map_layers(a);
        else if (cmd == "animmach") cmd_animmach(a);
        else if (cmd == "animevents") cmd_animevents(a);
        else if (cmd == "matcensus") cmd_matcensus(a);
        else if (cmd == "compress") cmd_compress(a);
        else if (cmd == "decompress") cmd_decompress(a);
        else if (cmd == "encode-texture") cmd_encode_texture(a);
        else if (cmd == "content") cmd_content(a);
        else if (cmd == "cntc-dump") cmd_cntc_dump(a);
        else if (cmd == "cgraph") cmd_cgraph(a);
        else if (cmd == "evtc-pairs") cmd_evtc_pairs(a);
        else if (cmd == "skillfx-export") cmd_skillfx_export(a);
        else if (cmd == "palette") cmd_palette(a);
        else if (cmd == "similar") cmd_similar(a);
        else if (cmd == "users") cmd_users(a);
        else if (cmd == "npc-list") cmd_npc_list(a);
        else if (cmd == "npc-show") cmd_npc_show(a);
        else if (cmd == "npc-export") cmd_npc_export(a);
        else if (cmd == "npc-model") cmd_npc_model(a);
        else if (cmd == "npc-anim-scan") cmd_npc_anim_scan(a);
        else if (cmd == "npc-folder") has(a, "unity-project") ? cmd_npc_folder_unity(a) : cmd_npc_folder(a);
        else if (cmd == "clips") cmd_clips(a);
        else if (cmd == "npc-names") cmd_npc_names(a);
        else if (cmd == "look-options") cmd_look_options(a);
        else if (cmd == "composite-types") cmd_composite_types(a);
        else if (cmd == "composite-colors") cmd_composite_colors(a);
        else if (cmd == "composite-find") cmd_composite_find(a);
        else if (cmd == "text-base") cmd_text_base(a);
        else if (cmd == "text-voices") cmd_text_voices(a);
        else if (cmd == "text-lines") cmd_text_lines(a);
        else if (cmd == "voice-export") cmd_voice_export(a);
        else if (cmd == "audio-bank-census") cmd_audio_bank_census(a);
        else if (cmd == "look-set") cmd_look_set(a);
        else if (cmd == "look-thumbs") cmd_look_thumbs(a);
        else if (cmd == "character-vrchat") has(a, "unity-project") ? cmd_character_vrchat_unity(a) : cmd_character_vrchat(a);
        else if (cmd == "keys") cmd_keys(a);
        else if (cmd == "character") cmd_character(a, std::move(key_flags), std::move(env_key));
        else if (cmd == "character-export") cmd_character_export(a);
        else if (cmd == "armor-sets") cmd_armor_sets(a);
        else if (cmd == "armor-set-export") cmd_armor_set_export(a);
        else if (cmd == "character-assemble") cmd_character_assemble(a);
        else fail("unknown command: " + cmd);
    } catch (const std::exception& ex) {
        fail(ex.what());
    }
    return 0;
}
