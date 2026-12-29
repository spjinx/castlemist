/// @file
/// @brief CINP/CSCN cinematics: tracks, subtitles, referenced movies and scene summary.

#include "cinematic_text.h"
#include "internal.h"
#include "castlemist/core/bytes.h"
#include "castlemist/extract/cinematic_view.h"
#include "castlemist/extract/movie_subtitles.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <set>

#include "castlemist/native/cmp_decompress_method0.hpp"

#include "castlemist/core/packfile.h"
#include "castlemist/media/video_player.h"

namespace castlemist::extract {

// TrackGroupData.type is a byte, not a named template enum. All observed v33/v35
// type 14 groups are volume* with a type 50 track. In v36 those moved to 15.
// See docs/research/gw2-cinematic-tracks.md for evidence and coverage.
// v9 to v29: every group name in the archive agrees with the same bytes 0 to 12
// (type 13, "uimarker", has no label). v6 to v8 are left unlabelled: the one v8 file
// names a type 10 group "model", which later versions store as 9.
CinematicGroupKind cscn_group_kind(int version, uint8_t type) {
    using enum CinematicGroupKind;
    if (version < 9 || version > 36) return Unknown;
    if (version < 30 && type > 12) return Unknown;
    switch (type) {
    case 0:  return AmbientLight;
    case 1:  return Audio;
    case 2:  return Camera;
    case 3:  return CameraCuts;
    case 5:  return ColourFilter;
    case 6:  return DirectionalLight;
    case 7:  return Framing;
    case 8:  return Image;
    case 9:  return Model;
    case 10: return ScreenEffect;
    case 11: return Script;
    case 12: return Text;
    case 14: return version == 36 ? Video : Volume;
    case 15: return version == 36 ? Volume : Unknown;
    default: return Unknown;
    }
}

const char* cscn_group_label(CinematicGroupKind kind) {
    using enum CinematicGroupKind;
    switch (kind) {
    case AmbientLight:     return "ambient light";
    case Audio:            return "audio";
    case Camera:           return "camera";
    case CameraCuts:       return "camera cuts";
    case ColourFilter:     return "colour filter";
    case DirectionalLight: return "directional light";
    case Framing:          return "framing";
    case Image:            return "image";
    case Model:            return "model";
    case ScreenEffect:     return "screen effect";
    case Script:           return "script";
    case Text:             return "text";
    case Video:            return "video";
    case Volume:           return "volume";
    default:               return "unknown";
    }
}

std::optional<CinematicGroupView::LightCurves> CinematicGroupView::lightCurves() const {
    using enum CinematicGroupKind;
    if (kind != AmbientLight && kind != DirectionalLight) return {};
    LightCurves curves{};
    for (const auto& t : track) {
        if (t.type < 7 || t.type > 9) continue;
        auto& curve = curves[t.type - 7];
        if (!curve.empty() || t.curveKey.empty()) return {};
        curve = t.curveKey;
    }
    if (curves[0].empty()) return {};
    for (const auto curve : curves) {
        if (curve.size() != curves[0].size()) return {};
        for (size_t i = 0; i < curve.size(); ++i) {
            const auto& k = curve[i];
            if (k.time != curves[0][i].time || !(k.value >= 0 && k.value <= 255)) return {};
        }
    }
    return curves;
}

// Strong: linked tokens, the client's own code (docs/research/gw2-cinematic-tracks.md,
// 2026-12-23), or synchronized light channels in this group.
// Tentative: group names, ranges and co-occurrence only.
CinematicChannel cinematic_channel(int version, uint8_t group, uint8_t t,
                                   bool synchronized_light) {
    using enum CinematicGroupKind;
    const auto kind = cscn_group_kind(version, group);
    // v9 numbers the types from 12 up one lower than v15 and later: the model and image
    // groups hold the same tracks in the same order. No file of v10 to v14 is known, so
    // those get no label.
    if (version > 9 && version < 15) return {};
    if (version == 9 && t >= 12) ++t;
    if (kind == CameraCuts && t == 6) return {"camera cut", "strong"};
    // 39 loads the text in every v15, v18, v29 and v31 file that has a line.
    if (kind == Text && ((version <= 31 && version != 30 && t == 39) || (version >= 33 && t == 40)))
        return {"load text", "strong"};
    if (kind == AmbientLight || kind == DirectionalLight) {
        static constexpr const char* kLight[] = {"light blue", "light green", "light red"};
        if (t >= 7 && t <= 9) return {kLight[t - 7], synchronized_light ? "strong" : "tentative"};
        if (t == 15 && kind == DirectionalLight) return {"strength", "strong"};
        if (t == 15 || (kind == AmbientLight && t == 16)) return {"intensity", "tentative"};
        if (kind == DirectionalLight && (t == 27 || t == 29)) return {"angle", "tentative"};
    }
    if (kind == Camera || kind == Model) {
        static constexpr const char* kPlace[] = {"position x", "position y", "position z", "pitch", "roll", "yaw"};
        if (t >= 24 && t <= 29) return {kPlace[t - 24], "strong"};
    }
    if (kind == Camera) {
        if (t == 13) return {"field of view", "strong"};
        if ((version <= 31 && t == 48) || (version >= 33 && t == 49))
            return {"follow a target", "strong"};
    }
    if (kind == Audio && t == 4) return {"audio event", "tentative"};
    if (kind == Script && t == 34) return {"script event", "tentative"};
    if (kind == Volume && t == 50 && version >= 33) return {"gain", "tentative"};
    if (kind == Model && t == 30) return {"size", "strong"};
    if (kind == Model && t == 2) return {"clip speed", "strong"};
    if (kind == Model && t == 3) return {"play a clip", "strong"};
    if (kind == Model && t == 4) return {"model event", "tentative"};
    if (kind == Image || kind == Text || kind == Model || kind == Video) {
        if (t == 0) return {"visibility", "tentative"};
        if (kind != Video && t == 22) return {"opacity", "tentative"};
    }
    if ((kind == Image || kind == Text) && (t == 24 || t == 25)) return {"position", "tentative"};
    if ((kind == ColourFilter || kind == Framing) && t == 22) return {"blend", "tentative"};
    if ((kind == ColourFilter || kind == Framing || kind == Text || kind == Model)
        && t >= 7 && t <= 9) return {"tint", "tentative"};
    return {};
}

namespace {
template<class Key>
auto after_time(std::span<const Key> keys, double time) {
    return std::upper_bound(keys.begin(), keys.end(), time,
                            [](double t, const Key& key) { return t < key.time; });
}
} // namespace

double cinematic_curve_at(std::span<const CinematicCurveKey> keys, double time) {
    if (keys.empty()) return 0;
    const auto next = after_time(keys, time);
    if (next == keys.begin()) return keys.front().value;
    if (next == keys.end()) return keys.back().value;
    const auto& a = *std::prev(next);
    const auto& b = *next;
    const double dt = double(b.time) - a.time; // strictly positive even across ties
    const double u = (time - a.time) / dt;
    const double c3 = 2.0 * a.value - 2.0 * b.value + a.outTangent + a.inTangent;
    const double c2 = 3.0 * b.value - 3.0 * a.value - 2.0 * a.outTangent - a.inTangent;
    return ((c3 * u + c2) * u + a.outTangent) * u + a.value;
}

float cinematic_flag_at(std::span<const CinematicFlagKey> keys, double time) {
    if (keys.empty()) return 0;
    const auto next = after_time(keys, time);
    return (next == keys.begin() ? keys.front() : *std::prev(next)).value;
}

std::optional<CinematicTracks> parse_cscn_tracks(const std::vector<uint8_t>& blob) {
    auto view = read_cinematic(blob);
    if (!view.ok) return std::nullopt;
    auto project = [](CinematicGroupView& g) {
        CinematicGroup group{g.name, g.type, g.kind, {}};
        for (auto& t : g.track)
            group.track.push_back({t.name, t.type, std::move(t.curveKey), std::move(t.flagKey)});
        return group;
    };
    CinematicTracks result{view.version, {}, {}};
    for (auto& s : view.sequence) {
        auto& seq = result.sequence.emplace_back();
        seq.name = s.name;
        for (auto& g : s.trackGroup) seq.trackGroup.push_back(project(g));
    }
    if (view.trackGroup) result.trackGroup = project(*view.trackGroup);
    return result;
}

std::wstring cscn_track_summary(const std::vector<uint8_t>& blob) {
    return cinematic_track_summary(read_cinematic(blob));
}

std::wstring cinematic_track_summary(const CinematicView& scene) {
    if (!scene.ok) return {};
    std::map<uint8_t, size_t> counts;
    size_t curves = 0, flags = 0;
    auto count_group = [&](const CinematicGroupView& group) {
        counts[group.type] += group.track.size();
        for (const auto& track : group.track) {
            curves += track.curveKey.size();
            flags += track.flagKey.size();
        }
    };
    for (const auto& seq : scene.sequence)
        for (const auto& group : seq.trackGroup) count_group(group);
    if (scene.trackGroup) count_group(*scene.trackGroup);
    if (counts.empty()) return {};
    // The text surface scrolls instead of wrapping, so wrap the per-kind
    // counts into indented lines of at most 64 columns, keeping each whole.
    constexpr size_t kWidth = 64;
    size_t total = 0;
    std::wstring list, line = L"  ";
    for (auto [type, count] : counts) {
        total += count;
        const auto kind = cscn_group_kind(scene.version, type);
        const std::string label = cscn_group_label(kind);
        std::wstring item(label.begin(), label.end());
        if (kind == CinematicGroupKind::Unknown) item += L" (" + std::to_wstring(type) + L")";
        item += L" " + std::to_wstring(count);
        if (line.size() > 2 && line.size() + 2 + item.size() + 1 > kWidth) { // room for ","
            list += line + L",\r\n";
            line = L"  ";
        } else if (line.size() > 2) {
            line += L", ";
        }
        line += item;
    }
    list += line + L"\r\n";
    return L"Tracks       " + std::to_wstring(total) + L"\r\n" + list +
           L"Keys         " + std::to_wstring(curves) + L" curve, " +
           std::to_wstring(flags) + L" flag\r\n";
}

bool parse_cscn_subtitles(const std::vector<uint8_t>& d, std::vector<SubtitleLine>& out) {
    return cinematic_movie_cues(read_cinematic(d), out);
}

// The lines of every sequence whose words are in the scene, shown when the movie player
// shows them (movie_subtitles.h movie_cues()). The shell's load-time list answers another
// question: when a line is loaded.
bool cinematic_movie_cues(const CinematicView& scene, std::vector<SubtitleLine>& out) {
    out.clear();
    if (!scene.ok) return false;
    CinematicTextBudget budget;
    for (size_t si = 0; si < scene.sequence.size(); ++si) {
        for (const MovieCue& cue : movie_cues(scene, static_cast<int>(si))) {
            const auto& entries = scene.text[static_cast<size_t>(cue.text)].entries;
            const auto e = std::find_if(entries.begin(), entries.end(), [](const auto& x) { return !x.text.empty(); });
            if (e != entries.end()) out.push_back({cue.from, cue.to, static_cast<int>(si), budget.copy(e->text)});
        }
    }
    return !out.empty();
}

// Resource rows collapse all uses of a file. A movie needs one binding per
// sequence, even when another sequence or the scene resource list names it too.
std::vector<std::pair<uint32_t, int>> cinematic_sequence_files(const CinematicView& scene) {
    std::vector<std::pair<uint32_t, int>> out;
    if (!scene.ok) return out;
    for (size_t si = 0; si < scene.sequence.size(); ++si) {
        std::set<uint32_t> seen;
        for (const auto& group : scene.sequence[si].trackGroup)
            for (const auto& p : group.prop)
                if (p.fileId && seen.insert(p.fileId).second)
                    out.emplace_back(p.fileId, static_cast<int>(si));
    }
    return out;
}

void collect_cscn_filerefs(const std::vector<uint8_t>& d,
                           std::vector<std::pair<uint32_t, int>>& out) {
    out = cinematic_sequence_files(read_cinematic(d));
}

void cscn_counts(const std::vector<uint8_t>& d, int& version, uint32_t& sequences, uint32_t& textRes) {
    const auto scene = read_cinematic(d);
    version = scene.version;
    sequences = static_cast<uint32_t>(scene.sequence.size());
    textRes = static_cast<uint32_t>(scene.text.size());
}

// Cheap "what is this entry?" probe: read only the head of the entry off disk and
// decompress 64 bytes. Enough for a magic test, and it does NOT pull a ~70 MB
// movie into memory just to find out it is a movie.
bool peek_is_bink_fileid(Gw2Dat& dat, uint32_t file_id) {
    uint32_t base = get_by_base_id(dat, file_id);
    if (!base || base - 1 >= dat.mft_data_list.size()) return false;
    const MftData& e = dat.mft_data_list[base - 1];
    std::vector<uint8_t> head;
    try {
        std::ifstream f(dat.file_info.file_path, std::ios::binary);
        if (!f) return false;
        size_t want = std::min<size_t>(e.size, 0x10000 + 64);
        std::vector<uint8_t> raw(want);
        f.seekg(static_cast<std::streamoff>(e.offset));
        if (!f.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(want))) return false;
        head = castlemist::cmp::decode_entry(raw, e.compression_flag != 0, 64);
    } catch (const std::exception&) {
        return false;
    }
    return castlemist::vid::is_video(head.data(), head.size());
}

