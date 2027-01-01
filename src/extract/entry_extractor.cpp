/// @file
/// @brief The dispatcher: sniffs a decompressed entry and routes it to a decoder.
///
/// Detection order matters. Cheap magic checks come first, structural packfile
/// checks next, and the "looks like text" heuristic last -- it accepts almost
/// anything, so every real format must get a chance before it.

#include "internal.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <span>

#include <dxgiformat.h>

#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2_atex.hpp"
#include "castlemist/native/gw2_audio.hpp"

#include "castlemist/core/packfile.h"
#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/cinematic_view.h"
#include "castlemist/core/text.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/map_pictures.h"
#include "castlemist/format/sdk_image.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/format/strs_view.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/format/wic_image.h"
#include "castlemist/media/video_player.h"
#include "castlemist/native/gw2model.hpp"

namespace castlemist::extract {

// Anim blend tree ("anic" container, "mach" chunk = PackAnimMachine* -- GW2's
// animation state-machine graph, see include/castlemist/native/gw2model.hpp's
// ::AnimMachineSet). It carries no mesh or skeleton of its own, only named
// states/transitions and which model(s) it drives (AnimMachineModelRef.
// modelFileId, decoded from its fileref). Preview it by loading whichever
// referenced model actually builds -- skeleton-only is fine, and several of
// these reference an anim-only MODL themselves -- falling back to a text
// summary of the state graph if no referenced model is usable.
bool build_anim_machine_preview(ExtractedEntry& result, const std::vector<uint8_t>& bytes,
                                const std::string& dat_path, const nlohmann::json& tpl) {
    castlemist::model::AnimMachineSet set;
    try {
        set = castlemist::model::Extractor(bytes, tpl).parseAnimMachines();
    } catch (const std::exception&) {
        return false;
    }
    if (set.machineType.empty()) return false;

    std::wstring summary = L"GW2 animation blend tree (" + castlemist::core::from_ascii(set.machineType) + L")\r\n";
    wchar_t line[200];
    swprintf(line, 200, L"%zu machine(s), %zu referenced model(s)\r\n\r\n", set.machines.size(), set.models.size());
    summary += line;
    for (size_t mi = 0; mi < set.machines.size(); ++mi) {
        const auto& mach = set.machines[mi];
        swprintf(line, 200, L"Machine %zu: %zu state(s)\r\n", mi, mach.states.size());
        summary += line;
        for (const auto& st : mach.states) {
            summary += L"  ";
            summary += castlemist::core::from_ascii(st.name.empty() ? "(unnamed)" : st.name);
            if (!st.transitions.empty()) {
                summary += L" -> ";
                for (size_t ti = 0; ti < st.transitions.size(); ++ti) {
                    if (ti) summary += L", ";
                    summary += castlemist::core::from_ascii(st.transitions[ti].targetStateName);
                }
            }
            summary += L"\r\n";
        }
    }

    // With the animation viewer on, the graph's host shows the clips on the model the
    // user picks a state of; loading the first bound model here would be thrown away.
    if (!dat_path.empty() && !animation_entries_light()) {
        Gw2Dat dat;
        bool dat_ok = true;
        try { load_dat_file(dat, dat_path); } catch (const std::exception&) { dat_ok = false; }
        if (dat_ok) {
            for (const auto& mref : set.models) {
                if (!mref.modelFileId) continue;
                std::vector<uint8_t> modelBytes = load_modl_bytes_by_fileid(dat, mref.modelFileId);
                if (modelBytes.empty()) continue;
                auto preview = build_model_preview(modelBytes, dat, tpl, /*want_game=*/true);
                if (preview) {
                    result.kind = PreviewKind::Model;
                    result.model = std::move(preview);
                    result.text_preview = std::move(summary);
                    return true;
                }
            }
        }
    }
    // No referenced model built -- still worth showing the state graph as text.
    result.kind = PreviewKind::Text;
    result.text_preview = std::move(summary);
    return true;
}

// A model's collision file: the parts as a model, or a plain message when the file
// is damaged, cut off or of a version the reader does not know.
void build_collision_entry(ExtractedEntry& result) {
    auto doc = std::make_shared<castlemist::extract::CollisionDoc>();
    std::string error;
    if (castlemist::format::read_model_collision(result.decompressed, doc->data, &error) !=
        castlemist::format::ModelCollisionRead::Ok) {
        result.kind = PreviewKind::Text;
        result.text_preview = L"This collision file could not be shown.\r\n" +
                              std::wstring(error.begin(), error.end());   // the reader's text is ASCII
        return;
    }
    result.kind = PreviewKind::Model;
    result.model = castlemist::extract::build_collision_preview(doc->data, {});
    result.collision = std::move(doc);
}

// All the CPU-bound decompression/format-detection work, independent of how
// `raw_bytes` was read off disk -- this is what makes it safe to run on a
// background thread. `dat_path` is used to resolve model textures.
ExtractedEntry decompress_raw_entry(std::vector<uint8_t> raw_bytes, uint16_t compression_flag,
                                    const std::string& dat_path, bool already_plain, uint32_t base_id,
                                    const std::vector<uint32_t>* file_ids, const std::function<bool()>& stop,
                                    bool framed) {
    namespace cmp = castlemist::cmp;
    ExtractedEntry result;
    if (already_plain) {
        // A loose file off disk is the finished asset already: it carries no MFT
        // CRC32C framing and no Method0 header, so stripping or inflating it here
        // would corrupt it. Only the unwrapping is skipped -- every format sniffer
        // below reads `decompressed` and neither knows nor cares where it came from.
        result.compressed = raw_bytes;
        result.decompressed = std::move(raw_bytes);
    } else {
        result.compressed = std::move(raw_bytes);   // moved: a movie is 100 MB
        const std::vector<uint8_t>& raw = result.compressed;
        if (const size_t bad = framed && !raw.empty() ? cmp::first_bad_block(raw) : cmp::no_bad_block;
            bad != cmp::no_bad_block)
            result.damage = cmp::entry_damaged(bad, (raw.size() + 0xFFFF) / 0x10000).what();
        try {
            result.decompressed = cmp::decode_entry(raw, compression_flag != 0);
        } catch (const cmp::decode_error&) {
            if (!result.damage.empty()) throw std::runtime_error(result.damage);   // the cause, not the symptom
            throw;
        }
    }

    // A model's collision file (hvkC): read here, on the extraction's thread, and drawn
    // by the model viewer. Checked by its own container, before any routing: a map
    // carries a havk chunk too and is not one of these.
    if (castlemist::core::is_packfile(result.decompressed, "hvkC")) {
        build_collision_entry(result);
        return result;
    }

    // ---- DB-first type routing -------------------------------------------
    //
    // When a gw2index DB is open and has a row for this entry, its `type` /
    // `container` / `chunks` were already computed once by index_builder.cpp
    // against the *actual* decompressed bytes (see classify()/parse_chunks()
    // there) and are authoritative -- they don't need to be re-derived by
    // re-sniffing magic numbers and re-walking the chunk table here. Using
    // them lets us route straight to the correct builder (model vs map vs
    // texture vs ...) instead of relying on the same heuristics the sniffers
    // below use, which is what "correct struct from db before fallback"
    // means: DB truth first, magic/chunk sniffing only as the fallback when
    // no index is open or it has nothing for this id.
    //
    // This only decides *routing* (which PreviewKind/builder to use); the
    // actual bytes parsed are always result.decompressed, so the builders
    // themselves stay unchanged and a mis-indexed row can never corrupt what
    // gets shown -- worst case it falls through to the sniffers exactly as
    // before.
    if (base_id != 0 && castlemist::db::is_open()) {
        castlemist::db::EntryInfo ie = castlemist::db::lookup(base_id);
        if (ie.found && ie.error.empty()) {
            if (ie.type == "packfile") {
                // container fourcc distinguishes MODL / mapc / area / cntc / txt* /
                // etc; chunks additionally tell us e.g. whether a MODL actually
                // carries GEOM (some are animation-only and have no mesh).
                auto db_has_chunk = [&](const char* fourcc) {
                    size_t n = std::strlen(fourcc);
                    for (const std::string& c : ie.chunks) {
                        if (c.size() >= n && c.compare(0, n, fourcc) == 0) return true;
                    }
                    return false;
                };

                if (db_has_chunk("prp2")) {
                    // Classified only: world::load_world reads maps (ui preview,
                    // Map Window, world export).
                    result.kind = PreviewKind::Map;
                    return result;
                }
                if (db_has_chunk("GEOM")) {
                    result.kind = PreviewKind::Model;
                    auto tpl = castlemist::tpl::get_or_auto_load();
                    if (tpl && !dat_path.empty()) {
                        result.model = build_model_preview(result.decompressed, dat_path, *tpl, /*want_game=*/true, stop);
                    }
                    return result;
                }
                // Anim-only MODL: no GEOM mesh, but SKEL/ANIM means a skeleton (+
                // clips) is still worth showing (model_preview.cpp's relaxed mesh/
                // skeleton bail-out + geometry.cpp's mesh-less set_model() path).
                // Scoped to the real MODL container so an unrelated packfile that
                // happens to carry a same-named chunk can't misfire into this path.
                if (ie.container == "MODL" && (db_has_chunk("SKEL") || db_has_chunk("ANIM"))) {
                    auto tpl = castlemist::tpl::get_or_auto_load();
                    if (tpl && !dat_path.empty()) {
                        result.model = build_anim_entry_preview(result.decompressed, dat_path, *tpl);
                    }
                    if (result.model) {
                        result.kind = PreviewKind::Model;
                    } else if (tpl) {
                        // Most real ANIM-only MODLs carry no skeleton at all, inline or
                        // by reference (see describe_animation_only_modl's comment) --
                        // nothing to render, but the clip names/durations/bone list are
                        // still worth showing instead of "(no preview)".
                        std::wstring desc = describe_animation_only_modl(result.decompressed, *tpl);
                        if (!desc.empty()) {
                            result.kind = PreviewKind::Text;
                            result.text_preview = std::move(desc);
                        } else {
                            result.kind = PreviewKind::Model; // template loaded, genuinely nothing to show
                        }
                    } else {
                        result.kind = PreviewKind::Model; // no template -> preview.cpp's own message
                    }
                    return result;
                }
                // Anim blend tree: no mesh/skeleton of its own, but names the
                // model(s) it drives -- see build_anim_machine_preview() above.
                if (ie.container == "anic" && db_has_chunk("mach")) {
                    auto tpl = castlemist::tpl::get_or_auto_load();
                    if (tpl && build_anim_machine_preview(result, result.decompressed, dat_path, *tpl))
                        return result;
                }
                // A sky's star field (gw2-sky.md §8.2): the star map preview. A
                // malformed one still lands here and shows its error.
                if (ie.container == "STAR") {
                    build_star_field_preview(result, dat_path);
                    return result;
                }
                if (db_has_chunk("CSCN") && castlemist::core::is_packfile(result.decompressed, "CINP")) {
                    // Fall through to the sniffers below: the CINP path also reads
                    // referenced Bink fileIds and subtitles, logic that only lives
                    // there today. DB routing here would just duplicate it.
                } else if (ie.container == "cntc") {
                    std::wstring summary = parse_cntc_summary(result.decompressed);
                    if (!summary.empty()) {
                        const auto file_refs = cntc_shared_file_refs(result.decompressed, dat_path);
                        result.content_asset_ids = cntc_referenced_asset_ids(result.decompressed, 100000, *file_refs);
                        result.content_objects = parse_cntc_objects(result.decompressed, 100000, *file_refs);
                        summary += L"\r\nReferences ";
                        summary += std::to_wstring(result.content_asset_ids.size());
                        summary += L" external asset fileIds across ";
                        summary += std::to_wstring(result.content_objects.size());
                        summary += L" content objects (item/skin/outfit/...).\r\n"
                                   L"Pick an object (master) -> its assets (child) -> preview (detail).\r\n\r\n"
                                   L"Content names/descriptions are stored as textIds, resolved through the\r\n"
                                   L"text-pack family: txtm (manifest: textId -> strs file+slot), txtv (voices:\r\n"
                                   L"textId -> voice audio), txtV (variants: textId -> one voice per race and sex).";
                        result.kind = result.content_objects.empty() ? PreviewKind::Text : PreviewKind::Content;
                        result.text_preview = std::move(summary);
                        return result;
                    }
                    // container said cntc but parsing it yielded nothing usable --
                    // fall through to the generic sniffers rather than guessing.
                }
                // Other packfile containers (eula/ABIX/CSCN/txtm/txtv/txtV/plain
                // text-bearing PF blobs, or a container we don't special-case) are
                // still routed by the sniffers below, which already know exactly
                // how to decode each of those -- DB only tells us "it's a
                // packfile", the sniffers still supply the format-specific logic.
            } else if (ie.type == "texture" || ie.type == "dds" || ie.type == "png" || ie.type == "jpeg" ||
                       ie.type == "riff" || ie.type == "webp") {  // "riff": a WebP in an older index
                // Image family: still runs through fill_preview_from_atex / dds /
                // the reference image codecs below, since those are what actually
                // decode pixels -- the DB only confirms *that* this is an image,
                // sparing us the container/text/audio branches entirely for what
                // would otherwise be several failed sniff attempts first.
            } else if (ie.type == "strs") {
                result.kind = PreviewKind::Strs;
                result.text_preview = castlemist::strs::decode(result.decompressed.data(), result.decompressed.size());
                return result;
            } else if (ie.type == "asnd") {
                // Falls through to the audio sniffer below, which distinguishes
                // AMSP sound-pool banks (external samples) from embedded clips --
                // logic worth keeping in one place rather than duplicating here.
            }
            // ie.type == "binary" / "exe" / "dll" / "bink" / "mp3" / "ogg" / "text" /
            // the fonts / "empty" / anything else: no faster route than the
            // fallback below, so just let it run.
        }
    }
    // ---- End DB-first routing; sniffers below are the fallback -----------

    // Bink cinematic ("KB2i"/"KB2j" in this dat). Checked first: the magic is
    // unambiguous, and these entries are ~100 MB, so there is no point running
    // them past the image/audio/packfile sniffers. Nothing is copied here -- the
    // player decodes straight out of result.decompressed.
    {
        castlemist::vid::Info vi;
        if (castlemist::vid::probe(result.decompressed.data(), result.decompressed.size(), vi)) {
            result.kind = PreviewKind::Video;
            result.video.ok = true;
            result.video.fourcc = vi.fourcc;
            result.video.codec = vi.codec;
            result.video.width = vi.width;
            result.video.height = vi.height;
            result.video.frames = vi.frames;
            result.video.fps_num = vi.fps_num;
            result.video.fps_den = vi.fps_den;
            result.video.tracks = vi.tracks;
            result.video.has_alpha = vi.has_alpha;
            result.video.seconds = vi.seconds;
            return result;
        }
    }

    // CINP cinematic script: the thing that actually ties a movie to its dialogue.
    // Preview it as a video player -- the referenced Bink(s) plus the subtitles
    // read straight off this timeline (no CINP scan needed, we ARE the CINP).
    if (castlemist::core::is_packfile(result.decompressed, "CINP") && castlemist::core::has_chunk(result.decompressed, "CSCN")) {
        const auto scene = read_cinematic(result.decompressed);
        const auto refs = cinematic_sequence_files(scene);
        cinematic_movie_cues(scene, result.subtitles);
        if (!refs.empty() && !dat_path.empty()) {
            Gw2Dat dat;
            std::map<uint32_t, bool> movies;
            try {
                load_dat_file(dat, dat_path);
                for (const auto& [fid, seq] : refs) {
                    auto [it, first] = movies.try_emplace(fid);
                    if (first) it->second = peek_is_bink_fileid(dat, fid);
                    if (it->second) {
                        result.cinp_video_ids.push_back(fid);
                        result.cinp_video_seq.push_back(seq);
                    } else if (first) {
                        result.cinp_other_ids.push_back(fid);
                    }
                }
            } catch (const std::exception&) {
                for (const auto& [fid, seq] : refs)
                    if (movies.try_emplace(fid, false).second) result.cinp_other_ids.push_back(fid);
            }
        }
        result.cinp_version = scene.version;
        result.cinp_sequences = static_cast<uint32_t>(scene.sequence.size());
        result.cinp_text_resources = static_cast<uint32_t>(scene.text.size());
        result.cinp_track_summary = cinematic_track_summary(scene);
        // A CINP is ALWAYS previewed as a cinematic now. Most of them are in-engine
        // scenes with no movie and no inline text (their dialogue lives in the
        // localized string packs), and those used to fall through to
        // "(no preview available)" -- describing the timeline is more useful.
        result.kind = PreviewKind::Cinematic;
        return result;
    }

    if (is_atex_family(result.decompressed)) {
        result.is_image = fill_preview_from_atex(result);
        // A page of the world map: its alpha is the depth of the water.
        const auto maps = castlemist::format::loaded_map_pictures();
        result.map_pictures_known = !maps->empty();
        if (result.is_image && file_ids)
            for (const uint32_t f : *file_ids)
                if (const auto* picture = maps->of_page(f); picture && picture->water()) {
                    paint_preview_water(result);
                    break;
                }
    } else if (starts_with_magic(result.decompressed, "DDS ")) {
        result.is_image = fill_preview_from_dds(result);
    } else if (castlemist::img::is_image(result.decompressed.data(), result.decompressed.size())) {
        // PNG / JPEG / WebP(RIFF) / AVIF / BMP / GIF via the reference libraries first
        // (libjpeg-turbo, libwebp), then WIC, then stb_image -- see sdk_image.h.
        auto img = castlemist::img::decode(result.decompressed.data(), result.decompressed.size());
        if (img) {
            result.preview_dxgi_format = DXGI_FORMAT_R8G8B8A8_UNORM;
            result.preview_width = img->width;
            result.preview_height = img->height;
            result.preview_pitch = img->width * 4;
            result.preview_pixels = std::move(img->rgba);
            // Label carries the decoder so the info panel shows which library ran.
            result.preview_format_label = img->format + "  [" + img->decoder + "]";
            result.is_image = true;
        }
    }

    if (result.is_image) {
        result.kind = PreviewKind::Image;
        return result;
    }

    // strs string table -> text listing.
    if (castlemist::strs::is_strs(result.decompressed.data(), result.decompressed.size())) {
        result.kind = PreviewKind::Strs;
        result.text_preview = castlemist::strs::decode(result.decompressed.data(), result.decompressed.size());
        return result;
    }

    // ASND audio packfile (or raw audio) with an embedded MP3/Ogg -> playable audio.
    // AMSP sound-pool metadata has no embedded samples, so extract() returns empty
    // and we fall through to the generic handling.
    if (castlemist::audio::isAudio(result.decompressed.data(), result.decompressed.size())) {
        bool isAmsp = result.decompressed.size() >= 12 &&
                      std::memcmp(result.decompressed.data() + 8, "AMSP", 4) == 0;
        if (isAmsp) {
            // The shell's script viewer lists the script itself and loads a sound when it
            // is played (castlemist/extract/audio_view.h): nothing more to read here.
            if (sound_scripts_light() && castlemist::tpl::get_or_auto_load()) {
                result.kind = PreviewKind::Text;
                result.text_preview = L"AMSP sound script. The browser's script viewer lists its sounds, triggers, "
                                      L"handlers, script references and properties.";
                return result;
            }
            // AMSP sound bank: the audio lives in external ASND entries it references.
            std::string why;
            if (build_amsp_audio(result.decompressed, dat_path, result, &why)) {
                result.kind = PreviewKind::Audio;
                return result;
            }
            if (!why.empty()) {  // an older AMSP version and no template to read it with
                result.kind = PreviewKind::Text;
                result.text_preview.assign(why.begin(), why.end());  // ASCII
                return result;
            }
        } else {
            const std::vector<uint8_t>& d = result.decompressed;
            const bool isAbnk = d.size() >= 12 && std::memcmp(d.data() + 8, "ABNK", 4) == 0;
            // ABNK bank: every voice slot by struct, encrypted ones listed (not mis-split).
            if (isAbnk && build_bank_audio(d, dat_path, result)) {
                result.kind = PreviewKind::Audio;
                return result;
            }
            // ASND / raw asnd (or a bank the struct walk cannot read): the audio is embedded.
            auto clips = castlemist::audio::extract(d.data(), d.size());
            if (!clips.empty()) {
                result.kind = PreviewKind::Audio;
                for (auto& c : clips) {
                    AudioClipCPU cc;
                    cc.codec = castlemist::audio::codecName(c.codec);
                    cc.voice_id = c.voiceId;
                    cc.data = std::move(c.data);
                    cc.status = castlemist::audio::exportOnlyStatus(c.codec);   // "" for MP3 / Ogg Vorbis
                    result.audio_clips.push_back(std::move(cc));
                }
                return result;
            }
            // An ASND whose struct reads but whose audioData is not a whole audio file: say why
            // (castlemist::audio::classifyAudio), in the bank rows' words.
            castlemist::audio::AsndInfo ai;
            std::string why;
            if (!isAbnk && castlemist::audio::parseAsnd(d.data(), d.size(), ai, &why) && !ai.whole()) {
                AudioClipCPU cc;
                cc.status = castlemist::audio::audioCheckStatus(ai.check);
                result.audio_clips.push_back(std::move(cc));
                result.kind = PreviewKind::Audio;
                return result;
            }
            // An ASND or ABNK the struct read refuses (cut short, say) and in which the fallback
            // found no whole file (review R46c M5a): one row saying why, rather than nothing.
            const bool isAsnd = d.size() >= 12 && d[0] == 'P' && d[1] == 'F' && std::memcmp(d.data() + 8, "ASND", 4) == 0;
            if (isAbnk) why = castlemist::audio::walkBank(d.data(), d.size()).error;
            if ((isAsnd || isAbnk) && !why.empty()) {
                AudioClipCPU cc;
                cc.status = "unreadable: " + why;
                result.audio_clips.push_back(std::move(cc));
                result.kind = PreviewKind::Audio;
                return result;
            }
        }
    }

    // STAR packfile (a sky's starFile) -> the star map preview.
    if (castlemist::core::is_packfile(result.decompressed, "STAR")) {
        build_star_field_preview(result, dat_path);
        return result;
    }

    // mpsd map shadow -> its tiles as one depth picture.
    if (castlemist::core::is_packfile(result.decompressed, "mpsd")) {
        build_map_shadow_preview(result, dat_path, base_id, file_ids);
        return result;
    }

    // PIMG paged-image atlas -> composite its referenced tiles into a preview image.
    if (result.decompressed.size() >= 12 && result.decompressed[0] == 'P' && result.decompressed[1] == 'F' &&
        std::memcmp(result.decompressed.data() + 8, "PIMG", 4) == 0) {
        PimgAtlas atlas;
        if (parse_pimg(result.decompressed, atlas) && !dat_path.empty()) {
            Gw2Dat dat;
            try { load_dat_file(dat, dat_path); } catch (const std::exception&) {}
            const auto maps = castlemist::format::loaded_map_pictures();
            result.map_pictures_known = !maps->empty();
            bool water = false;
            for (const uint32_t f : file_ids ? *file_ids : base_id ? get_by_file_id(dat, base_id) : std::vector<uint32_t>())
                if (const auto* picture = maps->find(f)) water |= picture->water();
            composite_pimg(atlas, dat, result, pimg_full_atlas(), water);
            result.kind = PreviewKind::Image;
            result.is_image = true;
            return result;
        }
    }

    // cntc content datastore -> a readable summary (counts + content codenames).
    if (result.decompressed.size() >= 12 && result.decompressed[0] == 'P' && result.decompressed[1] == 'F' &&
        std::memcmp(result.decompressed.data() + 8, "cntc", 4) == 0) {
        std::wstring summary = parse_cntc_summary(result.decompressed);
        if (!summary.empty()) {
            // Every external asset fileId the content references -> an interactive list.
            const auto file_refs = cntc_shared_file_refs(result.decompressed, dat_path);
            result.content_asset_ids = cntc_referenced_asset_ids(result.decompressed, 100000, *file_refs);
            result.content_objects = parse_cntc_objects(result.decompressed, 100000, *file_refs);
            summary += L"\r\nReferences ";
            summary += std::to_wstring(result.content_asset_ids.size());
            summary += L" external asset fileIds across ";
            summary += std::to_wstring(result.content_objects.size());
            summary += L" content objects (item/skin/outfit/...).\r\n"
                       L"Pick an object (master) -> its assets (child) -> preview (detail).\r\n\r\n"
                       L"Content names/descriptions are stored as textIds, resolved through the\r\n"
                       L"text-pack family: txtm (manifest: textId -> strs file+slot), txtv (voices:\r\n"
                       L"textId -> voice audio), txtV (variants: textId -> one voice per race and sex).";
            result.kind = result.content_objects.empty() ? PreviewKind::Text : PreviewKind::Content;
            result.text_preview = std::move(summary);
            return result;
        }
    }

    // Small non-renderable PF packfiles we decode into a readable text summary:
    // eula (agreement URLs), ABIX (audio bank index), the txt* localization packs
    // (that cntc content textIds resolve through), and CSCN cinematic scenes.
    {
        const auto& dec = result.decompressed;
        std::wstring summary;
        if      (castlemist::core::is_packfile(dec, "eula")) summary = parse_eula_summary(dec);
        else if (castlemist::core::is_packfile(dec, "ABIX")) summary = parse_abix_summary(dec);
        else if (castlemist::core::is_packfile(dec, "CSCN")) summary = parse_cscn_summary(dec);
        else if (castlemist::core::is_packfile(dec, "cmpc")) summary = parse_composite_summary(dec);
        else if (castlemist::core::is_packfile(dec, "txtm") || castlemist::core::is_packfile(dec, "txtv") || castlemist::core::is_packfile(dec, "txtV"))
            summary = parse_textpack_summary(dec, dat_path);
        if (!summary.empty()) {
            result.kind = PreviewKind::Text;
            result.text_preview = std::move(summary);
            return result;
        }
    }

    // PF packfile with a prop-placement chunk -> map scene (mapc/area). Checked
    // before GEOM since a map has prp2 but no GEOM of its own.
    if (castlemist::core::has_chunk(result.decompressed, "prp2")) {
        result.kind = PreviewKind::Map;   // classified only, as above
        return result;
    }

    // PF packfile with geometry -> model (parsed only if a template is loaded).
    if (castlemist::core::has_chunk(result.decompressed, "GEOM")) {
        result.kind = PreviewKind::Model;
        auto tpl = castlemist::tpl::get_or_auto_load();
        if (tpl && !dat_path.empty()) {
            // want_game=true: also extract the real game (bgfx DXBC) shaders per
            // material for the "Shader" render mode (single-model path only).
            result.model = build_model_preview(result.decompressed, dat_path, *tpl, /*want_game=*/true, stop);
        }
        return result;
    }

    // Anim-only MODL (no index loaded, so re-sniffed here instead of via
    // ie.container/db_has_chunk above): no GEOM mesh, but SKEL/ANIM means a
    // skeleton (+ clips) is still worth showing.
    if (castlemist::core::is_packfile(result.decompressed, "MODL") &&
        (castlemist::core::has_chunk(result.decompressed, "SKEL") ||
         castlemist::core::has_chunk(result.decompressed, "ANIM"))) {
        auto tpl = castlemist::tpl::get_or_auto_load();
        if (tpl && !dat_path.empty()) {
            result.model = build_anim_entry_preview(result.decompressed, dat_path, *tpl);
        }
        if (result.model) {
            result.kind = PreviewKind::Model;
        } else if (tpl) {
            // See the DB-first path above: most real ANIM-only MODLs carry no
            // skeleton at all, so describe the clip(s) instead of showing nothing.
            std::wstring desc = describe_animation_only_modl(result.decompressed, *tpl);
            if (!desc.empty()) {
                result.kind = PreviewKind::Text;
                result.text_preview = std::move(desc);
            } else {
                result.kind = PreviewKind::Model;
            }
        } else {
            result.kind = PreviewKind::Model;
        }
        return result;
    }

    // Anim blend tree (no index loaded): same "anic" + "mach" chunk check as
    // the DB-first path above, re-sniffed here instead of via ie.container.
    if (castlemist::core::is_packfile(result.decompressed, "anic") &&
        castlemist::core::has_chunk(result.decompressed, "mach")) {
        auto tpl = castlemist::tpl::get_or_auto_load();
        if (tpl && build_anim_machine_preview(result, result.decompressed, dat_path, *tpl)) return result;
    }

    // Fallback: printable text (html/css/js/xml/...).
    if (castlemist::core::looks_like_text(result.decompressed)) {
        result.kind = PreviewKind::Text;
        result.text_preview = castlemist::core::bytes_to_wide(result.decompressed);
        return result;
    }

    return result;
}


} // namespace castlemist::extract

