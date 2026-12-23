/// @file
/// @brief The cinematic viewer's reading of a CINP (castlemist/extract/cinematic_view.h).

#include "castlemist/extract/cinematic_view.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

#define NOMINMAX
#include <windows.h>  // IsCharUpperW

#include "castlemist/core/packfile.h"
#include "castlemist/extract/audio_view.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/media/video_player.h"
#include "castlemist/native/cmp_decompress_method0.hpp"

#include "cinematic_text.h"
#include "internal.h"

namespace castlemist::extract {
namespace {

// The scene's records by version, with P the pointer width and A = 4 + P (an array_ptr).
// Field names and order are the packfile template's SceneDataV6 to SceneDataV36; a
// record is packed with no padding. What changed, and when:
//   SceneData        { qword startingSequence; array_ptr sequence; ResourceData resources;
//                      v21 on: TrackGroupData* trackGroup }
//   ResourceData     { v9-33: dword crc; array_ptr ambientLight; v8 on: array_ptr fileNameRef;
//                      array_ptr script, textResource; v34 on: array_ptr speciesResource }
//   SequenceData     v6-11  { qword name; float length; filename environmentMap;
//                             wchar_ptr map, clientMap; array_ptr trackGroup }
//                    v12-14 { qword name; filename environmentMap; wchar_ptr map, clientMap;
//                             float length; array_ptr trackGroup }
//                    v15-22 the same with qword updateScript before length
//                    v23    { qword name, updateScript; filename environmentMap;
//                             wchar_ptr map, clientMap; float length; dword flags; array_ptr trackGroup }
//                    v24 on the same with token64 playScript before updateScript
//   TrackGroupData   v6-11  { qword name; byte type; dword flags; array_ptr prop, track }
//                    v12 on { token64 name; dword flags; array_ptr prop, track; byte type }
//   PropertyData     v6-11  { byte type; qword value; filename pathVal }
//                    v12 on { qword value; filename pathVal; byte type }
//   TrackData        v6-11  { qword name; byte type; array_ptr curveKey, flagKey, triggerKey }
//                    v12 on { qword name; array_ptr curveKey, flagKey, triggerKey; byte type }
//   CurveKeyData     { float time, value, inTangent, outTangent }                 16 bytes
//   FlagKeyData      { float time, value }                                         8 bytes
//   TriggerKeyData   { float time; byte flags1..4; token64 token1, token2; float value1..4 } 40 bytes
//   TextResourceData v6-13  { qword name; dword id; array_ptr textEntry }
//                    v14 on { qword name; dword id; dword voiceId; array_ptr textEntry }
//                    v29    the same after a byte16 guid
//   TextEntryData    { wchar_ptr text; byte language }
//   FileNameRefData  { qword name; filename fileName }
//   ScriptData       { qword name; array_ptr<byte> byteCode }
//   SpeciesResourceData v34    { byte16 speciesId; qword modelId, modelVariant }    32 bytes
//                       v35 on { byte16 speciesId; token64 name, modelId, modelVariant } 40 bytes
//   AmbientLightData { ColorDefData ground, sky, fill, hemispherical; qword name }
//   ColorDefData     v6-11 { byte3 color; float intensity }, v12 on { float intensity; byte3 color }
constexpr size_t kNone = ~size_t{0};  // a field this version does not have

struct Layout {
    size_t P = 4, A = 8;
    // SceneData, from the chunk's root.
    size_t seq_arr = 8, ambient = 0, file_names = kNone, scripts = 0, texts = 0, species = kNone;
    size_t scene_group = kNone, scene_size = 0;
    // SequenceData; the name is first in every version.
    size_t s_play = kNone, s_update = kNone, s_env = 0, s_map = 0, s_client = 0, s_length = 0;
    size_t s_flags = kNone, s_groups = 0, seq_stride = 0;
    // TrackGroupData, PropertyData and TrackData; a group's and a track's name is first.
    size_t g_type = 0, g_flags = 0, g_props = 0, g_tracks = 0, group_stride = 0;
    size_t p_type = 0, p_value = 0, p_file = 0, prop_stride = 0;
    size_t t_type = 0, t_curves = 0, track_stride = 0;
    // TextResourceData.
    size_t x_name = 0, x_voice = kNone, x_entries = 0, text_stride = 0;
    size_t entry_stride = 0, file_stride = 0, script_stride = 0;
    // ColorDefData and SpeciesResourceData.
    size_t c_intensity = 0, c_color = 4;
    size_t sp_name = kNone, sp_model = 16, species_stride = 0;
};

Layout layout_for(int version, size_t P) {
    Layout L;
    L.P = P;
    L.A = 4 + P;
    const size_t A = L.A;
    const bool old = version <= 11;  // the type byte leads its record; v12 moved it last

    size_t at = 8 + A;  // startingSequence, sequence[]
    if (version >= 9 && version <= 33) at += 4;  // ResourceData's crc
    L.ambient = at, at += A;
    if (version >= 8) L.file_names = at, at += A;
    L.scripts = at, at += A;
    L.texts = at, at += A;
    if (version >= 34) L.species = at, at += A;
    if (version >= 21) L.scene_group = at, at += P;
    L.scene_size = at;

    at = 8;  // name
    if (old) L.s_length = at, at += 4;
    if (version >= 24) L.s_play = at, at += 8;
    if (version >= 23) L.s_update = at, at += 8;
    L.s_env = at, L.s_map = at + P, L.s_client = at + 2 * P, at += 3 * P;
    if (version >= 15 && version <= 22) L.s_update = at, at += 8;
    if (!old) L.s_length = at, at += 4;
    if (version >= 23) L.s_flags = at, at += 4;
    L.s_groups = at;
    L.seq_stride = at + A;

    L.g_type = old ? 8 : 12 + 2 * A;
    L.g_flags = old ? 9 : 8;
    L.g_props = old ? 13 : 12;
    L.g_tracks = L.g_props + A;
    L.group_stride = 13 + 2 * A;
    L.p_type = old ? 0 : 8 + P;
    L.p_value = old ? 1 : 0;
    L.p_file = old ? 9 : 8;
    L.prop_stride = 9 + P;
    L.t_type = old ? 8 : 8 + 3 * A;
    L.t_curves = old ? 9 : 8;
    L.track_stride = 9 + 3 * A;

    L.x_name = version == 29 ? 16 : 0;
    if (version >= 14) L.x_voice = L.x_name + 12;
    L.x_entries = L.x_name + (version >= 14 ? 16 : 12);
    L.text_stride = L.x_entries + A;
    L.entry_stride = P + 1;
    L.file_stride = 8 + P;
    L.script_stride = 8 + A;

    L.c_intensity = old ? 3 : 0;
    L.c_color = old ? 0 : 4;
    if (version >= 35) L.sp_name = 16, L.sp_model = 24;
    L.species_stride = version >= 35 ? 40 : 32;
    return L;
}

constexpr size_t kTriggerStride = 40;
constexpr size_t kAmbientStride = 36;

// Many parents may point at one valid span, so bound the expanded tree too.
constexpr size_t kMaxSequences = 256, kMaxGroups = 4096, kMaxTracks = 65536, kMaxKeys = 262144;
constexpr size_t kMaxGroupTracks = 512, kMaxArrayKeys = 4096;
constexpr size_t kMaxTriggers = 65536, kMaxProps = 65536, kMaxGroupProps = 256;
constexpr size_t kMaxSceneTextEntries = 65536;
constexpr size_t kMaxResources = 65536, kMaxTextEntries = 16, kMaxChars = 8000;

class Reader {
public:
    Reader(const core::PackfileReader& r, size_t data, size_t end) : r_(r), data_(data), end_(end), reach_(data) {}