std::wstring parse_cscn_summary(const std::vector<uint8_t>& d) {
    if (!castlemist::core::is_packfile(d, "CSCN")) return {};
    const auto scene = read_cinematic(d);
    std::wstring s = L"GW2 cinematic scene (CSCN / SceneDataV" + std::to_wstring(scene.version) + L")\r\n";
    s += cinematic_track_summary(scene);
    s += L"A cutscene/scene packfile: entities, camera/animation tracks, physics and\r\n"
         L"referenced model/skeleton sub-files. Chunk layout:\r\n\r\n";
    s += castlemist::core::chunk_listing(d);
    return s;
}


} // namespace castlemist::extract

// ---- public API (declared in castlemist/extract/entry_extractor.h) ----

using namespace castlemist::extract;

uint32_t find_video_subtitles(const std::string& dat_path, const std::vector<uint32_t>& cinp_base_ids,
                              uint32_t video_file_id, std::vector<SubtitleLine>& out) {
    out.clear();
    if (dat_path.empty() || cinp_base_ids.empty() || video_file_id == 0) return 0;

    // The four bytes a reference to it is stored as: far cheaper to look for than
    // parsing every CINP's filename table.
    uint8_t pat[4];
    if (!castlemist::core::encode_fileref(video_file_id, pat)) return 0;

    Gw2Dat dat;
    try {
        load_dat_file(dat, dat_path);
    } catch (const std::exception&) {
        return 0;
    }

    for (uint32_t base_id : cinp_base_ids) {
        uint32_t idx = base_id - 1;
        if (idx >= dat.mft_data_list.size()) continue;
        std::vector<uint8_t> dec;
        try {
            std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, dat.mft_data_list[idx]);
            dec = castlemist::cmp::decode_entry(raw, dat.mft_data_list[idx].compression_flag != 0);
        } catch (const std::exception&) {
            continue;
        }
        bool referenced = false;
        for (size_t i = 0; i + 4 <= dec.size(); ++i) {
            if (dec[i] == pat[0] && dec[i + 1] == pat[1] && dec[i + 2] == pat[2] && dec[i + 3] == pat[3]) {
                referenced = true;
                break;
            }
        }
        if (!referenced) continue;
        // The byte match is only a prefilter. Other sequences can play other movies.
        const auto scene = read_cinematic(dec);
        std::set<int> sequences;
        for (const auto& [file, seq] : cinematic_sequence_files(scene))
            if (file == video_file_id) sequences.insert(seq);
        if (sequences.empty() || !cinematic_movie_cues(scene, out)) continue;
        std::erase_if(out, [&](const SubtitleLine& line) { return !sequences.count(line.sequence); });
        if (!out.empty()) return base_id;
    }
    return 0;
}

std::vector<uint8_t> load_video_by_fileid(const std::string& dat_path, uint32_t file_id,
                                         std::string* error) {
    if (error) error->clear();
    if (dat_path.empty() || file_id == 0) return {};
    try {
        Gw2Dat dat;
        load_dat_file(dat, dat_path);
        uint32_t base = get_by_base_id(dat, file_id);
        if (!base || base - 1 >= dat.mft_data_list.size()) return {};
        const MftData& e = dat.mft_data_list[base - 1];
        std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, e);
        std::vector<uint8_t> dec = castlemist::cmp::decode_entry(raw, e.compression_flag != 0);
        if (!castlemist::vid::is_video(dec.data(), dec.size())) return {};
        return dec;
    } catch (const std::exception& ex) {
        if (error) *error = ex.what();
        return {};
    }
}
