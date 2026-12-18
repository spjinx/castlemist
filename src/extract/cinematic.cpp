/// @file
/// @brief CINP/CSCN cinematics: tracks, subtitles, referenced movies and scene summary.

#include "internal.h"
#include "castlemist/extract/cinematic.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "castlemist/native/cmp_decompress_method0.hpp"

#include "castlemist/core/packfile.h"
#include "castlemist/media/video_player.h"

namespace castlemist::extract {

// CSCN scene layout (V30..V36). PTR is 4 or 8, AP = 4 + PTR.
//   SceneData        { qword startingSequence; array_ptr sequence; ResourceData resources;
//                      TrackGroupData* trackGroup }
//   ResourceData     { array_ptr ambientLightResource, fileNameRef, script,
//                      textResource, speciesResource }
//   TextResourceData { qword name; dword index; dword voiceId; array_ptr textEntry }   stride 16+AP
//   TextEntryData    { wchar_ptr text; byte language }                                  stride ptr+1
//   SequenceData     { token64 name, playScript, updateScript; filename environmentMap;
//                      wchar_ptr map, clientMap; float length; dword flags;
//                      array_ptr trackGroup }                          trackGroup @ 24+3*ptr+8
//   TrackGroupData   { token64 name; dword flags; array_ptr prop, track; byte type }    track @ 12+AP
//   TrackData        { qword name; array_ptr curveKey, flagKey, triggerKey; byte type } trigger @ 8+2*AP
//   TriggerKeyData   { float time; byte flags[4]; token64 token1, token2; float v[4] }  stride 40
// The link is triggerKey.token1 == textResource.name.
// Layout changes across versions. Assuming v36 everywhere silently misreads v33 packs:
//   ResourceData  v30-33: { dword crc; array_ptr ambientLight, fileNameRef, script, textResource }
//                 v34-36: { array_ptr ambientLight, fileNameRef, script, textResource, speciesResource }
//                 => textResource sits 4 bytes later in the older ones.
//   TriggerKeyData v30-31: { qword name; array_ptr triggerMarker }  -- a different thing entirely
//                  v32+  : { float time; byte flags[4]; token64 token1, token2; float v[4] }  (40 B)
//   PropertyData   v30-31: { qword name; qword tokenValue; float floatValue }  (20 B, no fileref)
//                  v32+  : { qword value; filename pathVal; byte type }
// Everything else (SequenceData / TrackGroupData / TrackData / TextResourceData /
// TextEntryData / FlagKeyData) is identical across v30..v36.
struct CscnLayout {
    int      version = 0;
    bool     ok = false;
    size_t   seq_arr = 0;   // array_ptr<SequenceData>
    size_t   scene_group = 0; // ptr<TrackGroupData> after resources
    size_t   text_arr = 0;  // array_ptr<TextResourceData>
    size_t   seq_stride = 0, group_stride = 0, track_stride = 0, prop_stride = 0;
    size_t   text_stride = 0, text_entry_stride = 0;
    size_t   group_off_in_seq = 0;
    bool     has_trigger_keys = false; // v32+ 40-byte trigger records
    bool     has_prop_fileref = false; // v32+ PropertyData carries a filename
};

CscnLayout cscn_layout(const castlemist::core::PackfileReader& r, size_t root) {
    CscnLayout L;
    L.version = static_cast<int>(r.u16(root - 16 + 8)); // chunk version @ chunkStart+8
    if (L.version < 30 || L.version > 36) return L;
    const size_t AP = static_cast<size_t>(r.array_ptr_size());
    const size_t PTR = static_cast<size_t>(r.pointer_size());
    L.seq_arr = root + 8;                       // after qword startingSequence
    size_t res = L.seq_arr + AP;                // ResourceData follows
    if (L.version <= 33) res += 4;              // ...preceded by its crc dword
    L.text_arr = res + 3 * AP;                  // ambientLight, fileNameRef, script, -> textResource
    L.scene_group = res + (L.version <= 33 ? 4 : 5) * AP;
    L.seq_stride = 24 + 3 * PTR + 8 + AP;
    L.group_off_in_seq = 24 + 3 * PTR + 8;
    L.group_stride = 12 + 2 * AP + 1;
    L.track_stride = 8 + 3 * AP + 1;
    L.text_stride = 16 + AP;
    L.text_entry_stride = PTR + 1;
    L.has_trigger_keys = L.version >= 32;
    L.has_prop_fileref = L.version >= 32;
    L.prop_stride = L.has_prop_fileref ? (8 + PTR + 1) : 20;
    L.ok = true;
    return L;
}

// TrackGroupData.type is a byte, not a named template enum. All observed v33/v35
// type 14 groups are volume* with a type 50 track. In v36 those moved to 15.
// See docs/research/gw2-cinematic-tracks.md for evidence and coverage.
CinematicGroupKind cscn_group_kind(int version, uint8_t type) {
    using enum CinematicGroupKind;
    if (version < 30 || version > 36) return Unknown;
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

std::optional<CinematicTracks> parse_cscn_tracks(const std::vector<uint8_t>& blob) {
    core::PackfileReader r;
    size_t root = 0;
    if (!core::open_chunk(blob, "CSCN", r, root)) return std::nullopt;
    const auto L = cscn_layout(r, root);
    const size_t ap = r.array_ptr_size();
    // open_chunk covers the whole PF. A bad relative pointer must not pull in a
    // different chunk, and a zero delta on a non-empty array is a null pointer.
    const size_t size = r.u32(root - 12);
    if (!L.ok || r.u16(6) < 12 || r.u16(root - 6) != 16 ||
        size < 8 || !r.bytes().has(root, size - 8)) return std::nullopt;
    const size_t end = root + size - 8;
    const size_t data = L.scene_group + r.pointer_size();
    if (data > end) return std::nullopt;

    // Bound the expanded tree too: many parents can point to the same valid span.
    // Largest observed scene has 1,101 groups, 17,042 tracks and 23,337 keys
    // (up to 521 groups in a single sequence).
    size_t groups = 4096, tracks = 65536, keys = 262144;
    auto span_ok = [&](size_t at, size_t count, size_t stride) {
        return at >= data && at <= end && count <= (end - at) / stride;
    };
    auto array = [&](size_t field, size_t stride, size_t limit, auto visit) {
        const size_t count = r.u32(field);
        if (!count) return true;
        const size_t at = r.deref(field + 4);
        if (count > limit || !span_ok(at, count, stride)) return false;
        for (size_t i = 0; i < count; ++i)
            if (!visit(at + i * stride)) return false;
        return true;
    };

    auto read_group = [&](size_t g, CinematicGroup& group) {
        group.name = r.bytes().u64(g);
        group.type = r.u8(g + 12 + 2 * ap);
        group.kind = cscn_group_kind(L.version, group.type);
        --groups;
        return array(g + 12 + ap, L.track_stride, std::min<size_t>(512, tracks), [&](size_t t) {
            auto& track = group.track.emplace_back();
            track.name = r.bytes().u64(t);
            track.type = r.u8(t + 8 + 3 * ap);
            --tracks;
            if (!array(t + 8, 16, std::min<size_t>(4096, keys), [&](size_t a) {
                const auto& k = track.curveKey.emplace_back(
                    r.f32(a), r.f32(a + 4), r.f32(a + 8), r.f32(a + 12));
                --keys;
                return std::isfinite(k.time) && std::isfinite(k.value) &&
                       std::isfinite(k.inTangent) && std::isfinite(k.outTangent);
            })) return false;
            return array(t + 8 + ap, 8, std::min<size_t>(4096, keys), [&](size_t a) {
                const auto& k = track.flagKey.emplace_back(r.f32(a), r.f32(a + 4));
                --keys;
                return std::isfinite(k.time) && std::isfinite(k.value);
            });
        });
    };

    CinematicTracks result{};
    result.version = L.version;
    const size_t scene_group = r.deref(L.scene_group);
    bool alias = false;
    if (!array(L.seq_arr, L.seq_stride, 256, [&](size_t s) {
        auto& seq = result.sequence.emplace_back();
        seq.name = r.bytes().u64(s);
        return array(s + L.group_off_in_seq, L.group_stride, groups, [&](size_t g) {
            if (g == scene_group) alias = true;
            return read_group(g, seq.trackGroup.emplace_back());
        });
    })) return std::nullopt;
    if (r.sptr(L.scene_group) != 0 && !alias) {
        if (!groups || !span_ok(scene_group, 1, L.group_stride) ||
            !read_group(scene_group, result.trackGroup.emplace())) return std::nullopt;
    }
    return result;
}

std::wstring cscn_track_summary(const std::vector<uint8_t>& blob) {
    const auto scene = parse_cscn_tracks(blob);
    if (!scene) return {};
    std::map<uint8_t, size_t> counts;
    size_t curves = 0, flags = 0;
    auto count_group = [&](const CinematicGroup& group) {
        counts[group.type] += group.track.size();
        for (const auto& track : group.track) {
            curves += track.curveKey.size();
            flags += track.flagKey.size();
        }
    };
    for (const auto& seq : scene->sequence)
        for (const auto& group : seq.trackGroup) count_group(group);
    if (scene->trackGroup) count_group(*scene->trackGroup);
    if (counts.empty()) return {};
    // The text surface scrolls instead of wrapping, so wrap the per-kind
    // counts into indented lines of at most 64 columns, keeping each whole.
    constexpr size_t kWidth = 64;
    size_t total = 0;
    std::wstring list, line = L"  ";
    for (auto [type, count] : counts) {
        total += count;
        const auto kind = cscn_group_kind(scene->version, type);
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
    castlemist::core::PackfileReader r;
    size_t root = 0;
    if (!castlemist::core::open_chunk(d, "CSCN", r, root)) return false;
    CscnLayout L = cscn_layout(r, root);
    if (!L.ok) return false;
    const int AP = r.array_ptr_size();
    const size_t pSeq = L.seq_arr;
    const size_t pText = L.text_arr;

    // token -> the line's text. Prefer language 0 (the authored source text);
    // shipped packs only carry that one, localized text lives in the strs packs.
    std::map<uint64_t, std::wstring> by_token;
    size_t t_off = 0;
    uint32_t t_count = r.array(pText, t_off);
    const size_t kTextRes = L.text_stride;
    const size_t kTextEntry = L.text_entry_stride;
    for (uint32_t i = 0; i < t_count && i < 8192; ++i) {
        size_t e = t_off + i * kTextRes;
        if (e + kTextRes > r.size()) break;
        uint64_t name = static_cast<uint64_t>(r.u32(e)) | (static_cast<uint64_t>(r.u32(e + 4)) << 32);
        size_t e_off = 0;
        uint32_t e_count = r.array(e + 16, e_off);
        for (uint32_t k = 0; k < e_count && k < 16; ++k) {
            size_t te = e_off + k * kTextEntry;
            if (te + kTextEntry > r.size()) break;
            std::wstring s = r.wstring(te);
            if (!s.empty() && by_token.find(name) == by_token.end()) by_token[name] = std::move(s);
        }
    }
    if (by_token.empty()) return false;

    // Walk sequence -> trackGroup. A subtitle group holds TWO tracks that have to
    // be read together:
    //   * a trigger track  -- each key LOADS a line (time + the text's token)
    //   * a flagKey track  -- a 0/1 step curve that says when a line is VISIBLE
    // The trigger time is NOT when the text appears: in the Heart of Thorns
    // trailer line 1 is loaded at 0.08 s but only shown 5.70-7.10 s. Pairing the
    // two gives a real start/end cue, exactly like an .srt entry. If a group has
    // triggers but no flag track we fall back to "until the next trigger".
    if (!L.has_trigger_keys) return false; // v30/31 triggers are a different record
    size_t s_off = 0;
    uint32_t s_count = r.array(pSeq, s_off);
    const size_t kSeq = L.seq_stride;
    const size_t kGroup = L.group_stride;
    const size_t kTrack = L.track_stride;
    const size_t kTrigger = 40;
    const size_t kFlag = 8; // FlagKeyData { float time; float value }

    for (uint32_t si = 0; si < s_count && si < 256; ++si) {
        size_t seq = s_off + si * kSeq;
        if (seq + kSeq > r.size()) break;
        size_t g_off = 0;
        uint32_t g_count = r.array(seq + L.group_off_in_seq, g_off);
        for (uint32_t gi = 0; gi < g_count && gi < 512; ++gi) {
            size_t grp = g_off + gi * kGroup;
            if (grp + kGroup > r.size()) break;

            std::vector<std::pair<double, std::wstring>> loads; // (time, text)
            std::vector<std::pair<double, double>> flags;       // (time, value)
            size_t tr_off = 0;
            uint32_t tr_count = r.array(grp + 12 + AP, tr_off);
            for (uint32_t ti = 0; ti < tr_count && ti < 512; ++ti) {
                size_t trk = tr_off + ti * kTrack;
                if (trk + kTrack > r.size()) break;
                size_t k_off = 0;
                uint32_t k_count = r.array(trk + 8 + 2 * AP, k_off);
                for (uint32_t ki = 0; ki < k_count && ki < 4096; ++ki) {
                    size_t key = k_off + ki * kTrigger;
                    if (key + kTrigger > r.size()) break;
                    double time = r.f32(key);
                    uint64_t token = static_cast<uint64_t>(r.u32(key + 8)) |
                                     (static_cast<uint64_t>(r.u32(key + 12)) << 32);
                    auto it = by_token.find(token);
                    if (it != by_token.end() && time >= 0.0 && time < 100000.0) {
                        loads.emplace_back(time, it->second);
                    }
                }
                size_t f_off = 0;
                uint32_t f_count = r.array(trk + 8 + AP, f_off);
                for (uint32_t fi = 0; fi < f_count && fi < 4096; ++fi) {
                    size_t key = f_off + fi * kFlag;
                    if (key + kFlag > r.size()) break;
                    flags.emplace_back(r.f32(key), r.f32(key + 4));
                }
            }
            if (loads.empty()) continue;
            std::sort(loads.begin(), loads.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });
            std::sort(flags.begin(), flags.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });

            // Text of the last line loaded at or before `t`.
            auto text_at = [&](double t) -> const std::wstring& {
                size_t best = 0;
                for (size_t i = 0; i < loads.size(); ++i) {
                    if (loads[i].first <= t + 1e-4) best = i; else break;
                }
                return loads[best].second;
            };

            bool used_flags = false;
            for (size_t i = 0; i < flags.size(); ++i) {
                if (flags[i].second < 0.5) continue;             // only 0 -> 1 edges start a cue
                if (i > 0 && flags[i - 1].second >= 0.5) continue; // already on
                double start = flags[i].first;
                double end = start;
                for (size_t j = i + 1; j < flags.size(); ++j) {
                    if (flags[j].second < 0.5) { end = flags[j].first; break; }
                }
                if (end <= start) continue;
                out.push_back(SubtitleLine{start, end, static_cast<int>(si), text_at(start)});
                used_flags = true;
            }
            if (!used_flags) {
                // No visibility curve in this group -- show each line until the
                // next one loads (capped, so a trailing line doesn't sit forever).
                constexpr double kHold = 6.0;
                for (size_t i = 0; i < loads.size(); ++i) {
                    double end = (i + 1 < loads.size()) ? loads[i + 1].first : loads[i].first + kHold;
                    end = std::min(end, loads[i].first + kHold);
                    out.push_back(SubtitleLine{loads[i].first, end, static_cast<int>(si), loads[i].second});
                }
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const SubtitleLine& a, const SubtitleLine& b) {
        return a.sequence != b.sequence ? a.sequence < b.sequence : a.time < b.time;
    });
    return !out.empty();
}

// Every file this cinematic references, in timeline order: each TrackGroup's
// PropertyData carries a `pathVal` fileref, and that is where the CSCN names the
// movie it plays (plus sound scripts and the like). Layout notes as above.
void collect_cscn_filerefs(const std::vector<uint8_t>& d, std::vector<std::pair<uint32_t, int>>& out) {
    castlemist::core::PackfileReader r;
    size_t root = 0;
    if (!castlemist::core::open_chunk(d, "CSCN", r, root)) return;
    CscnLayout L = cscn_layout(r, root);
    if (!L.ok || !L.has_prop_fileref) return; // pre-v32 PropertyData has no filename
    const size_t kSeq = L.seq_stride;
    const size_t kGroup = L.group_stride;
    const size_t kProp = L.prop_stride;
    size_t s_off = 0;
    uint32_t s_count = r.array(L.seq_arr, s_off);
    for (uint32_t si = 0; si < s_count && si < 256; ++si) {
        size_t seq = s_off + si * kSeq;
        if (seq + kSeq > r.size()) break;
        size_t g_off = 0;
        uint32_t g_count = r.array(seq + L.group_off_in_seq, g_off);
        for (uint32_t gi = 0; gi < g_count && gi < 512; ++gi) {
            size_t grp = g_off + gi * kGroup;
            if (grp + kGroup > r.size()) break;
            size_t p_off = 0;
            uint32_t p_count = r.array(grp + 12, p_off); // prop comes before track
            for (uint32_t pi = 0; pi < p_count && pi < 256; ++pi) {
                size_t prop = p_off + pi * kProp;
                if (prop + kProp > r.size()) break;
                uint32_t fid = r.fileref(prop + 8);
                bool seen = false;
                for (const auto& p : out) if (p.first == fid) { seen = true; break; }
                // The sequence index is kept because each sequence plays its own
                // movie -- that is how a movie's subtitles are told apart.
                if (fid && !seen) out.emplace_back(fid, static_cast<int>(si));
            }
        }
    }
}

// Sequence / dialogue-slot counts, so a CINP we cannot play still describes itself.
void cscn_counts(const std::vector<uint8_t>& d, int& version, uint32_t& sequences, uint32_t& textRes) {
    version = 0; sequences = 0; textRes = 0;
    castlemist::core::PackfileReader r; size_t root = 0;
    if (!castlemist::core::open_chunk(d, "CSCN", r, root)) return;
    CscnLayout L = cscn_layout(r, root);
    version = L.version;
    if (!L.ok) return;
    size_t off = 0;
    sequences = r.array(L.seq_arr, off);
    textRes = r.array(L.text_arr, off);
    if (sequences > 100000) sequences = 0;   // guard against an unmodelled layout
    if (textRes > 100000) textRes = 0;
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
    castlemist::core::PackfileReader r; size_t root;
    uint32_t ver = 0;
    if (castlemist::core::open_chunk(d, "CSCN", r, root)) ver = r.u16(root - 16 + 8); // chunk version @ chunkStart+8
    std::wstring s = L"GW2 cinematic scene (CSCN / SceneDataV" + std::to_wstring(ver) + L")\r\n";
    s += cscn_track_summary(d);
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

    // ArenaNet file references are a {u16 lo, u16 hi} pair decoded as
    //   fileId = 0xFF00*hi + lo - 0xFF00FF
    // (same rule as castlemist::core::PackfileReader::fileref). Invert it to get the 4 bytes to look for --
    // far cheaper than parsing every CINP's filename table.
    uint64_t v = static_cast<uint64_t>(video_file_id) + 0xFF00FFull;
    uint32_t hi = static_cast<uint32_t>(v / 0xFF00ull);
    uint32_t lo = static_cast<uint32_t>(v % 0xFF00ull);
    if (hi > 0xFFFF || lo > 0xFFFF) return 0;
    const uint8_t pat[4] = {static_cast<uint8_t>(lo & 0xFF), static_cast<uint8_t>(lo >> 8),
                            static_cast<uint8_t>(hi & 0xFF), static_cast<uint8_t>(hi >> 8)};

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
        if (parse_cscn_subtitles(dec, out)) return base_id;
        out.clear(); // referenced but carried no dialogue -- keep looking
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