    bool span_ok(size_t at, size_t count, size_t stride) const {
        return at >= data_ && at <= end_ && count <= (end_ - at) / stride;
    }

    /// Visits an array_ptr's elements; false (with nothing more visited) on a bad span,
    /// a count over @p limit or a visit that fails.
    template <typename Visit>
    bool array(size_t field, size_t stride, size_t limit, Visit visit) const {
        ++pointers_;
        const size_t count = r_.u32(field);
        if (!count) return true;
        const size_t at = r_.deref(field + 4);
        if (count > limit || !span_ok(at, count, stride)) return false;
        used(at + count * stride);
        for (size_t i = 0; i < count; ++i)
            if (!visit(at + i * stride)) return false;
        return true;
    }

    /// A filename field: the fileId, 0 for a null pointer; false when it points outside.
    bool fileref(size_t field, uint32_t& out) const {
        out = 0;
        ++pointers_;
        if (r_.sptr(field) == 0) return true;
        const size_t at = r_.deref(field);
        if (!span_ok(at, 1, 4)) return false;
        // Stored as three words { lo, hi, 0 }; the id is in the first two.
        used(std::min(at + 6, end_));
        out = r_.fileref(field);
        return true;
    }

    /// A wchar_ptr field: "" for null; false when it points outside or runs off the chunk.
    bool wstring(size_t field, std::wstring& out, size_t limit = kMaxChars) const {
        out.clear();
        ++pointers_;
        if (r_.sptr(field) == 0) return true;
        const size_t at = r_.deref(field);
        if (at < data_ || at >= end_) return false;
        for (size_t p = at; p + 2 <= end_; p += 2) {
            const wchar_t ch = static_cast<wchar_t>(r_.u16(p));
            used(p + 2);
            if (!ch) return true;
            if (out.size() >= kMaxChars) return true;  // capped, as PackfileReader::wstring
            if (out.size() == limit) return false;
            out.push_back(ch);
        }
        return false;
    }

