/// @file
/// @brief The animation documents shown as cards: anic sequences, emotes and bone
///        scales (castlemist/extract/anim_docs.h).

#include "castlemist/extract/anim_docs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>

#include <nlohmann/json.hpp>

#include "castlemist/core/packfile.h"
#include "castlemist/native/gw2model.hpp"

namespace castlemist::extract {
namespace {

namespace cm = castlemist::model;

} // namespace

// ------------------------------------------------------------- sequences --

AnimSequencesDoc read_anim_sequences(const std::vector<uint8_t>& anic, const nlohmann::json& tpl) {
    AnimSequencesDoc out;
    if (!castlemist::core::is_packfile(anic, "anic")) {
        out.error = "Not an anic file.";
        return out;
    }
    if (!castlemist::core::has_chunk(anic, "seqn")) {
        out.error = "This file has no sequences (no seqn chunk).";
        return out;
    }
    try {
        cm::AnimGraphExtras x = cm::Extractor(anic, tpl).parseAnimGraphExtras();
        if (!x.hasSeqn) {
            out.error = "The struct template does not describe this file's seqn chunk.";
            return out;
        }
        out.sequences = std::move(x.sequences);
    } catch (const std::exception& e) {
        out.error = std::string("The sequences did not read: ") + e.what();
        return out;
    }
    out.ok = true;
    for (const cm::AnimSequence& s : out.sequences) out.variants += s.animationData.size();
    return out;
}

uint32_t sequence_step_ms(const cm::AnimSequenceStep& step) {
    // As anim_view.cpp's sequence_length: a step with a move and no action lasts the move.
    return step.hasMove && !step.hasAction ? step.moveDuration : step.actionDuration;
}

// ---------------------------------------------------------------- emotes --

EmotesDoc read_emotes(const std::vector<uint8_t>& emoc, const nlohmann::json& tpl) {
    EmotesDoc out;
    if (!castlemist::core::is_packfile(emoc, "emoc")) {
        out.error = "Not an emote file.";
        return out;
    }
    for (const castlemist::core::PackfileChunk& c : castlemist::core::chunks(emoc))
        if (std::memcmp(c.name, "anim", 4) == 0) out.version = c.version;
    if (out.version < 0) {
        out.error = "This file has no emotes (no anim chunk).";
        return out;
    }
    try {
        out.emotes = cm::Extractor(emoc, tpl).parseEmotes();
    } catch (const std::exception& e) {
        out.error = std::string("The emotes did not read: ") + e.what();
        return out;
    }
    if (out.emotes.empty()) {
        out.error = "The struct template does not describe this file's anim chunk (version " +
                    std::to_string(out.version) + "), or it lists no emote.";
        return out;
    }
    out.ok = true;
    for (const cm::EmoteAnimation& e : out.emotes) out.timings += e.timings.size();
    return out;
}

EmoteClips emote_clips(uint64_t token) {
    if (token >> 60) {
        EmoteClips one;
        one.single = token;
        return one;
    }
    const uint64_t base = token & 0x0FFFFFFFFFFFFFFFull;
    return {base | (4ull << 60), base | (8ull << 60), base | (12ull << 60), 0};
}

// ----------------------------------------------------------- bone scales --

namespace {

/// The scal chunk's byte ranges. Its payload runs from the struct root to the type
/// names: the chunk header's descriptorOffset (relative to the struct root) points
/// at the descriptor area, which holds the pointer fixup tables and then the type
/// names, the root's "PackCompositeBoneScaleV<N>" last (all 65 files of the 2026-12
/// archive; their chunk version is 0, so it cannot carry N). Clamped to the blob.
struct ScalChunk {
    size_t root = 0;     ///< the struct root
    size_t dataEnd = 0;  ///< where the descriptor area starts: the payload's end
    size_t end = 0;      ///< the chunk's end
    bool found = false;
};

ScalChunk scal_chunk(const std::vector<uint8_t>& b) {
    ScalChunk out;
    const castlemist::core::Bytes by(b);
    for (const castlemist::core::PackfileChunk& c : castlemist::core::chunks(b)) {
        if (std::memcmp(c.name, "scal", 4) != 0) continue;
        out.found = true;
        out.root = c.root;
        out.end = std::min(b.size(), c.offset + 8 + size_t(c.size));
        out.dataEnd = out.end;
        const uint32_t desc = by.has(c.offset + 12, 4) ? by.u32(c.offset + 12) : 0;
        const size_t at = c.root + size_t(desc);
        if (desc && at >= out.root && at <= out.end) out.dataEnd = at;
        break;
    }
    return out;
}

/// The N of the root type name "PackCompositeBoneScaleV<N>\0" in the scal chunk's
/// descriptor area [dataEnd, end); -1 when the chunk has no descriptor area or it
/// names no such type. No byte outside the chunk is read.
int bone_scale_version(const std::vector<uint8_t>& b, const ScalChunk& c) {
    static constexpr std::string_view kName = "PackCompositeBoneScaleV";
    if (c.dataEnd >= c.end) return -1;
    const std::string_view area(reinterpret_cast<const char*>(b.data()) + c.dataEnd, c.end - c.dataEnd);
    for (size_t at = area.find(kName); at != std::string_view::npos; at = area.find(kName, at + 1)) {
        if (at && area[at - 1] != '\0') continue;  // a whole name, not the tail of another
        size_t p = at + kName.size();
        int v = 0, digits = 0;
        while (p < area.size() && area[p] >= '0' && area[p] <= '9' && digits < 4) v = v * 10 + (area[p++] - '0'), ++digits;
        if (digits && p < area.size() && area[p] == '\0') return v;
    }
    return -1;
}

constexpr size_t kParamSize = 53;  // name u64, flags u8, max f32, min f32, rotate/scale/translate float3 (packed)

} // namespace

BoneScaleDoc read_bone_scales(const std::vector<uint8_t>& bone) {
    BoneScaleDoc out;
    namespace core = castlemist::core;
    if (!core::is_packfile(bone, "bone")) {
        out.error = "Not a bone scale file.";
        return out;
    }
    core::PackfileReader r;
    size_t root = 0;
    const ScalChunk chunk = scal_chunk(bone);
    if (!chunk.found || !core::open_chunk(bone, "scal", r, root)) {
        out.error = "This file has no scal chunk.";
        return out;
    }
    out.version = bone_scale_version(bone, chunk);
    // V11: the region has no name and the root no morph weights. V12, V13: a morph
    // weight is {value, name}; V14 on: {name, value}. V19 is not in the template; its
    // own type list names the same fields in the same order as V20, and its data reads
    // as V20 does.
    if (out.version < 11 || out.version > 20) {
        out.error = out.version < 0 ? std::string("The file does not name its bone scale struct.")
                                    : "Bone scale version " + std::to_string(out.version) + " is not known.";
        return out;
    }
    const bool regionNames = out.version >= 12;
    const bool morphNameFirst = out.version >= 14;
    const size_t ap = r.array_ptr_size();
    const size_t regionSize = (regionNames ? 8 : 0) + 4 + ap;
    // Every table lies in the chunk's payload, between its root and its type names.
    const size_t n = chunk.dataEnd;
    const auto fits = [&](size_t at, size_t count, size_t size) {
        return at >= root && at <= n && count <= (n - at) / (size ? size : 1);
    };
    if (!fits(root, regionNames ? 2 : 1, ap)) {
        out.error = "The scal chunk is too short for its root.";
        return out;
    }
    const auto finite3 = [](const std::array<float, 3>& v) {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    };

    size_t regions = 0;
    const uint32_t nr = r.array(root, regions);
    if (nr && !fits(regions, nr, regionSize)) {
        out.error = "The body region table runs past the end of the scal chunk.";
        return out;
    }
    for (uint32_t i = 0; i < nr; ++i) {
        const size_t e = regions + i * regionSize;
        BoneScaleRegion g;
        size_t at = e;
        if (regionNames) g.name = r.bytes().u64(at), at += 8;
        g.value = r.f32(at);
        at += 4;
        size_t bones = 0;
        const uint32_t nb = r.array(at, bones);
        if (nb && !fits(bones, nb, kParamSize)) {
            out.error = "Region " + std::to_string(i + 1) + "'s bone table runs past the end of the scal chunk.";
            return out;
        }
        for (uint32_t k = 0; k < nb; ++k) {
            const size_t b = bones + k * kParamSize;
            BoneScaleBone p;
            p.name = r.bytes().u64(b);
            p.flags = r.u8(b + 8);
            p.max = r.f32(b + 9);
            p.min = r.f32(b + 13);
            for (int q = 0; q < 3; ++q) {
                p.rotate[q] = r.f32(b + 17 + 4 * q);
                p.scale[q] = r.f32(b + 29 + 4 * q);
                p.translate[q] = r.f32(b + 41 + 4 * q);
            }
            if (!std::isfinite(p.max) || !std::isfinite(p.min) || !finite3(p.rotate) || !finite3(p.scale) ||
                !finite3(p.translate)) {
                out.error = "Region " + std::to_string(i + 1) + ", bone " + std::to_string(k + 1) +
                            " holds a value that is not a number: the layout does not fit this file.";
                return out;
            }
            g.bones.push_back(p);
        }
        out.bones += g.bones.size();
        out.regions.push_back(std::move(g));
    }
    if (out.version >= 12) {
        size_t morphs = 0;
        const uint32_t nm = r.array(root + ap, morphs);
        if (nm && !fits(morphs, nm, 12)) {
            out.error = "The morph weight table runs past the end of the scal chunk.";
            return out;
        }
        for (uint32_t i = 0; i < nm; ++i) {
            const size_t e = morphs + i * 12;
            BoneScaleMorph m;
            m.name = r.bytes().u64(morphNameFirst ? e : e + 4);
            m.value = r.f32(morphNameFirst ? e + 8 : e);
            out.morphs.push_back(m);
        }
    }
    out.ok = true;
    return out;
}

} // namespace castlemist::extract