// ---- public API (declared in castlemist/extract/entry_extractor.h) ----

using namespace castlemist::extract;

ExtractedEntry extract_entry(Gw2Dat& data_gw2, uint32_t mft_index) {
    std::vector<uint8_t> raw = extract_compressed_data(data_gw2, mft_index);
    // base_id = mft_index + 1 is the established convention this app uses
    // everywhere else to key the gw2index DB (see info_panel.cpp's lookup for
    // the "Index (gw2index DB)" panel section).
    // The archive is open here: its fileIds go along, so no preview opens it again for them.
    const std::vector<uint32_t> file_ids = get_by_file_id(data_gw2, mft_index + 1);
    return decompress_raw_entry(std::move(raw), data_gw2.mft_data_list[mft_index].compression_flag,
                                data_gw2.file_info.file_path, /*already_plain=*/false, mft_index + 1, &file_ids, {},
                                data_gw2.mft_data_list[mft_index].framed);
}

ExtractedEntry extract_entry(const std::string& file_path, const MftData& entry) {
    std::vector<uint8_t> raw = read_entry_bytes(file_path, entry);
    // No mft_index is available on this overload's signature -- the caller
    // (preview.cpp's background-extract thread) knows it but doesn't thread it
    // through MftData itself, so this path can't offer the DB-first lookup and
    // always uses the sniffer fallback. See the Gw2Dat& overload above, and
    // extract_entry_indexed() below, for the DB-aware path.
    return decompress_raw_entry(std::move(raw), entry.compression_flag, file_path, /*already_plain=*/false, 0, nullptr, {},
                                entry.framed);
}

