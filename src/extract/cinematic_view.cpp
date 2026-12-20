/// @file
/// @brief The cinematic viewer's reading of a CINP (castlemist/extract/cinematic_view.h).

#include "castlemist/extract/cinematic_view.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

#include "castlemist/core/packfile.h"
#include "castlemist/extract/audio_view.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/media/video_player.h"
#include "castlemist/native/cmp_decompress_method0.hpp"

#include "internal.h"

namespace castlemist::extract {
namespace {

// SceneData layout, V30..V36, with P the pointer width and A = 4 + P (an array_ptr):
//   SceneData        { qword startingSequence; array_ptr sequence; ResourceData resources;
//                      TrackGroupData* trackGroup }
//   ResourceData     v30-33 { dword crc; array_ptr ambientLight, fileNameRef, script, textResource }
//                    v34-36 { array_ptr ambientLight, fileNameRef, script, textResource, speciesResource }
//   SequenceData     { token64 name, playScript, updateScript; filename environmentMap;
//                      wchar_ptr map, clientMap; float length; dword flags; array_ptr trackGroup }
//   TrackGroupData   { token64 name; dword flags; array_ptr prop, track; byte type }
//   PropertyData     { qword value; filename pathVal; byte type }
//   TrackData        { qword name; array_ptr curveKey, flagKey, triggerKey; byte type }
//   CurveKeyData     { float time, value, inTangent, outTangent }                 16 bytes
//   FlagKeyData      { float time, value }                                         8 bytes
//   TriggerKeyData   { float time; byte flags1..4; token64 token1, token2; float value1..4 } 40 bytes
//   TextResourceData { qword name; dword index; dword voiceId; array_ptr textEntry }
//   TextEntryData    { wchar_ptr text; byte language }
//   FileNameRefData  { qword name; filename fileName }
//   ScriptData       { qword name; array_ptr<byte> byteCode }
//   SpeciesResourceData { byte16 speciesId; token64 name, modelId, modelVariant }   40 bytes
//   AmbientLightData { ColorDefData ground, sky, fill, hemispherical; qword name }  ColorDef { float; byte3 }
struct Layout {
    size_t P = 4, A = 8;
    size_t seq_arr = 0, ambient = 0, file_names = 0, scripts = 0, texts = 0, species = 0, scene_group = 0;
    size_t seq_stride = 0, group_stride = 0, prop_stride = 0, track_stride = 0;
    size_t text_stride = 0, entry_stride = 0, file_stride = 0, script_stride = 0;
};

constexpr size_t kTriggerStride = 40;
constexpr size_t kSpeciesStride = 40;
constexpr size_t kAmbientStride = 36;

// The same budgets as parse_cscn_tracks (src/extract/cinematic.cpp), and one for the
// triggers it does not read. Many parents may point at one valid span, so the totals
// bound the expanded tree.
constexpr size_t kMaxSequences = 256, kMaxGroups = 4096, kMaxTracks = 65536, kMaxKeys = 262144;
constexpr size_t kMaxGroupTracks = 512, kMaxArrayKeys = 4096;
constexpr size_t kMaxTriggers = 65536, kMaxProps = 65536, kMaxGroupProps = 256;
constexpr size_t kMaxResources = 65536, kMaxTextEntries = 16, kMaxChars = 8000;

class Reader {
public:
    Reader(const core::PackfileReader& r, size_t data, size_t end) : r_(r), data_(data), end_(end) {}

    bool span_ok(size_t at, size_t count, size_t stride) const {
        return at >= data_ && at <= end_ && count <= (end_ - at) / stride;
    }

    /// Visits an array_ptr's elements; false (with nothing more visited) on a bad span,
    /// a count over @p limit or a visit that fails.
    template <typename Visit>
    bool array(size_t field, size_t stride, size_t limit, Visit visit) const {
        const size_t count = r_.u32(field);
        if (!count) return true;
        const size_t at = r_.deref(field + 4);
        if (count > limit || !span_ok(at, count, stride)) return false;
        for (size_t i = 0; i < count; ++i)
            if (!visit(at + i * stride)) return false;
        return true;
    }