    /// Bytes read as they are (a script's byte code): only their span is checked.
    bool bytes(size_t at, size_t count) const {
        if (!span_ok(at, count, 1)) return false;
        used(at + count);
        return true;
    }

    void used(size_t to) const { reach_ = std::max(reach_, to); }
    void followed() const { ++pointers_; }
    size_t reach() const { return reach_; }
    size_t pointers() const { return pointers_; }
    const core::PackfileReader& r() const { return r_; }

private:
    const core::PackfileReader& r_;
    size_t data_, end_;
    mutable size_t reach_, pointers_ = 0;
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
    if (v.version < kCinematicFirstVersion || v.version > kCinematicLastVersion) {
        v.error = "CSCN v" + std::to_string(v.version) + " has no layout in Castlemist (it reads v" +
                  std::to_string(kCinematicFirstVersion) + " to v" + std::to_string(kCinematicLastVersion) + ")";
        return v;
    }
    const Layout L = layout_for(v.version, static_cast<size_t>(r.pointer_size()));
    const std::string what = "malformed CSCN v" + std::to_string(v.version);

    // The chunk's own bytes only: a bad pointer must not reach into another chunk.
    const size_t size = r.u32(root - 12);
    if (r.u16(6) < 12 || r.u16(root - 6) != 16 || size < 8 || !r.bytes().has(root, size - 8)) {
        v.error = what + " chunk header";
        return v;
    }
    const size_t end = root + size - 8;
    const size_t data = root + L.scene_size;
    if (data > end) {
        v.error = what + ": the scene record runs past the chunk";
        return v;
    }
    const Reader in(r, data, end);
    v.startingSequence = r.bytes().u64(root);
    // The records stop where the chunk's pointer table starts, when the header names one.
    const size_t table = r.u32(root - 4);
    v.dataBytes = table >= L.scene_size && table <= end - root ? table : end - root;
    if (v.dataBytes + 4 <= end - root) v.pointersListed = r.u32(root + v.dataBytes);

    size_t groups = kMaxGroups, tracks = kMaxTracks, keys = kMaxKeys, triggers = kMaxTriggers, props = kMaxProps;
    std::string why;
    auto fail = [&](const std::string& reason) {
        why = reason;
        return false;
    };