ExtractedEntry extract_entry_indexed(const std::string& file_path, const MftData& entry, uint32_t mft_index) {
    std::vector<uint8_t> raw = read_entry_bytes(file_path, entry);
    return decompress_raw_entry(std::move(raw), entry.compression_flag, file_path, /*already_plain=*/false,
                                mft_index + 1, nullptr, {}, entry.framed);
}

std::optional<ExtractedEntry> extract_entry_indexed(const std::string& file_path, const MftData& entry,
                                                    uint32_t mft_index, const std::function<bool()>& cancelled,
                                                    const std::vector<uint32_t>* file_ids) {
    std::vector<uint8_t> raw = read_entry_bytes(file_path, entry);
    if (cancelled && cancelled()) return std::nullopt;
    return decompress_raw_entry(std::move(raw), entry.compression_flag, file_path, /*already_plain=*/false,
                                mft_index + 1, file_ids, cancelled, entry.framed);
}

ExtractedEntry extract_loose_file(std::vector<uint8_t> bytes, const std::string& source_path) {
    // Two kinds of file land here and they cannot be told apart by extension:
    // a finished asset (a .dds/.bik, or this app's own "Export Decompressed"),
    // and a raw MFT dump from "Export Compressed" that still has CRC32C framing
    // and possibly a Method0 payload. Try the plain reading first because it
    // cannot throw or mangle anything, and only fall back to unwrapping when it
    // yields nothing recognisable.
    ExtractedEntry plain;
    bool plain_ok = false;
    try {
        plain = decompress_raw_entry(bytes, 0, source_path, /*already_plain=*/true);
        plain_ok = true;
    } catch (const std::exception&) {
    }
    if (plain_ok && plain.kind != PreviewKind::None) return plain;

    // Compressed first: an entry that was stored uncompressed still needs its
    // CRC32C stripped, which flag 0 handles on the second pass.
    for (uint16_t flag : {uint16_t{1}, uint16_t{0}}) {
        try {
            ExtractedEntry unwrapped = decompress_raw_entry(bytes, flag, source_path, /*already_plain=*/false);
            if (unwrapped.kind != PreviewKind::None) return unwrapped;
        } catch (const std::exception&) {
        }
    }

    // Nothing recognised it. Return the plain reading anyway so the hex view still
    // shows the real file rather than a failed unwrap of it.
    if (plain_ok) return plain;
    return decompress_raw_entry(std::move(bytes), 0, source_path, /*already_plain=*/true);
}

bool decode_texture_rgba(Gw2Dat& dat, uint32_t file_id, ModelTextureCPU& out) {
    if (file_id == 0) return false;
    return decode_texture_exact(dat, file_id, out);
}

bool decode_texture_full(Gw2Dat& dat, uint32_t file_id, ModelTextureCPU& out, int* exact_width) {
    if (file_id == 0) return false;
    return decode_texture_full_res(dat, file_id, out, exact_width);
}