    /// A filename field: the fileId, 0 for a null pointer; false when it points outside.
    bool fileref(size_t field, uint32_t& out) const {
        out = 0;
        if (r_.sptr(field) == 0) return true;
        const size_t at = r_.deref(field);
        if (!span_ok(at, 1, 4)) return false;
        out = r_.fileref(field);
        return true;
    }

    /// A wchar_ptr field: "" for null; false when it points outside or runs off the chunk.
    bool wstring(size_t field, std::wstring& out) const {
        out.clear();
        if (r_.sptr(field) == 0) return true;
        const size_t at = r_.deref(field);
        if (at < data_ || at >= end_) return false;
        for (size_t p = at; p + 2 <= end_; p += 2) {
            const wchar_t ch = static_cast<wchar_t>(r_.u16(p));
            if (!ch) return true;
            if (out.size() >= kMaxChars) return true;  // capped, as PackfileReader::wstring
            out.push_back(ch);
        }
        return false;
    }

    const core::PackfileReader& r() const { return r_; }

private:
    const core::PackfileReader& r_;
    size_t data_, end_;
};

bool finite(float f) { return std::isfinite(f); }

} // namespace

size_t CinematicView::groupCount() const {
    size_t n = trackGroup ? 1 : 0;
    for (const auto& s : sequence) n += s.trackGroup.size();
    return n;
}

namespace {
template <typename F>
size_t sum_tracks(const CinematicView& v, F f) {
    size_t n = 0;
    auto group = [&](const CinematicGroupView& g) {
        for (const auto& t : g.track) n += f(t);
    };
    for (const auto& s : v.sequence)
        for (const auto& g : s.trackGroup) group(g);
    if (v.trackGroup) group(*v.trackGroup);
    return n;
}
} // namespace

size_t CinematicView::trackCount() const { return sum_tracks(*this, [](const CinematicTrackView&) { return size_t{1}; }); }
size_t CinematicView::curveKeyCount() const { return sum_tracks(*this, [](const CinematicTrackView& t) { return t.curveKey.size(); }); }
size_t CinematicView::flagKeyCount() const { return sum_tracks(*this, [](const CinematicTrackView& t) { return t.flagKey.size(); }); }
size_t CinematicView::triggerKeyCount() const { return sum_tracks(*this, [](const CinematicTrackView& t) { return t.triggerKey.size(); }); }

int cinematic_chunk_version(const std::vector<uint8_t>& blob) {
    core::PackfileReader r;
    size_t root = 0;
    if (!core::open_chunk(blob, "CSCN", r, root)) return 0;
    return static_cast<int>(r.u16(root - 16 + 8));
}

CinematicView read_cinematic(const std::vector<uint8_t>& blob) {
    CinematicView v;
    core::PackfileReader r;
    size_t root = 0;
    if (!core::open_chunk(blob, "CSCN", r, root)) {
        v.error = core::is_packfile(blob) ? "the packfile has no CSCN chunk" : "not a packfile";
        return v;
    }
    v.version = static_cast<int>(r.u16(root - 16 + 8));
    v.pointerSize = r.pointer_size();
    if (v.version < 30 || v.version > 36) {
        v.error = "CSCN v" + std::to_string(v.version) + " has no layout in Castlemist (it reads v30 to v36)";
        return v;
    }
    Layout L;
    L.P = static_cast<size_t>(r.pointer_size());
    L.A = r.array_ptr_size();
    L.seq_arr = root + 8;
    size_t res = L.seq_arr + L.A;
    if (v.version <= 33) res += 4;  // ResourceData's crc
    L.ambient = res;
    L.file_names = res + L.A;
    L.scripts = res + 2 * L.A;
    L.texts = res + 3 * L.A;
    L.species = v.version <= 33 ? 0 : res + 4 * L.A;
    L.scene_group = res + (v.version <= 33 ? 4 : 5) * L.A;
    L.seq_stride = 32 + 3 * L.P + L.A;
    L.group_stride = 13 + 2 * L.A;
    L.prop_stride = 9 + L.P;
    L.track_stride = 9 + 3 * L.A;
    L.text_stride = 16 + L.A;
    L.entry_stride = L.P + 1;
    L.file_stride = 8 + L.P;
    L.script_stride = 8 + L.A;

    // The chunk's own bytes only: a bad pointer must not reach into another chunk.
    const size_t size = r.u32(root - 12);
    if (r.u16(6) < 12 || r.u16(root - 6) != 16 || size < 8 || !r.bytes().has(root, size - 8)) {
        v.error = "malformed CSCN v" + std::to_string(v.version) + " chunk header";
        return v;
    }
    const size_t end = root + size - 8;
    const size_t data = L.scene_group + L.P;
    if (data > end) {
        v.error = "malformed CSCN v" + std::to_string(v.version) + ": the scene record runs past the chunk";
        return v;
    }
    const Reader in(r, data, end);
    v.startingSequence = r.bytes().u64(root);

    size_t groups = kMaxGroups, tracks = kMaxTracks, keys = kMaxKeys, triggers = kMaxTriggers, props = kMaxProps;
    std::string why;
    auto fail = [&](const std::string& what) {
        why = what;
        return false;
    };

    auto read_group = [&](size_t g, CinematicGroupView& group) -> bool {
        if (!groups) return fail("over " + std::to_string(kMaxGroups) + " track groups");
        --groups;
        group.name = r.bytes().u64(g);
        group.flags = r.u32(g + 8);
        group.type = r.u8(g + 12 + 2 * L.A);
        group.kind = cscn_group_kind(v.version, group.type);
        if (!in.array(g + 12, L.prop_stride, std::min(kMaxGroupProps, props), [&](size_t p) {
                auto& prop = group.prop.emplace_back();
                --props;
                prop.value = r.bytes().u64(p);
                prop.type = r.u8(p + 8 + L.P);
                return in.fileref(p + 8, prop.fileId);
            }))
            return fail("a bad property list");
        return in.array(g + 12 + L.A, L.track_stride, std::min(kMaxGroupTracks, tracks), [&](size_t t) {
            auto& track = group.track.emplace_back();
            --tracks;
            track.name = r.bytes().u64(t);
            track.type = r.u8(t + 8 + 3 * L.A);
            if (!in.array(t + 8, 16, std::min(kMaxArrayKeys, keys), [&](size_t a) {
                    const auto& k = track.curveKey.emplace_back(r.f32(a), r.f32(a + 4), r.f32(a + 8), r.f32(a + 12));
                    --keys;
                    return finite(k.time) && finite(k.value) && finite(k.inTangent) && finite(k.outTangent);
                }))
                return fail("a bad curve key list");
            if (!in.array(t + 8 + L.A, 8, std::min(kMaxArrayKeys, keys), [&](size_t a) {
                    const auto& k = track.flagKey.emplace_back(r.f32(a), r.f32(a + 4));
                    --keys;
                    return finite(k.time) && finite(k.value);
                }))
                return fail("a bad flag key list");
            if (!in.array(t + 8 + 2 * L.A, kTriggerStride, std::min(kMaxArrayKeys, triggers), [&](size_t a) {
                    auto& k = track.triggerKey.emplace_back();
                    --triggers;
                    k.time = r.f32(a);
                    for (size_t i = 0; i < 4; ++i) k.flags[i] = r.u8(a + 4 + i);
                    k.token1 = r.bytes().u64(a + 8);
                    k.token2 = r.bytes().u64(a + 16);
                    for (size_t i = 0; i < 4; ++i) k.value[i] = r.f32(a + 24 + 4 * i);
                    return finite(k.time);
                }))
                return fail("a bad trigger key list");
            return true;
        });
    };

    const size_t scene_group = r.deref(L.scene_group);
    bool alias = false;
    if (!in.array(L.seq_arr, L.seq_stride, kMaxSequences, [&](size_t s) {
            auto& seq = v.sequence.emplace_back();
            seq.name = r.bytes().u64(s);
            seq.playScript = r.bytes().u64(s + 8);
            seq.updateScript = r.bytes().u64(s + 16);
            seq.length = r.f32(s + 24 + 3 * L.P);
            seq.flags = r.u32(s + 28 + 3 * L.P);
            if (!finite(seq.length)) return fail("a sequence length that is not a number");
            if (!in.fileref(s + 24, seq.environmentMap) || !in.wstring(s + 24 + L.P, seq.map) ||
                !in.wstring(s + 24 + 2 * L.P, seq.clientMap))
                return fail("a bad sequence field");
            return in.array(s + 32 + 3 * L.P, L.group_stride, groups, [&](size_t g) {
                if (g == scene_group) alias = true;
                return read_group(g, seq.trackGroup.emplace_back());
            });
        })) {
        v.sequence.clear();
        v.error = "malformed CSCN v" + std::to_string(v.version) + " timeline" + (why.empty() ? std::string(": a bad span") : ": " + why);
        return v;
    }
    if (r.sptr(L.scene_group) != 0 && !alias) {
        if (!in.span_ok(scene_group, 1, L.group_stride) || !read_group(scene_group, v.trackGroup.emplace())) {
            v.sequence.clear();
            v.trackGroup.reset();
            v.error = "malformed CSCN v" + std::to_string(v.version) + " scene track group" + (why.empty() ? std::string() : ": " + why);
            return v;
        }
    }
    for (size_t i = 0; i < v.sequence.size(); ++i)
        if (v.sequence[i].name == v.startingSequence) {
            v.startIndex = static_cast<int>(i);
            break;
        }

    // ---- the resources: each list on its own ----
    auto resource = [&](const char* name, bool ok, auto& list) {
        if (ok) return;
        list.clear();
        v.resourceErrors.push_back(std::string(name) + ": a bad list");
    };
    resource("textResource", in.array(L.texts, L.text_stride, kMaxResources, [&](size_t t) {
                 auto& text = v.text.emplace_back();
                 text.name = r.bytes().u64(t);
                 text.index = r.u32(t + 8);
                 text.voiceId = r.u32(t + 12);
                 return in.array(t + 16, L.entry_stride, kMaxTextEntries, [&](size_t e) {
                     auto& entry = text.entries.emplace_back();
                     entry.language = r.u8(e + L.P);
                     return in.wstring(e, entry.text);
                 });
             }),
             v.text);
    resource("fileNameRef", in.array(L.file_names, L.file_stride, kMaxResources, [&](size_t f) {
                 auto& file = v.fileName.emplace_back();
                 file.name = r.bytes().u64(f);
                 return in.fileref(f + 8, file.fileId);
             }),
             v.fileName);
    resource("script", in.array(L.scripts, L.script_stride, kMaxResources, [&](size_t s) {
                 auto& script = v.script.emplace_back();
                 script.name = r.bytes().u64(s);
                 script.bytes = r.u32(s + 8);
                 // The byte code itself is not read; its span must still be inside.
                 return script.bytes == 0 || in.span_ok(r.deref(s + 12), script.bytes, 1);
             }),
             v.script);
    if (L.species)
        resource("speciesResource", in.array(L.species, kSpeciesStride, kMaxResources, [&](size_t s) {
                     auto& sp = v.species.emplace_back();
                     for (size_t i = 0; i < 16; ++i) sp.id[i] = r.u8(s + i);
                     sp.name = r.bytes().u64(s + 16);
                     sp.modelId = r.bytes().u64(s + 24);
                     sp.modelVariant = r.bytes().u64(s + 32);
                     return true;
                 }),
                 v.species);
    resource("ambientLightResource", in.array(L.ambient, kAmbientStride, kMaxResources, [&](size_t a) {
                 auto& amb = v.ambient.emplace_back();
                 for (size_t i = 0; i < 4; ++i) {
                     amb.intensity[i] = r.f32(a + 7 * i);
                     amb.rgb[i] = (uint32_t(r.u8(a + 7 * i + 4)) << 16) | (uint32_t(r.u8(a + 7 * i + 5)) << 8) |
                                  r.u8(a + 7 * i + 6);
                 }
                 amb.name = r.bytes().u64(a + 28);
                 return true;
             }),
             v.ambient);
    v.ok = true;
    return v;
}

// ------------------------------------------------------------- dialogue --

std::vector<CinematicLine> cinematic_dialogue(const CinematicView& view) {
    std::vector<CinematicLine> out;
    std::unordered_map<uint64_t, int> by_name;
    for (size_t i = 0; i < view.text.size(); ++i) by_name.emplace(view.text[i].name, static_cast<int>(i));
    if (by_name.empty()) return out;
    for (size_t si = 0; si < view.sequence.size(); ++si) {
        const auto& seq = view.sequence[si];
        for (size_t gi = 0; gi < seq.trackGroup.size(); ++gi) {
            const auto& group = seq.trackGroup[gi];
            // The group's visibility steps: every flag key of its tracks, in time order.
            std::vector<CinematicFlagKey> flags;
            for (const auto& t : group.track) flags.insert(flags.end(), t.flagKey.begin(), t.flagKey.end());
            std::stable_sort(flags.begin(), flags.end(), [](const auto& a, const auto& b) { return a.time < b.time; });
            for (size_t ti = 0; ti < group.track.size(); ++ti) {
                const auto& track = group.track[ti];
                for (size_t ki = 0; ki < track.triggerKey.size(); ++ki) {
                    const CinematicTrigger& k = track.triggerKey[ki];
                    const auto it = by_name.find(k.token1);
                    if (it == by_name.end() || k.token1 == 0) continue;
                    CinematicLine line;
                    line.sequence = static_cast<int>(si);
                    line.group = static_cast<int>(gi);
                    line.track = static_cast<int>(ti);
                    line.trigger = static_cast<int>(ki);
                    line.time = k.time;
                    line.text = it->second;
                    line.style = k.token2;
                    const CinematicText& text = view.text[static_cast<size_t>(it->second)];
                    line.voiceId = text.voiceId;
                    for (const auto& e : text.entries)
                        if (e.language == 0 && !e.text.empty()) {
                            line.inlineText = e.text;
                            break;
                        }
                    if (line.inlineText.empty())
                        for (const auto& e : text.entries)
                            if (!e.text.empty()) {
                                line.inlineText = e.text;
                                break;
                            }
                    for (size_t f = 0; f < flags.size(); ++f) {
                        if (flags[f].time + 1e-4f < k.time || flags[f].value < 0.5f) continue;
                        if (f > 0 && flags[f - 1].value >= 0.5f && flags[f - 1].time + 1e-4f >= k.time) continue;
                        line.shownFrom = flags[f].time;
                        line.shownTo = flags[f].time;
                        for (size_t g = f + 1; g < flags.size(); ++g)
                            if (flags[g].value < 0.5f) {
                                line.shownTo = flags[g].time;
                                break;
                            }
                        if (line.shownTo <= line.shownFrom) line.shownFrom = line.shownTo = -1.0f;
                        break;
                    }
                    out.push_back(std::move(line));
                }
            }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const CinematicLine& a, const CinematicLine& b) {
        return a.sequence != b.sequence ? a.sequence < b.sequence : a.time < b.time;
    });
    return out;
}

std::vector<int> cinematic_unplaced_texts(const CinematicView& view) {
    std::set<int> placed;
    for (const CinematicLine& l : cinematic_dialogue(view)) placed.insert(l.text);
    std::vector<int> out;
    for (size_t i = 0; i < view.text.size(); ++i)
        if (!placed.count(static_cast<int>(i))) out.push_back(static_cast<int>(i));
    return out;
}

// ------------------------------------------------------------- resources --

std::vector<CinematicResource> cinematic_resources(const CinematicView& view) {
    std::vector<CinematicResource> out;
    std::unordered_map<uint32_t, size_t> at;
    auto add = [&](CinematicResource r) {
        if (!r.fileId) return;
        const auto it = at.find(r.fileId);
        if (it != at.end()) {
            ++out[it->second].uses;
            return;
        }
        at.emplace(r.fileId, out.size());
        out.push_back(r);
    };
    for (const auto& f : view.fileName) {
        CinematicResource r;
        r.fileId = f.fileId;
        r.source = CinematicRefSource::FileName;
        r.name = f.name;
        add(r);
    }
    auto group_props = [&](const CinematicGroupView& g, int si, int gi) {
        for (const auto& p : g.prop) {
            CinematicResource r;
            r.fileId = p.fileId;
            r.source = CinematicRefSource::Property;
            r.name = g.name;
            r.sequence = si;
            r.group = gi;
            r.kind = g.kind;
            add(r);
        }
    };
    for (size_t si = 0; si < view.sequence.size(); ++si) {
        const auto& seq = view.sequence[si];
        CinematicResource env;
        env.fileId = seq.environmentMap;
        env.source = CinematicRefSource::EnvironmentMap;
        env.name = seq.name;
        env.sequence = static_cast<int>(si);
        add(env);
        for (size_t gi = 0; gi < seq.trackGroup.size(); ++gi)
            group_props(seq.trackGroup[gi], static_cast<int>(si), static_cast<int>(gi));
    }
    if (view.trackGroup) group_props(*view.trackGroup, -1, -1);
    return out;
}

std::string cinematic_name(uint64_t token) { return script_token_label(token); }

std::string cinematic_file_kind(const uint8_t* b, size_t n) {
    if (!b || n < 4) return "file";
    auto is = [&](size_t at, const char* m) { return n >= at + 4 && std::memcmp(b + at, m, 4) == 0; };
    if (b[0] == 'P' && b[1] == 'F' && n >= 12) {
        if (is(8, "MODL")) return "model";
        if (is(8, "ASND") || is(8, "ABNK")) return "sound";
        if (is(8, "AMSP")) return "sound script";
        if (is(8, "AMAT")) return "material";
        if (is(8, "mapc")) return "map";
        if (is(8, "CINP")) return "cinematic";
        if (is(8, "PIMG")) return "image";
        std::string cs;
        for (size_t i = 8; i < 12; ++i) cs.push_back(b[i] >= 32 && b[i] < 127 ? static_cast<char>(b[i]) : '.');
        return "packfile " + cs;
    }
    static const char* const kTextures[] = {"ATEX", "ATTX", "ATEC", "ATEP", "ATEU", "ATET", "CTEX", "CTEU", "DDS "};
    for (const char* m : kTextures)
        if (is(0, m)) return "image";
    if (n >= 8 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G') return "image";
    if (b[0] == 0xFF && b[1] == 0xD8) return "image";
    if (is(0, "RIFF") && is(8, "WEBP")) return "image";
    if (is(0, "OggS") || (b[0] == 'I' && b[1] == 'D' && b[2] == '3') || (b[0] == 0xFF && (b[1] & 0xE0) == 0xE0)) return "sound";
    if (castlemist::vid::is_video(b, n)) return "movie";
    if (is(0, "strs")) return "strings";
    return "file";
}

CinematicLookup cinematic_lookup(const std::vector<uint32_t>& voiceIds, const std::vector<uint32_t>& fileIds,
                                 const std::string& datPath) {
    CinematicLookup out;
    out.voices.resize(voiceIds.size());
    out.kinds.resize(fileIds.size());
    for (size_t i = 0; i < voiceIds.size(); ++i) out.voices[i].voiceId = voiceIds[i];
    if (datPath.empty()) {
        out.error = "no archive is open";
        return out;
    }
    Gw2Dat dat;
    try {
        load_dat_file(dat, datPath);
    } catch (const std::exception& e) {
        out.error = std::string("the archive did not open: ") + e.what();
        return out;
    }
    for (size_t i = 0; i < fileIds.size(); ++i) {
        const uint32_t base = fileIds[i] ? get_by_base_id(dat, fileIds[i]) : 0;
        if (!base || base - 1 >= dat.mft_data_list.size()) continue;
        const MftData& e = dat.mft_data_list[base - 1];
        try {
            // The head only: a movie or a large model is not read whole to be named.
            std::ifstream f(dat.file_info.file_path, std::ios::binary);
            const size_t want = std::min<size_t>(e.size, 0x10000 + 64);
            std::vector<uint8_t> raw(want);
            f.seekg(static_cast<std::streamoff>(e.offset));
            if (!f || !f.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(want))) {
                out.kinds[i] = "file";
                continue;
            }
            const std::vector<uint8_t> head = castlemist::cmp::decode_entry(raw, e.compression_flag != 0, 64);
            out.kinds[i] = cinematic_file_kind(head.data(), head.size());
        } catch (const std::exception&) {
            out.kinds[i] = "file";
        }
    }
    if (voiceIds.empty()) return out;
    const auto get_dat = [&]() -> Gw2Dat* { return &dat; };
    const castlemist::skeys::Snapshot tables = castlemist::skeys::snapshot();
    std::unordered_map<uint32_t, std::vector<uint8_t>> strs;
    for (CinematicVoiceText& v : out.voices) {
        if (!v.voiceId) continue;
        v.textId = voice_text_id(datPath, v.voiceId, get_dat);
        if (v.textId && castlemist::skeys::textbase_ready(tables)) v.text = resolve_textid_string(tables, dat, v.textId, strs);
    }
    return out;
}

} // namespace castlemist::extract