    auto read_group = [&](size_t g, CinematicGroupView& group) -> bool {
        if (!groups) return fail("over " + std::to_string(kMaxGroups) + " track groups");
        --groups;
        group.name = r.bytes().u64(g);
        group.flags = r.u32(g + L.g_flags);
        group.type = r.u8(g + L.g_type);
        group.kind = cscn_group_kind(v.version, group.type);
        if (!in.array(g + L.g_props, L.prop_stride, std::min(kMaxGroupProps, props), [&](size_t p) {
                auto& prop = group.prop.emplace_back();
                --props;
                prop.value = r.bytes().u64(p + L.p_value);
                prop.type = r.u8(p + L.p_type);
                return in.fileref(p + L.p_file, prop.fileId);
            }))
            return fail("a bad property list");
        return in.array(g + L.g_tracks, L.track_stride, std::min(kMaxGroupTracks, tracks), [&](size_t t) {
            auto& track = group.track.emplace_back();
            --tracks;
            track.name = r.bytes().u64(t);
            track.type = r.u8(t + L.t_type);
            const size_t arrays = t + L.t_curves;
            if (!in.array(arrays, 16, std::min(kMaxArrayKeys, keys), [&](size_t a) {
                    const auto& k = track.curveKey.emplace_back(r.f32(a), r.f32(a + 4), r.f32(a + 8), r.f32(a + 12));
                    --keys;
                    return finite(k.time) && finite(k.value) && finite(k.inTangent) && finite(k.outTangent);
                }))
                return fail("a bad curve key list");
            if (!in.array(arrays + L.A, 8, std::min(kMaxArrayKeys, keys), [&](size_t a) {
                    const auto& k = track.flagKey.emplace_back(r.f32(a), r.f32(a + 4));
                    --keys;
                    return finite(k.time) && finite(k.value);
                }))
                return fail("a bad flag key list");
            if (!in.array(arrays + 2 * L.A, kTriggerStride, std::min(kMaxArrayKeys, triggers), [&](size_t a) {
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

    const bool has_scene_group = L.scene_group != kNone && r.sptr(root + L.scene_group) != 0;
    const size_t scene_group = has_scene_group ? r.deref(root + L.scene_group) : 0;
    bool alias = false;
    if (!in.array(root + L.seq_arr, L.seq_stride, kMaxSequences, [&](size_t s) {
            auto& seq = v.sequence.emplace_back();
            seq.name = r.bytes().u64(s);
            if (L.s_play != kNone) seq.playScript = r.bytes().u64(s + L.s_play);
            if (L.s_update != kNone) seq.updateScript = r.bytes().u64(s + L.s_update);
            seq.length = r.f32(s + L.s_length);
            if (L.s_flags != kNone) seq.flags = r.u32(s + L.s_flags);
            if (!finite(seq.length)) return fail("a sequence length that is not a number");
            if (!in.fileref(s + L.s_env, seq.environmentMap) || !in.wstring(s + L.s_map, seq.map) ||
                !in.wstring(s + L.s_client, seq.clientMap))
                return fail("a bad sequence field");
            return in.array(s + L.s_groups, L.group_stride, groups, [&](size_t g) {
                if (has_scene_group && g == scene_group) alias = true;
                return read_group(g, seq.trackGroup.emplace_back());
            });
        })) {
        v.sequence.clear();
        v.error = what + " timeline" + (why.empty() ? std::string(": a bad span") : ": " + why);
        return v;
    }
    if (has_scene_group && !alias) {
        if (!in.span_ok(scene_group, 1, L.group_stride) || !read_group(scene_group, v.trackGroup.emplace())) {
            v.sequence.clear();
            v.trackGroup.reset();
            v.error = what + " scene track group" + (why.empty() ? std::string() : ": " + why);
            return v;
        }
        in.used(scene_group + L.group_stride);
    }
    if (L.scene_group != kNone) in.followed();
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
    size_t entries = kMaxSceneTextEntries, units = kMaxCinematicTextUnits;
    const bool texts_ok = in.array(root + L.texts, L.text_stride, kMaxResources, [&](size_t t) {
        auto& text = v.text.emplace_back();
        text.name = r.bytes().u64(t + L.x_name);
        text.index = r.u32(t + L.x_name + 8);
        if (L.x_voice != kNone) text.voiceId = r.u32(t + L.x_voice);
        return in.array(t + L.x_entries, L.entry_stride, kMaxTextEntries, [&](size_t e) {
            if (!entries) return fail("expanded text entry limit exceeded");
            --entries;
            auto& entry = text.entries.emplace_back();
            entry.language = r.u8(e + L.P);
            if (!in.wstring(e, entry.text, units))
                return fail(entry.text.size() == units ? "expanded text length limit exceeded"
                                                       : "a bad string");
            units -= entry.text.size();
            return true;
        });
    });
    if (!texts_ok) {
        v.text.clear();
        v.resourceErrors.push_back("textResource: " + (why.empty() ? "a bad list" : why));
    }
    if (L.file_names != kNone)
        resource("fileNameRef", in.array(root + L.file_names, L.file_stride, kMaxResources, [&](size_t f) {
                     auto& file = v.fileName.emplace_back();
                     file.name = r.bytes().u64(f);
                     return in.fileref(f + 8, file.fileId);
                 }),
                 v.fileName);
    resource("script", in.array(root + L.scripts, L.script_stride, kMaxResources, [&](size_t s) {
                 auto& script = v.script.emplace_back();
                 script.name = r.bytes().u64(s);
                 script.bytes = r.u32(s + 8);
                 // The byte code itself is not read; its span must still be inside.
                 in.followed();
                 return script.bytes == 0 || in.bytes(r.deref(s + 12), script.bytes);
             }),
             v.script);
    if (L.species != kNone)
        resource("speciesResource", in.array(root + L.species, L.species_stride, kMaxResources, [&](size_t s) {
                     auto& sp = v.species.emplace_back();
                     for (size_t i = 0; i < 16; ++i) sp.id[i] = r.u8(s + i);
                     if (L.sp_name != kNone) sp.name = r.bytes().u64(s + L.sp_name);
                     sp.modelId = r.bytes().u64(s + L.sp_model);
                     sp.modelVariant = r.bytes().u64(s + L.sp_model + 8);
                     return true;
                 }),
                 v.species);
    resource("ambientLightResource", in.array(root + L.ambient, kAmbientStride, kMaxResources, [&](size_t a) {
                 auto& amb = v.ambient.emplace_back();
                 for (size_t i = 0; i < 4; ++i) {
                     const size_t c = a + 7 * i + L.c_color;
                     amb.intensity[i] = r.f32(a + 7 * i + L.c_intensity);
                     amb.rgb[i] = (uint32_t(r.u8(c)) << 16) | (uint32_t(r.u8(c + 1)) << 8) | r.u8(c + 2);
                 }
                 amb.name = r.bytes().u64(a + 28);
                 return true;
             }),
             v.ambient);
    v.readBytes = in.reach() - root;
    v.pointersRead = in.pointers();
    v.ok = true;
    return v;
}

// ------------------------------------------------------------- dialogue --

std::vector<CinematicLine> cinematic_dialogue(const CinematicView& view) {
    std::vector<CinematicLine> out;
    CinematicTextBudget budget;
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
            // From each key on, the first that shows and the first that hides: one step a
            // trigger, however many keys a file claims.
            std::vector<size_t> on(flags.size() + 1, flags.size()), off(flags.size() + 1, flags.size());
            for (size_t f = flags.size(); f-- > 0;) {
                const bool hides = flags[f].value < 0.5f;
                on[f] = hides ? on[f + 1] : f;
                off[f] = hides ? f : off[f + 1];
            }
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
                    const std::wstring* caption = nullptr;
                    for (const auto& e : text.entries) {
                        if (e.text.empty()) continue;
                        if (!caption || e.language == 0) caption = &e.text;
                        if (e.language == 0) break;
                    }
                    if (caption) line.inlineText = budget.copy(*caption);
                    const auto from = std::partition_point(flags.begin(), flags.end(), [&k](const CinematicFlagKey& f) {
                        return f.time + 1e-4f < k.time;
                    });
                    const size_t show = on[static_cast<size_t>(from - flags.begin())];
                    if (show < flags.size() && off[show] < flags.size() && flags[off[show]].time > flags[show].time) {
                        line.shownFrom = flags[show].time;
                        line.shownTo = flags[off[show]].time;
                    }
                    out.push_back(std::move(line));
                }
            }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const CinematicLine& a, const CinematicLine& b) {
        // In the order they are read: a scene often starts every line at 0 and shows each in turn.
        const auto at = [](const CinematicLine& l) { return l.shownFrom >= 0.0f ? l.shownFrom : l.time; };
        return a.sequence != b.sequence ? a.sequence < b.sequence : at(a) < at(b);
    });
    return out;
}

std::wstring cinematic_speaker(const std::wstring& text, std::wstring* line) {
    if (line) *line = text;
    constexpr size_t kMaxName = 48, kMaxWords = 5;
    const size_t colon = text.find(L':');
    if (colon == std::wstring::npos || colon == 0 || colon > kMaxName) return {};
    // French puts a no-break space before the colon.
    size_t end = colon;
    while (end > 0 && (text[end - 1] == 0xA0 || text[end - 1] == 0x202F)) --end;
    if (end == 0) return {};
    // A space and then the line itself must follow.
    size_t rest = colon + 1;
    if (rest >= text.size() || text[rest] != L' ') return {};
    while (rest < text.size() && text[rest] == L' ') ++rest;
    if (rest == text.size()) return {};
    static const wchar_t* const kJoining[] = {L"the", L"of", L"and", L"al'", L"von", L"van", L"de", L"du", L"la"};
    size_t words = 0;
    bool first = true;  // of this name
    for (size_t at = 0; at < end;) {
        if (text[at] == L' ') return {};  // a leading, doubled or trailing space
        size_t to = at;
        while (to < end && text[to] != L' ' && text[to] != L',') ++to;
        const std::wstring word = text.substr(at, to - at);
        if (word.empty()) return {};
        for (wchar_t c : word)
            if (c < 32 || std::wcschr(L"?!;\"()[]<>=/\\\u201c\u201d\u201e\u00ab\u00bb", c)) return {};
        const bool capital = (word[0] >= L'A' && word[0] <= L'Z') || (word[0] >= 0xC0 && IsCharUpperW(word[0]));
        bool joining = false;
        for (const wchar_t* j : kJoining) joining = joining || word == j;
        if (!capital && (first || !joining)) return {};
        if (++words > kMaxWords) return {};
        first = false;
        at = to;
        if (at < end && text[at] == L',') {  // the next name
            if (++at >= end || text[at] != L' ') return {};
            first = true;
            words = 0;
        }
        if (at < end && text[at] == L' ' && ++at == end) return {};
    }
    if (line) *line = text.substr(rest);
    return text.substr(0, end);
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
