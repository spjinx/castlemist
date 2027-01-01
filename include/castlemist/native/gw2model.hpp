// gw2model.hpp -- extract renderable geometry + material textures from a
// decompressed GW2 .modl packfile, driven by the same type registry the
// BinaryParser uses (templates/gw2_packfile.json).
//
// Path (verified against the registry + real models):
//   GEOM chunk -> ModelFileGeometryV1.meshes[] -> ModelMeshDataV66
//                   .materialIndex, .geometry -> ModelMeshGeometryV1
//                       .verts (ModelMeshVertexDataV1: vertexCount,
//                                mesh=PackVertexType{ fvf, vertices[byte] })
//                       .indices (ModelMeshIndexDataV1: indices[word])
//   MODL chunk -> ModelFileDataV*.permutations[0].materials[] ->
//                   ModelMaterialDataV*.textures[] -> ModelTextureDataV*.filename
//
// The FVF bitmask decode follows GW2_Vertex_FVF_Notes.md (GrFvf).
//
// The types it fills are in gw2model_types.hpp: include that one where no file is read.
#ifndef GW2MODEL_HPP
#define GW2MODEL_HPP

#include <functional>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "castlemist/core/tangent_frame.h"
#include "castlemist/native/amat_shader_stage.h"
#include "castlemist/native/bone_offset.hpp"
#include "castlemist/native/dxbc_ir.hpp"
#include "castlemist/native/gw2_reverb.hpp"
#include "castlemist/native/gw2model_types.hpp"

namespace castlemist::model {

using nlohmann::json;

// --------------------------------------------------------------------------
class Extractor {
public:
    Extractor(const std::vector<uint8_t>& data, const json& tpl)
        : d_(data.data()), n_(data.size()), tpl_(tpl) {
        if (n_ < 12 || d_[0] != 'P' || d_[1] != 'F') throw std::runtime_error("not a PF packfile");
        types_ = tpl_.contains("types") ? &tpl_["types"] : nullptr;
        if (!types_) throw std::runtime_error("template missing 'types'");
        uint16_t pfv = rd16(2);
        ptr_ = (pfv & 4) ? 8 : 4;
        char c[5] = {0};
        std::memcpy(c, d_ + 8, 4);
        container_ = c;
    }

    /// @param permutation token64 of the permutation (set of materials) to read; the first one
    ///        when the model has none of that name.
    Model extract(uint64_t permutation = 0) {
        Model m;
        beginModelBudget();
        size_t geom = findChunk("GEOM"), modl = findChunk("MODL");
        if (modl) parseMaterials(modl, m, permutation);
        if (geom) parseGeometry(geom, m);
        markFarCopies(m.meshes);
        try { if (modl) parseCloth(modl, m); } catch (const std::exception&) { /* cloth is optional */ }
        try { parseSkeleton(m); } catch (const std::exception&) { /* skeleton is optional */ }
        try { parseAnim(m); }     catch (const std::exception&) { /* animation is optional */ }
        try { parseEffects(m); }  catch (const std::exception&) { /* effects are optional */ }
        try { if (modl) parseLodOverride(modl, m); } catch (const std::exception&) { /* optional */ }
        try { if (modl) parseBoneOffsets(modl, m); } catch (const std::exception&) { m.boneOffsets.clear(); }
        m.gearSize = gearSizeOfBody(d_, n_);
        try {
            std::string root;
            size_t mc = findChunk("MODL", &root);
            size_t o; json f;
            if (mc && !root.empty() && fieldOffset(root, "soundScript", o, f)) m.soundScript = decodeFilenameAt(mc + o);
        } catch (const std::exception&) { /* optional */ }
        resolveBoneBindings(m);
        return m;
    }

    // Cloth pieces and the skeleton only (no GEOM, no materials): what the cloth census reads.
    Model extractCloth() {
        Model m;
        const size_t modl = findChunk("MODL");
        try { if (modl) parseCloth(modl, m); } catch (const std::exception&) { /* cloth is optional */ }
        try { parseSkeleton(m); } catch (const std::exception&) { /* skeleton is optional */ }
        resolveBoneBindings(m);
        return m;
    }

    // Effects and clips only (no geometry or materials): what the fx census reads.
    Model extractEffects() {
        Model m;
        beginModelBudget();
        try { parseAnim(m); }    catch (const std::exception&) { /* animation is optional */ }
        try { parseEffects(m); } catch (const std::exception&) { /* effects are optional */ }
        return m;
    }

    /// @brief An AMSP sound script (ScriptFileData, chunk "AMSP"): its metaSounds, trigger keys
    ///        and handler names, as stored (2026-10-25). present = false when this is no AMSP.
    SoundScript parseSoundScript() {
        SoundScript out;
        std::string root;
        size_t end = 0;
        size_t s = findChunk("AMSP", &root, nullptr, &end);
        if (!s || root.empty()) return out;
        ChunkScope scope(*this, s, end);
        out.present = true;
        size_t o; json f;
        // By the cached layout (fieldSlot): no template walk and no JSON copy a field.
        auto f32 = [&](const std::string& t, const char* n, size_t b, float def) -> float {
            const FieldSlot* fs = fieldSlot(t, n);
            return fs ? rdf(b + fs->off) : def;
        };
        auto u64 = [&](const std::string& t, const char* n, size_t b) -> uint64_t {
            const FieldSlot* fs = fieldSlot(t, n);
            return fs ? rd64(b + fs->off) : 0;
        };
        auto u32 = [&](const std::string& t, const char* n, size_t b, uint32_t def) -> uint32_t {
            const FieldSlot* fs = fieldSlot(t, n);
            return fs ? rd32(b + fs->off) : def;
        };
        auto u8 = [&](const std::string& t, const char* n, size_t b) -> uint8_t {
            const FieldSlot* fs = fieldSlot(t, n);
            return fs ? rd8(b + fs->off) : 0;
        };
        // an embedded struct field: its type and start (empty type if absent)
        auto sub = [&](const std::string& t, const char* n, size_t b, size_t& at) -> std::string {
            const FieldSlot* fs = fieldSlot(t, n);
            if (!fs) return std::string();
            at = b + fs->off;
            return fs->f->value("type", std::string());
        };
        // a ptr field: target type and start (0 if null)
        auto ptr = [&](const std::string& t, const char* n, size_t b, std::string& tt) -> size_t {
            const FieldSlot* fs = fieldSlot(t, n);
            if (!fs || !fs->f->contains("target") || !(*fs->f)["target"].is_object()) return 0;
            tt = (*fs->f)["target"].value("struct", std::string());
            return tt.empty() ? 0 : follow(b + fs->off);
        };
        // RangeData at `at`: max, min, and the byte the template names `min` again (the "Bias").
        auto rangeAt = [&](const std::string& rt, size_t at) -> SoundRange {
            SoundRange r;
            r.min = f32(rt, "min", at, 0);   // the first "min" is the float
            r.max = f32(rt, "max", at, 0);
            if (const FieldSlot* bs = fieldSlot(rt, "min", 1); bs && bs->f->value("kind", std::string()) == "byte") r.bias = rd8(at + bs->off);
            return r;
        };
        auto rangeB = [&](const std::string& t, const char* n, size_t b) -> SoundRange {
            size_t at = 0;
            std::string rt = sub(t, n, b, at);
            return rt.empty() ? SoundRange() : rangeAt(rt, at);
        };
        auto range = [&](const std::string& t, const char* n, size_t b, float mm[2], uint8_t* bias = nullptr) {
            const SoundRange r = rangeB(t, n, b);
            mm[0] = r.min;
            mm[1] = r.max;
            if (bias) *bias = r.bias;
        };
        auto param = [&](const std::string& t, const char* n, size_t b) -> SoundParam {
            SoundParam p;
            size_t at = 0;
            std::string pt = sub(t, n, b, at);
            if (pt.empty()) return p;
            p.value = f32(pt, "value", at, 0);
            p.type = u8(pt, "type", at);
            std::string rt;
            if (size_t r = ptr(pt, "randomParamData", at, rt)) {
                p.hasRandom = true;
                p.randomValue = rangeB(rt, "value", r);
                p.randomTime = rangeB(rt, "time", r);
                p.randomMin = p.randomValue.min;
                p.randomMax = p.randomValue.max;
            }
            std::string et;
            if (size_t e = ptr(pt, "envelopeData", at, et)) {
                p.hasEnvelope = true;
                if (fieldSlot(et, "inputType")) {
                    p.envelope.inputType = u8(et, "inputType", e);
                    p.envelope.inputParameter = u64(et, "inputParameter", e);
                } else {   // before version 30
                    p.envelope.legacy = true;
                    p.envelope.inputType = u8(et, "offsetType", e);
                    p.envelope.inputParameter = u64(et, "offsetParameter", e);
                }
                p.envelope.inputScale = f32(et, "inputScale", e, 1);
                p.envelope.inputOffset = f32(et, "inputOffset", e, 0);
                p.envelope.outputScale = f32(et, "outputScale", e, 1);
                p.envelope.outputOffset = f32(et, "outputOffset", e, 0);
                p.envelope.inputOffsetProperty = u64(et, "inputOffsetProperty", e);
                p.envelope.inputScaleProperty = u64(et, "inputScaleProperty", e);
                p.envelope.outputOffsetProperty = u64(et, "outputOffsetProperty", e);
                p.envelope.outputScaleProperty = u64(et, "outputScaleProperty", e);
                FieldArray pts = fieldArray(et, "envelopePoint", e);
                if (!spend(pts)) pts.n = 0;
                for (uint32_t k = 0; k < pts.n; ++k) {
                    size_t pe = pts.base + (size_t)k * pts.stride;
                    p.envelope.points.emplace_back(f32(pts.type, "offset", pe, 0), f32(pts.type, "value", pe, 0));
                }
            }
            return p;
        };
        auto has = [&](const std::string& t, const char* n) -> bool {
            return fieldSlot(t, n) != nullptr;
        };
        if (fieldOffset(root, "volume", o, f)) out.volume = rdf(s + o);
        out.reverbOverride = u64(root, "reverbOverride", s);
        out.snapshot = u64(root, "snapshot", s);
        if ((u32(root, "flags", s, 0) & 0x20) && u8(root, "interpolation", s) == 2) {
            out.joinMetres = f32(root, "radialLimit", s, 0);
            if (!std::isfinite(out.joinMetres) || out.joinMetres < 0) out.joinMetres = 0;
        }
        try {
            FieldArray ms = fieldArray(root, "metaSound", s);
            for (uint32_t i = 0; i < ms.n; ++i) {
                size_t e = ms.base + (size_t)i * ms.stride;
                const std::string& t = ms.type;
                MetaSound m;
                m.name = u64(t, "name", e);
                m.category = u64(t, "category", e);
                FieldArray fa = fieldArray(t, "fileName", e);
                if (!spend(fa)) fa.n = 0;
                for (uint32_t k = 0; k < fa.n; ++k) {
                    size_t fe = fa.base + (size_t)k * fa.stride;
                    SoundFile sf;
                    size_t fo; json fj;
                    if (fieldOffset(fa.type, "fileName", fo, fj)) sf.fileId = decodeFilenameAt(fe + fo);
                    sf.weight = f32(fa.type, "weight", fe, 1);
                    sf.volume = f32(fa.type, "volume", fe, 1);
                    sf.language = u64(fa.type, "language", fe);
                    sf.condition = u64(fa.type, "condition", fe);
                    sf.audioType = u8(fa.type, "audioType", fe);
                    sf.noteBase = u8(fa.type, "noteBase", fe);
                    sf.noteMin = u8(fa.type, "noteMin", fe);
                    sf.noteMax = u8(fa.type, "noteMax", fe);
                    if (sf.fileId) m.files.push_back(sf);
                }
                m.volume = param(t, "volume", e);
                m.pitch = param(t, "pitch", e);
                std::string at;
                if (size_t a = ptr(t, "attenuation", e, at)) {
                    m.hasAttenuation = true;
                    SoundAttenuation& A = m.attenuationData;
                    A.hasDoppler = has(at, "doppler");
                    A.doppler = f32(at, "doppler", a, 0);
                    for (int c = 0; c < kSoundCurveCount; ++c) {
                        A.has[c] = has(at, soundCurveField(c));
                        if (A.has[c]) A.curve[c] = param(at, soundCurveField(c), a);
                    }
                    A.hasCone = has(at, "coneInsideAngle");
                    A.coneInsideAngle = f32(at, "coneInsideAngle", a, 0);
                    A.coneOutsideAngle = f32(at, "coneOutsideAngle", a, 0);
                    A.coneOutsideVolume = f32(at, "coneOutsideVolume", a, 0);
                    m.attenuationVolume = A.curve[kCurveVolumeA];
                }
                m.fadeIn = f32(t, "fadeInTime", e, 0);
                m.fadeOut = f32(t, "fadeOutTime", e, 0);
                range(t, "playLength", e, m.playLength, &m.playLengthBias);
                range(t, "replayDelay", e, m.replayDelay, &m.replayDelayBias);
                range(t, "initialDelay", e, m.initialDelay, &m.initialDelayBias);
                m.loopCount = u32(t, "loopCount", e, 1);
                m.flags = u32(t, "flags", e, 0);
                m.loopMode = u8(t, "loopMode", e);
                m.playbackMode = u8(t, "playbackMode", e);
                m.fileIterateMode = u8(t, "fileIterateMode", e);
                m.hasOffsetBone = has(t, "offsetBone");
                m.offsetBone = u64(t, "offsetBone", e);
                m.positionMode = u8(t, "positionMode", e);
                {
                    size_t po; json pj;
                    if (fieldOffset(t, "positionOffset", po, pj) && pj.value("kind", std::string()) == "float3")
                        for (int k = 0; k < 3; ++k) m.positionOffset[k] = rdf(e + po + 4u * (unsigned)k);
                }
                m.positionOffsetAngle = rangeB(t, "positionOffsetAngle", e);
                m.positionRange = rangeB(t, "positionRange", e);
                m.hasChannelLimit = has(t, "channelMax");
                m.channelMax = u32(t, "channelMax", e, 0);
                m.channelFadeIn = f32(t, "channelFadeIn", e, 0);
                m.channelFadeOut = f32(t, "channelFadeOut", e, 0);
                m.channelMode = u8(t, "channelMode", e);
                m.channelPriority = u8(t, "channelPriority", e);
                m.musicPriority = u8(t, "musicPriority", e);
                m.repeatTimeFrom = u8(t, "repeatTimeFrom", e);
                m.startTimeOffset = rangeB(t, "startTimeOffset", e);
                m.repeatCount = rangeB(t, "repeatCount", e);
                m.repeatTime = rangeB(t, "repeatTime", e);
                m.hasReplayDelay = has(t, "replayDelay");
                m.endCue = u64(t, "endCue", e);
                m.playlistId = u64(t, "playlistId", e);
                m.endCueOffset = f32(t, "endCueOffset", e, 0);
                m.modelScaleSizeFactor = f32(t, "modelScaleSizeFactor", e, 0);
                m.pan = param(t, "pan", e);
                m.depth = param(t, "depth", e);
                m.pitchMS = param(t, "pitchMS", e);
                m.volumeMS = param(t, "volumeMS", e);
                {
                    size_t dof; json dj;
                    if (fieldOffset(t, "dsp", dof, dj) && dj.value("kind", std::string()) == "array_ptr") m.dspCount = rd32(e + dof);
                }
                out.sounds.push_back(std::move(m));
            }
        } catch (const std::exception&) {}
        try {
            FieldArray tk = fieldArray(root, "triggerKey", s);
            for (uint32_t i = 0; i < tk.n; ++i) {
                size_t e = tk.base + (size_t)i * tk.stride;
                SoundTrigger tr;
                tr.name = u64(tk.type, "name", e);
                FieldArray mk = fieldArray(tk.type, "triggerMarker", e);
                if (!spend(mk)) mk.n = 0;
                for (uint32_t k = 0; k < mk.n; ++k) {
                    size_t me = mk.base + (size_t)k * mk.stride;
                    SoundMarker sm;
                    sm.cue = u64(mk.type, "cue", me);
                    sm.time = f32(mk.type, "time", me, 0);
                    sm.type = u8(mk.type, "type", me);
                    sm.end = u64(mk.type, "end", me);
                    tr.markers.push_back(sm);
                }
                out.triggers.push_back(std::move(tr));
            }
        } catch (const std::exception&) {}
        try {
            FieldArray hd = fieldArray(root, "handler", s);
            for (uint32_t i = 0; i < hd.n; ++i) out.handlers.push_back(u64(hd.type, "name", hd.base + (size_t)i * hd.stride));
        } catch (const std::exception&) {}
        return out;
    }

    // One scattered zone instance: which model, and where it lands.
    //
    // `pos[2]` is the zone's own `zPos`; the caller replaces it with the sampled
    // terrain height when it has a heightfield (which is what the game does --
    // zone foliage sits ON the ground, not on a per-zone plane).
    struct MapZoneInst {
        uint32_t fileId = 0;
        float pos[3] = {0, 0, 0};
        float scale = 1.0f;
    };

    /// @brief One `modelArray` entry of a zone layer def, as stored
    ///        (docs/superpowers/specs/2026-10-16-world-foliage-design.md D2).
    struct Zon2LayerModel { uint32_t fileId = 0; float probability = 0; uint32_t flags = 0;
                            float hslOffset[3]{}; float zOffsets[2]{}; uint64_t permutation = 0; };
    /// @brief One `layerDefArray` entry; fields named as in the template (spec D2).
    struct Zon2Layer {
        uint8_t type = 0, width = 0, height = 0, radiusGround = 0, sortGroup = 0, tiling = 0, noise = 0;
        float scaleRange[2]{}, probability = 0, fadeRange[2]{}, rotRange[3][2]{}, hslRanges[4][2]{};
        float instanceScaleJitter = 0; uint32_t layerFlags = 0;
        uint32_t materialFileId = 0;                ///< the `materialname` filename
        std::vector<Zon2LayerModel> models;
        bool hasSubModel = false;                   ///< `subModel` (a ptr) is non-null
        Zon2LayerModel subModel;                    ///< as stored when hasSubModel
    };
    /// @brief One `pageTable.pageArray` entry of a zone def: ground cover painted on one 32 x 32-cell
    ///        chunk (1536 units a side), one byte per cell, never run-length coded
    ///        (docs/research/gw2-terrain-to-unity.md §1.3, "Painted pages").
    struct Zon2Page { uint32_t chunk[2]{}; uint8_t seed = 0; std::vector<uint8_t> flags; };
    /// @brief One `zoneDefArray` entry: its `token`, layer defs and painted pages.
    struct Zon2Def { uint32_t token = 0; std::vector<Zon2Layer> layers; std::vector<Zon2Page> pages; };
    /// @brief One `encodeData` entry: row r's first cell is in pair `index`, `offset` cells into it
    ///        (Gw2-64.exe 0x140cd0410; 687 / 687 encoded zones, research note §1.3 2026-10-16).
    struct Zon2EncodeRow { uint16_t index = 0; uint8_t offset = 0; };
    /// @brief One `zoneArray` entry, as stored.
    struct Zon2Zone {
        uint32_t defToken = 0; int32_t vertRect[4]{}; uint8_t seed = 0; float range[2]{}, zPos = 0, waterHeight = 0;
        uint32_t zoneFlags = 0; uint16_t broadId = 0;
        std::vector<uint8_t> flags;                 ///< as stored: (count, value) pairs, or raw bytes without encodeData (walkZoneFlags)
        std::vector<Zon2EncodeRow> encodeData;
        std::vector<float> collideData;             ///< normalX, normalY, zPos triples
        std::vector<uint16_t> offsetData;
    };
    /// @brief The `zon2` chunk read by template name (spec D2).
    struct MapZon2 {
        bool present = false; uint16_t version = 0;
        float rect[4]{}; bool hasRect = false;      ///< parm rect, as parseMapZones reads it
        std::vector<Zon2Def> defs; std::vector<Zon2Zone> zones;
        std::vector<std::string> missingFields;     ///< "<struct>.<field>" the template version lacks (kept at defaults)
    };

    /// @brief The client's decode of a zone's `flags` (Gw2-64.exe 0x140cd0660 / 0x140cd0410,
    ///        ZnCompress.cpp; docs/research/gw2-terrain-to-unity.md §1.3, 2026-10-16): calls
    ///        fn(p, c, r, f) for every non-zero cell, in cell order, with p the cell index in
    ///        vertRect (row-major) and (c, r) = (vr[0] + p mod w, vr[1] + p / w).
    ///
    /// - With `encodeData`, `flags` is (count, value) run-length pairs: `count` cells of
    ///   `value`. (encodeData is only a per-row index into those pairs.) A trailing odd
    ///   byte is ignored.
    /// - Without `encodeData`, `flags` is one raw byte per cell.
    ///
    /// Cells past w * h are not visited. Nothing when w <= 0 or h <= 0. The phase-1 walk
    /// read the pairs as (skip, flag); its position was one past the run, so a one-cell
    /// run sat at its k - 1 (spec M2's "c - 1", U4).
    template <class F> static void walkZoneFlags(const Zon2Zone& z, F&& fn) {
        const int32_t w = z.vertRect[2] - z.vertRect[0], h = z.vertRect[3] - z.vertRect[1];
        if (w <= 0 || h <= 0) return;
        const uint64_t cells = uint64_t(w) * uint64_t(h);
        auto visit = [&](uint64_t p, uint8_t f) {
            fn((uint32_t)p, z.vertRect[0] + (int32_t)(p % (uint32_t)w), z.vertRect[1] + (int32_t)(p / (uint32_t)w), f);
        };
        if (z.encodeData.empty()) {
            for (uint64_t p = 0; p < cells && p < z.flags.size(); ++p)
                if (z.flags[p]) visit(p, z.flags[p]);
            return;
        }
        uint64_t p = 0;
        for (size_t i = 0; i + 1 < z.flags.size() && p < cells; i += 2) {
            const uint8_t n = z.flags[i], f = z.flags[i + 1];
            if (!f) { p += n; continue; }
            for (uint32_t k = 0; k < n && p < cells; ++k, ++p) visit(p, f);
        }
    }

    /// @brief Read `zon2` by template field name, version-agnostic: nested
    ///        struct names come from each field's own `element`, as parseHavok()
    ///        does (spec D2). A field the chunk's version lacks is named in
    ///        `missingFields` and keeps its default. An array that would run past
    ///        the file reads as empty.
    MapZon2 parseZon2() {
        MapZon2 out;
        std::string root; uint16_t ver = 0;
        const size_t z = findChunk("zon2", &root, &ver);
        if (!z || root.empty()) return out;
        out.present = true;
        out.version = ver;
        {
            std::string proot; uint16_t pver = 0;
            const size_t parm = findChunk("parm", &proot, &pver);
            size_t po; json pf;
            if (parm && !proot.empty() && fieldOffset(proot, "rect", po, pf)) {
                for (int k = 0; k < 4; ++k) out.rect[k] = rdf(parm + po + 4 * k);
                out.hasRect = true;
            }
        }

        // Each struct type's expected fields are checked once.
        std::vector<std::string> checked;
        auto expect = [&](const std::string& type, std::initializer_list<const char*> names) {
            if (type.empty() || std::find(checked.begin(), checked.end(), type) != checked.end()) return;
            checked.push_back(type);
            for (const char* n : names) {
                size_t o; json fj;
                if (!fieldOffset(type, n, o, fj)) out.missingFields.push_back(type + "." + n);
            }
        };
        // Field readers by name; a field the struct lacks reads nothing.
        auto at = [&](const std::string& t, const char* n, size_t e, size_t& p) {
            size_t o; json fj;
            if (!fieldOffset(t, n, o, fj)) return false;
            p = e + o;
            return true;
        };
        auto floats = [&](const std::string& t, const char* n, size_t e, float* dst, int count) {
            size_t p;
            if (at(t, n, e, p)) for (int k = 0; k < count; ++k) dst[k] = rdf(p + 4ull * k);
        };
        auto byteField = [&](const std::string& t, const char* n, size_t e, uint8_t& dst) {
            size_t p;
            if (at(t, n, e, p)) dst = rd8(p);
        };
        auto dwordField = [&](const std::string& t, const char* n, size_t e, uint32_t& dst) {
            size_t p;
            if (at(t, n, e, p)) dst = rd32(p);
        };

        expect(root, {"zoneDefArray", "zoneArray"});
        const FieldArray defs = fieldArray(root, "zoneDefArray", z);
        expect(defs.type, {"token", "layerDefArray"});
        out.defs.resize(defs.n);
        for (uint32_t i = 0; i < defs.n; ++i) {
            const size_t de = defs.base + (size_t)i * defs.stride;
            Zon2Def& d = out.defs[i];
            dwordField(defs.type, "token", de, d.token);
            const FieldArray layers = fieldArray(defs.type, "layerDefArray", de);
            const std::string& lt = layers.type;
            expect(lt, {"type", "width", "height", "radiusGround", "sortGroup", "tiling", "noise", "scaleRange",
                        "probability", "fadeRange", "rotRange", "hslRanges", "instanceScaleJitter", "layerFlags",
                        "materialname", "modelArray", "subModel"});
            d.layers.resize(layers.n);
            for (uint32_t li = 0; li < layers.n; ++li) {
                const size_t le = layers.base + (size_t)li * layers.stride;
                Zon2Layer& L = d.layers[li];
                byteField(lt, "type", le, L.type);
                byteField(lt, "width", le, L.width);
                byteField(lt, "height", le, L.height);
                byteField(lt, "radiusGround", le, L.radiusGround);
                byteField(lt, "sortGroup", le, L.sortGroup);
                byteField(lt, "tiling", le, L.tiling);
                byteField(lt, "noise", le, L.noise);
                floats(lt, "scaleRange", le, L.scaleRange, 2);
                floats(lt, "probability", le, &L.probability, 1);
                floats(lt, "fadeRange", le, L.fadeRange, 2);
                floats(lt, "rotRange", le, &L.rotRange[0][0], 6);
                floats(lt, "hslRanges", le, &L.hslRanges[0][0], 8);
                floats(lt, "instanceScaleJitter", le, &L.instanceScaleJitter, 1);
                dwordField(lt, "layerFlags", le, L.layerFlags);
                L.materialFileId = decodeFilename(lt, le, "materialname");
                const FieldArray models = fieldArray(lt, "modelArray", le);
                const std::string& mt = models.type;
                expect(mt, {"filename", "probability", "flags", "hslOffset", "zOffsets", "permutation"});
                auto readModel = [&](const std::string& t, size_t me, Zon2LayerModel& M) {
                    M.fileId = decodeFilename(t, me);
                    floats(t, "probability", me, &M.probability, 1);
                    dwordField(t, "flags", me, M.flags);
                    floats(t, "hslOffset", me, M.hslOffset, 3);
                    // `zOffsets` is byte[2] in the template; kept as the stored byte values.
                    size_t p;
                    if (at(t, "zOffsets", me, p)) for (int k = 0; k < 2; ++k) M.zOffsets[k] = (float)rd8(p + k);
                    if (at(t, "permutation", me, p)) M.permutation = rd64(p);
                };
                L.models.resize(models.n);
                for (uint32_t mi = 0; mi < models.n; ++mi)
                    readModel(mt, models.base + (size_t)mi * models.stride, L.models[mi]);
                // `subModel`: a ptr to one more model struct (Gw2-64.exe 0x140cbc210 reads it).
                {
                    size_t so; json sf;
                    if (fieldOffset(lt, "subModel", so, sf) && sf.value("kind", std::string()) == "ptr") {
                        const std::string st = ptrTargetStruct(sf);
                        const size_t sm = follow(le + so);
                        if (!st.empty() && sm && sm < n_) {
                            L.hasSubModel = true;
                            readModel(st, sm, L.subModel);
                        }
                    }
                }
            }
        }

        // The painted pages. A def without any has a null `pageTable`; old chunk versions have no such field.
        for (uint32_t i = 0; i < defs.n; ++i) {
            const size_t de = defs.base + (size_t)i * defs.stride;
            size_t to; json tf;
            if (!fieldOffset(defs.type, "pageTable", to, tf) || tf.value("kind", std::string()) != "ptr") break;
            const std::string tt = ptrTargetStruct(tf);
            const size_t te = follow(de + to);
            if (tt.empty() || !te || te >= n_) continue;
            const FieldArray pages = fieldArray(tt, "pageArray", te);
            expect(pages.type, {"flags", "chunkCoord", "seed"});
            out.defs[i].pages.resize(pages.n);
            for (uint32_t k = 0; k < pages.n; ++k) {
                const size_t pe = pages.base + (size_t)k * pages.stride;
                Zon2Page& P = out.defs[i].pages[k];
                size_t p;
                if (at(pages.type, "chunkCoord", pe, p)) for (int c = 0; c < 2; ++c) P.chunk[c] = rd32(p + 4ull * c);
                byteField(pages.type, "seed", pe, P.seed);
                const FieldArray fl = fieldArray(pages.type, "flags", pe);
                if (fl.stride == 1 && fl.n) P.flags.assign(d_ + fl.base, d_ + fl.base + fl.n);
            }
        }

        const FieldArray zones = fieldArray(root, "zoneArray", z);
        const std::string& zt = zones.type;
        expect(zt, {"defToken", "vertRect", "seed", "range", "zPos", "waterHeight", "zoneFlags", "broadId", "flags",
                    "encodeData", "collideData", "offsetData"});
        out.zones.resize(zones.n);
        for (uint32_t i = 0; i < zones.n; ++i) {
            const size_t e = zones.base + (size_t)i * zones.stride;
            Zon2Zone& Z = out.zones[i];
            dwordField(zt, "defToken", e, Z.defToken);
            size_t p;
            if (at(zt, "vertRect", e, p)) for (int k = 0; k < 4; ++k) Z.vertRect[k] = (int32_t)rd32(p + 4ull * k);
            byteField(zt, "seed", e, Z.seed);
            floats(zt, "range", e, Z.range, 2);
            floats(zt, "zPos", e, &Z.zPos, 1);
            floats(zt, "waterHeight", e, &Z.waterHeight, 1);
            dwordField(zt, "zoneFlags", e, Z.zoneFlags);
            if (at(zt, "broadId", e, p)) Z.broadId = rd16(p);

            const FieldArray fl = fieldArray(zt, "flags", e);
            if (fl.stride == 1 && fl.n) Z.flags.assign(d_ + fl.base, d_ + fl.base + fl.n);
            const FieldArray en = fieldArray(zt, "encodeData", e);
            expect(en.type, {"index", "offset"});
            Z.encodeData.resize(en.n);
            for (uint32_t k = 0; k < en.n; ++k) {
                const size_t ee = en.base + (size_t)k * en.stride;
                if (at(en.type, "index", ee, p)) Z.encodeData[k].index = rd16(p);
                byteField(en.type, "offset", ee, Z.encodeData[k].offset);
            }
            const FieldArray cd = fieldArray(zt, "collideData", e);
            expect(cd.type, {"normalX", "normalY", "zPos"});
            Z.collideData.resize(3ull * cd.n);
            for (uint32_t k = 0; k < cd.n; ++k) {
                const size_t ce = cd.base + (size_t)k * cd.stride;
                floats(cd.type, "normalX", ce, &Z.collideData[3ull * k], 1);
                floats(cd.type, "normalY", ce, &Z.collideData[3ull * k + 1], 1);
                floats(cd.type, "zPos", ce, &Z.collideData[3ull * k + 2], 1);
            }
            const FieldArray od = fieldArray(zt, "offsetData", e);
            if (od.stride == 2) {
                Z.offsetData.reserve(od.n);
                for (uint32_t k = 0; k < od.n; ++k) Z.offsetData.push_back(rd16(od.base + 2ull * k));
            }
        }
        return out;
    }

    /// @brief `zon2` -> the map's scattered zone placements (foliage, rocks, ground clutter).
    ///
    /// GW2 does not store a zone's instances as a list of transforms. A zone owns a
    /// rectangle of points on a fixed 48-unit grid (`vertRect`), and `flags[]` holds
    /// one byte per point, run-length coded as (count, value) pairs when the zone has
    /// `encodeData`. Each non-zero cell `f` is one placement (walkZoneFlags(), parseZon2()).
    ///
    /// Measured on Queensdale, Lion's Arch and Spirit Vale against the havk
    /// `zoneModels` colliders and the prp2 props
    /// (docs/superpowers/specs/2026-10-16-world-foliage-design.md M2-M3):
    /// - the position is the cell's vertex `(x0 + 48 * c, y0 + 48 * r)` from the
    ///   parm rect's south-west corner `(x0, y0)`, rows counting north (M2, with the
    ///   client decode of docs/research/gw2-terrain-to-unity.md §1.3, 2026-10-16;
    ///   the phase-1 walk's "c - 1" was its off-by-one run position);
    /// - the model is `layerDefArray[(f >> 4) - 1].modelArray[(f >> 1) & 7]` (M3).
    ///
    /// An earlier reader of ours used `modelArray[0]` and read the pairs as (skip, flag);
    /// both were wrong (M3, the research amendment). A placement whose layer or slot does
    /// not resolve, or whose model has no fileId, is skipped. The per-layer scatter
    /// (`scaleRange`, `rotRange`, `instanceScaleJitter`, `probability`, `noise`,
    /// bit 0 of `f`) is NOT reproduced: every instance is unrotated at scale 1, and
    /// `pos[2]` is the zone's `zPos` (spec D5, phase 2).
    std::vector<MapZoneInst> parseMapZones() {
        std::vector<MapZoneInst> out;
        const MapZon2 z = parseZon2();
        if (!z.present || !z.hasRect) return out;
        constexpr float kCell = 48.0f;   // map units per zone grid step (spec M2)
        std::unordered_map<uint32_t, const Zon2Def*> defs;
        for (const auto& d : z.defs) defs.emplace(d.token, &d);
        for (const auto& zone : z.zones) {
            auto it = defs.find(zone.defToken);
            if (it == defs.end()) continue;
            const Zon2Def& def = *it->second;
            walkZoneFlags(zone, [&](uint32_t, int32_t c, int32_t r, uint8_t f) {
                const uint32_t layer = f >> 4, slot = (f >> 1) & 7u;   // layer is 1-based
                if (layer == 0 || layer > def.layers.size()) return;
                const auto& models = def.layers[layer - 1].models;
                if (slot >= models.size() || !models[slot].fileId) return;
                MapZoneInst mz;
                mz.fileId = models[slot].fileId;
                mz.pos[0] = z.rect[0] + kCell * (float)c;
                mz.pos[1] = z.rect[1] + kCell * (float)r;
                mz.pos[2] = zone.zPos;
                out.push_back(mz);
            });
        }
        return out;
    }

    // Map collision: the Havok collision meshes (walls/floors/ramps) stored in the
    // `havk` chunk as plain vertex+index geometry, plus the real water level.
    struct MapCollision {
        bool present = false;
        float waterZ = 0; bool hasWater = false;
        std::vector<float> verts;      // x,y,z triples (Z-up, world space)
        std::vector<uint32_t> indices; // triangle list
        /// parseHavok() only: `surfaces` as stored, one word for the whole hull or one per triangle. An index
        /// into the surf chunk's attributeData, 0xFFFF = none (docs/research/gw2-sound-echo.md).
        std::vector<uint16_t> surfaces;
        /// @brief Sizes of the havk sub-arrays, reported by `gw2dat_cli map`.
        ///
        /// Kept because the placement arrays are what this parser still ignores
        /// (see the note in parseMapCollision): comparing `collisions` against
        /// `geometries`/`propModels` is how you tell whether a map's collision
        /// hulls are being resolved at all.
        std::vector<std::pair<std::string, uint32_t>> counts;
    };

    MapCollision parseMapCollision() {
        MapCollision out;
        std::string root; uint16_t ver = 0;
        size_t h = findChunk("havk", &root, &ver);
        if (!h || root.empty()) return out;
        size_t off; json f;
        if (fieldOffset(root, "waterSurfaceZ", off, f)) { out.waterZ = rdf(h + off); out.hasWater = true; }
        if (!fieldOffset(root, "collisions", off, f)) return out;
        std::string ct = f["element"].value("struct", std::string());
        int cs = typeSize(ct);
        uint32_t cn = 0; size_t cbase = arrayAt(h + off, cn);
        if (cn > 100000) cn = 100000;
        for (uint32_t i = 0; cbase && cs > 0 && i < cn; ++i) {
            size_t ce = cbase + (size_t)i * cs;
            size_t vo, io; json vf, iff;
            if (!fieldOffset(ct, "vertices", vo, vf) || !fieldOffset(ct, "indices", io, iff)) continue;
            uint32_t vn = 0; size_t vbase = arrayAt(ce + vo, vn);
            uint32_t in = 0; size_t ibase = arrayAt(ce + io, in);
            if (!vbase || !ibase || !vn || !in) continue;
            uint32_t voff = (uint32_t)(out.verts.size() / 3);
            for (uint32_t v = 0; v < vn; ++v) {
                out.verts.push_back(rdf(vbase + 12u * v));
                out.verts.push_back(rdf(vbase + 12u * v + 4));
                out.verts.push_back(rdf(vbase + 12u * v + 8));
            }
            for (uint32_t k = 0; k < in; ++k) out.indices.push_back(voff + rd16(ibase + 2u * k));
        }
        out.present = !out.verts.empty() && !out.indices.empty();

        // KNOWN INCOMPLETE: `collisions[]` holds LOCAL-space hulls, and the real
        // placements live in `obsModels[]` / `propModels[]` / `zoneModels[]`
        // (each: translate + rotate + scale + geometryIndex). None of that is
        // applied here, so every hull piles up around the origin -- on map 179282
        // the whole collision set comes out as a 35-unit blob on a 6144-unit map,
        // which is why the Collision layer toggle looks like it does nothing.
        // Resolving it needs the client's geometryIndex semantics: the arrays are
        // NOT parallel (179282 has 48 collisions but only 11 geometries).
        // parseHavok() below reads them for the world layer
        // (docs/research/gw2-world-frame.md §7); this reader is the old path's.
        for (const char* an : {"geometries", "obsModels", "propModels", "zoneModels"}) {
            size_t ao; json af;
            uint32_t n = 0;
            if (fieldOffset(root, an, ao, af)) arrayAt(h + ao, n);
            out.counts.push_back({an, n});
        }
        out.counts.push_back({"collisions", cn});
        return out;
    }

    /// @brief One havk collision placement (docs/research/gw2-world-frame.md §7):
    ///        an `obsModels`, `propModels` or `zoneModels` entry, as stored.
    struct HavokPlacement {
        uint32_t geometryIndex = 0;            ///< index into MapHavok::geometryAnimations
        float translate[3] = {}, rotate[3] = {};
        float scale = 1;                       ///< 1 where the struct has no `scale` (obsModels)
        std::string group;                     ///< "obs" | "prop" | "zone"
        bool hasSequence = false;              ///< the struct has a qword `sequence` (propModels)
        uint64_t sequence = 0;                 ///< `sequence` as stored: the animation it plays (§7.1)
        uint64_t token = 0;                    ///< propModels `token`, as stored: a prp2 prop's `guid` (§7.1); 0 elsewhere
    };

    /// @brief The `havk` chunk's hulls and placements, unresolved
    ///        (docs/research/gw2-world-frame.md §7). Indices are kept as stored;
    ///        world::build_collision range-checks them.
    struct MapHavok {
        bool present = false;                                  ///< the map has a havk chunk
        std::vector<MapCollision> hulls;                       ///< collisions[i] in hull-local space (verts, indices)
        std::vector<std::vector<uint32_t>> geometryAnimations; ///< geometries[i].animations[]
        std::vector<std::vector<uint32_t>> animationCollisions;///< animations[i].collisionIndices[]
        std::vector<uint64_t> animationSequences;              ///< animations[i].sequence (empty if no such field)
        std::vector<HavokPlacement> placements;                ///< obsModels, propModels, zoneModels, in that order
    };

    /// @brief Read `havk` by template field name, version-agnostic: nested
    ///        struct names come from each field's own `element`.
    ///
    /// Unlike parseMapCollision() this keeps one hull per `collisions[]` entry
    /// and reads the placement arrays, so the hulls can be placed. An array
    /// whose header would run past the file reads as empty.
    MapHavok parseHavok() {
        MapHavok out;
        std::string root; uint16_t ver = 0;
        const size_t h = findChunk("havk", &root, &ver);
        if (!h || root.empty()) return out;
        out.present = true;

        const FieldArray coll = fieldArray(root, "collisions", h);
        out.hulls.resize(coll.n);
        for (uint32_t i = 0; i < coll.n; ++i) {
            const size_t e = coll.base + (size_t)i * coll.stride;
            MapCollision& hull = out.hulls[i];
            const FieldArray v = fieldArray(coll.type, "vertices", e);
            const FieldArray ix = fieldArray(coll.type, "indices", e);
            if (v.stride == 12) {
                hull.verts.reserve(3ull * v.n);
                for (uint32_t k = 0; k < 3 * v.n; ++k) hull.verts.push_back(rdf(v.base + 4ull * k));
            }
            if (ix.stride == 2) {
                hull.indices.reserve(ix.n);
                for (uint32_t k = 0; k < ix.n; ++k) hull.indices.push_back(rd16(ix.base + 2ull * k));
            }
            const FieldArray sf = fieldArray(coll.type, "surfaces", e);
            if (sf.stride == 2) {
                hull.surfaces.reserve(sf.n);
                for (uint32_t k = 0; k < sf.n; ++k) hull.surfaces.push_back(rd16(sf.base + 2ull * k));
            }
            hull.present = !hull.verts.empty() && !hull.indices.empty();
        }

        // A dword array field of each element of `arr`, one list per element.
        auto dwordLists = [&](const FieldArray& arr, const char* name, std::vector<std::vector<uint32_t>>& lists) {
            lists.resize(arr.n);
            for (uint32_t i = 0; i < arr.n; ++i) {
                const FieldArray a = fieldArray(arr.type, name, arr.base + (size_t)i * arr.stride);
                if (a.stride != 4) continue;
                lists[i].reserve(a.n);
                for (uint32_t k = 0; k < a.n; ++k) lists[i].push_back(rd32(a.base + 4ull * k));
            }
        };
        dwordLists(fieldArray(root, "geometries", h), "animations", out.geometryAnimations);
        const FieldArray anims = fieldArray(root, "animations", h);
        dwordLists(anims, "collisionIndices", out.animationCollisions);
        // A qword field `name` of struct `type`: its offset, or false.
        auto qwordField = [&](const std::string& type, const char* name, size_t& o) {
            json fj;
            return fieldOffset(type, name, o, fj) && fj.value("kind", std::string()) == "qword";
        };
        size_t oSeq = 0;
        if (qwordField(anims.type, "sequence", oSeq)) {
            out.animationSequences.reserve(anims.n);
            for (uint32_t i = 0; i < anims.n; ++i)
                out.animationSequences.push_back(rd64(anims.base + (size_t)i * anims.stride + oSeq));
        }

        for (const auto& [arrayName, group] : {std::pair<const char*, const char*>{"obsModels", "obs"},
                                               {"propModels", "prop"}, {"zoneModels", "zone"}}) {
            const FieldArray m = fieldArray(root, arrayName, h);
            size_t oT = 0, oR = 0, oS = 0, oG = 0, oQ = 0, oK = 0; json fj;
            const bool hQ = qwordField(m.type, "sequence", oQ), hK = qwordField(m.type, "token", oK);
            const bool hT = fieldOffset(m.type, "translate", oT, fj), hR = fieldOffset(m.type, "rotate", oR, fj),
                       hS = fieldOffset(m.type, "scale", oS, fj), hG = fieldOffset(m.type, "geometryIndex", oG, fj);
            if (!hG) continue;
            out.placements.reserve(out.placements.size() + m.n);
            for (uint32_t i = 0; i < m.n; ++i) {
                const size_t e = m.base + (size_t)i * m.stride;
                HavokPlacement p;
                p.group = group;
                p.geometryIndex = rd32(e + oG);
                for (int k = 0; k < 3; ++k) {
                    if (hT) p.translate[k] = rdf(e + oT + 4 * k);
                    if (hR) p.rotate[k] = rdf(e + oR + 4 * k);
                }
                if (hS) p.scale = rdf(e + oS);
                if (hQ) { p.hasSequence = true; p.sequence = rd64(e + oQ); }
                if (hK) p.token = rd64(e + oK);
                out.placements.push_back(std::move(p));
            }
        }
        return out;
    }

    /// @brief A `lght` flicker curve (PackMapCurve*), as stored.
    struct MapLightCurve {
        float gust = 0, gustFreq = 0, noise = 0, phase = 0, offset = 0, amplitude = 0;
        uint32_t curveType = 0;
    };
    /// @brief One `lght` point or spot light (PackMapLight* / PackMapSpotLight*), as stored:
    ///        map space, colour bytes in file order, distances in map units.
    struct MapPointLight {
        float position[3] = {};
        uint8_t color[3] = {};
        float intensity = 0, nearDistance = 0, farDistance = 0;
        uint32_t flags = 0;
        bool spot = false;
        float direction[3] = {}, upDirection[3] = {};
        float innerAngle = 0, outerAngle = 0;           ///< as stored (spot)
        uint64_t group = 0;                             ///< its light group's guid
        int curve = -1;                                 ///< index into MapLights::curves of its group's first curve
        // WP07: the rest of the record, as stored.
        int groupIndex = -1;                            ///< index into MapLights::groups
        uint32_t textureFile = 0;                       ///< spot `textureName` (fileId, 0 = none)
        uint32_t shadowFile = 0;                        ///< spot `shadowData->shadowFilename` (fileId, 0 = none)
        /// spot `lodData[2]` (PackMapSpotLod*), as stored; meaning UNPROVEN.
        struct Lod { float distance = 0; uint32_t flags = 0, lightFlags = 0; uint8_t color[3] = {};
                     float intensity = 0, nearDist = 0, farDist = 0, innerAngle = 0, outerAngle = 0; };
        std::vector<Lod> lods;
    };
    /// @brief A `lght` point or spot light group (WP07): its guid (the key `laye` lights[] names),
    ///        broadId, its curves (a range of MapLights::curves) and its lights.
    struct MapLightGroup {
        uint64_t guid = 0;
        bool spot = false;
        uint32_t broadId = 0;
        int firstCurve = -1, curveCount = 0;
        uint32_t lights = 0;
    };
    /// @brief One `lght` portal light (PackMapPortalLight*), as stored (WP07; meaning UNPROVEN).
    struct MapPortalLight {
        uint64_t guid = 0;
        uint32_t broadId = 0;
        std::vector<float> points;                      ///< x,y,z triples, map space
        struct Data { float fadeCamera = 0, fadeLight = 0, lighten = 0, darken = 0; };
        std::vector<Data> data;
    };
    /// @brief One `lght` volume light (PackMapVolumeLight*), as stored (WP07; meaning UNPROVEN).
    ///        The images' pixel bytes are not kept (only their size).
    struct MapVolumeLight {
        uint64_t guid = 0;
        std::string name;
        float position[3] = {}, extents[3] = {}, rotation[3] = {};
        float intensities[2] = {}, pack[4] = {};
        uint32_t flags = 0, broadId = 0;
        std::vector<float> floodPoints;                 ///< x,y,z triples, map space
        struct Image { uint32_t file = 0; uint32_t dims[2] = {0, 0}; uint32_t format = 0; uint32_t bytes = 0; };
        std::vector<Image> images;
    };
    /// @brief The map's `lght` chunk (2026-10-25): point and spot lights by group, each group
    ///        with its flicker curves. Portal and volume lights are counted, not read.
    struct MapLights {
        bool present = false;
        std::vector<MapPointLight> lights;
        std::vector<MapLightCurve> curves;
        uint32_t portalLights = 0, volumeLights = 0;
        std::vector<MapLightGroup> groups;              ///< WP07: point groups, then spot groups
        std::vector<MapPortalLight> portals;            ///< WP07
        std::vector<MapVolumeLight> volumes;            ///< WP07
        uint32_t maxBroadId = 0, maxLightVsConstants = 0;   ///< WP07, as stored
    };

    /// @brief The map's `laye` chunk (PackMapLayers*, 2026-10-25): the layer ids of props (by prp2
    ///        guid) and of light groups (by lght group guid), and each layer's id and metaData
    ///        (dword4s), as stored. What a layer means (a festival, a story state) is not in it.
    struct MapLayers {
        bool present = false;
        std::vector<std::pair<uint64_t, std::vector<uint32_t>>> props, lights;
        struct Layer { uint32_t id = 0; std::vector<std::array<uint32_t, 4>> meta; };
        std::vector<Layer> layers;
    };

    MapLayers parseMapLayers() {
        MapLayers out;
        std::string root; uint16_t ver = 0;
        const size_t h = findChunk("laye", &root, &ver);
        if (!h || root.empty()) return out;
        out.present = true;
        json fj;
        for (const auto& [name, dst] : {std::pair<const char*, std::vector<std::pair<uint64_t, std::vector<uint32_t>>>*>{"props", &out.props},
                                        {"lights", &out.lights}}) {
            const FieldArray a = fieldArray(root, name, h);
            size_t oG = 0;
            const bool hG = fieldOffset(a.type, "guid", oG, fj);
            for (uint32_t i = 0; i < a.n && i < 1000000; ++i) {
                const size_t e = a.base + (size_t)i * a.stride;
                const FieldArray ids = fieldArray(a.type, "layerIds", e);
                std::vector<uint32_t> v;
                for (uint32_t k = 0; ids.stride == 4 && k < ids.n && k < 256; ++k) v.push_back(rd32(ids.base + 4ull * k));
                dst->emplace_back(hG ? rd64(e + oG) : 0, std::move(v));
            }
        }
        const FieldArray ls = fieldArray(root, "layers", h);
        size_t oId = 0;
        const bool hId = fieldOffset(ls.type, "layerId", oId, fj);
        for (uint32_t i = 0; i < ls.n && i < 100000; ++i) {
            const size_t e = ls.base + (size_t)i * ls.stride;
            MapLayers::Layer L;
            if (hId) L.id = rd32(e + oId);
            const FieldArray md = fieldArray(ls.type, "metaData", e);
            for (uint32_t k = 0; md.stride == 16 && k < md.n && k < 256; ++k)
                L.meta.push_back({rd32(md.base + 16ull * k), rd32(md.base + 16ull * k + 4), rd32(md.base + 16ull * k + 8), rd32(md.base + 16ull * k + 12)});
            out.layers.push_back(std::move(L));
        }
        return out;
    }

    MapLights parseMapLights() {
        MapLights out;
        std::string root; uint16_t ver = 0;
        const size_t h = findChunk("lght", &root, &ver);
        if (!h || root.empty()) return out;
        out.present = true;
        out.portalLights = fieldArray(root, "portalLights", h).n;
        out.volumeLights = fieldArray(root, "volumeLights", h).n;
        auto f3 = [&](size_t p, float v[3]) { for (int k = 0; k < 3; ++k) v[k] = rdf(p + 4ull * k); };
        // A word / dword field by name (0 when absent).
        auto rdWordOrDword = [&](const std::string& t, const char* name, size_t base) -> uint32_t {
            size_t o; json wf;
            if (!fieldOffset(t, name, o, wf)) return 0;
            const std::string k = wf.value("kind", std::string());
            return k == "word" ? rd16(base + o) : k == "dword" ? rd32(base + o) : 0;
        };
        out.maxBroadId = rdWordOrDword(root, "maxBroadId", h);
        out.maxLightVsConstants = rdWordOrDword(root, "maxLightVsConstants", h);
        auto qword = [&](const std::string& t, const char* name, size_t base) -> uint64_t {
            size_t o; json qf;
            return fieldOffset(t, name, o, qf) && qf.value("kind", std::string()) == "qword" ? rd64(base + o) : 0;
        };
        auto float3s = [&](const std::string& t, const char* name, size_t base, std::vector<float>& dst) {
            const FieldArray a = fieldArray(t, name, base);
            if (a.stride == 12)
                for (uint32_t k = 0; k < 3 * a.n && k < 3000000; ++k) dst.push_back(rdf(a.base + 4ull * k));
        };
        {   // WP07: portal lights, as stored
            const FieldArray pl = fieldArray(root, "portalLights", h);
            for (uint32_t i = 0; i < pl.n && i < 100000; ++i) {
                const size_t e = pl.base + (size_t)i * pl.stride;
                MapPortalLight P;
                P.guid = qword(pl.type, "guid", e);
                P.broadId = rdWordOrDword(pl.type, "broadId", e);
                float3s(pl.type, "points", e, P.points);
                const FieldArray pd = fieldArray(pl.type, "portalData", e);
                for (uint32_t k = 0; k < pd.n && k < 4096; ++k) {
                    const size_t de = pd.base + (size_t)k * pd.stride;
                    P.data.push_back({rdFloat1(pd.type, "fadeCamera", de), rdFloat1(pd.type, "fadeLight", de),
                                      rdFloat1(pd.type, "lighten", de), rdFloat1(pd.type, "darken", de)});
                }
                out.portals.push_back(std::move(P));
            }
        }
        {   // WP07: volume lights, as stored (image pixels not kept)
            const FieldArray vl = fieldArray(root, "volumeLights", h);
            for (uint32_t i = 0; i < vl.n && i < 100000; ++i) {
                const size_t e = vl.base + (size_t)i * vl.stride;
                MapVolumeLight V;
                V.guid = qword(vl.type, "guid", e);
                size_t o; json vf;
                if (fieldOffset(vl.type, "name", o, vf) && vf.value("kind", std::string()) == "wchar_ptr")
                    V.name = readWString(follow(e + o));
                if (fieldOffset(vl.type, "position", o, vf)) f3(e + o, V.position);
                if (fieldOffset(vl.type, "extents", o, vf)) f3(e + o, V.extents);
                if (fieldOffset(vl.type, "rotation", o, vf)) f3(e + o, V.rotation);
                if (fieldOffset(vl.type, "intensities", o, vf)) { V.intensities[0] = rdf(e + o); V.intensities[1] = rdf(e + o + 4); }
                if (fieldOffset(vl.type, "pack", o, vf)) for (int k = 0; k < 4; ++k) V.pack[k] = rdf(e + o + 4 * k);
                V.flags = rdWordOrDword(vl.type, "flags", e);
                V.broadId = rdWordOrDword(vl.type, "broadId", e);
                float3s(vl.type, "floodPoints", e, V.floodPoints);
                const FieldArray im = fieldArray(vl.type, "images", e);
                for (uint32_t k = 0; k < im.n && k < 4096; ++k) {
                    const size_t ie = im.base + (size_t)k * im.stride;
                    MapVolumeLight::Image I;
                    if (fieldOffset(im.type, "filename", o, vf) && vf.value("kind", std::string()) == "filename")
                        I.file = decodeFilenameAt(ie + o);
                    if (fieldOffset(im.type, "dims", o, vf)) { I.dims[0] = rd32(ie + o); I.dims[1] = rd32(ie + o + 4); }
                    I.format = rdWordOrDword(im.type, "format", ie);
                    {   // the pixel array's length only (byte elements; fieldArray needs a known stride)
                        size_t io; json ij;
                        if (fieldOffset(im.type, "image", io, ij) && ij.value("kind", std::string()) == "array_ptr")
                            I.bytes = rd32(ie + io);
                    }
                    V.images.push_back(I);
                }
                out.volumes.push_back(std::move(V));
            }
        }
        for (const auto& [arrayName, spot] : {std::pair<const char*, bool>{"pointLights", false}, {"spotLights", true}}) {
            const FieldArray groups = fieldArray(root, arrayName, h);
            size_t oGuid = 0; json fj;
            const bool hGuid = fieldOffset(groups.type, "guid", oGuid, fj);
            for (uint32_t g = 0; g < groups.n && g < 100000; ++g) {
                const size_t ge = groups.base + (size_t)g * groups.stride;
                const int firstCurve = int(out.curves.size());
                MapLightGroup G;
                G.guid = hGuid ? rd64(ge + oGuid) : 0;
                G.spot = spot;
                G.broadId = rdWordOrDword(groups.type, "broadId", ge);
                const FieldArray cs = fieldArray(groups.type, "curves", ge);
                for (uint32_t c = 0; c < cs.n && c < 64; ++c) {
                    const size_t ce = cs.base + (size_t)c * cs.stride;
                    MapLightCurve k;
                    k.gust = rdFloat1(cs.type, "gust", ce);
                    k.gustFreq = rdFloat1(cs.type, "gustFreq", ce);
                    k.noise = rdFloat1(cs.type, "noise", ce);
                    k.phase = rdFloat1(cs.type, "phase", ce);
                    k.offset = rdFloat1(cs.type, "offset", ce);
                    k.amplitude = rdFloat1(cs.type, "amplitude", ce);
                    size_t o;
                    if (fieldOffset(cs.type, "curveType", o, fj)) k.curveType = rd32(ce + o);
                    out.curves.push_back(k);
                }
                const FieldArray ls = fieldArray(groups.type, "lights", ge);
                G.firstCurve = cs.n ? firstCurve : -1;
                G.curveCount = int(out.curves.size()) - firstCurve;
                G.lights = ls.n;
                const int groupIndex = int(out.groups.size());
                out.groups.push_back(G);
                for (uint32_t i = 0; i < ls.n && i < 100000; ++i) {
                    const size_t e = ls.base + (size_t)i * ls.stride;
                    MapPointLight L;
                    L.spot = spot;
                    L.group = hGuid ? rd64(ge + oGuid) : 0;
                    L.groupIndex = groupIndex;
                    L.curve = cs.n ? firstCurve : -1;
                    size_t o;
                    if (fieldOffset(ls.type, "position", o, fj)) f3(e + o, L.position);
                    if (fieldOffset(ls.type, "color", o, fj)) for (int k = 0; k < 3; ++k) L.color[k] = rd8(e + o + k);
                    L.intensity = rdFloat1(ls.type, "intensity", e);
                    L.nearDistance = rdFloat1(ls.type, "nearDistance", e);
                    L.farDistance = rdFloat1(ls.type, "farDistance", e);
                    if (fieldOffset(ls.type, "flags", o, fj)) L.flags = rd32(e + o);
                    if (spot) {
                        if (fieldOffset(ls.type, "direction", o, fj)) f3(e + o, L.direction);
                        if (fieldOffset(ls.type, "upDirection", o, fj)) f3(e + o, L.upDirection);
                        L.innerAngle = rdFloat1(ls.type, "innerAngle", e);
                        L.outerAngle = rdFloat1(ls.type, "outerAngle", e);
                        // WP07: the spot's texture, shadow file and LOD records, as stored.
                        if (fieldOffset(ls.type, "textureName", o, fj) && fj.value("kind", std::string()) == "filename")
                            L.textureFile = decodeFilenameAt(e + o);
                        if (fieldOffset(ls.type, "shadowData", o, fj) && fj.value("kind", std::string()) == "ptr" &&
                            fj.contains("target") && fj["target"].is_object()) {
                            const std::string st = fj["target"].value("struct", std::string());
                            const size_t sp = follow(e + o);
                            size_t so; json sf;
                            if (sp && fieldOffset(st, "shadowFilename", so, sf)) L.shadowFile = decodeFilenameAt(sp + so);
                        }
                        if (fieldOffset(ls.type, "lodData", o, fj) && fj.value("kind", std::string()) == "array" &&
                            fj.contains("element") && fj["element"].is_object()) {
                            const std::string lt = fj["element"].value("struct", std::string());
                            const int lsz = typeSize(lt), cnt = fj.value("count", 0);
                            for (int k = 0; lsz > 0 && k < cnt && k < 16; ++k) {
                                const size_t le = e + o + (size_t)k * lsz;
                                MapPointLight::Lod d;
                                d.distance = rdFloat1(lt, "distance", le);
                                d.flags = rdWordOrDword(lt, "flags", le);
                                d.lightFlags = rdWordOrDword(lt, "lightFlags", le);
                                size_t co; json cf;
                                if (fieldOffset(lt, "color", co, cf)) for (int c = 0; c < 3; ++c) d.color[c] = rd8(le + co + c);
                                d.intensity = rdFloat1(lt, "intensity", le);
                                d.nearDist = rdFloat1(lt, "nearDist", le);
                                d.farDist = rdFloat1(lt, "farDist", le);
                                d.innerAngle = rdFloat1(lt, "innerAngle", le);
                                d.outerAngle = rdFloat1(lt, "outerAngle", le);
                                L.lods.push_back(d);
                            }
                        }
                    }
                    out.lights.push_back(L);
                }
            }
        }
        return out;
    }

    /// @brief The map's `cube` chunk (PackMapCubeMapV*, WP07): the map's own cubemap samples and the
    ///        params array, as stored. Field meaning beyond the names is UNPROVEN; samples and params
    ///        are kept as two arrays (how a sample picks its params is not read).
    struct MapCubeMaps {
        bool present = false;                  ///< the map has a cube chunk with a template root
        uint16_t version = 0;
        struct Sample {
            float position[3] = {};            ///< map space
            /// fileIds (0 = none): day/night x default/script x normal/hiRes, the `filename*` fields
            uint32_t dayDefault = 0, nightDefault = 0, dayScript = 0, nightScript = 0;
            uint32_t dayDefaultHiRes = 0, nightDefaultHiRes = 0, dayScriptHiRes = 0, nightScriptHiRes = 0;
            uint64_t envId = 0;                ///< `envID` as stored
        };
        struct Params {
            uint32_t modulateColor = 0;        ///< dword as stored (byte order UNPROVEN)
            float brightness = 0, contrast = 0;
            uint32_t blurPasses = 0;
            std::string envVolume;             ///< `envVolume` wchar string
        };
        std::vector<Sample> samples;
        std::vector<Params> params;
    };

    MapCubeMaps parseMapCubeMaps() {
        MapCubeMaps out;
        std::string root; uint16_t ver = 0;
        const size_t c = findChunk("cube", &root, &ver);
        if (!c || root.empty()) return out;
        out.present = true;
        out.version = ver;
        json fj;
        auto file = [&](const std::string& t, const char* name, size_t base) -> uint32_t {
            size_t o;
            return fieldOffset(t, name, o, fj) && fj.value("kind", std::string()) == "filename" ? decodeFilenameAt(base + o) : 0;
        };
        const FieldArray sa = fieldArray(root, "sampleArray", c);
        for (uint32_t i = 0; i < sa.n && i < 100000; ++i) {
            const size_t e = sa.base + (size_t)i * sa.stride;
            MapCubeMaps::Sample s;
            size_t o;
            if (fieldOffset(sa.type, "position", o, fj) && fj.value("kind", std::string()) == "float3")
                for (int k = 0; k < 3; ++k) s.position[k] = rdf(e + o + 4 * k);
            s.dayDefault = file(sa.type, "filenameDayDefault", e);
            s.nightDefault = file(sa.type, "filenameNightDefault", e);
            s.dayScript = file(sa.type, "filenameDayScript", e);
            s.nightScript = file(sa.type, "filenameNightScript", e);
            s.dayDefaultHiRes = file(sa.type, "filenameDayDefaultHiRes", e);
            s.nightDefaultHiRes = file(sa.type, "filenameNightDefaultHiRes", e);
            s.dayScriptHiRes = file(sa.type, "filenameDayScriptHiRes", e);
            s.nightScriptHiRes = file(sa.type, "filenameNightScriptHiRes", e);
            if (fieldOffset(sa.type, "envID", o, fj) && fj.value("kind", std::string()) == "qword") s.envId = rd64(e + o);
            out.samples.push_back(s);
        }
        const FieldArray pa = fieldArray(root, "paramsArray", c);
        for (uint32_t i = 0; i < pa.n && i < 100000; ++i) {
            const size_t e = pa.base + (size_t)i * pa.stride;
            MapCubeMaps::Params p;
            p.modulateColor = rdDword(pa.type, "modulateColor", e);
            p.brightness = rdFloat1(pa.type, "brightness", e);
            p.contrast = rdFloat1(pa.type, "contrast", e);
            p.blurPasses = rdDword(pa.type, "blurPasses", e);
            size_t o;
            if (fieldOffset(pa.type, "envVolume", o, fj) && fj.value("kind", std::string()) == "wchar_ptr")
                p.envVolume = readWString(follow(e + o));
            out.params.push_back(std::move(p));
        }
        return out;
    }

    // ---- WP13: the map chunks dcal, msn, area, audi, surf and the env spawn lists, read by template name, as
    //      stored. Every meaning beyond the field names is UNPROVEN (docs/research/gw2-map-audio.md). ----

    /// @brief A filename array (array_ptr of `filename`): the fileIds (0 = a null entry), at most @p cap.
    std::vector<uint32_t> filenameArray(const std::string& t, const char* name, size_t base, uint32_t cap = 4096) {
        std::vector<uint32_t> out;
        size_t o; json fj;
        if (!fieldOffset(t, name, o, fj) || fj.value("kind", std::string()) != "array_ptr") return out;
        uint32_t n = 0;
        const size_t a = arrayAt(base + o, n);
        if (!a || (uint64_t)a + (uint64_t)n * ptr_ > n_) return out;
        for (uint32_t k = 0; k < n && k < cap; ++k) out.push_back(decodeFilenameAt(a + (size_t)k * ptr_));
        return out;
    }
    /// @brief A `filename` field's fileId (0 when absent or null).
    uint32_t filenameField(const std::string& t, const char* name, size_t base) {
        size_t o; json fj;
        return fieldOffset(t, name, o, fj) && fj.value("kind", std::string()) == "filename" ? decodeFilenameAt(base + o) : 0;
    }
    /// @brief A float2 / float3 field by name into @p v (left unchanged when absent).
    void rdFloatN(const std::string& t, const char* name, size_t base, float* v, int n) const {
        size_t o; json fj;
        if (fieldOffset(t, name, o, fj)) for (int k = 0; k < n; ++k) v[k] = rdf(base + o + 4ull * k);
    }
    /// @brief A qword field by name (0 when absent).
    uint64_t rdQword(const std::string& t, const char* name, size_t base) const {
        size_t o; json fj;
        return fieldOffset(t, name, o, fj) && fj.value("kind", std::string()) == "qword" ? rd64(base + o) : 0;
    }
    /// @brief A byte field by name (0 when absent).
    uint8_t rdByteField(const std::string& t, const char* name, size_t base) const {
        size_t o; json fj;
        return fieldOffset(t, name, o, fj) && fj.value("kind", std::string()) == "byte" ? rd8(base + o) : 0;
    }
    /// @brief A wchar_ptr field by name ("" when absent or null).
    std::string rdWName(const std::string& t, const char* name, size_t base) const {
        size_t o; json fj;
        return fieldOffset(t, name, o, fj) && fj.value("kind", std::string()) == "wchar_ptr" ? readWString(follow(base + o)) : std::string();
    }

    /// @brief The `dcal` chunk (PackMapDecals*, WP13): the map's projected decals, as stored.
    struct MapDecals {
        bool present = false;
        uint16_t version = 0;
        struct Decal {
            float position[3] = {}, extents[3] = {}, rotation[3] = {};
            float uvScale0[2] = {1, 1}, uvOffset0[2] = {}, uvScale1[2] = {1, 1}, uvOffset1[2] = {}, gridSize[2] = {};
            uint32_t material = 0;                  ///< materialFilename (AMAT fileId)
            std::vector<uint32_t> textures;         ///< textureFilenames, in stored order
            uint32_t flags = 0;
            float animTranslation[2] = {}, animScaleRangeX[2] = {}, animScaleRangeY[2] = {}, animScaleSpeed[2] = {};
            float animRotation = 0, surfaceBias = 0;
            std::vector<std::pair<uint32_t, std::array<float, 4>>> constants;   ///< constantTokens[k], constantValues[k]
            std::vector<float> positions, normals;  ///< vertices[] position / normal (xyz each), as stored
            std::vector<uint16_t> indices;
            std::vector<uint64_t> propIds;
            uint8_t projection = 0;
            uint64_t surfaceId = 0, id = 0;
        };
        std::vector<Decal> decals;
    };

    MapDecals parseMapDecals() {
        MapDecals out;
        std::string root; uint16_t ver = 0;
        const size_t c = findChunk("dcal", &root, &ver);
        if (!c || root.empty()) return out;
        out.present = true;
        out.version = ver;
        const FieldArray da = fieldArray(root, "decals", c);
        for (uint32_t i = 0; i < da.n && i < 200000; ++i) {
            const size_t e = da.base + (size_t)i * da.stride;
            const std::string& t = da.type;
            MapDecals::Decal d;
            rdFloatN(t, "position", e, d.position, 3);
            rdFloatN(t, "extents", e, d.extents, 3);
            rdFloatN(t, "rotation", e, d.rotation, 3);
            rdFloatN(t, "textureScaleUV0", e, d.uvScale0, 2);
            rdFloatN(t, "textureOffsetUV0", e, d.uvOffset0, 2);
            rdFloatN(t, "textureScaleUV1", e, d.uvScale1, 2);
            rdFloatN(t, "textureOffsetUV1", e, d.uvOffset1, 2);
            rdFloatN(t, "gridSize", e, d.gridSize, 2);
            d.material = filenameField(t, "materialFilename", e);
            d.textures = filenameArray(t, "textureFilenames", e, 64);
            d.flags = rdDword(t, "flags", e);
            rdFloatN(t, "animTranslation", e, d.animTranslation, 2);
            rdFloatN(t, "animScaleRangeX", e, d.animScaleRangeX, 2);
            rdFloatN(t, "animScaleRangeY", e, d.animScaleRangeY, 2);
            rdFloatN(t, "animScaleSpeed", e, d.animScaleSpeed, 2);
            d.animRotation = rdFloat1(t, "animRotation", e);
            d.surfaceBias = rdFloat1(t, "surfaceBias", e);
            {
                const FieldArray tk = fieldArray(t, "constantTokens", e), tv = fieldArray(t, "constantValues", e);
                for (uint32_t k = 0; k < tk.n && k < tv.n && k < 256 && tk.stride == 4 && tv.stride == 16; ++k) {
                    std::array<float, 4> v{};
                    for (int q = 0; q < 4; ++q) v[q] = rdf(tv.base + 16ull * k + 4ull * q);
                    d.constants.emplace_back(rd32(tk.base + 4ull * k), v);
                }
            }
            {
                const FieldArray va = fieldArray(t, "vertices", e);
                size_t po = 0, no = 0; json fj;
                const bool hp = fieldOffset(va.type, "position", po, fj), hn = fieldOffset(va.type, "normal", no, fj);
                for (uint32_t k = 0; hp && k < va.n && k < 65536; ++k) {
                    const size_t ve = va.base + (size_t)k * va.stride;
                    for (int q = 0; q < 3; ++q) d.positions.push_back(rdf(ve + po + 4ull * q));
                    for (int q = 0; q < 3; ++q) d.normals.push_back(hn ? rdf(ve + no + 4ull * q) : 0.f);
                }
                const FieldArray ia = fieldArray(t, "indices", e);
                for (uint32_t k = 0; ia.stride == 2 && k < ia.n && k < 3u * 65536u; ++k) d.indices.push_back(rd16(ia.base + 2ull * k));
                const FieldArray pa = fieldArray(t, "propIds", e);
                for (uint32_t k = 0; pa.stride == 8 && k < pa.n && k < 4096; ++k) d.propIds.push_back(rd64(pa.base + 8ull * k));
            }
            d.projection = rdByteField(t, "projection", e);
            d.surfaceId = rdQword(t, "surfaceId", e);
            d.id = rdQword(t, "id", e);
            out.decals.push_back(std::move(d));
        }
        return out;
    }

    /// @brief The `msn` chunk (MapMission*, WP13): interestPoint[] {position, forward, description}, as stored.
    struct MapMission {
        bool present = false;
        uint16_t version = 0;
        struct Point { float position[3] = {}, forward[3] = {}; std::string description; };
        std::vector<Point> points;
    };

    MapMission parseMapMission() {
        MapMission out;
        std::string root; uint16_t ver = 0;
        const size_t c = findChunk("msn", &root, &ver);
        if (!c || root.empty()) return out;
        out.present = true;
        out.version = ver;
        const FieldArray pa = fieldArray(root, "interestPoint", c);
        for (uint32_t i = 0; i < pa.n && i < 100000; ++i) {
            const size_t e = pa.base + (size_t)i * pa.stride;
            MapMission::Point p;
            rdFloatN(pa.type, "position", e, p.position, 3);
            rdFloatN(pa.type, "forward", e, p.forward, 3);
            p.description = rdWName(pa.type, "description", e);
            out.points.push_back(std::move(p));
        }
        return out;
    }

    /// @brief The `area` chunk (PackMapAreas*, WP13): areas {token, type, floor, flags, polygon {points, height},
    ///        volume {portals, position, extents, pointInterior, pointExterior}} and areaTools, as stored.
    struct MapAreas {
        bool present = false;
        uint16_t version = 0;
        struct Portal { float position[3] = {}, extents[3] = {}, rotation[3] = {}; };
        struct Area {
            uint64_t token = 0; uint8_t type = 0, floor = 0; uint32_t flags = 0;
            std::vector<float> points;              ///< polygon.points, xyz triples
            float height = 0;                       ///< polygon.height
            std::vector<Portal> portals;            ///< volume.portals
            float position[3] = {}, extents[3] = {}, pointInterior[3] = {}, pointExterior[3] = {};   ///< volume.*
        };
        struct Tool { std::string annotation; float renderOffset = 0; };
        std::vector<Area> areas;
        std::vector<Tool> tools;
    };

    MapAreas parseMapAreas() {
        MapAreas out;
        std::string root; uint16_t ver = 0;
        const size_t c = findChunk("area", &root, &ver);
        if (!c || root.empty()) return out;
        out.present = true;
        out.version = ver;
        const FieldArray aa = fieldArray(root, "areas", c);
        for (uint32_t i = 0; i < aa.n && i < 100000; ++i) {
            const size_t e = aa.base + (size_t)i * aa.stride;
            const std::string& t = aa.type;
            MapAreas::Area a;
            a.token = rdQword(t, "token", e);
            a.type = rdByteField(t, "type", e);
            a.floor = rdByteField(t, "floor", e);
            a.flags = rdDword(t, "flags", e);
            size_t o; json fj;
            if (fieldOffset(t, "polygon", o, fj) && fj.value("kind", std::string()) == "struct") {
                const std::string pt = fj.value("type", std::string());
                const FieldArray pp = fieldArray(pt, "points", e + o);
                for (uint32_t k = 0; pp.stride == 12 && k < pp.n && k < 100000; ++k)
                    for (int q = 0; q < 3; ++q) a.points.push_back(rdf(pp.base + 12ull * k + 4ull * q));
                a.height = rdFloat1(pt, "height", e + o);
            }
            if (fieldOffset(t, "volume", o, fj) && fj.value("kind", std::string()) == "struct") {
                const std::string vt = fj.value("type", std::string());
                const size_t v = e + o;
                const FieldArray pa = fieldArray(vt, "portals", v);
                for (uint32_t k = 0; k < pa.n && k < 10000; ++k) {
                    const size_t pe = pa.base + (size_t)k * pa.stride;
                    MapAreas::Portal p;
                    rdFloatN(pa.type, "position", pe, p.position, 3);
                    rdFloatN(pa.type, "extents", pe, p.extents, 3);
                    rdFloatN(pa.type, "rotation", pe, p.rotation, 3);
                    a.portals.push_back(p);
                }
                rdFloatN(vt, "position", v, a.position, 3);
                rdFloatN(vt, "extents", v, a.extents, 3);
                rdFloatN(vt, "pointInterior", v, a.pointInterior, 3);
                rdFloatN(vt, "pointExterior", v, a.pointExterior, 3);
            }
            out.areas.push_back(std::move(a));
        }
        const FieldArray ta = fieldArray(root, "areaTools", c);
        for (uint32_t i = 0; i < ta.n && i < 100000; ++i) {
            const size_t e = ta.base + (size_t)i * ta.stride;
            out.tools.push_back({rdWName(ta.type, "annotation", e), rdFloat1(ta.type, "renderOffset", e)});
        }
        return out;
    }

    /// @brief The `audi` chunk (MapAudio*, WP13): the four ambient AMSPs, the audio regions and the deps, as stored.
    struct MapAudio {
        bool present = false;
        uint16_t version = 0;
        uint32_t ambientDaySurface = 0, ambientDayUnderwater = 0, ambientNightSurface = 0, ambientNightUnderwater = 0;
        struct Region {
            uint32_t regionType = 0, overrideMode = 0;
            uint32_t sourceDay = 0, ambientDay = 0, sourceNight = 0, ambientNight = 0, interior = 0;   ///< AMSP fileIds
            float exteriorVolume = 0; uint32_t priority = 0;
            std::vector<float> points;              ///< xyz triples
            float position[3] = {}, orientation[3] = {};
            float fadeBand = 0, height = 0, radius = 0;
            uint64_t guid = 0; uint32_t flags = 0;
        };
        std::vector<Region> regions;
        std::vector<std::string> regionTools;       ///< audioRegionTools[].annotation
        std::vector<std::pair<uint32_t, uint32_t>> deps;   ///< audioDepArray (dependency fileId, flags)
    };

    MapAudio parseMapAudio() {
        MapAudio out;
        std::string root; uint16_t ver = 0;
        const size_t c = findChunk("audi", &root, &ver);
        if (!c || root.empty()) return out;
        out.present = true;
        out.version = ver;
        out.ambientDaySurface = filenameField(root, "filenameAmbientDaySurface", c);
        out.ambientDayUnderwater = filenameField(root, "filenameAmbientDayUnderwater", c);
        out.ambientNightSurface = filenameField(root, "filenameAmbientNightSurface", c);
        out.ambientNightUnderwater = filenameField(root, "filenameAmbientNightUnderwater", c);
        const FieldArray ra = fieldArray(root, "audioRegions", c);
        for (uint32_t i = 0; i < ra.n && i < 100000; ++i) {
            const size_t e = ra.base + (size_t)i * ra.stride;
            const std::string& t = ra.type;
            MapAudio::Region r;
            r.regionType = rdDword(t, "regionType", e);
            r.overrideMode = rdDword(t, "overrideMode", e);
            r.sourceDay = filenameField(t, "filenameSourceDay", e);
            r.ambientDay = filenameField(t, "filenameAmbientDay", e);
            r.sourceNight = filenameField(t, "filenameSourceNight", e);
            r.ambientNight = filenameField(t, "filenameAmbientNight", e);
            r.interior = filenameField(t, "filenameInterior", e);
            r.exteriorVolume = rdFloat1(t, "exteriorVolume", e);
            r.priority = rdDword(t, "priority", e);
            const FieldArray pp = fieldArray(t, "points", e);
            for (uint32_t k = 0; pp.stride == 12 && k < pp.n && k < 100000; ++k)
                for (int q = 0; q < 3; ++q) r.points.push_back(rdf(pp.base + 12ull * k + 4ull * q));
            rdFloatN(t, "position", e, r.position, 3);
            rdFloatN(t, "orientation", e, r.orientation, 3);
            r.fadeBand = rdFloat1(t, "fadeBand", e);
            r.height = rdFloat1(t, "height", e);
            r.radius = rdFloat1(t, "radius", e);
            r.guid = rdQword(t, "guid", e);
            r.flags = rdDword(t, "flags", e);
            out.regions.push_back(std::move(r));
        }
        const FieldArray ta = fieldArray(root, "audioRegionTools", c);
        for (uint32_t i = 0; i < ta.n && i < 100000; ++i) out.regionTools.push_back(rdWName(ta.type, "annotation", ta.base + (size_t)i * ta.stride));
        const FieldArray dp = fieldArray(root, "audioDepArray", c);
        for (uint32_t i = 0; i < dp.n && i < 100000; ++i) {
            const size_t e = dp.base + (size_t)i * dp.stride;
            out.deps.emplace_back(filenameField(dp.type, "dependency", e), rdDword(dp.type, "flags", e));
        }
        return out;
    }

    /// @brief The `surf` chunk (MapSurfaces*, WP13, report-only): attributes {Id, Sound, flags}, the tools' names
    ///        and the terrain / prop override counts, as stored. The sound token -> AMSP link is UNPROVEN.
    struct MapSurfaces {
        bool present = false;
        uint16_t version = 0;
        struct Attribute { uint64_t id = 0, sound = 0; uint32_t flags = 0; std::string name, category; };
        std::vector<Attribute> attributes;          ///< attributeData[k] with toolData[k]'s name / category when present
        uint32_t terrainOverrides = 0, propOverrides = 0;
    };

    MapSurfaces parseMapSurfaces() {
        MapSurfaces out;
        std::string root; uint16_t ver = 0;
        const size_t c = findChunk("surf", &root, &ver);
        if (!c || root.empty()) return out;
        out.present = true;
        out.version = ver;
        const FieldArray aa = fieldArray(root, "attributeData", c);
        const FieldArray ta = fieldArray(root, "toolData", c);
        for (uint32_t i = 0; i < aa.n && i < 100000; ++i) {
            const size_t e = aa.base + (size_t)i * aa.stride;
            MapSurfaces::Attribute a;
            a.id = rdQword(aa.type, "Id", e);
            a.sound = rdQword(aa.type, "Sound", e);
            a.flags = rdDword(aa.type, "flags", e);
            if (i < ta.n) {
                const size_t te = ta.base + (size_t)i * ta.stride;
                a.name = rdWName(ta.type, "name", te);
                a.category = rdWName(ta.type, "category", te);
            }
            out.attributes.push_back(std::move(a));
        }
        out.terrainOverrides = fieldArray(root, "terrainArray", c).n;
        out.propOverrides = fieldArray(root, "propArray", c).n;
        return out;
    }

    /// @brief The env chunk's spawn lists and audio tokens per env block (WP13): dataGlobal, each dataLocalArray
    ///        entry and each dataOverrideArray entry. spawns -> spawnGroups[] -> spawns[] (PackMapEnvDataSpawnModelData*)
    ///        and spawns -> targets[]; audio[] -> token. As stored; what the client spawns from them is UNPROVEN.
    struct MapEnvSpawns {
        bool present = false;                       ///< an env chunk with a template root
        uint16_t envVersion = 0;
        struct Model {
            uint32_t spawnRange[2] = {}, lifeSpan[2] = {};
            float scaleRange[2] = {}, heightRange[2] = {}, rotXRange[2] = {}, rotYRange[2] = {}, rotZRange[2] = {};
            float probability = 0, delay = 0;
            uint32_t flags = 0;
            uint64_t animSequence = 0;
            uint32_t modelFile = 0;
            uint32_t maxConcurrent = 0;
        };
        struct Block {
            std::string kind;                       ///< "global" | "local" | "override"
            int index = 0;                          ///< position in its array (0 for global)
            std::string name;                       ///< the block's `name`
            std::vector<std::vector<Model>> groups; ///< spawnGroups[g].spawns
            std::vector<uint64_t> targets;          ///< spawns.targets
            std::vector<uint64_t> audio;            ///< audio[k].token
        };
        std::vector<Block> blocks;                  ///< only blocks with spawn groups, targets or audio tokens
    };

    MapEnvSpawns parseMapEnvSpawns() {
        MapEnvSpawns out;
        std::string root; uint16_t ver = 0;
        const size_t env = findChunk("env", &root, &ver);
        if (!env || root.empty()) return out;
        out.present = true;
        out.envVersion = ver;
        auto subType = [](const json& fj, const char* key) -> std::string {
            return (fj.contains(key) && fj[key].is_object()) ? fj[key].value("struct", std::string()) : std::string();
        };
        auto readBlock = [&](const std::string& bt, size_t b, MapEnvSpawns::Block& B) {
            B.name = rdWName(bt, "name", b);
            size_t o; json fj;
            if (fieldOffset(bt, "spawns", o, fj) && fj.value("kind", std::string()) == "ptr") {
                const std::string st = subType(fj, "target");
                const size_t s = st.empty() ? 0 : follow(b + o);
                if (s) {
                    const FieldArray ga = fieldArray(st, "spawnGroups", s);
                    for (uint32_t g = 0; g < ga.n && g < 4096; ++g) {
                        const size_t ge = ga.base + (size_t)g * ga.stride;
                        const FieldArray ma = fieldArray(ga.type, "spawns", ge);
                        std::vector<MapEnvSpawns::Model> models;
                        for (uint32_t k = 0; k < ma.n && k < 4096; ++k) {
                            const size_t me = ma.base + (size_t)k * ma.stride;
                            const std::string& mt = ma.type;
                            MapEnvSpawns::Model m;
                            size_t fo; json ff;
                            if (fieldOffset(mt, "spawnRange", fo, ff)) { m.spawnRange[0] = rd32(me + fo); m.spawnRange[1] = rd32(me + fo + 4); }
                            if (fieldOffset(mt, "lifeSpan", fo, ff)) { m.lifeSpan[0] = rd32(me + fo); m.lifeSpan[1] = rd32(me + fo + 4); }
                            rdFloatN(mt, "scaleRange", me, m.scaleRange, 2);
                            rdFloatN(mt, "heightRange", me, m.heightRange, 2);
                            rdFloatN(mt, "rotXRange", me, m.rotXRange, 2);
                            rdFloatN(mt, "rotYRange", me, m.rotYRange, 2);
                            rdFloatN(mt, "rotZRange", me, m.rotZRange, 2);
                            m.probability = rdFloat1(mt, "probability", me);
                            m.delay = rdFloat1(mt, "delay", me);
                            m.flags = rdDword(mt, "flags", me);
                            m.animSequence = rdQword(mt, "animSequence", me);
                            m.modelFile = filenameField(mt, "modelFile", me);
                            if (fieldOffset(mt, "maxConcurrent", fo, ff))
                                m.maxConcurrent = ff.value("kind", std::string()) == "word" ? rd16(me + fo) : rd32(me + fo);
                            models.push_back(m);
                        }
                        B.groups.push_back(std::move(models));
                    }
                    const FieldArray ta = fieldArray(st, "targets", s);
                    for (uint32_t k = 0; ta.stride == 8 && k < ta.n && k < 4096; ++k) B.targets.push_back(rd64(ta.base + 8ull * k));
                }
            }
            if (fieldOffset(bt, "audio", o, fj) && fj.value("kind", std::string()) == "ptr_array_ptr") {
                const std::string at = subType(fj, "element");
                uint32_t n = 0;
                const size_t base = arrayAt(b + o, n);
                for (uint32_t k = 0; base && !at.empty() && k < n && k < 64 && base + (uint64_t)(k + 1) * ptr_ <= n_; ++k) {
                    const size_t e = follow(base + (size_t)k * ptr_);
                    if (e) B.audio.push_back(rdQword(at, "token", e));
                }
            }
        };
        auto keep = [&](MapEnvSpawns::Block&& B) {
            if (!B.groups.empty() || !B.targets.empty() || !B.audio.empty()) out.blocks.push_back(std::move(B));
        };
        size_t o; json fj;
        if (fieldOffset(root, "dataGlobal", o, fj)) {
            const std::string gt = subType(fj, "target");
            const size_t g = gt.empty() ? 0 : follow(env + o);
            if (g) { MapEnvSpawns::Block B; B.kind = "global"; readBlock(gt, g, B); keep(std::move(B)); }
        }
        for (const auto& [arr, kind] : {std::pair<const char*, const char*>{"dataLocalArray", "local"}, {"dataOverrideArray", "override"}}) {
            const FieldArray a = fieldArray(root, arr, env);
            for (uint32_t i = 0; i < a.n && i < 4096; ++i) {
                MapEnvSpawns::Block B;
                B.kind = kind;
                B.index = int(i);
                readBlock(a.type, a.base + (size_t)i * a.stride, B);
                keep(std::move(B));
            }
        }
        return out;
    }

    /// @brief The global audio settings of an AMSP (ScriptFileData.audioSettings -> AudioSettingsData*, WP13):
    ///        distanceScale and the music playlists, as stored. present = false when the script has none.
    struct AudioSettings {
        bool present = false;
        float distanceScale = 1;
        struct Playlist {
            uint64_t name = 0, category = 0, primary = 0, secondary = 0;
            struct File { uint32_t fileId = 0; float weight = 1, volume = 1; };
            std::vector<File> files;
            float fadeIn = 0, fadeOut = 0;
            uint32_t flags = 0;
            float initialSilence[2] = {}, intervalSilence[2] = {}, maxPlayLength[2] = {};
            float volume = 1;
            uint8_t iterateMode = 0;
        };
        std::vector<Playlist> playlists;
        std::vector<uint64_t> musicConditions;      ///< names only (bytecode not decoded)
        /// A sound category (`propsmall`, `ambient`...) and the curves it gives a sound whose flags do
        /// not name its own (world/sound_curves.h): volumeA by distance, volumeB by angle or hour.
        struct Category {
            uint64_t name = 0;
            bool hasCurves = false;
            SoundParam volumeA, volumeB;
            SoundParam reverb;                      ///< attenuation->reverb: how much of it goes to the echo, by distance
            SoundParam lowPass, highPass;           ///< how dull and how thin it gets, 0 = clear
            SoundParam pan3D = [] { SoundParam p; p.value = 1; return p; }();   ///< how much of it comes from its place
            SoundParam spread3D;                    ///< ... and from all around
            uint32_t maxAudible = 0;                ///< how many may sound at once, at the middle quality step; 0 = not stored
            uint8_t priority = 0;                   ///< its rank, 0 to 4
            /// The default snapshot's levels for it, in mB: the sound itself and its echo.
            float reverbDirect = 0, reverbRoom = 0;
        };
        std::vector<Category> categories;
        // ---- echo (docs/research/gw2-sound-echo.md) ----
        /// One echo by name ("cavea", "citya"): what a script's reverbOverride names.
        struct Reverb { uint64_t name = 0; castlemist::audio::ReverbNumbers numbers; };
        std::vector<Reverb> reverbs;
        /// How much of a sound a ground swallows (low, middle, high; 0 .. 1), by the ground's name ("stn").
        struct Material { uint64_t name = 0; float absorptionLF = 0, absorptionMF = 0, absorptionHF = 0, occlusion = 0; };
        std::vector<Material> materials;
        /// A mixing group: what it runs into, its automatic volume and its compressor.
        struct Buss {
            uint64_t name = 0, output = 0;
            uint32_t flags = 0;
            float normalizeFadeTime = 0, normalizeThreshold = 0, normalizeMaxAmp = 0;
            float compressorThreshold = 0, compressorAttack = 0, compressorRelease = 0, compressorGainMakeup = 0;
        };
        std::vector<Buss> busses;
        /// One of the game's mixes ("combat", "underwtr"): what each kind of sound does while it is on.
        struct Snapshot {
            uint64_t name = 0;
            float blendIn = 0, blendOut = 0;        ///< seconds
            uint8_t priority = 0;
            struct Category {
                uint64_t name = 0;
                float volume = 1, lowPass = 0, highPass = 0;
                uint32_t flags = 0;                 ///< 1: the mix sets this kind; else it stays as in the normal one
            };
            std::vector<Category> categories;
        };
        std::vector<Snapshot> snapshots;
        uint64_t defaultSnapshot = 0;               ///< the normal one
        float echoLevel = 0, reverbLevel = 0;       ///< as stored; the client reads 0 as "not set": 1
    };

    AudioSettings parseAudioSettings() {
        AudioSettings out;
        std::string root;
        size_t end = 0;
        const size_t s = findChunk("AMSP", &root, nullptr, &end);
        if (!s || root.empty()) return out;
        ChunkScope scope(*this, s, end);
        size_t o; json fj;
        if (!fieldOffset(root, "audioSettings", o, fj) || fj.value("kind", std::string()) != "ptr") return out;
        const std::string at = (fj.contains("target") && fj["target"].is_object()) ? fj["target"].value("struct", std::string()) : std::string();
        const size_t a = at.empty() ? 0 : follow(s + o);
        if (!a) return out;
        out.present = true;
        out.distanceScale = rdFloat1(at, "distanceScale", a, 1);
        auto range = [&](const std::string& t, const char* n, size_t b, float mm[2]) {
            size_t ro; json rf;
            if (!fieldOffset(t, n, ro, rf) || rf.value("kind", std::string()) != "struct") return;
            const std::string rt = rf.value("type", std::string());
            mm[0] = rdFloat1(rt, "min", b + ro);   // the first "min" is the float (a byte follows)
            mm[1] = rdFloat1(rt, "max", b + ro);
        };
        const FieldArray pl = fieldArray(at, "musicPlaylist", a);
        for (uint32_t i = 0; i < pl.n && i < 100000; ++i) {
            const size_t e = pl.base + (size_t)i * pl.stride;
            const std::string& t = pl.type;
            AudioSettings::Playlist p;
            p.name = rdQword(t, "name", e);
            p.category = rdQword(t, "category", e);
            p.primary = rdQword(t, "primaryPlaylistId", e);
            p.secondary = rdQword(t, "secondaryPlaylistId", e);
            FieldArray fa = fieldArray(t, "fileName", e);
            if (fa.n > 4096) fa.n = 4096;
            if (!spend(fa)) fa.n = 0;
            for (uint32_t k = 0; k < fa.n; ++k) {
                const size_t fe = fa.base + (size_t)k * fa.stride;
                AudioSettings::Playlist::File f;
                f.fileId = filenameField(fa.type, "fileName", fe);
                f.weight = rdFloat1(fa.type, "weight", fe, 1);
                f.volume = rdFloat1(fa.type, "volume", fe, 1);
                if (f.fileId) p.files.push_back(f);
            }
            p.fadeIn = rdFloat1(t, "fadeInTime", e);
            p.fadeOut = rdFloat1(t, "fadeOutTime", e);
            p.flags = rdDword(t, "flags", e);
            range(t, "initialSilence", e, p.initialSilence);
            range(t, "intervalSilence", e, p.intervalSilence);
            range(t, "maxPlayLength", e, p.maxPlayLength);
            if (fieldOffset(t, "volume", o, fj) && fj.value("kind", std::string()) == "struct")
                p.volume = rdFloat1(fj.value("type", std::string()), "value", e + o, 1);
            p.iterateMode = rdByteField(t, "fileIterateMode", e);
            out.playlists.push_back(std::move(p));
        }
        try {
            const FieldArray ca = fieldArray(at, "category", a);
            for (uint32_t i = 0; i < ca.n && i < 4096; ++i) {
                const size_t e = ca.base + (size_t)i * ca.stride;
                AudioSettings::Category c;
                c.name = rdQword(ca.type, "name", e);
                auto target = [](const json& f) {
                    return (f.contains("target") && f["target"].is_object()) ? f["target"].value("struct", std::string()) : std::string();
                };
                size_t po; json pj;
                const std::string att = fieldOffset(ca.type, "attenuation", po, pj) && pj.value("kind", std::string()) == "ptr" ? target(pj) : std::string();
                const size_t ab = att.empty() ? 0 : follow(e + po);
                auto curve = [&](const char* name, SoundParam& p) {
                    size_t vo, eo; json vj, ej;
                    if (!fieldOffset(att, name, vo, vj) || vj.value("kind", std::string()) != "struct") return;
                    const std::string pt = vj.value("type", std::string());
                    p.value = rdFloat1(pt, "value", ab + vo);
                    p.type = rdByteField(pt, "type", ab + vo);
                    if (!fieldOffset(pt, "envelopeData", eo, ej) || ej.value("kind", std::string()) != "ptr") return;
                    const std::string et = target(ej);
                    const size_t eb = et.empty() ? 0 : follow(ab + vo + eo);
                    if (!eb) return;
                    p.hasEnvelope = true;
                    p.envelope.inputType = rdByteField(et, "inputType", eb);
                    p.envelope.inputParameter = rdQword(et, "inputParameter", eb);
                    p.envelope.inputOffset = rdFloat1(et, "inputOffset", eb);
                    p.envelope.inputScale = rdFloat1(et, "inputScale", eb, 1);
                    p.envelope.outputOffset = rdFloat1(et, "outputOffset", eb);
                    p.envelope.outputScale = rdFloat1(et, "outputScale", eb, 1);
                    FieldArray pts = fieldArray(et, "envelopePoint", eb);
                    if (pts.n > 64) pts.n = 64;
                    if (!spend(pts)) pts.n = 0;
                    for (uint32_t k = 0; k < pts.n; ++k) {
                        const size_t pe = pts.base + (size_t)k * pts.stride;
                        p.envelope.points.emplace_back(rdFloat1(pts.type, "offset", pe), rdFloat1(pts.type, "value", pe));
                    }
                };
                if (ab) {
                    c.hasCurves = true;
                    curve("volumeA", c.volumeA);
                    curve("volumeB", c.volumeB);
                    curve("reverb", c.reverb);
                    curve("lowPass", c.lowPass);
                    curve("highPass", c.highPass);
                    curve("pan3D", c.pan3D);
                    curve("spread3D", c.spread3D);
                }
                c.maxAudible = rdDword(ca.type, "maxAudible", e);
                c.priority = rdByteField(ca.type, "priority", e);
                out.categories.push_back(std::move(c));
            }
        } catch (const std::exception&) {}
        try {
            readEchoSettings(at, a, out);
        } catch (const std::exception&) {}
        const FieldArray mc = fieldArray(at, "musicCondition", a);
        for (uint32_t i = 0; i < mc.n && i < 100000; ++i) out.musicConditions.push_back(rdQword(mc.type, "name", mc.base + (size_t)i * mc.stride));
        return out;
    }

    /// The echo part of the audio settings struct at @p a: reverb[], material[], buss[], the two levels and
    /// the default snapshot's echo levels of each category (out.categories is filled before).
    void readEchoSettings(const std::string& at, size_t a, AudioSettings& out) {
        out.echoLevel = rdFloat1(at, "echoLevel", a);
        out.reverbLevel = rdFloat1(at, "reverbLevel", a);
        const FieldArray rv = fieldArray(at, "reverb", a);
        for (uint32_t i = 0; i < rv.n && i < 4096; ++i) {
            const size_t e = rv.base + (size_t)i * rv.stride;
            const std::string& t = rv.type;
            AudioSettings::Reverb r;
            r.name = rdQword(t, "name", e);
            auto& n = r.numbers;
            for (const auto& [field, to] : {std::pair<const char*, float*>{"room", &n.room}, {"roomHF", &n.roomHF}, {"roomLF", &n.roomLF},
                     {"decayTime", &n.decayTime}, {"decayHFRatio", &n.decayHFRatio}, {"reflections", &n.reflections},
                     {"reflectionsDelay", &n.reflectionsDelay}, {"reverb", &n.reverb}, {"reverbDelay", &n.reverbDelay},
                     {"referenceHF", &n.referenceHF}, {"referenceLF", &n.referenceLF}, {"diffusion", &n.diffusion},
                     {"density", &n.density}, {"echoDelay", &n.echoDelay}, {"echoDecayRatio", &n.echoDecayRatio},
                     {"echoWetMix", &n.echoWetMix}, {"echoDryMix", &n.echoDryMix}})
                *to = rdFloat1(t, field, e, *to);
            out.reverbs.push_back(r);
        }
        const FieldArray mt = fieldArray(at, "material", a);
        for (uint32_t i = 0; i < mt.n && i < 4096; ++i) {
            const size_t e = mt.base + (size_t)i * mt.stride;
            out.materials.push_back({rdQword(mt.type, "name", e), rdFloat1(mt.type, "absorptionLF", e), rdFloat1(mt.type, "absorptionMF", e),
                                     rdFloat1(mt.type, "absorptionHF", e), rdFloat1(mt.type, "occlusion", e)});
        }
        const FieldArray bs = fieldArray(at, "buss", a);
        for (uint32_t i = 0; i < bs.n && i < 4096; ++i) {
            const size_t e = bs.base + (size_t)i * bs.stride;
            const std::string& t = bs.type;
            AudioSettings::Buss b;
            b.name = rdQword(t, "name", e);
            b.output = rdQword(t, "output", e);
            b.flags = rdDword(t, "flags", e);
            b.normalizeFadeTime = rdFloat1(t, "normalizeFadeTime", e);
            b.normalizeThreshold = rdFloat1(t, "normalizeThreshold", e);
            b.normalizeMaxAmp = rdFloat1(t, "normalizeMaxAmp", e);
            b.compressorThreshold = rdFloat1(t, "compressorThreshold", e);
            b.compressorAttack = rdFloat1(t, "compressorAttack", e);
            b.compressorRelease = rdFloat1(t, "compressorRelease", e);
            b.compressorGainMakeup = rdFloat1(t, "compressorGainMakeup", e);
            out.busses.push_back(b);
        }
        // The snapshot the settings name as the normal one.
        const uint64_t normal = out.defaultSnapshot = rdQword(at, "defaultSnapshot", a);
        const FieldArray sn = fieldArray(at, "snapshot", a);
        for (uint32_t i = 0; i < sn.n && i < 4096; ++i) {
            const size_t e = sn.base + (size_t)i * sn.stride;
            AudioSettings::Snapshot shot;
            shot.name = rdQword(sn.type, "name", e);
            shot.blendIn = rdFloat1(sn.type, "blendInTime", e);
            shot.blendOut = rdFloat1(sn.type, "blendOutTime", e);
            shot.priority = rdByteField(sn.type, "priority", e);
            const FieldArray sc = fieldArray(sn.type, "category", e);
            for (uint32_t k = 0; k < sc.n && k < 4096; ++k) {
                const size_t ce = sc.base + (size_t)k * sc.stride;
                const uint64_t name = rdQword(sc.type, "name", ce);
                shot.categories.push_back({name, rdFloat1(sc.type, "volume", ce, 1), rdFloat1(sc.type, "lowPass", ce),
                                           rdFloat1(sc.type, "highPass", ce), rdDword(sc.type, "flags", ce)});
                if (shot.name != normal) continue;
                for (AudioSettings::Category& c : out.categories)
                    if (c.name == name) {
                        c.reverbDirect = rdFloat1(sc.type, "reverbDirect", ce);
                        c.reverbRoom = rdFloat1(sc.type, "reverbRoom", ce);
                    }
            }
            out.snapshots.push_back(std::move(shot));
        }
    }

    /// @brief The map-level fields of an AMSP the model sidecar does not carry (WP13): musicCue, scriptRef[]
    ///        {name, fileName} and every handler's byteCode bytes, as stored.
    struct ScriptLinks {
        bool present = false;
        uint64_t musicCue = 0;
        std::vector<std::pair<uint64_t, uint32_t>> scriptRefs;
        std::vector<std::pair<uint64_t, std::vector<uint8_t>>> handlerCode;   ///< (handler name, byteCode)
    };

    ScriptLinks parseScriptLinks() {
        ScriptLinks out;
        std::string root;
        size_t end = 0;
        const size_t s = findChunk("AMSP", &root, nullptr, &end);
        if (!s || root.empty()) return out;
        ChunkScope scope(*this, s, end);
        out.present = true;
        out.musicCue = rdQword(root, "musicCue", s);
        const FieldArray sr = fieldArray(root, "scriptRef", s);
        for (uint32_t i = 0; i < sr.n && i < 100000; ++i) {
            const size_t e = sr.base + (size_t)i * sr.stride;
            out.scriptRefs.emplace_back(rdQword(sr.type, "name", e), filenameField(sr.type, "fileName", e));
        }
        const FieldArray hd = fieldArray(root, "handler", s);
        for (uint32_t i = 0; i < hd.n && i < 100000; ++i) {
            const size_t e = hd.base + (size_t)i * hd.stride;
            const FieldArray bc = fieldArray(hd.type, "byteCode", e);
            std::vector<uint8_t> bytes;
            // fieldArray checked the span against the chunk; spend() pays for the copy.
            if (bc.stride == 1 && bc.n && spend(bc)) bytes.assign(d_ + bc.base, d_ + bc.base + bc.n);
            out.handlerCode.emplace_back(rdQword(hd.type, "name", e), std::move(bytes));
        }
        return out;
    }

    /// @brief One field of a struct as stored, under the name the template gives it.
    ///        `kind` is the template's ("qword", "float", "byte", ...), or "array" (an
    ///        array_ptr: `bits` is its count), "ptr" (`bits` 1 when it points somewhere)
    ///        or "filename" (`bits` is the fileId). A field of an embedded struct is
    ///        named "outer.inner"; RangeData's second `min` (a byte after the float
    ///        of the same name) comes out as "min#2".
    struct ScriptField {
        std::string name, kind;
        uint64_t bits = 0;          ///< integer kinds, as stored
        float number[4] = {};       ///< float, float2, float3, float4
        int numbers = 0;            ///< how many of `number` are set
    };
    /// @brief Whether a script reader of this Extractor left a nested array out because
    ///        the script budget ran out (many fields naming one shared array: each copy
    ///        is paid for, see spend()).
    bool scriptBudgetHit() const { return budgetHit_; }

    /// @brief What the sound script viewer shows beyond parseSoundScript() and
    ///        parseScriptLinks() (2026-12-18): every scalar field of the root and of each
    ///        metaSound by its template name, the script's `property` array and each
    ///        handler's flags. Nothing here is interpreted.
    struct ScriptDetails {
        bool present = false;
        uint16_t version = 0;                           ///< the AMSP chunk's version
        std::string rootType;                           ///< "ScriptFileDataV33"; empty: no layout for this version
        std::vector<ScriptField> fields;                ///< the root's own fields
        std::vector<std::vector<ScriptField>> sounds;   ///< per metaSound, parallel to SoundScript::sounds
        struct Property { uint64_t name = 0, tokenValue = 0; float floatValue = 0; };
        std::vector<Property> properties;
        std::vector<uint32_t> handlerFlags;             ///< parallel to SoundScript::handlers
        bool audioSettings = false;                     ///< the script carries the global audio settings
        std::vector<ScriptField> settings;              ///< ... and their own fields (AudioSettingsData)
    };

    ScriptDetails parseScriptDetails() {
        ScriptDetails out;
        std::string root;
        size_t end = 0;
        const size_t s = findChunk("AMSP", &root, &out.version, &end);
        if (!s) return out;
        out.present = true;
        out.rootType = root;
        if (root.empty()) return out;
        ChunkScope scope(*this, s, end);
        scriptFields(root, s, std::string(), 0, out.fields);
        {
            size_t o; json fj;
            if (fieldOffset(root, "audioSettings", o, fj) && fj.value("kind", std::string()) == "ptr") {
                const size_t at = follow(s + o);
                out.audioSettings = at != 0;
                if (at && fj.contains("target") && fj["target"].is_object())
                    scriptFields(fj["target"].value("struct", std::string()), at, std::string(), 0, out.settings);
            }
        }
        const FieldArray ms = fieldArray(root, "metaSound", s);
        for (uint32_t i = 0; i < ms.n && i < 100000; ++i) {
            out.sounds.emplace_back();
            scriptFields(ms.type, ms.base + (size_t)i * ms.stride, std::string(), 0, out.sounds.back());
        }
        const FieldArray pr = fieldArray(root, "property", s);
        for (uint32_t i = 0; i < pr.n && i < 100000; ++i) {
            const size_t e = pr.base + (size_t)i * pr.stride;
            ScriptDetails::Property p;
            p.name = rdQword(pr.type, "name", e);
            p.tokenValue = rdQword(pr.type, "tokenValue", e);
            p.floatValue = rdFloat1(pr.type, "floatValue", e);
            out.properties.push_back(p);
        }
        const FieldArray hd = fieldArray(root, "handler", s);
        for (uint32_t i = 0; i < hd.n && i < 100000; ++i) out.handlerFlags.push_back(rdDword(hd.type, "flags", hd.base + (size_t)i * hd.stride));
        return out;
    }

    // Map environment lighting: the sun (the preset's first light) + accumulated sky/fill lights of
    // the `env` chunk's day preset. Reconstructs the real per-map light rig the
    // game feeds its lighting shaders. Path (all template-navigated, so field
    // packing is exact): env -> dataGlobal -> PackMapEnvDataGlobalV* -> lighting[]
    // (time-of-day presets) -> [preset].lights[] (ptr array) ->
    // PackMapEnvDataLightV*{ color byte3 (B, G, R), intensity float, direction float3 }.
    // sunColor / fillColor are R, G, B.
    struct MapEnvLight {
        bool  present = false;
        // The direction the light travels, map space (up = -Z, so a day sun has
        // z > 0); measured in the world export's Task 13. Toward the sun is -sunDir.
        float sunDir[3] = {0.45f, 0.80f, 0.40f};
        float sunColor[3] = {1.0f, 0.91f, 0.75f};
        float sunIntensity = 1.0f;
        float fillColor[3] = {0.49f, 0.68f, 0.97f};
        float fillIntensity = 0.3f;
        int   lightCount = 0;
        int   presetIndex = -1;   // the lighting[] index the rig was read from; -1 unless present
        // Every light of the preset in stored order (a null pointer or a NaN
        // intensity is skipped, as above): colour R, G, B 0..1, direction as
        // stored (map space, not normalised).
        struct Light { float color[3] = {0, 0, 0}; float intensity = 0; float direction[3] = {0, 0, 0}; };
        std::vector<Light> lights;
        // PackMapEnvDataLighting* shadowInfluence / backlightColor (byte3, read
        // B, G, R like the lights' colour through lightColorFromStored; likely for
        // the backlight, not traced in the client) / backlightIntensity; hasBacklight false when the
        // version lacks them.
        float shadowInfluence = 0;
        bool  hasBacklight = false;
        float backlightColor[3] = {0, 0, 0};
        float backlightIntensity = 0;
    };

    // preset: a specific time-of-day index (0..2), or -1 (default) to AUTO-select:
    // slot 0 (the client's daytime slot) when it has a lit light, else the brightest
    // preset (the one whose dominant light is strongest).
    MapEnvLight parseMapEnv(int preset = -1) {
        std::string root; uint16_t ver = 0;
        size_t env = findChunk("env", &root, &ver);
        if (!env || root.empty()) return {};
        size_t off; json f;
        if (!fieldOffset(root, "dataGlobal", off, f)) return {};
        size_t g = follow(env + off);
        if (!g) return {};
        return lightingFrom(resolveVariant("PackMapEnvDataGlobal", ver), g, preset);
    }

    /// The lighting rig of env block @p g (type @p globalType: dataGlobal, a dataLocalArray zone, ...): as
    /// parseMapEnv (2026-11-10, generalised for the zones).
    MapEnvLight lightingFrom(const std::string& globalType, size_t g, int preset = -1) {
        MapEnvLight out;
        size_t off; json f;
        if (globalType.empty() || !g || !fieldOffset(globalType, "lighting", off, f)) return out;
        std::string lightingType = f["element"].value("struct", std::string());
        int lightingSize = typeSize(lightingType);
        uint32_t nPresets = 0; size_t lbase = arrayAt(g + off, nPresets);
        if (!lbase || lightingSize <= 0 || nPresets == 0) return out;

        size_t loff; json lf;
        if (!fieldOffset(lightingType, "lights", loff, lf)) return out;
        std::string lightType = lf["element"].value("struct", std::string());
        size_t lco, ico, dco; json cf, iff, df;
        if (!fieldOffset(lightType, "color", lco, cf) ||
            !fieldOffset(lightType, "intensity", ico, iff) ||
            !fieldOffset(lightType, "direction", dco, df)) return out;

        struct L { float c[3], dir[3], inten; };
        // Read one preset's lights into `lights`; returns the max intensity found.
        auto readPreset = [&](uint32_t pi, std::vector<L>& lights) -> float {
            lights.clear();
            size_t elem = lbase + (size_t)pi * lightingSize;
            uint32_t nLights = 0; size_t pbase = arrayAt(elem + loff, nLights);
            if (!pbase || nLights == 0) return -1;
            if (nLights > 256) nLights = 256;
            float mx = -1;
            for (uint32_t i = 0; i < nLights; ++i) {
                size_t lp = follow(pbase + (size_t)i * ptr_);
                if (!lp) continue;
                L l;
                try {
                    // Stored B, G, R: the client's lighting import puts byte 2 in x (red), byte 1 in
                    // y, byte 0 in z (Gw2-64.exe 2026-10-14, 0x140c8f60e..0x140c8f64f), as the haze
                    // import does for its colours.
                    const uint8_t stored[3] = {rd8(lp + lco), rd8(lp + lco + 1), rd8(lp + lco + 2)};
                    lightColorFromStored(stored, l.c);
                    l.inten = rdf(lp + ico);
                    l.dir[0] = rdf(lp + dco); l.dir[1] = rdf(lp + dco + 4); l.dir[2] = rdf(lp + dco + 8);
                } catch (const std::exception&) { continue; }
                if (!(l.inten == l.inten)) continue; // NaN guard
                lights.push_back(l);
                if (l.inten > mx) mx = l.inten;
            }
            return mx;
        };

        std::vector<L> lights;
        uint32_t usedPi = 0;
        if (preset >= 0 && (uint32_t)preset < nPresets) {
            usedPi = (uint32_t)preset;
            readPreset(usedPi, lights);
        } else {
            // Auto: slot 0, the one the client takes by day (0x140c60340: slot 0 at t = 1, slot 2
            // only on an env flag; docs/research/gw2-sky.md A.2), when it has a lit light; else the
            // brightest preset. (Until 2026-10-23 always the brightest: the Wizard Vault's slot 2, a
            // warm 1.3 sun, where the game shows slot 0's dim blue night rig.)
            std::vector<L> tmp;
            if (readPreset(0, tmp) > 0) usedPi = 0;
            else {
                float best = -1; uint32_t bestPi = 0;
                for (uint32_t pi = 0; pi < nPresets; ++pi) {
                    float mx = readPreset(pi, tmp);
                    if (mx > best) { best = mx; bestPi = pi; }
                }
                usedPi = bestPi;
            }
            readPreset(usedPi, lights);
        }

        // The sun: the preset's first light, whatever its strength (the client takes index 0 and
        // writes colour times intensity, Gw2-64.exe 2026-12-20, 0x140c71bc0). A first light of
        // strength 0 is a dark sun, not the next light's turn; the rest are fills.
        if (lights.empty()) return out;
        const int sunIdx = 0;

        for (const L& l : lights) {
            MapEnvLight::Light o;
            for (int k = 0; k < 3; ++k) { o.color[k] = l.c[k]; o.direction[k] = l.dir[k]; }
            o.intensity = l.inten;
            out.lights.push_back(o);
        }
        try {
            const size_t elem = lbase + (size_t)usedPi * lightingSize;
            out.shadowInfluence = rdFloat1(lightingType, "shadowInfluence", elem);
            size_t bc, bi; json bcf, bif;
            if (fOff(lightingType, "backlightColor", elem, bc, bcf) && fOff(lightingType, "backlightIntensity", elem, bi, bif)) {
                const uint8_t stored[3] = {rd8(bc), rd8(bc + 1), rd8(bc + 2)};
                lightColorFromStored(stored, out.backlightColor);
                out.backlightIntensity = rdf(bi);
                out.hasBacklight = true;
            }
        } catch (const std::exception&) {}

        const L& sun = lights[sunIdx];
        for (int k = 0; k < 3; ++k) { out.sunColor[k] = sun.c[k]; out.sunDir[k] = sun.dir[k]; }
        out.sunIntensity = sun.inten;
        float len = std::sqrt(out.sunDir[0]*out.sunDir[0] + out.sunDir[1]*out.sunDir[1] + out.sunDir[2]*out.sunDir[2]);
        if (len > 1e-6f) for (int k = 0; k < 3; ++k) out.sunDir[k] /= len;

        float fc[3] = {0, 0, 0}, fw = 0;
        for (int i = 0; i < (int)lights.size(); ++i) {
            if (i == sunIdx) continue;
            float w = lights[i].inten > 0 ? lights[i].inten : 0;
            fc[0] += lights[i].c[0]*w; fc[1] += lights[i].c[1]*w; fc[2] += lights[i].c[2]*w; fw += w;
        }
        if (fw > 1e-6f) { for (int k = 0; k < 3; ++k) out.fillColor[k] = fc[k] / fw; out.fillIntensity = fw; }
        else out.fillIntensity = 0;
        out.lightCount = (int)lights.size();
        out.presetIndex = (int)usedPi;
        out.present = true;
        return out;
    }

    // Map sky: what the `env` chunk's dataGlobal stores about the global sky, as
    // fileIds and raw parameters -- no decoding, no maths (docs/research/gw2-sky.md
    // says what they mean). Same template walk as parseMapEnv: env -> dataGlobal
    // -> PackMapEnvDataGlobalV* -> skyModeTex[] / skyModeCubeTex[] / starFile /
    // clouds->layers[] / skyCards->cards[] / sky. A field the resolved version
    // lacks keeps its default: skyModeCubeTex only exists from env v76, so older
    // maps come back with every cube face 0.
    // A card half's lens flare (PackMapEnvLensFlareV*), as stored (docs/research/gw2-sky-motion.md).
    // The client never reads its reverseFadeBand and constants[], nor an atom's flags, so they are left out.
    struct MapLensFlare {
        struct Atom {
            uint32_t rows = 1, columns = 1, start = 0;
            float fps = 0;
            uint8_t color[4] = {0, 0, 0, 0};     // stored B, G, R, A
            float offset[2] = {0, 0}, scale[2] = {0, 0}, baseRotation = 0, cameraRotation = 0;
        };
        bool present = false;
        std::vector<Atom> atoms;
        std::vector<uint32_t> textures;          // fileIds
        uint32_t materialFile = 0;
        float fadeBand[2] = {0, 0}, opacityCoeff = 0;
        uint8_t flags = 0;
    };
    struct MapSkyCardAttr {                  // PackMapEnvDataSkyCardAttributesV*
        uint32_t texture = 0;
        float azimuth = 0, latitude = 0, density = 0, hazeDensity = 0, minHaze = 0,
              lightIntensity = 0, brightness = 0, speed = 0;
        float scale[2] = {0, 0};
        float textureUV[4] = {0, 0, 1, 1};
        uint8_t flags = 0;
        MapLensFlare flare;
    };
    struct MapSkyCard {                      // PackMapEnvDataSkyCardV*
        std::string name;
        uint32_t flags = 0;
        float location[3] = {0, 0, 0};
        MapSkyCardAttr day, night;
        uint32_t materialFile = 0;               // material->filename, 0 if none
        // material->constants[] (token32 name, float4) and material->textures[]
        // (filename, textureUV), as stored; empty without a material.
        struct Constant { uint32_t token = 0; float value[4] = {0, 0, 0, 0}; };
        struct Texture { uint32_t fileId = 0; float textureUV[4] = {0, 1, 1, 0}; };
        std::vector<Constant> materialConstants;
        std::vector<Texture> materialTextures;
        // material->textureAnimation (used with flag 0x20) and ->flipbook (flag 0x40), as stored.
        struct TextureAnimation {
            float translation[2] = {0, 0}, scaleRangeX[2] = {1, 1}, scaleRangeY[2] = {1, 1}, scaleSpeed[2] = {0, 0};
            float rotation = 0;
            uint32_t texCoords = 0;              // bit j: UV set j moves
        } textureAnimation;
        struct Flipbook { uint32_t rows = 1, columns = 1, start = 0, count = 1; float fps = 0; } flipbook;
    };
    struct MapSkyCloudAttr { float brightness = 0, density = 0, haze = 0, lightIntensity = 0,
                             velocity[2] = {0, 0}, fadeWidth = 0, fadeEnd = 0; };
    struct MapSkyCloudLayer {                // PackMapEnvDataLayerV*
        std::string name;
        uint32_t texture = 0;
        float altitude = 0, cutOut = 0, depth = 0, extent = 0, scale = 0;
        std::vector<MapSkyCloudAttr> attributes; // one per preset, as stored
    };
    struct MapSkyMode {
        uint32_t ne = 0, sw = 0, top = 0;        // skyModeTex[i]
        uint32_t cube[6] = {0, 0, 0, 0, 0, 0};   // skyModeCubeTex[i], stored order E, W, N, S, B, T
        bool hasPanorama() const { return ne && sw && top; }
        bool hasCube() const {                   // all six non-zero
            for (uint32_t f : cube) if (!f) return false;
            return true;
        }
    };
    struct MapSkyParams {                        // PackMapEnvDataSky*
        uint8_t flags = 0;
        float dayBrightness = 0, dayHazeBottom = 0, dayHazeDensity = 0, dayHazeFalloff = 0,
              dayLightIntensity = 0, dayStarDensity = 0,
              nightBrightness = 0, nightHazeBottom = 0, nightHazeDensity = 0, nightHazeFalloff = 0,
              nightLightIntensity = 0, nightStarDensity = 0, verticalOffset = 0;
    };
    // Haze (PackMapEnvDataHaze*), the source of the engine fog uniforms
    // (docs/research/gw2-sky.md §11, amendment 2026-10-17). Colours are RGBA
    // 0..1: the file stores each byte4 as B, G, R, A -- the client's import
    // (0x140c889e0) puts byte 2 in x, byte 1 in y, byte 0 in z, byte 3 in w.
    struct MapHaze {
        float nearColor[4] = {0, 0, 0, 0}, farColor[4] = {0, 0, 0, 0}, heightColor[4] = {0, 0, 0, 0};
        float distRange[2] = {0, 0}, heightRange[2] = {0, 0}, sunDirRange[2] = {0, 0};
        float depthCue = 0;
    };
    // Post-processing (PackMapEnvDataEffect*, dataGlobal->effect[]), as stored.
    // Colours are byte4 read B, G, R, A like the haze's, as the client's effect
    // import does (0x140c94790; gw2-colour-filter.md). Older versions
    // have fewer fields (V29: glow, tintColor, saturation, tintAmount, glowLevel,
    // glowAmplify; V50 adds tintTargetColor, tintFocus, focalDepth, focalRange;
    // V76 the ssao*, flags and clutTexturePath): `has` names the ones this
    // version stores, by the Field bits.
    struct MapEnvEffect {
        enum Field : uint32_t {
            Glow = 1u << 0, TintColor = 1u << 1, TintTargetColor = 1u << 2, Saturation = 1u << 3,
            TintAmount = 1u << 4, TintFocus = 1u << 5, GlowLevel = 1u << 6, GlowAmplify = 1u << 7,
            FocalDepth = 1u << 8, FocalRange = 1u << 9, SsaoAmount = 1u << 10, SsaoBrighten = 1u << 11,
            SsaoContrast = 1u << 12, SsaoSunScale = 1u << 13, Flags = 1u << 14, Clut = 1u << 15,
        };
        uint32_t has = 0;
        float glow[4] = {0, 0, 0, 0}, tintColor[4] = {0, 0, 0, 0}, tintTargetColor[4] = {0, 0, 0, 0},
              glowLevel[4] = {0, 0, 0, 0};
        float saturation = 0, tintAmount = 0, tintFocus = 0, glowAmplify = 0, focalDepth = 0, focalRange = 0,
              ssaoAmount = 0, ssaoBrighten = 0, ssaoContrast = 0, ssaoSunScale = 0;
        uint32_t flags = 0;
        uint32_t clutFile = 0;                   // clutTexturePath fileId, 0 if null
    };
    // The numbers of the light adjustment (the env block's `ext`, PackMapEnvDataBaseExV*): how the picture gets used
    // to dark and bright. As stored; the defaults are the client's own (docs/research/gw2-engine-last-picture.md).
    struct MapEnvEye {
        bool present = false;
        float brightTime = 2.5f, dimTime = 5, darkCoeff = 1.2f, darkExp = 0.8f, darkMin = 0.1f, darkMax = 0.3f,
              brightMin = 0.3f, brightMax = 0.5f, brightScale = 1, darkScale = 1;
    };
    // Wind (PackMapEnvDataWind*, wind[] of the map and of a zone), the raw bytes as stored (V29 has
    // no gustSpeed: hasGustSpeed false). What they mean: castlemist/world/map_wind.h.
    struct MapWind {
        uint8_t azimuth = 0, elevation = 0, noise = 0, speed = 0, gust = 0, gustFreq = 0, gustSpeed = 0;
        bool hasGustSpeed = false;
    };
    // dataGlobal->particleFields[i] (PackMapEnvDataPField*): one tile of ambient particles the
    // shader wraps around the camera (docs/research/gw2-particle-fields.md). Pairs are {min, max}.
    struct MapParticleField {
        std::string name;
        float altitude = 0, depth = 0, deviation = 0, fade = 0, texFPS = 0;
        float angle[2] = {0, 0}, clustering[2] = {0, 0}, deviationSpeed[2] = {0, 0}, lifetime[2] = {0, 0},
              opacity[2] = {0, 0}, period[2] = {0, 0}, rotation[2] = {0, 0}, scaleX[2] = {0, 0},
              scaleY[2] = {0, 0}, speed[2] = {0, 0};
        float fieldDirection[3] = {0, 0, 0};
        uint32_t clusterCount = 0, extent = 0, flags = 0, particleCount = 0, seed = 0, type = 0;
        uint32_t texColRow[2] = {1, 1};
        uint32_t texFile = 0;                    // texPath fileId, 0 if null
    };
    // dataGlobal->particleFieldCutouts[i]: the rows x, y, z of a box transform; particles inside hide.
    struct MapParticleFieldCutout {
        std::string name;
        float x[4] = {0, 0, 0, 0}, y[4] = {0, 0, 0, 0}, z[4] = {0, 0, 0, 0};
    };
    // One per-zone env block (dataLocalArray[i]): its haze and the shapes
    // (balls, drums and outlines) it covers. An empty `haze` means the zone has none of its
    // own; the client then takes its parent's (EnvEnvironment 0x140c60340).
    struct MapEnvZone {
        std::string name;
        std::vector<MapHaze> haze;                          // as stored, slot 0 day, 1 night, 2 alternate
        std::vector<std::vector<std::array<float, 2>>> shapes;   // shapeArray[k].vertexArray (x, y); empty for a ball or a drum
        float area = 0;                                     // summed shoelace area of the outlines; a round shape adds 0
        // per shape (as `shapes`): center (map space), height (map units, vertical extent around center.z),
        // fadeHorizInner / fadeHorizOuter / fadeVertical (map units) and shapeType, as stored (2026-11-10).
        // The type is its low byte (0 a ball, 1 a drum, 2 an outline); the file leaves junk in the other three.
        struct ShapeInfo { float center[3] = {0, 0, 0}; float height = 0, fadeInner = 0, fadeOuter = 0, fadeVertical = 0; uint32_t type = 0; };
        std::vector<ShapeInfo> shapeInfo;
        std::vector<MapEnvEffect> effect;                   // its effect[] (same slots), empty = the parent's
        MapEnvEye eye;                                      // its ext; present false = none
        std::vector<MapEnvLight> lighting;                  // its lighting[k], k = 0..2; present false = none
        uint64_t token = 0;                                 // dataOverrideArray: its `token`, as stored
        uint32_t flags = 0;                                 // as stored (75+); bit 0: while one such zone counts, only they do
        uint8_t type = 0;                                   // dataLocalArray, as stored; 3 and 4 are switched on by the game
        std::vector<uint8_t> nightMods;                     // as MapSky::nightMods; empty = none stored
        std::vector<MapParticleField> particleFields;       // dataLocalArray: its own ambient particles (mist, dust, rain)
        std::vector<MapParticleFieldCutout> particleFieldCutouts;   // and the boxes that hide those
        std::vector<MapWind> wind;                          // its wind[] (same slots), empty = the map's
        uint64_t guid = 0, bindTarget = 0;                  // dataLocalArray, as stored: its id; the id of the block the game can lay over it
        // dataLocalArray: its own sky numbers, sky cards and clouds. has...: it points at its own, which then
        // stand in for the map's; an empty list of its own shows none (0x140c6d1b0, 0x140c4fde0 of 2026-12-20).
        bool hasSky = false, hasCards = false, hasClouds = false;
        MapSkyParams params;
        std::vector<MapSkyCard> cards;
        std::vector<MapSkyCloudLayer> clouds;
    };
    struct MapSky {
        bool present = false;                    // env chunk + dataGlobal found
        uint16_t envVersion = 0;
        std::vector<MapSkyMode> modes;           // index = picture set; max(len(skyModeTex), len(skyModeCubeTex))
        // The picture set the map shows by day or by night: sets 0 and 1, or 2 and 3 when bit 0 of
        // the sky's `flags` is set (Gw2-64.exe 2026-12-20, 0x140c7a850). A map with the flag but no
        // picture in that set keeps set 0 or 1 (ours: the client draws its missing-texture squares).
        size_t setFor(bool night) const {
            const size_t plain = night ? 1 : 0, second = plain + 2;
            const bool use = (params.flags & 1) && second < modes.size() &&
                             (modes[second].hasPanorama() || modes[second].hasCube());
            return use ? second : plain;
        }
        uint32_t starFile = 0;
        std::vector<MapSkyCloudLayer> clouds;
        std::vector<MapSkyCard> cards;
        MapSkyParams params;
        // Sky distance F0 (docs/research/gw2-sky.md §7.1): the EnvContext
        // constructor's argument, from the map's `trn` chunk as
        // 3072 * max(3, round(swapDistance / 3072)); 24576 with no trn chunk.
        // Sizes the hemicube (0.4 F0), the star sphere (0.5 F0) and the sky
        // card quads (F = F0 at load).
        float skyDistance = 24576.0f;
        // dataGlobal->haze[] (slot 0 day, 1 night, 2 alternate: 0x140c60340
        // picks 0 at t = 1, 1 at t = 0, 2 when its flag is set).
        std::vector<MapHaze> haze;
        // dataGlobal->effect[] (same slots as haze, as stored).
        std::vector<MapEnvEffect> effect;
        // dataGlobal->ext.
        MapEnvEye eye;
        // dataGlobal->wind[] as stored: slot 0 day, 1 night, 2 alternate, as the haze.
        std::vector<MapWind> wind;
        // dataGlobal->particleFields[] and particleFieldCutouts[].
        std::vector<MapParticleField> particleFields;
        std::vector<MapParticleFieldCutout> particleFieldCutouts;
        // dataLocalArray[]: per-zone blocks (haze and shapes only).
        std::vector<MapEnvZone> zones;
        // Whether zone z counts where its shapes are: types 3 and 4 wait for the game to switch them on.
        static bool zoneCounts(const MapEnvZone& z) { return !z.shapeInfo.empty() && z.type != 3 && z.type != 4; }
        bool hasPlaces() const { return std::any_of(zones.begin(), zones.end(), zoneCounts); }
        // The second block of zone z (its bindTarget); null: it names none, itself or one that is not there.
        const MapEnvZone* secondOf(const MapEnvZone& z) const {
            if (z.bindTarget == 0) return nullptr;
            for (const MapEnvZone& t : zones)
                if (t.guid == z.bindTarget) return &t != &z ? &t : nullptr;
            return nullptr;
        }
        // Every zone whose block can show: those that count, and the second blocks they lead to.
        std::vector<const MapEnvZone*> shownZones() const {
            std::vector<const MapEnvZone*> out;
            for (const MapEnvZone& z : zones)
                if (zoneCounts(z)) out.push_back(&z);
            for (size_t i = 0; i < out.size(); ++i)
                if (const MapEnvZone* t = secondOf(*out[i]); t && std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
            return out;
        }
        // dataOverrideArray[]: named whole-map presets (no shapes; `token` names them)
        std::vector<MapEnvZone> overrides;
        // dataGlobal->nightMods[], as stored: under water at night the lights, the glow and the haze colours
        // are taken times byte 0, 1 and 2 over 255 (gw2-colour-filter.md); empty = none stored.
        std::vector<uint8_t> nightMods;
        // parm.flags, as stored; bit 1: the filter's glow is added, not screened (0x140c4fc70).
        uint32_t mapFlags = 0;
        // parm.rect (x0, y0, x1, y1), the map's extent; all 0 without a parm chunk.
        float mapRect[4] = {0, 0, 0, 0};
        // dataGlobal->lighting[k] for k = 0..2, read like parseMapEnv(k) (colour
        // bytes in stored order); `present` false for a missing slot.
        std::vector<MapEnvLight> lighting;
        // Median of trn.heightMapArray (map space, up = -Z): a ground-level
        // height for a stand-in camera; hasGroundZ false without terrain.
        float groundZ = 0;
        bool hasGroundZ = false;
    };

    MapSky parseMapSky() {
        MapSky out;
        std::string root; uint16_t ver = 0;
        size_t env = findChunk("env", &root, &ver);
        if (!env || root.empty()) return out;
        size_t off; json f;
        if (!fieldOffset(root, "dataGlobal", off, f)) return out;
        size_t g = follow(env + off);
        if (!g) return out;
        std::string gt = resolveVariant("PackMapEnvDataGlobal", ver);
        if (gt.empty()) return out;
        out.present = true;
        out.envVersion = ver;

        // Nested type names come from the field itself (element/target/type), so
        // every version's own layout is used.
        auto subType = [](const json& fj, const char* key) -> std::string {
            return (fj.contains(key) && fj[key].is_object()) ? fj[key].value("struct", std::string()) : std::string();
        };
        // filename field -> fileId (0 if absent from this version or null)
        auto fileAt = [&](const std::string& t, const char* name, size_t base) -> uint32_t {
            size_t o; json fj;
            return fieldOffset(t, name, o, fj) ? decodeFilenameAt(base + o) : 0;
        };
        // wchar_ptr field -> string ("" if absent or null)
        auto nameAt = [&](const std::string& t, const char* name, size_t base) -> std::string {
            size_t o; json fj;
            return fieldOffset(t, name, o, fj) ? readWString(follow(base + o)) : std::string();
        };
        // array_ptr field -> element type, base, count, stride. A count that
        // would run past the file is garbage: treated as empty.
        struct Arr { std::string type; size_t base = 0; uint32_t n = 0; int size = 0; };
        auto arrayField = [&](const std::string& t, const char* name, size_t base) -> Arr {
            Arr a; size_t o; json fj;
            if (!fieldOffset(t, name, o, fj)) return a;
            a.type = subType(fj, "element");
            a.size = typeSize(a.type);
            a.base = arrayAt(base + o, a.n);
            if (!a.base || a.size <= 0 || a.base + (uint64_t)a.n * a.size > n_) a.n = 0;
            return a;
        };
        // ptr field -> target struct start (0 if absent or null), its type in `tt`
        auto ptrField = [&](const std::string& t, const char* name, size_t base, std::string& tt) -> size_t {
            size_t o; json fj;
            if (!fieldOffset(t, name, o, fj)) return 0;
            tt = subType(fj, "target");
            return tt.empty() ? 0 : follow(base + o);
        };
        auto rdFloat4 = [&](const std::string& t, const char* name, size_t base, float o4[4]) {
            size_t a; json fj;
            if (fOff(t, name, base, a, fj)) for (int k = 0; k < 4; ++k) o4[k] = rdf(a + 4 * k);
        };

        // Each section in its own try: one bad section doesn't drop the others.
        try {
            static const char* kCube[6] = {"texPathE", "texPathW", "texPathN", "texPathS", "texPathB", "texPathT"};
            Arr tex = arrayField(gt, "skyModeTex", g);
            Arr cube = arrayField(gt, "skyModeCubeTex", g);
            out.modes.resize(std::max(tex.n, cube.n));
            for (uint32_t i = 0; i < tex.n; ++i) {
                size_t e = tex.base + (size_t)i * tex.size;
                out.modes[i].ne = fileAt(tex.type, "texPathNE", e);
                out.modes[i].sw = fileAt(tex.type, "texPathSW", e);
                out.modes[i].top = fileAt(tex.type, "texPathT", e);
            }
            for (uint32_t i = 0; i < cube.n; ++i) {
                size_t e = cube.base + (size_t)i * cube.size;
                for (int k = 0; k < 6; ++k) out.modes[i].cube[k] = fileAt(cube.type, kCube[k], e);
            }
        } catch (const std::exception&) {}

        try { out.starFile = fileAt(gt, "starFile", g); } catch (const std::exception&) {}

        // Clouds, sky cards and sky numbers: any env block can have them (dataGlobal, a zone). @p has: the block
        // points at a list of its own, be it an empty one.
        auto readClouds = [&](const std::string& t, size_t at0, std::vector<MapSkyCloudLayer>& to, bool& has) {
            std::string ct;
            size_t c = ptrField(t, "clouds", at0, ct);
            has = c != 0;
            Arr layers = c ? arrayField(ct, "layers", c) : Arr{};
            for (uint32_t i = 0; i < layers.n; ++i) {
                size_t e = layers.base + (size_t)i * layers.size;
                const std::string& lt = layers.type;
                MapSkyCloudLayer l;
                l.name = nameAt(lt, "name", e);
                l.texture = fileAt(lt, "texture", e);
                l.altitude = rdFloat1(lt, "altitude", e);
                l.cutOut = rdFloat1(lt, "cutOut", e);
                l.depth = rdFloat1(lt, "depth", e);
                l.extent = rdFloat1(lt, "extent", e);
                l.scale = rdFloat1(lt, "scale", e);
                Arr at = arrayField(lt, "attributes", e);
                for (uint32_t k = 0; k < at.n; ++k) {
                    size_t ae = at.base + (size_t)k * at.size;
                    MapSkyCloudAttr a;
                    a.brightness = rdFloat1(at.type, "brightness", ae);
                    a.density = rdFloat1(at.type, "density", ae);
                    a.haze = rdFloat1(at.type, "haze", ae);
                    a.lightIntensity = rdFloat1(at.type, "lightIntensity", ae);
                    rdFloat2(at.type, "velocity", ae, a.velocity);
                    a.fadeWidth = rdFloat1(at.type, "fadeWidth", ae);
                    a.fadeEnd = rdFloat1(at.type, "fadeEnd", ae);
                    l.attributes.push_back(a);
                }
                to.push_back(std::move(l));
            }
        };
        bool mapHas = false;
        try { readClouds(gt, g, out.clouds, mapHas); } catch (const std::exception&) {}

        auto readCards = [&](const std::string& bt, size_t at0, std::vector<MapSkyCard>& to, bool& has) {
            // day/night are inline structs (kind "struct", type in "type").
            auto readAttr = [&](const std::string& t, const char* name, size_t base, MapSkyCardAttr& a) {
                size_t o; json fj;
                if (!fieldOffset(t, name, o, fj)) return;
                std::string at = fj.value("type", std::string());
                size_t s = base + o;
                a.texture = fileAt(at, "texture", s);
                a.azimuth = rdFloat1(at, "azimuth", s);
                a.latitude = rdFloat1(at, "latitude", s);
                a.density = rdFloat1(at, "density", s);
                a.hazeDensity = rdFloat1(at, "hazeDensity", s);
                a.minHaze = rdFloat1(at, "minHaze", s);
                a.lightIntensity = rdFloat1(at, "lightIntensity", s);
                a.brightness = rdFloat1(at, "brightness", s);
                a.speed = rdFloat1(at, "speed", s);
                rdFloat2(at, "scale", s, a.scale);
                rdFloat4(at, "textureUV", s, a.textureUV);
                size_t fa; json ffj;
                if (fOff(at, "flags", s, fa, ffj)) a.flags = rd8(fa);
                std::string ft;
                const size_t fl = ptrField(at, "lensFlare", s, ft);
                if (!fl) return;
                MapLensFlare& L = a.flare;
                L.present = true;
                L.materialFile = fileAt(ft, "material", fl);
                rdFloat2(ft, "fadeBand", fl, L.fadeBand);
                L.opacityCoeff = rdFloat1(ft, "opacityCoeff", fl);
                if (fOff(ft, "flags", fl, fa, ffj)) L.flags = rd8(fa);
                const Arr tx = arrayField(ft, "textures", fl);
                for (uint32_t k = 0; k < tx.n && k < 16; ++k)
                    L.textures.push_back(fileAt(tx.type, "texture", tx.base + (size_t)k * tx.size));
                const Arr atoms = arrayField(ft, "atoms", fl);
                for (uint32_t k = 0; k < atoms.n && k < 256; ++k) {
                    const size_t e = atoms.base + (size_t)k * atoms.size;
                    MapLensFlare::Atom o;
                    o.rows = rdDword(atoms.type, "rows", e);
                    o.columns = rdDword(atoms.type, "columns", e);
                    o.start = rdDword(atoms.type, "start", e);
                    o.fps = rdFloat1(atoms.type, "fps", e);
                    if (fOff(atoms.type, "color", e, fa, ffj)) for (int c = 0; c < 4; ++c) o.color[c] = rd8(fa + c);
                    rdFloat2(atoms.type, "offset", e, o.offset);
                    rdFloat2(atoms.type, "scale", e, o.scale);
                    o.baseRotation = rdFloat1(atoms.type, "baseRotation", e);
                    o.cameraRotation = rdFloat1(atoms.type, "cameraRotation", e);
                    L.atoms.push_back(o);
                }
            };
            std::string sct;
            size_t sc = ptrField(bt, "skyCards", at0, sct);
            has = sc != 0;
            Arr cards = sc ? arrayField(sct, "cards", sc) : Arr{};
            for (uint32_t i = 0; i < cards.n; ++i) {
                size_t e = cards.base + (size_t)i * cards.size;
                const std::string& ct = cards.type;
                MapSkyCard c;
                c.name = nameAt(ct, "name", e);
                c.flags = rdDword(ct, "flags", e);
                size_t la; json lfj;
                if (fOff(ct, "location", e, la, lfj)) for (int k = 0; k < 3; ++k) c.location[k] = rdf(la + 4 * k);
                readAttr(ct, "day", e, c.day);
                readAttr(ct, "night", e, c.night);
                std::string mt;
                size_t m = ptrField(ct, "material", e, mt);
                if (m) {
                    c.materialFile = decodeFilename(mt, m);
                    Arr cs = arrayField(mt, "constants", m);
                    for (uint32_t k = 0; k < cs.n && k < 256; ++k) {
                        const size_t ce = cs.base + (size_t)k * cs.size;
                        MapSkyCard::Constant cc;
                        cc.token = rdDword(cs.type, "token", ce);
                        rdFloat4(cs.type, "value", ce, cc.value);
                        c.materialConstants.push_back(cc);
                    }
                    Arr ts = arrayField(mt, "textures", m);
                    for (uint32_t k = 0; k < ts.n && k < 64; ++k) {
                        const size_t te = ts.base + (size_t)k * ts.size;
                        MapSkyCard::Texture tx;
                        tx.fileId = fileAt(ts.type, "filename", te);
                        rdFloat4(ts.type, "textureUV", te, tx.textureUV);
                        c.materialTextures.push_back(tx);
                    }
                    // Inline structs, as day and night are.
                    size_t ao; json aj;
                    if (fieldOffset(mt, "textureAnimation", ao, aj)) {
                        const std::string at = aj.value("type", std::string());
                        MapSkyCard::TextureAnimation& a = c.textureAnimation;
                        rdFloat2(at, "textureAnimTranslation", m + ao, a.translation);
                        rdFloat2(at, "textureAnimScaleRangeX", m + ao, a.scaleRangeX);
                        rdFloat2(at, "textureAnimScaleRangeY", m + ao, a.scaleRangeY);
                        rdFloat2(at, "textureAnimScaleSpeed", m + ao, a.scaleSpeed);
                        a.rotation = rdFloat1(at, "textureAnimRotation", m + ao);
                        a.texCoords = rdDword(at, "texCoords", m + ao);
                    }
                    if (fieldOffset(mt, "flipbook", ao, aj)) {
                        const std::string ft = aj.value("type", std::string());
                        c.flipbook = {rdDword(ft, "rows", m + ao), rdDword(ft, "columns", m + ao), rdDword(ft, "start", m + ao),
                                      rdDword(ft, "count", m + ao), rdFloat1(ft, "fps", m + ao)};
                    }
                }
                to.push_back(std::move(c));
            }
        };
        try { readCards(gt, g, out.cards, mapHas); } catch (const std::exception&) {}

        auto readNumbers = [&](const std::string& bt, size_t at0, MapSkyParams& p, bool& has) {
            std::string st;
            size_t s = ptrField(bt, "sky", at0, st);
            has = s != 0;
            if (s) {
                size_t fa; json ffj;
                if (fOff(st, "flags", s, fa, ffj)) p.flags = rd8(fa);
                p.dayBrightness = rdFloat1(st, "dayBrightness", s);
                p.dayHazeBottom = rdFloat1(st, "dayHazeBottom", s);
                p.dayHazeDensity = rdFloat1(st, "dayHazeDensity", s);
                p.dayHazeFalloff = rdFloat1(st, "dayHazeFalloff", s);
                p.dayLightIntensity = rdFloat1(st, "dayLightIntensity", s);
                p.dayStarDensity = rdFloat1(st, "dayStarDensity", s);
                p.nightBrightness = rdFloat1(st, "nightBrightness", s);
                p.nightHazeBottom = rdFloat1(st, "nightHazeBottom", s);
                p.nightHazeDensity = rdFloat1(st, "nightHazeDensity", s);
                p.nightHazeFalloff = rdFloat1(st, "nightHazeFalloff", s);
                p.nightLightIntensity = rdFloat1(st, "nightLightIntensity", s);
                p.nightStarDensity = rdFloat1(st, "nightStarDensity", s);
                p.verticalOffset = rdFloat1(st, "verticalOffset", s);
            }
        };
        try { readNumbers(gt, g, out.params, mapHas); } catch (const std::exception&) {}

        // Haze, per env block (gw2-sky.md amendment 2026-10-17). A haze
        // ptr_array_ptr holds pointers to PackMapEnvDataHaze*; several blocks
        // may point at the same record.
        auto readHaze = [&](const std::string& blockType, size_t block, std::vector<MapHaze>& out) {
            size_t o; json fj;
            if (!fieldOffset(blockType, "haze", o, fj)) return;
            const std::string ht = subType(fj, "element");
            if (ht.empty()) return;
            uint32_t n = 0;
            size_t base = arrayAt(block + o, n);
            if (!base || n > 16) return;
            auto colour = [&](const char* name, size_t e, float c[4]) {
                size_t a; json cf;
                if (!fOff(ht, name, e, a, cf)) return;
                // byte4 stored B, G, R, A (0x140c889e0: byte 2 -> x ... byte 3 -> w).
                c[0] = rd8(a + 2) / 255.f; c[1] = rd8(a + 1) / 255.f; c[2] = rd8(a) / 255.f; c[3] = rd8(a + 3) / 255.f;
            };
            for (uint32_t i = 0; i < n; ++i) {
                size_t e = follow(base + (size_t)i * ptr_);
                if (!e) continue;
                MapHaze h;
                colour("nearColor", e, h.nearColor);
                colour("farColor", e, h.farColor);
                colour("heightColor", e, h.heightColor);
                rdFloat2(ht, "distRange", e, h.distRange);
                rdFloat2(ht, "heightRange", e, h.heightRange);
                rdFloat2(ht, "sunDirRange", e, h.sunDirRange);
                h.depthCue = rdFloat1(ht, "depthCue", e);
                out.push_back(h);
            }
        };
        try { readHaze(gt, g, out.haze); } catch (const std::exception&) { out.haze.clear(); }
        // Wind: a ptr_array_ptr of PackMapEnvDataWind*, byte fields (any env block: dataGlobal, a zone).
        auto readWind = [&](const std::string& gt, size_t g, std::vector<MapWind>& windOut) {
            size_t o; json fj;
            const std::string wt = fieldOffset(gt, "wind", o, fj) ? subType(fj, "element") : std::string();
            uint32_t n = 0;
            const size_t base = wt.empty() ? 0 : arrayAt(g + o, n);
            for (uint32_t i = 0; base && n <= 16 && i < n; ++i) {
                const size_t e = follow(base + (size_t)i * ptr_);
                if (!e) continue;
                MapWind w;
                auto byte = [&](const char* name, uint8_t& v) {
                    size_t a; json cf;
                    if (!fOff(wt, name, e, a, cf)) return false;
                    v = rd8(a);
                    return true;
                };
                byte("azimuth", w.azimuth);
                byte("elevation", w.elevation);
                byte("noise", w.noise);
                byte("speed", w.speed);
                byte("gust", w.gust);
                byte("gustFreq", w.gustFreq);
                w.hasGustSpeed = byte("gustSpeed", w.gustSpeed);
                windOut.push_back(w);
            }
        };
        try { readWind(gt, g, out.wind); } catch (const std::exception&) { out.wind.clear(); }
        // Effect: a ptr_array_ptr of PackMapEnvDataEffect*, like haze (any env block: dataGlobal, a zone).
        auto readEffects = [&](const std::string& gt, size_t g, std::vector<MapEnvEffect>& effOut) {
            size_t o; json fj;
            const std::string et = fieldOffset(gt, "effect", o, fj) ? subType(fj, "element") : std::string();
            uint32_t n = 0;
            const size_t base = et.empty() ? 0 : arrayAt(g + o, n);
            for (uint32_t i = 0; base && n <= 16 && i < n; ++i) {
                const size_t e = follow(base + (size_t)i * ptr_);
                if (!e) continue;
                MapEnvEffect x;
                auto colour = [&](const char* name, uint32_t bit, float c[4]) {
                    size_t a; json cf;
                    if (!fOff(et, name, e, a, cf)) return;
                    c[0] = rd8(a + 2) / 255.f; c[1] = rd8(a + 1) / 255.f; c[2] = rd8(a) / 255.f; c[3] = rd8(a + 3) / 255.f;
                    x.has |= bit;
                };
                auto scalar = [&](const char* name, uint32_t bit, float& v) {
                    size_t a; json cf;
                    if (!fOff(et, name, e, a, cf)) return;
                    v = rdf(a);
                    x.has |= bit;
                };
                using F = MapEnvEffect;
                colour("glow", F::Glow, x.glow);
                colour("tintColor", F::TintColor, x.tintColor);
                colour("tintTargetColor", F::TintTargetColor, x.tintTargetColor);
                colour("glowLevel", F::GlowLevel, x.glowLevel);
                scalar("saturation", F::Saturation, x.saturation);
                scalar("tintAmount", F::TintAmount, x.tintAmount);
                scalar("tintFocus", F::TintFocus, x.tintFocus);
                scalar("glowAmplify", F::GlowAmplify, x.glowAmplify);
                scalar("focalDepth", F::FocalDepth, x.focalDepth);
                scalar("focalRange", F::FocalRange, x.focalRange);
                scalar("ssaoAmount", F::SsaoAmount, x.ssaoAmount);
                scalar("ssaoBrighten", F::SsaoBrighten, x.ssaoBrighten);
                scalar("ssaoContrast", F::SsaoContrast, x.ssaoContrast);
                scalar("ssaoSunScale", F::SsaoSunScale, x.ssaoSunScale);
                size_t a; json cf;
                if (fOff(et, "flags", e, a, cf)) { x.flags = rd32(a); x.has |= F::Flags; }
                if (fOff(et, "clutTexturePath", e, a, cf)) { x.clutFile = decodeFilenameAt(a); x.has |= F::Clut; }
                effOut.push_back(x);
            }
        };
        try { readEffects(gt, g, out.effect); } catch (const std::exception&) { out.effect.clear(); }
        auto readEye = [&](const std::string& t, size_t at0, MapEnvEye& eye) {
            std::string xt;
            const size_t x = ptrField(t, "ext", at0, xt);
            if (!x) return;
            MapEnvEye v;
            const std::pair<const char*, float*> all[] = {
                {"brightTime", &v.brightTime}, {"dimTime", &v.dimTime}, {"darkCoeff", &v.darkCoeff}, {"darkExp", &v.darkExp},
                {"darkMin", &v.darkMin}, {"darkMax", &v.darkMax}, {"brightMin", &v.brightMin}, {"brightMax", &v.brightMax},
                {"brightScale", &v.brightScale}, {"darkScale", &v.darkScale}};
            for (const auto& [name, to] : all) {
                size_t a; json cf;
                if (!fOff(xt, name, x, a, cf)) return;
                *to = rdf(a);
            }
            v.present = true;
            eye = v;
        };
        try { readEye(gt, g, out.eye); } catch (const std::exception&) {}
        auto readBytes = [&](const std::string& t, const char* name, size_t e) {
            std::vector<uint8_t> v;
            size_t o; json fj;
            uint32_t n = 0;
            const size_t base = fieldOffset(t, name, o, fj) ? arrayAt(e + o, n) : 0;
            if (base && n <= 64 && base + n <= n_)
                for (uint32_t i = 0; i < n; ++i) v.push_back(rd8(base + i));
            return v;
        };
        try { out.nightMods = readBytes(gt, "nightMods", g); } catch (const std::exception&) {}
        // Particle fields: a ptr_array_ptr of PackMapEnvDataPField*, like effect. The zones have lists of their own.
        auto readFields = [&](const std::string& ot, size_t oe, std::vector<MapParticleField>& fieldsOut,
                              std::vector<MapParticleFieldCutout>& cutsOut) {
            size_t o; json fj;
            const std::string pt = fieldOffset(ot, "particleFields", o, fj) ? subType(fj, "element") : std::string();
            uint32_t n = 0;
            const size_t base = pt.empty() ? 0 : arrayAt(oe + o, n);
            for (uint32_t i = 0; base && n <= 256 && i < n; ++i) {
                const size_t e = follow(base + (size_t)i * ptr_);
                if (!e) continue;
                MapParticleField x;
                auto word = [&](const char* name, uint32_t& v) {
                    size_t a; json cf;
                    if (fOff(pt, name, e, a, cf)) v = cf.value("kind", std::string()) == "word" ? rd16(a) : rd32(a);
                };
                x.name = nameAt(pt, "name", e);
                x.altitude = rdFloat1(pt, "altitude", e);
                x.depth = rdFloat1(pt, "depth", e);
                x.deviation = rdFloat1(pt, "deviation", e);
                x.fade = rdFloat1(pt, "fade", e);
                x.texFPS = rdFloat1(pt, "texFPS", e);
                rdFloat2(pt, "angle", e, x.angle);
                rdFloat2(pt, "clustering", e, x.clustering);
                rdFloat2(pt, "deviationSpeed", e, x.deviationSpeed);
                rdFloat2(pt, "lifetime", e, x.lifetime);
                rdFloat2(pt, "opacity", e, x.opacity);
                rdFloat2(pt, "period", e, x.period);
                rdFloat2(pt, "rotation", e, x.rotation);
                rdFloat2(pt, "scaleX", e, x.scaleX);
                rdFloat2(pt, "scaleY", e, x.scaleY);
                rdFloat2(pt, "speed", e, x.speed);
                size_t a; json cf;
                if (fOff(pt, "fieldDirection", e, a, cf)) for (int k = 0; k < 3; ++k) x.fieldDirection[k] = rdf(a + 4 * k);
                if (fOff(pt, "texColRow", e, a, cf)) { x.texColRow[0] = rd32(a); x.texColRow[1] = rd32(a + 4); }
                if (fOff(pt, "type", e, a, cf)) x.type = rd8(a);
                word("clusterCount", x.clusterCount);
                word("extent", x.extent);
                word("flags", x.flags);
                word("particleCount", x.particleCount);
                word("seed", x.seed);
                x.texFile = fileAt(pt, "texPath", e);
                fieldsOut.push_back(x);
            }
            Arr cut = arrayField(ot, "particleFieldCutouts", oe);
            for (uint32_t i = 0; i < cut.n; ++i) {
                const size_t e = cut.base + (size_t)i * cut.size;
                MapParticleFieldCutout c;
                c.name = nameAt(cut.type, "name", e);
                rdFloat4(cut.type, "x", e, c.x);
                rdFloat4(cut.type, "y", e, c.y);
                rdFloat4(cut.type, "z", e, c.z);
                cutsOut.push_back(c);
            }
        };
        try { readFields(gt, g, out.particleFields, out.particleFieldCutouts); }
        catch (const std::exception&) { out.particleFields.clear(); out.particleFieldCutouts.clear(); }
        try {
            size_t lo; json lfj;
            if (fieldOffset(root, "dataLocalArray", lo, lfj)) {
                const std::string zt = subType(lfj, "element");
                const int zs = typeSize(zt);
                uint32_t nz = 0;
                size_t zbase = arrayAt(env + lo, nz);
                if (zbase && zs > 0 && nz <= 4096 && zbase + (uint64_t)nz * zs <= n_) {
                    for (uint32_t i = 0; i < nz; ++i) {
                        const size_t e = zbase + (size_t)i * zs;
                        MapEnvZone z;
                        try { z.name = nameAt(zt, "name", e); } catch (const std::exception&) {}
                        try { readHaze(zt, e, z.haze); } catch (const std::exception&) { z.haze.clear(); }
                        // 2026-11-10: the zone's own post effect and lighting (Comosus Isle's cave: a purple rig and
                        // its own clut); the slots as dataGlobal's
                        try { readEffects(zt, e, z.effect); } catch (const std::exception&) { z.effect.clear(); }
                        try { readWind(zt, e, z.wind); } catch (const std::exception&) { z.wind.clear(); }
                        try { readEye(zt, e, z.eye); } catch (const std::exception&) {}
                        try {
                            size_t a; json cf;
                            if (fOff(zt, "flags", e, a, cf)) z.flags = rd32(a);
                            if (fOff(zt, "type", e, a, cf)) z.type = rd8(a);
                            z.nightMods = readBytes(zt, "nightMods", e);
                            if (fOff(zt, "guid", e, a, cf)) z.guid = rd64(a);
                            if (fOff(zt, "bindTarget", e, a, cf)) z.bindTarget = rd64(a);
                        } catch (const std::exception&) {}
                        try { readFields(zt, e, z.particleFields, z.particleFieldCutouts); }
                        catch (const std::exception&) { z.particleFields.clear(); z.particleFieldCutouts.clear(); }
                        try { readNumbers(zt, e, z.params, z.hasSky); } catch (const std::exception&) { z.params = {}; z.hasSky = false; }
                        try { readCards(zt, e, z.cards, z.hasCards); } catch (const std::exception&) { z.cards.clear(); z.hasCards = false; }
                        try { readClouds(zt, e, z.clouds, z.hasClouds); } catch (const std::exception&) { z.clouds.clear(); z.hasClouds = false; }
                        for (int k = 0; k < 3; ++k) {
                            try { z.lighting.push_back(lightingFrom(zt, e, k)); } catch (const std::exception&) { z.lighting.push_back({}); }
                        }
                        try {
                            Arr shapes = arrayField(zt, "shapeArray", e);
                            for (uint32_t k = 0; k < shapes.n && k < 256; ++k) {
                                const size_t se = shapes.base + (size_t)k * shapes.size;
                                size_t vo; json vfj;
                                if (!fieldOffset(shapes.type, "vertexArray", vo, vfj)) continue;
                                uint32_t nv = 0;
                                size_t vb = arrayAt(se + vo, nv);   // float2 elements, 8 bytes each
                                // A ball and a drum have no corners, only a centre and radii.
                                if (nv && (!vb || nv > 4096 || vb + (uint64_t)nv * 8 > n_)) continue;
                                std::vector<std::array<float, 2>> poly;
                                for (uint32_t v = 0; v < nv; ++v) poly.push_back({rdf(vb + 8 * v), rdf(vb + 8 * v + 4)});
                                double a2 = 0;
                                for (size_t v = 0; v < poly.size(); ++v) {
                                    const auto& p = poly[v];
                                    const auto& q = poly[(v + 1) % poly.size()];
                                    a2 += (double)p[0] * q[1] - (double)q[0] * p[1];
                                }
                                z.area += (float)(std::fabs(a2) * 0.5);
                                z.shapes.push_back(std::move(poly));
                                MapEnvZone::ShapeInfo si;
                                try {
                                    size_t a; json cf;
                                    if (fOff(shapes.type, "center", se, a, cf)) for (int c = 0; c < 3; ++c) si.center[c] = rdf(a + 4 * c);
                                    if (fOff(shapes.type, "height", se, a, cf)) si.height = rdf(a);
                                    if (fOff(shapes.type, "fadeHorizInner", se, a, cf)) si.fadeInner = rdf(a);
                                    if (fOff(shapes.type, "fadeHorizOuter", se, a, cf)) si.fadeOuter = rdf(a);
                                    if (fOff(shapes.type, "fadeVertical", se, a, cf)) si.fadeVertical = rdf(a);
                                    if (fOff(shapes.type, "shapeType", se, a, cf)) si.type = rd32(a);
                                } catch (const std::exception&) {}
                                z.shapeInfo.push_back(si);
                            }
                        } catch (const std::exception&) {}
                        out.zones.push_back(std::move(z));
                    }
                }
            }
        } catch (const std::exception&) {}
        // dataOverrideArray[] (2026-11-10): whole-map env presets switched on by name (Comosus Isle's homestead
        // atmospheres: Foggy Forest, Mad King, Aurora, Blazing Lands, Rainbow): name, token, haze, effect, lighting.
        try {
            size_t oo; json ofj;
            if (fieldOffset(root, "dataOverrideArray", oo, ofj)) {
                const std::string ot = subType(ofj, "element");
                const int os = typeSize(ot);
                uint32_t no = 0;
                size_t obase = arrayAt(env + oo, no);
                if (obase && os > 0 && no <= 256 && obase + (uint64_t)no * os <= n_) {
                    for (uint32_t i = 0; i < no; ++i) {
                        const size_t e = obase + (size_t)i * os;
                        MapEnvZone z;
                        try { z.name = nameAt(ot, "name", e); } catch (const std::exception&) {}
                        try { size_t a; json cf; if (fOff(ot, "token", e, a, cf)) z.token = rd64(a); } catch (const std::exception&) {}
                        try { readHaze(ot, e, z.haze); } catch (const std::exception&) { z.haze.clear(); }
                        try { readEffects(ot, e, z.effect); } catch (const std::exception&) { z.effect.clear(); }
                        for (int k = 0; k < 3; ++k) {
                            try { z.lighting.push_back(lightingFrom(ot, e, k)); } catch (const std::exception&) { z.lighting.push_back({}); }
                        }
                        out.overrides.push_back(std::move(z));
                    }
                }
            }
        } catch (const std::exception&) {}
        try {
            std::string pr; uint16_t pv = 0;
            size_t parm = findChunk("parm", &pr, &pv);
            size_t ro; json rf;
            if (parm && !pr.empty() && fieldOffset(pr, "rect", ro, rf))
                for (int k = 0; k < 4; ++k) out.mapRect[k] = rdf(parm + ro + 4 * k);
            if (parm && !pr.empty() && fieldOffset(pr, "flags", ro, rf)) out.mapFlags = rd32(parm + ro);
        } catch (const std::exception&) {}
        for (int k = 0; k < 3; ++k) {
            try { out.lighting.push_back(parseMapEnv(k)); } catch (const std::exception&) { out.lighting.push_back({}); }
        }
        try {
            MapTerrain t = parseTerrain();
            std::vector<float> h;
            for (float z : t.heights) if (std::isfinite(z)) h.push_back(z);
            if (!h.empty()) {
                std::nth_element(h.begin(), h.begin() + h.size() / 2, h.end());
                out.groundZ = h[h.size() / 2];
                out.hasGroundZ = true;
            }
        } catch (const std::exception&) {}

        // gw2-sky.md §7.1: TerrainClient hands the EnvContext
        // (float)(3072 * max(3, round(trn.swapDistance / 3072))); the 3072 is
        // (3072 div V) * V for V = verticesPerChunkSide (32 in the maps read).
        // Without a trn chunk the count keeps its default round(24576 / 3072).
        try {
            std::string tr; uint16_t tv = 0;
            size_t trn = findChunk("trn", &tr, &tv);
            size_t so; json sf;
            if (trn && !tr.empty() && fieldOffset(tr, "swapDistance", so, sf)) {
                const float swap = rdf(trn + so);
                if (std::isfinite(swap))
                    out.skyDistance = 3072.0f * std::max(3.0f, std::round(swap / 3072.0f));
            }
        } catch (const std::exception&) {}
        return out;
    }

    // Star field of a sky's `starFile` (docs/research/gw2-sky.md §8.2): a PF
    // packfile whose chunk `STAR` (v0) the game reads as
    //   +0 float S (size scale), +4 array_ptr of 24-byte stars, then a filename
    //   (the atlas texture, a plain DDS).
    // The template carries no STAR chunk, so this is an explicit reader of that
    // layout; the array_ptr and filename take this file's pointer size.
    struct MapStar { float e0 = 0, e1 = 0, u0 = 0, u1 = 0, v0 = 0, v1 = 0; };  // azimuth, elevation (rad), atlas rect
    struct MapStars {
        bool present = false;                    // STAR chunk found
        float scale = 0;                         // S
        uint32_t atlas = 0;                      // atlas texture fileId, 0 if none
        std::vector<MapStar> stars;
        std::string error;                       // set: the chunk does not hold together (stars empty)
    };

    // Every read is checked against the STAR chunk itself, not just the file:
    // the header must fit, the count x 24 bytes of stars must lie inside the
    // chunk (checked in 64 bits before anything is reserved, so a corrupt count
    // cannot ask for gigabytes) and the atlas filename must point into it. A
    // chunk that fails any of these comes back present, with `error` set and no
    // stars; nothing here throws for it.
    MapStars parseStars() {
        MapStars out;
        size_t c = 0, end = 0;
        uint16_t ver = 0;
        try {
            if (!findChunkSpan("STAR", c, end, ver)) return out;
        } catch (const std::exception&) {
            return out;   // the chunk table itself is cut short: no STAR chunk to speak of
        }
        out.present = true;
        auto bad = [&](const std::string& why) {
            out.stars.clear();
            out.atlas = 0;
            out.error = "STAR: " + why;
            return out;
        };
        if (end > n_) return bad("chunk runs past the end of the file");
        if (ver != 0) return bad("unsupported chunk version " + std::to_string(ver) + " (only v0 is known)");
        const size_t head = 8 + 2 * (size_t)ptr_;   // S, count, star array, atlas filename
        if (end < c || end - c < head) return bad("chunk too short for its header");
        out.scale = rdf(c);
        const uint32_t n = rd32(c + 4);
        const size_t arr = c + 8;
        const uint64_t rel = rdPtr(arr);
        if (n) {
            if (!rel) return bad(std::to_string(n) + " stars but a null star array");
            const uint64_t base = (uint64_t)arr + rel;   // a backward pointer wraps far past `end`
            if (base < c || base > end || (uint64_t)n * 24 > end - base)
                return bad(std::to_string(n) + " stars (" + std::to_string((uint64_t)n * 24) +
                           " bytes) do not fit in the chunk");
            out.stars.reserve(n);   // bounded by the chunk's size / 24
            for (uint32_t i = 0; i < n; ++i) {
                size_t e = (size_t)base + (size_t)i * 24;
                out.stars.push_back({rdf(e), rdf(e + 4), rdf(e + 8), rdf(e + 12), rdf(e + 16), rdf(e + 20)});
            }
        }
        const size_t name = arr + ptr_;
        if (const uint64_t nrel = rdPtr(name)) {
            const uint64_t t = (uint64_t)name + nrel;
            if (t < c || t > end || end - t < 4) return bad("atlas filename reference points outside the chunk");
            out.atlas = decodeFilenameAt(name);
        }
        return out;
    }

    // Map prop placement: one placed model instance in an `area` (map) packfile.
    struct MapProp {
        uint32_t fileId = 0;   // model .modl fileId (0 = none)
        float pos[3] = {0, 0, 0};
        float rot[3] = {0, 0, 0}; // Euler angles (radians)
        float scale = 1.0f;
        float bounds[4] = {0, 0, 0, 0};
        uint8_t color[4] = {0, 0, 0, 0};  // `color` byte4, as stored (meaning UNPROVEN, world-materials §3)
        uint64_t animSequence = 0;        // propAnimArray only: the clip's token64 name (world-materials §5)
        // prp2 `guid` qword, as stored (a havk propModels `token` names it, world-frame §7.1).
        // A propInstanceArray transform's struct has none: it carries its base record's,
        // which is what the laye chunk lists (its layers are the base's).
        uint64_t guid = 0;
        // The placement's own number: `guid`, and for a propInstanceArray transform its entry of
        // `origGuidArray` (as long as `transforms` on every map; 0 = none). The laye chunk lists the
        // transforms by it one by one, and a copy can be on other layers than its base.
        uint64_t own = 0;
        // `lod1`, `lod2` (float) and `flags` (MapPropFlags dword), as stored; a
        // propInstanceArray transform has its base record's. Bit 16 is OVERRIDE_LOD:
        // the client passes lod1 / lod2 to the model only when it is set and they are
        // not both 0 (Gw2-64.exe 0x140cb3f05; docs/research/gw2-model-lods.md).
        float lod1 = 0, lod2 = 0;
        uint32_t flags = 0;
        // `blitTextures` (array of filename), as stored: per-placement texture swaps for the model's textures whose
        // blitId names a slot (2026-11-10, read from Comosus Isle: rock 1831435 "propmatf" = its projector takes slot 6,
        // 1831528 "propmate" its projector slot 5, "propmata".."propmatd" (diffuse / normal / decal / decal normal)
        // slots 0..3; Gw2-64.exe not read: the letter -> slot table is UNPROVEN beyond those). 0 = no swap.
        uint32_t blit[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        uint32_t blitCount = 0;
        // `constants` (PackMapPropConstantV*), as stored: `token` a MatConstant name, `submodel` which of the
        // model's meshes / materials it is for. `permutation`: a token64 naming one of the MODL's permutations.
        struct Constant { uint32_t token = 0; float value[4] = {0, 0, 0, 0}; uint32_t submodel = 0; };
        std::vector<Constant> constants;
        uint64_t permutation = 0;
        // As stored, no known use: `sortLayer`, `byte`; propMetaArray's `layerMask` and `glomType`.
        uint8_t sortLayer = 0, byteValue = 0, glomType = 0;
        uint32_t layerMask = 0;
        // The prp2 array this placement came from: "propArray", "propAnimArray",
        // "propMetaArray" or "propInstanceArray" (a base placement or one of its transforms).
        std::string group;
    };

    // Map terrain: a height-map grid (GW2 is Z-up, so heights are the Z axis).
    struct MapTerrain {
        bool present = false;
        uint32_t dimX = 0, dimY = 0;      // grid dimensions (tiles)
        float swapDistance = 0;
        uint32_t vertsPerChunkSide = 0;
        std::vector<float> heights;       // row-major height samples
        float rect[4] = {0, 0, 0, 0};     // map world rect (x0,y0,x1,y1) from the parm chunk
        bool hasRect = false;
        // `tileFlagArray`: 2 bits per tile, 16 tiles a dword, row-major over dimX x dimY from the north-west
        // (Gw2-64.exe's getter: (flags[i >> 4] >> ((i & 15) * 2)) & 3, i = y * dimX + x; read 2026-11-10). The
        // code picks the tile's entry in its chunk's surfaceIndexArray (the client's next call).
        std::vector<uint32_t> tileFlags;
        // chunkArray[].chunkFlags, chunk order (row-major from the north-west), as stored (the client keeps bits
        // 2, 4, 8 and 0x20 and inverts bit 1; world/terrain.cpp reads holes from them).
        std::vector<uint32_t> chunkFlags;
        // chunkArray[].surfaceIndexArray, chunk order: the row of `surf` each of the four tile codes stands for
        // (0xFFFF = none; also where a chunk stores fewer). Empty when the version has no such field.
        std::vector<std::array<uint16_t, 4>> chunkSurfaces;
    };

    /// @brief Every chunk in the packfile, in file order, as (fourcc, version).
    std::vector<std::pair<std::string, uint16_t>> chunkList() const {
        std::vector<std::pair<std::string, uint16_t>> out;
        size_t pos = rd16(6); // headerSize
        while (pos + 16 <= n_) {
            char fourcc[5] = {0};
            std::memcpy(fourcc, d_ + pos, 4);
            const size_t next = pos + 8 + rd32(pos + 4);
            if (next <= pos || next > n_) break;   // a truncated final chunk is not listed
            out.emplace_back(fourcc, rd16(pos + 8));
            pos = next;
        }
        return out;
    }

    MapTerrain parseTerrain() {
        MapTerrain out;
        // Map world rect (terrain placement) from the parm chunk.
        {
            std::string proot; uint16_t pver = 0;
            size_t parm = findChunk("parm", &proot, &pver);
            size_t po; json pf;
            if (parm && !proot.empty() && fieldOffset(proot, "rect", po, pf)) {
                for (int k = 0; k < 4; ++k) out.rect[k] = rdf(parm + po + 4 * k);
                out.hasRect = true;
            }
        }
        std::string root; uint16_t ver = 0;
        size_t trn = findChunk("trn", &root, &ver);
        if (!trn || root.empty()) return out;
        size_t off; json f;
        if (fieldOffset(root, "dims", off, f)) { out.dimX = rd32(trn + off); out.dimY = rd32(trn + off + 4); }
        if (fieldOffset(root, "swapDistance", off, f)) out.swapDistance = rdf(trn + off);
        if (fieldOffset(root, "verticesPerChunkSide", off, f)) out.vertsPerChunkSide = rd32(trn + off);
        if (fieldOffset(root, "heightMapArray", off, f)) {
            uint32_t n = 0; size_t base = arrayAt(trn + off, n);
            if (n > 16u * 1024 * 1024) n = 16u * 1024 * 1024;
            out.heights.reserve(n);
            for (uint32_t i = 0; base && i < n; ++i) out.heights.push_back(rdf(base + 4u * i));
        }
        if (fieldOffset(root, "tileFlagArray", off, f)) {
            uint32_t n = 0; size_t base = arrayAt(trn + off, n);
            if (n > 16u * 1024 * 1024) n = 16u * 1024 * 1024;
            out.tileFlags.reserve(n);
            for (uint32_t i = 0; base && i < n; ++i) out.tileFlags.push_back(rd32(base + 4u * i));
        }
        if (fieldOffset(root, "chunkArray", off, f)) {
            uint32_t n = 0; size_t base = arrayAt(trn + off, n);
            const std::string ct = f["element"].value("struct", std::string());
            const int cs = typeSize(ct);
            size_t fo; json ff;
            if (cs > 0 && fieldOffset(ct, "chunkFlags", fo, ff))
                for (uint32_t i = 0; base && i < n && i < 65536; ++i) out.chunkFlags.push_back(rd32(base + (size_t)i * cs + fo));
            if (cs > 0 && fieldOffset(ct, "surfaceIndexArray", fo, ff))
                for (uint32_t i = 0; base && i < n && i < 65536; ++i) {
                    std::array<uint16_t, 4> own{0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};
                    uint32_t m = 0; const size_t at = arrayAt(base + (size_t)i * cs + fo, m);
                    for (uint32_t k = 0; at && k < m && k < 4; ++k) own[k] = rd16(at + 2u * k);
                    out.chunkSurfaces.push_back(own);
                }
        }
        out.present = !out.heights.empty() && out.dimX > 0 && out.dimY > 0;
        return out;
    }

    /// @brief `trn.materials` -> the terrain's texture table and per-chunk
    ///        materials (docs/research/gw2-world-frame.md §4).
    ///
    /// Read by template field name, version-agnostic: nested struct names come
    /// from each field's own `target` / `element` / `type`.
    struct MapTerrainMaterials {
        bool present = false;
        /// One `texFileArray` entry, as stored.
        struct Tex {
            uint32_t token = 0;          ///< `tokenName` (base-23 Token: "color", "blend", "normal", ...)
            uint32_t flags = 0;          ///< the first `flags` field (dword)
            uint32_t fileId = 0;         ///< `filename`; 0 for a paged-image page reference
            uint32_t coord[2] = {0, 0};  ///< the second `flags` field (dword2): page-image coord, in chunks (§4.2)
            uint32_t layer = 0;          ///< `layer`: paged-image layer (0xFFFFFFFF for a texture file)
        };
        std::vector<uint32_t> texFileIds;  ///< materials.texFileArray[].filename (0 kept)
        std::vector<Tex> texFiles;         ///< the same entries in full
        /// A chunk's `uvData` target (PackMapTerrainChunkUVDataV*), as stored.
        struct UvData {
            float translation[2]{}, xScaleRange[2]{}, yScaleRange[2]{}, scaleSpeed[2]{};
            float rotation = 0;
        };
        struct Chunk {
            uint32_t materialFileId = 0;          ///< loResMaterial.materialFile
            std::vector<uint32_t> texIndices;     ///< loResMaterial.texIndexArray
            uint32_t hiMaterialFileId = 0;        ///< hiResMaterial.materialFile
            std::vector<uint32_t> hiTexIndices;   ///< hiResMaterial.texIndexArray
            uint8_t tiling[3] = {0, 0, 0};        ///< `tiling`, as stored: one per UV set; [1] and [2] are ground repeats per chunk
            int tilingCount = 0;                  ///< bytes of `tiling` this version has (1 or 3)
            bool hasUvData = false;               ///< `uvData` pointer is non-null
            UvData uv;                            ///< `uvData`'s fields when hasUvData, else 0
        };
        std::vector<Chunk> chunks;  ///< per terrain chunk, chunk order (index = cy * chunksX + cx)
        uint32_t pimgFileId = 0;    ///< materials.pagedImage: the terrain's paged image (PIMG) file
    };

    MapTerrainMaterials parseTerrainMaterials() {
        MapTerrainMaterials out;
        std::string root; uint16_t ver = 0;
        size_t trn = findChunk("trn", &root, &ver);
        if (!trn || root.empty()) return out;
        auto sub = [](const json& fj, const char* key) -> std::string {
            return (fj.contains(key) && fj[key].is_object()) ? fj[key].value("struct", std::string()) : std::string();
        };
        size_t off; json f;
        if (!fieldOffset(root, "materials", off, f)) return out;
        const std::string mt = sub(f, "target");
        const size_t m = follow(trn + off);
        if (!m || mt.empty()) return out;
        out.present = true;
        if (fieldOffset(mt, "pagedImage", off, f)) out.pimgFileId = decodeFilenameAt(m + off);

        // texFileArray
        if (fieldOffset(mt, "texFileArray", off, f)) {
            const std::string tt = sub(f, "element");
            const int ts = typeSize(tt);
            uint32_t n = 0; size_t base = arrayAt(m + off, n);
            if (!base || ts <= 0 || base + (uint64_t)n * ts > n_) n = 0;
            // The template names two fields of this struct `flags`: a dword, then
            // a dword2 that holds the page coord (§4.2). Find each by name + kind.
            auto named = [&](const char* name, const char* kind, size_t& o) {
                if (!types_->contains(tt)) return false;
                size_t at = 0;
                for (const auto& fj : (*types_)[tt]["fields"]) {
                    if (fj.value("name", std::string()) == name && fj.value("kind", std::string()) == kind) { o = at; return true; }
                    at += fieldSize(fj);
                }
                return false;
            };
            size_t oTok = 0, oFl = 0, oFn = 0, oCo = 0, oLa = 0;
            const bool hTok = named("tokenName", "dword", oTok), hFl = named("flags", "dword", oFl),
                       hFn = named("filename", "filename", oFn), hCo = named("flags", "dword2", oCo),
                       hLa = named("layer", "dword", oLa);
            for (uint32_t i = 0; i < n; ++i) {
                const size_t e = base + (size_t)i * ts;
                MapTerrainMaterials::Tex t;
                if (hTok) t.token = rd32(e + oTok);
                if (hFl) t.flags = rd32(e + oFl);
                if (hFn) t.fileId = decodeFilenameAt(e + oFn);
                if (hCo) { t.coord[0] = rd32(e + oCo); t.coord[1] = rd32(e + oCo + 4); }
                if (hLa) t.layer = rd32(e + oLa);
                out.texFileIds.push_back(t.fileId);
                out.texFiles.push_back(t);
            }
        }

        // materials[] (one per chunk): tiling, hiResMaterial, loResMaterial, uvData
        if (fieldOffset(mt, "materials", off, f)) {
            const std::string ct = sub(f, "element");
            const int cs = typeSize(ct);
            uint32_t n = 0; size_t base = arrayAt(m + off, n);
            if (!base || cs <= 0 || base + (uint64_t)n * cs > n_) n = 0;
            auto readMat = [&](size_t e, const char* name, uint32_t& file, std::vector<uint32_t>& idx) {
                size_t o; json fj;
                if (!fieldOffset(ct, name, o, fj)) return;
                const std::string at = fj.value("type", std::string());
                size_t fo; json ff;
                if (fieldOffset(at, "materialFile", fo, ff)) file = decodeFilenameAt(e + o + fo);
                if (fieldOffset(at, "texIndexArray", fo, ff)) {
                    uint32_t k = 0; size_t ib = arrayAt(e + o + fo, k);
                    if (!ib || ib + 4ull * k > n_) k = 0;
                    for (uint32_t j = 0; j < k; ++j) idx.push_back(rd32(ib + 4u * j));
                }
            };
            out.chunks.reserve(n);
            for (uint32_t i = 0; i < n; ++i) {
                const size_t e = base + (size_t)i * cs;
                MapTerrainMaterials::Chunk c;
                readMat(e, "loResMaterial", c.materialFileId, c.texIndices);
                readMat(e, "hiResMaterial", c.hiMaterialFileId, c.hiTexIndices);
                size_t o; json fj;
                if (fieldOffset(ct, "tiling", o, fj)) {
                    c.tilingCount = fj.value("kind", std::string()) == "array" ? std::min(3, fj.value("count", 0)) : 1;
                    for (int k = 0; k < c.tilingCount; ++k) c.tiling[k] = rd8(e + o + k);
                }
                if (fieldOffset(ct, "uvData", o, fj)) {
                    // ptr -> PackMapTerrainChunkUVDataV*, read by field name.
                    const size_t u = follow(e + o);
                    const std::string ut = sub(fj, "target");
                    c.hasUvData = u != 0;
                    if (u && !ut.empty() && u + (uint64_t)typeSize(ut) <= n_) {
                        rdFloat2(ut, "translation", u, c.uv.translation);
                        rdFloat2(ut, "xScaleRange", u, c.uv.xScaleRange);
                        rdFloat2(ut, "yScaleRange", u, c.uv.yScaleRange);
                        rdFloat2(ut, "scaleSpeed", u, c.uv.scaleSpeed);
                        c.uv.rotation = rdFloat1(ut, "rotation", u);
                    }
                }
                out.chunks.push_back(std::move(c));
            }
        }
        return out;
    }

    /// @brief A PIMG paged image's `PGTB` table: its layers and stripped pages
    ///        (docs/research/gw2-world-frame.md §4.2).
    struct MapPagedImage {
        bool present = false;
        struct Layer { uint32_t strippedDims[2] = {0, 0}; uint32_t strippedFormat = 0; };
        struct Page {
            uint32_t layer = 0;
            uint32_t coord[2] = {0, 0};   ///< page coord (pages, not chunks)
            uint32_t fileId = 0;          ///< `filename`; 0 = no texture (see solidColor)
            uint32_t flags = 0;
            uint8_t solidColor[4] = {0, 0, 0, 0};
        };
        std::vector<Layer> layers;
        std::vector<Page> strippedPages;
    };

    MapPagedImage parsePagedImage() {
        MapPagedImage out;
        std::string root; uint16_t ver = 0;
        size_t p = findChunk("PGTB", &root, &ver);
        if (!p || root.empty()) return out;
        out.present = true;
        auto sub = [](const json& fj) -> std::string {
            return (fj.contains("element") && fj["element"].is_object()) ? fj["element"].value("struct", std::string())
                                                                           : std::string();
        };
        size_t off; json f;
        if (fieldOffset(root, "layers", off, f)) {
            const std::string lt = sub(f);
            const int ls = typeSize(lt);
            uint32_t n = 0; size_t base = arrayAt(p + off, n);
            if (!base || ls <= 0 || base + (uint64_t)n * ls > n_) n = 0;
            for (uint32_t i = 0; i < n; ++i) {
                const size_t e = base + (size_t)i * ls;
                MapPagedImage::Layer l;
                size_t o; json fj;
                if (fieldOffset(lt, "strippedDims", o, fj)) { l.strippedDims[0] = rd32(e + o); l.strippedDims[1] = rd32(e + o + 4); }
                if (fieldOffset(lt, "strippedFormat", o, fj)) l.strippedFormat = rd32(e + o);
                out.layers.push_back(l);
            }
        }
        if (fieldOffset(root, "strippedPages", off, f)) {
            const std::string pt = sub(f);
            const int ps = typeSize(pt);
            uint32_t n = 0; size_t base = arrayAt(p + off, n);
            if (!base || ps <= 0 || base + (uint64_t)n * ps > n_) n = 0;
            for (uint32_t i = 0; i < n; ++i) {
                const size_t e = base + (size_t)i * ps;
                MapPagedImage::Page pg;
                size_t o; json fj;
                if (fieldOffset(pt, "layer", o, fj)) pg.layer = rd32(e + o);
                if (fieldOffset(pt, "coord", o, fj)) { pg.coord[0] = rd32(e + o); pg.coord[1] = rd32(e + o + 4); }
                if (fieldOffset(pt, "filename", o, fj)) pg.fileId = decodeFilenameAt(e + o);
                if (fieldOffset(pt, "flags", o, fj)) pg.flags = rd32(e + o);
                if (fieldOffset(pt, "solidColor", o, fj)) for (int k = 0; k < 4; ++k) pg.solidColor[k] = rd8(e + o + k);
                out.strippedPages.push_back(pg);
            }
        }
        return out;
    }

    // Map water: the rendered water-surface mesh(es) from the `watr` chunk --
    // distinct from the flat gameplay water-plane height parseMapCollision()
    // already reads out of `havk` (that one is a single number for physics;
    // this is the actual per-surface geometry a renderer draws). The field names
    // (waterSurfaceZ, waterSurfaceFlags, vertices) are the game's own: they are in
    // the struct table of its program (PackMapWaterV1, PackMapWaterSurfaceV1), which
    // `gw2dat_cli gen-template` reads.
    // Only the V1 shape (versioned, per-surface) is read; V0's flat
    // waterFoamData/waterChunks arrays aren't decoded here -- fieldOffset()
    // simply won't find "waterSurfaces" on a V0 file, so this comes back
    // `present = false` on one rather than misreading it.
    struct MapWaterSurface {
        float z = 0;
        uint32_t flags = 0;
        std::vector<float> points;  // x,y pairs, at height `z` in map space
        uint64_t guid = 0;          ///< `guid` as stored (WP07; 0 where the version has none)
    };
    struct MapWater {
        bool present = false;                 ///< at least one surface was read
        bool chunk = false;                   ///< the map has a `watr` chunk
        uint16_t version = 0;                 ///< its chunk version
        bool hasSurfacesField = false;        ///< the version has `waterSurfaces` (V1; V0 has not)
        bool hasPlane = false;                ///< `waterPlaneZ` read (V1)
        float planeZ = 0;                     ///< `waterPlaneZ` as stored, map-space z
        uint32_t flags = 0;                   ///< `waterFlags` as stored (V1)
        std::vector<MapWaterSurface> surfaces;
        /// Why part of a present chunk was not read ("" = nothing skipped):
        /// no template root for its version, or a surface struct without the
        /// fields read here.
        std::string problem;
    };

    MapWater parseWater() {
        MapWater out;
        std::string root; uint16_t ver = 0;
        size_t w = findChunk("watr", &root, &ver);
        if (!w) return out;
        out.chunk = true;
        out.version = ver;
        if (root.empty()) {
            out.problem = "no template struct for watr v" + std::to_string(ver) + "; chunk not read";
            return out;
        }
        size_t off; json f;
        if (fieldOffset(root, "waterPlaneZ", off, f) && f.value("kind", std::string()) == "float") {
            out.planeZ = rdf(w + off);
            out.hasPlane = true;
        }
        if (fieldOffset(root, "waterFlags", off, f) && f.value("kind", std::string()) == "dword") out.flags = rd32(w + off);
        if (!fieldOffset(root, "waterSurfaces", off, f)) return out;
        out.hasSurfacesField = true;
        std::string st = f["element"].value("struct", std::string());
        int ss = typeSize(st);
        uint32_t sn = 0; size_t sbase = arrayAt(w + off, sn);
        if (sn > 100000) sn = 100000;
        size_t zo, flo, vo; json zf, flf, vf;
        if (ss <= 0 || !fieldOffset(st, "waterSurfaceZ", zo, zf) ||
            !fieldOffset(st, "waterSurfaceFlags", flo, flf) || !fieldOffset(st, "vertices", vo, vf)) {
            out.problem = std::to_string(sn) + " waterSurfaces not read: surface struct '" + st +
                          "' lacks waterSurfaceZ, waterSurfaceFlags or vertices";
            return out;
        }
        for (uint32_t i = 0; sbase && i < sn; ++i) {
            size_t se = sbase + (size_t)i * ss;
            MapWaterSurface s;
            s.z = rdf(se + zo);
            s.flags = rd32(se + flo);
            {
                size_t go; json gf;
                if (fieldOffset(st, "guid", go, gf) && gf.value("kind", std::string()) == "qword") s.guid = rd64(se + go);
            }
            uint32_t vn = 0; size_t vbase = arrayAt(se + vo, vn);
            if (vn > 1000000) vn = 1000000;
            for (uint32_t k = 0; vbase && k < vn; ++k) {
                s.points.push_back(rdf(vbase + 8u * k));
                s.points.push_back(rdf(vbase + 8u * k + 4));
            }
            out.surfaces.push_back(std::move(s));
        }
        out.present = !out.surfaces.empty();
        return out;
    }

    // Shoreline geometry from the `shor` chunk: per-chain 2D point strips
    // (edgeSize-wide foam/wave bands along a coastline) plus the material and
    // texture(s) they're rendered with. The field names are the game's own, from
    // the struct table of its program (MapShore / MapShoreChain; version 3 only
    // adds three simplify* floats this doesn't need, so versions 2 and 3 read the
    // same here). No map of the archive has the chunk, so nothing is proven on
    // real data.
    struct MapShoreChain {
        float offsetDist = 0, opacity = 0, animationSpeed = 0;
        float edgeSize[2] = {0, 0};
        uint32_t flags = 0;
        std::vector<float> points;  // x,y pairs
        uint32_t materialFileId = 0;
        std::vector<uint32_t> textureFileIds;
    };
    struct MapShore {
        bool present = false;
        std::vector<MapShoreChain> chains;
    };

    MapShore parseShore() {
        MapShore out;
        std::string root; uint16_t ver = 0;
        size_t s = findChunk("shor", &root, &ver);
        if (!s || root.empty()) return out;
        size_t off; json f;
        if (!fieldOffset(root, "chains", off, f)) return out;
        std::string ct = f["element"].value("struct", std::string());
        int cs = typeSize(ct);
        uint32_t cn = 0; size_t cbase = arrayAt(s + off, cn);
        if (cn > 100000) cn = 100000;

        size_t offO, opO, asO, esO, flO, ptO, mfO, tfO;
        json offF, opF, asF, esF, flF, ptF, mfF, tfF;
        bool haveCore = cs > 0 && fieldOffset(ct, "offset", offO, offF) && fieldOffset(ct, "opacity", opO, opF) &&
                        fieldOffset(ct, "animationSpeed", asO, asF) && fieldOffset(ct, "edgeSize", esO, esF) &&
                        fieldOffset(ct, "flags", flO, flF) && fieldOffset(ct, "points", ptO, ptF);
        if (!haveCore) return out;
        bool haveMaterial = fieldOffset(ct, "materialFilename", mfO, mfF);
        bool haveTextures = fieldOffset(ct, "textureFilenames", tfO, tfF);

        for (uint32_t i = 0; cbase && i < cn; ++i) {
            size_t ce = cbase + (size_t)i * cs;
            MapShoreChain c;
            c.offsetDist = rdf(ce + offO);
            c.opacity = rdf(ce + opO);
            c.animationSpeed = rdf(ce + asO);
            c.edgeSize[0] = rdf(ce + esO);
            c.edgeSize[1] = rdf(ce + esO + 4);
            c.flags = rd32(ce + flO);

            uint32_t pn = 0; size_t pbase = arrayAt(ce + ptO, pn);
            if (pn > 1000000) pn = 1000000;
            for (uint32_t k = 0; pbase && k < pn; ++k) {
                c.points.push_back(rdf(pbase + 8u * k));
                c.points.push_back(rdf(pbase + 8u * k + 4));
            }

            if (haveMaterial) c.materialFileId = decodeFilenameAt(ce + mfO);
            if (haveTextures) {
                uint32_t tn = 0; size_t tbase = arrayAt(ce + tfO, tn);
                if (tn > 4096) tn = 4096;
                for (uint32_t k = 0; tbase && k < tn; ++k) {
                    uint32_t fid = decodeFilenameAt(tbase + (size_t)k * (size_t)ptr_);
                    if (fid) c.textureFileIds.push_back(fid);
                }
            }
            out.chains.push_back(std::move(c));
        }
        out.present = !out.chains.empty();
        return out;
    }

    /// @brief The `havk` chunk's water fields (docs/research/gw2-world-frame.md §6).
    /// @brief One havk `waterVolumes` element (PackMapCollideWaterVolumeV*), as stored: a pool, or a dry room in the
    ///        sea (gw2-day-night.md, "Under water").
    struct MapWaterVolume {
        uint64_t guid = 0;
        std::string name;
        uint32_t flags = 0;                   ///< bit 0: a dry room
        float verticalRange[2] = {0, 0};      ///< as stored, map-space z: its top, its bottom
        std::vector<float> vertices;          ///< x,y pairs, map space
    };
    struct MapHavokWater {
        bool present = false;                 ///< the map has a havk chunk
        bool hasSurfaceZ = false;             ///< the version has `waterSurfaceZ` (15+)
        float surfaceZ = 0;                   ///< `waterSurfaceZ` as stored, map-space z
        uint32_t flags = 0;                   ///< `flags` as stored; bit 0: there is water everywhere below `surfaceZ`
        uint32_t waterVolumes = 0;            ///< `waterVolumes` count (15+)
        std::vector<MapWaterVolume> volumes;  ///< the elements, read by field name (WP07)
    };

    /// @brief Read havk's water height and water-volume count by field name,
    ///        without its hulls (parseHavok reads those).
    MapHavokWater parseHavokWater() {
        MapHavokWater out;
        std::string root; uint16_t ver = 0;
        const size_t h = findChunk("havk", &root, &ver);
        if (!h || root.empty()) return out;
        out.present = true;
        size_t off; json f;
        if (fieldOffset(root, "waterSurfaceZ", off, f) && f.value("kind", std::string()) == "float") {
            out.surfaceZ = rdf(h + off);
            out.hasSurfaceZ = true;
        }
        if (fieldOffset(root, "flags", off, f)) out.flags = rd32(h + off);
        const FieldArray wv = fieldArray(root, "waterVolumes", h);
        out.waterVolumes = wv.n;
        json fj;
        size_t oG = 0, oN = 0, oF = 0, oR = 0;
        const bool hG = fieldOffset(wv.type, "guid", oG, fj) && fj.value("kind", std::string()) == "qword";
        const bool hN = fieldOffset(wv.type, "name", oN, fj) && fj.value("kind", std::string()) == "wchar_ptr";
        const bool hF = fieldOffset(wv.type, "flags", oF, fj);
        const bool hR = fieldOffset(wv.type, "verticalRange", oR, fj) && fj.value("kind", std::string()) == "float2";
        for (uint32_t i = 0; i < wv.n && i < 100000; ++i) {
            const size_t e = wv.base + (size_t)i * wv.stride;
            MapWaterVolume v;
            if (hG) v.guid = rd64(e + oG);
            if (hN) v.name = readWString(follow(e + oN));
            if (hF) v.flags = rd32(e + oF);
            if (hR) { v.verticalRange[0] = rdf(e + oR); v.verticalRange[1] = rdf(e + oR + 4); }
            const FieldArray vx = fieldArray(wv.type, "vertices", e);
            if (vx.stride == 8)
                for (uint32_t k = 0; k < 2 * vx.n && k < 2000000; ++k) v.vertices.push_back(rdf(vx.base + 4ull * k));
            out.volumes.push_back(std::move(v));
        }
        return out;
    }

    /// @brief River centrelines from the `rive` chunk (docs/research/gw2-world-frame.md §6.3).
    struct MapRivers {
        /// One `properties` entry (PackMapRiverPropertyV*), as stored (WP07): `type` is an unnamed hash
        /// (what it keys is UNPROVEN), `val` a qword, `strVal` a filename (its fileId, 0 = none).
        struct Property { uint32_t type = 0; uint64_t val = 0; uint32_t strVal = 0; };
        struct River {
            std::string name;                 ///< `name` ("" where the version has none)
            std::vector<float> points;        ///< `points`: x,y,z triples, map space
            uint64_t guid = 0;                ///< `guid` as stored (WP07; 0 where the version has none)
            std::vector<Property> properties; ///< the river's `properties` bag, as stored (WP07)
            std::vector<std::vector<Property>> reaches;   ///< `reaches[].properties`, as stored (WP07)
        };
        bool present = false;                 ///< at least one river was read
        uint16_t version = 0;
        std::vector<River> rivers;
        uint32_t droppedPoints = 0;           ///< rivers whose `points` element is not 12 bytes (not read)
    };

    /// @brief Read each river's name and centreline points by field name.
    ///
    /// Width, tessellation and materials are not read: older versions store
    /// them as named fields, but the test maps' versions (5, 6) keep them in a
    /// `properties` bag keyed by unnamed hashes.
    MapRivers parseRivers() {
        MapRivers out;
        std::string root; uint16_t ver = 0;
        const size_t r = findChunk("rive", &root, &ver);
        if (!r || root.empty()) return out;
        out.version = ver;
        const FieldArray rv = fieldArray(root, "rivers", r);
        for (uint32_t i = 0; i < rv.n; ++i) {
            const size_t e = rv.base + (size_t)i * rv.stride;
            MapRivers::River river;
            size_t o; json fj;
            if (fieldOffset(rv.type, "name", o, fj) && fj.value("kind", std::string()) == "wchar_ptr")
                river.name = readWString(follow(e + o));
            if (fieldOffset(rv.type, "guid", o, fj) && fj.value("kind", std::string()) == "qword") river.guid = rd64(e + o);
            // WP07: the properties bags (river and reaches), raw: the hash keys are not decoded.
            auto bag = [&](const std::string& type, size_t at) {
                std::vector<MapRivers::Property> out;
                const FieldArray pa = fieldArray(type, "properties", at);
                size_t oT = 0, oV = 0, oS = 0; json pj;
                const bool hT = fieldOffset(pa.type, "type", oT, pj);
                const bool hV = fieldOffset(pa.type, "val", oV, pj) && pj.value("kind", std::string()) == "qword";
                const bool hS = fieldOffset(pa.type, "strVal", oS, pj) && pj.value("kind", std::string()) == "filename";
                for (uint32_t k = 0; k < pa.n && k < 4096; ++k) {
                    const size_t pe = pa.base + (size_t)k * pa.stride;
                    MapRivers::Property q;
                    if (hT) q.type = rd32(pe + oT);
                    if (hV) q.val = rd64(pe + oV);
                    if (hS) q.strVal = decodeFilenameAt(pe + oS);
                    out.push_back(q);
                }
                return out;
            };
            river.properties = bag(rv.type, e);
            const FieldArray reaches = fieldArray(rv.type, "reaches", e);
            for (uint32_t k = 0; k < reaches.n && k < 4096; ++k)
                river.reaches.push_back(bag(reaches.type, reaches.base + (size_t)k * reaches.stride));
            const FieldArray pts = fieldArray(rv.type, "points", e);
            if (pts.stride == 12) {
                river.points.reserve(3ull * pts.n);
                for (uint32_t k = 0; k < 3 * pts.n; ++k) river.points.push_back(rdf(pts.base + 4ull * k));
            } else if (pts.n) {
                ++out.droppedPoints;
            }
            out.rivers.push_back(std::move(river));
        }
        out.present = !out.rivers.empty();
        return out;
    }

    /// @brief Sizes of the `env` arrays attach_environment does not attach.
    struct MapEnvCounts {
        bool present = false;                 ///< env chunk with a template root
        uint32_t lightingPresets = 0;         ///< dataGlobal `lighting` entries
        uint32_t localBlocks = 0;             ///< `dataLocalArray` entries (per-zone overrides)
        uint32_t overrideBlocks = 0;          ///< `dataOverrideArray` entries
    };

    MapEnvCounts countEnv() {
        MapEnvCounts out;
        std::string root; uint16_t ver = 0;
        const size_t env = findChunk("env", &root, &ver);
        if (!env || root.empty()) return out;
        out.present = true;
        out.localBlocks = fieldArray(root, "dataLocalArray", env).n;
        out.overrideBlocks = fieldArray(root, "dataOverrideArray", env).n;
        size_t off; json f;
        if (fieldOffset(root, "dataGlobal", off, f) && f.value("kind", std::string()) == "ptr" &&
            f.contains("target") && f["target"].is_object()) {
            const size_t g = follow(env + off);
            const std::string gt = f["target"].value("struct", std::string());
            if (g && !gt.empty()) out.lightingPresets = fieldArray(gt, "lighting", g).n;
        }
        return out;
    }

    /// @brief How many water presets (PackMapEnvDataWater) the `env` chunk
    ///        holds: `water` of dataGlobal, of each dataLocalArray entry and of
    ///        each dataOverrideArray entry. They are not read further.
    uint32_t countEnvWaterPresets() {
        std::string root; uint16_t ver = 0;
        const size_t env = findChunk("env", &root, &ver);
        if (!env || root.empty()) return 0;
        // `water` count of one env data block of type `t` at `at`.
        auto waterIn = [&](const std::string& t, size_t at) -> uint32_t {
            size_t o; json fj;
            if (t.empty() || !at || !fieldOffset(t, "water", o, fj)) return 0;
            const std::string k = fj.value("kind", std::string());
            if (k != "ptr_array_ptr" && k != "array_ptr") return 0;
            uint32_t n = 0;
            return arrayAt(at + o, n) ? n : 0;
        };
        uint32_t total = 0;
        size_t off; json f;
        if (fieldOffset(root, "dataGlobal", off, f) && f.value("kind", std::string()) == "ptr" &&
            f.contains("target") && f["target"].is_object())
            total += waterIn(f["target"].value("struct", std::string()), follow(env + off));
        for (const char* arr : {"dataLocalArray", "dataOverrideArray"}) {
            const FieldArray a = fieldArray(root, arr, env);
            for (uint32_t i = 0; i < a.n; ++i) total += waterIn(a.type, a.base + (size_t)i * a.stride);
        }
        return total;
    }

    /// @brief One water preset (PackMapEnvDataWaterV*), as stored
    ///        (docs/research/gw2-world-materials.md §6). A field the version
    ///        lacks keeps its default; what the units mean is UNPROVEN there.
    struct MapEnvWater {
        uint32_t waterFlags = 0;
        float animAmplitude = 0, animChoppiness = 0, animWind[2]{}, bumpAmount = 0;
        float bumpAngle[2]{}, bumpScale[2]{}, bumpSpeed[2]{}, bumpTile[2]{};   // ...0 / ...1
        float patternAngle = 0, patternTile = 0, patternSpeed = 0, patternEdge = 0;
        uint8_t surfaceShallowColor[4]{}, surfaceDeepColor[4]{}, patternColor[4]{};
        float surfaceFresnel = 0, distortAmount = 0, depthAttenuation = 0;
        uint32_t materialFileId = 0;                 // materialFilename
        std::vector<uint32_t> textureFileIds;        // textureFilenames (0 kept)
        std::vector<uint32_t> constantTokens;
        std::vector<std::array<float, 4>> constantValues;
        float foamSpawn = 0, foamDissolve = 0, foamDepthAttenuation = 0;
        uint8_t foamColor0[4]{}, foamColor1[4]{};
        uint32_t bumpTextureFileId = 0, patternTextureFileId = 0;   // older versions' own fields (V29: bumpTexture, patternTexture)
    };

    /// @brief The `env` chunk's global water presets: env -> dataGlobal (ptr)
    ///        -> `water`, inline (`array_ptr`) or one pointer per element
    ///        (`ptr_array_ptr`). Each field by template name. Empty when the
    ///        chunk, the pointer or the field is missing, or when the stored
    ///        count would run past the file. Otherwise the result keeps the
    ///        stored indices (size == the stored count, so it pairs with a
    ///        lighting presetIndex): a preset that is null or cannot be read is
    ///        a default MapEnvWater, and one bad textureFilenames entry is 0.
    std::vector<MapEnvWater> parseMapEnvWater() {
        std::vector<MapEnvWater> out;
        std::string root; uint16_t ver = 0;
        const size_t env = findChunk("env", &root, &ver);
        if (!env || root.empty()) return out;
        size_t off; json f;
        if (!fieldOffset(root, "dataGlobal", off, f) || f.value("kind", std::string()) != "ptr" ||
            !f.contains("target") || !f["target"].is_object()) return out;
        const size_t g = follow(env + off);
        const std::string gt = f["target"].value("struct", std::string());
        if (!g || gt.empty() || !fieldOffset(gt, "water", off, f)) return out;
        const std::string kind = f.value("kind", std::string());
        const bool byPtr = kind == "ptr_array_ptr";
        if (!byPtr && kind != "array_ptr") return out;
        const std::string wt = (f.contains("element") && f["element"].is_object())
                                   ? f["element"].value("struct", std::string()) : std::string();
        const int ws = typeSize(wt);
        uint32_t n = 0; const size_t base = arrayAt(g + off, n);
        if (!base || ws <= 0 || base + (uint64_t)n * (byPtr ? ptr_ : ws) > n_) return out;

        auto byte4 = [&](const char* name, size_t e, uint8_t o4[4]) {
            size_t a; json fj;
            if (fOff(wt, name, e, a, fj)) for (int k = 0; k < 4; ++k) o4[k] = rd8(a + k);
        };
        auto file = [&](const char* name, size_t e) -> uint32_t {
            size_t a; json fj;
            return fOff(wt, name, e, a, fj) ? decodeFilenameAt(a) : 0;
        };
        out.reserve(n);
        for (uint32_t i = 0; i < n; ++i) {
            const size_t e = byPtr ? follow(base + (size_t)i * ptr_) : base + (size_t)i * ws;
            MapEnvWater w;
            if (!e || e + (uint64_t)ws > n_) { out.push_back(std::move(w)); continue; }
            try {
                w.waterFlags = rdDword(wt, "waterFlags", e);
                w.animAmplitude = rdFloat1(wt, "animAmplitude", e);
                w.animChoppiness = rdFloat1(wt, "animChoppiness", e);
                rdFloat2(wt, "animWind", e, w.animWind);
                w.bumpAmount = rdFloat1(wt, "bumpAmount", e);
                w.bumpAngle[0] = rdFloat1(wt, "bumpAngle0", e); w.bumpAngle[1] = rdFloat1(wt, "bumpAngle1", e);
                w.bumpScale[0] = rdFloat1(wt, "bumpScale0", e); w.bumpScale[1] = rdFloat1(wt, "bumpScale1", e);
                w.bumpSpeed[0] = rdFloat1(wt, "bumpSpeed0", e); w.bumpSpeed[1] = rdFloat1(wt, "bumpSpeed1", e);
                w.bumpTile[0] = rdFloat1(wt, "bumpTile0", e);   w.bumpTile[1] = rdFloat1(wt, "bumpTile1", e);
                w.patternAngle = rdFloat1(wt, "patternAngle", e);
                w.patternTile = rdFloat1(wt, "patternTile", e);
                w.patternSpeed = rdFloat1(wt, "patternSpeed", e);
                w.patternEdge = rdFloat1(wt, "patternEdge", e);
                byte4("surfaceShallowColor", e, w.surfaceShallowColor);
                byte4("surfaceDeepColor", e, w.surfaceDeepColor);
                byte4("patternColor", e, w.patternColor);
                w.surfaceFresnel = rdFloat1(wt, "surfaceFresnel", e);
                w.distortAmount = rdFloat1(wt, "distortAmount", e);
                w.depthAttenuation = rdFloat1(wt, "depthAttenuation", e);
                w.materialFileId = file("materialFilename", e);
                {   // array_ptr of filename: one pointer per entry, null kept as 0
                    size_t a; json fj;
                    if (fOff(wt, "textureFilenames", e, a, fj)) {
                        uint32_t k = 0; const size_t tb = arrayAt(a, k);
                        if (tb && tb + (uint64_t)k * ptr_ <= n_)
                            for (uint32_t j = 0; j < k; ++j) {
                                uint32_t id = 0;
                                try { id = decodeFilenameAt(tb + (size_t)j * ptr_); } catch (const std::exception&) {}
                                w.textureFileIds.push_back(id);
                            }
                    }
                }
                const FieldArray toks = fieldArray(wt, "constantTokens", e);
                for (uint32_t j = 0; j < toks.n; ++j) w.constantTokens.push_back(rd32(toks.base + (size_t)j * toks.stride));
                const FieldArray vals = fieldArray(wt, "constantValues", e);
                for (uint32_t j = 0; j < vals.n; ++j) {
                    std::array<float, 4> v{};
                    for (int k = 0; k < 4; ++k) v[k] = rdf(vals.base + (size_t)j * vals.stride + 4 * k);
                    w.constantValues.push_back(v);
                }
                w.foamSpawn = rdFloat1(wt, "foamSpawn", e);
                w.foamDissolve = rdFloat1(wt, "foamDissolve", e);
                w.foamDepthAttenuation = rdFloat1(wt, "foamDepthAttenuation", e);
                byte4("foamColor0", e, w.foamColor0);
                byte4("foamColor1", e, w.foamColor1);
                w.bumpTextureFileId = file("bumpTexture", e);
                w.patternTextureFileId = file("patternTexture", e);
            } catch (const std::exception&) { w = MapEnvWater{}; }
            out.push_back(std::move(w));
        }
        return out;
    }

    // Map navigation mesh, bounding-box level only: from `nm15` (falling back
    // to `pnvm`, the physics variant, if `nm15` isn't present). Each chunk's
    // `navMeshData`/`coarseGraphData`/`queryMediatorMoppData` payload is an
    // OPAQUE byte blob in a binary sub-format that is not decoded here: the
    // struct table of the game's program names it as plain bytes, with no
    // further structure. Reading the actual walkable-triangle mesh
    // would need new reverse engineering this project hasn't done. What IS
    // decoded -- each chunk's boundsMin/boundsMax -- at least shows WHERE
    // navmesh data exists on the map.
    struct MapNavMeshChunkBounds { float boundsMin[3] = {0, 0, 0}, boundsMax[3] = {0, 0, 0}; };
    struct MapNavMesh {
        bool present = false;
        float boundsMin[3] = {0, 0, 0}, boundsMax[3] = {0, 0, 0};
        std::vector<MapNavMeshChunkBounds> chunks;
    };

    MapNavMesh parseNavMesh() {
        MapNavMesh out;
        for (const char* fourcc : {"nm15", "pnvm"}) {
            std::string root; uint16_t ver = 0;
            size_t n = findChunk(fourcc, &root, &ver);
            if (!n || root.empty()) continue;
            size_t off; json f;
            if (fieldOffset(root, "boundsMin", off, f)) for (int k = 0; k < 3; ++k) out.boundsMin[k] = rdf(n + off + 4 * k);
            if (fieldOffset(root, "boundsMax", off, f)) for (int k = 0; k < 3; ++k) out.boundsMax[k] = rdf(n + off + 4 * k);
            if (!fieldOffset(root, "chunkArray", off, f)) continue;
            std::string ct = f["element"].value("struct", std::string());
            int cs = typeSize(ct);
            uint32_t cn = 0; size_t cbase = arrayAt(n + off, cn);
            if (cn > 100000) cn = 100000;
            size_t bmo, bxo; json bmf, bxf;
            if (cs <= 0 || !fieldOffset(ct, "boundsMin", bmo, bmf) || !fieldOffset(ct, "boundsMax", bxo, bxf)) continue;
            for (uint32_t i = 0; cbase && i < cn; ++i) {
                size_t ce = cbase + (size_t)i * cs;
                MapNavMeshChunkBounds cb;
                for (int k = 0; k < 3; ++k) { cb.boundsMin[k] = rdf(ce + bmo + 4 * k); cb.boundsMax[k] = rdf(ce + bxo + 4 * k); }
                out.chunks.push_back(cb);
            }
            out.present = !out.chunks.empty();
            break;
        }
        return out;
    }

    // Map navigation COARSE GRAPH from the `cg15` chunk: regions (nodes, each
    // a bounding box + centroid) and the portal EDGES connecting them, even
    // across different map sections (targetSectionUid). Unlike parseNavMesh()
    // above, this is real, fully typed pathfinding connectivity data -- every
    // field here is a plain scalar or FixedArray<Float32>, not an opaque
    // blob, so it's read the same offset-by-name way as everything else in
    // this file. A node's `faces` array (face indices into the fine navmesh)
    // is deliberately not read: those indices are meaningless without the
    // undecoded navMeshData triangle list they point into.
    struct MapNavGraphEdge { float start[3] = {0, 0, 0}, end[3] = {0, 0, 0}; };
    struct MapNavGraphNode {
        uint32_t materialId = 0;
        float boundsMin[3] = {0, 0, 0}, boundsMax[3] = {0, 0, 0}, centroid[3] = {0, 0, 0};
    };
    struct MapNavGraphConnection {
        uint32_t fromNodeIndex = 0;
        uint32_t targetSectionUid = 0, targetNodeIndex = 0;
        std::vector<MapNavGraphEdge> edges;
    };
    struct MapNavGraphSection {
        uint32_t sectionUid = 0;
        std::vector<MapNavGraphNode> nodes;
        std::vector<MapNavGraphConnection> connections;
    };
    struct MapNavGraph {
        bool present = false;
        std::vector<MapNavGraphSection> sections;
    };

    MapNavGraph parseNavGraph() {
        MapNavGraph out;
        std::string root; uint16_t ver = 0;
        size_t g = findChunk("cg15", &root, &ver);
        if (!g || root.empty()) return out;
        size_t secOff; json secF;
        if (!fieldOffset(root, "sections", secOff, secF)) return out;
        std::string sectType = secF["element"].value("struct", std::string());
        int sectSize = typeSize(sectType);
        uint32_t secCount = 0; size_t secBase = arrayAt(g + secOff, secCount);
        if (secCount > 100000) secCount = 100000;
        size_t uidO, nodesO, connO; json uidF, nodesF, connF;
        if (sectSize <= 0 || !fieldOffset(sectType, "sectionUid", uidO, uidF) ||
            !fieldOffset(sectType, "nodes", nodesO, nodesF) || !fieldOffset(sectType, "nodeConnections", connO, connF)) {
            return out;
        }

        std::string nodeType = nodesF["element"].value("struct", std::string());
        int nodeSize = typeSize(nodeType);
        size_t matO, bmO, bxO, cenO; json matF, bmF, bxF, cenF;
        bool haveNodeFields = nodeSize > 0 && fieldOffset(nodeType, "materialId", matO, matF) &&
                              fieldOffset(nodeType, "bottomLeftBound", bmO, bmF) &&
                              fieldOffset(nodeType, "topRightBound", bxO, bxF) &&
                              fieldOffset(nodeType, "centroid", cenO, cenF);

        std::string ncType = connF["element"].value("struct", std::string());
        int ncSize = typeSize(ncType);
        size_t niO, connsO; json niF, connsF;
        bool haveNc = ncSize > 0 && fieldOffset(ncType, "nodeIndex", niO, niF) &&
                      fieldOffset(ncType, "connections", connsO, connsF);

        std::string connType = haveNc ? connsF["element"].value("struct", std::string()) : std::string();
        int connSize = haveNc ? typeSize(connType) : 0;
        size_t tsO, tnO, edgesO; json tsF, tnF, edgesF;
        bool haveConn = connSize > 0 && fieldOffset(connType, "targetSectionUid", tsO, tsF) &&
                        fieldOffset(connType, "targetNodeIndex", tnO, tnF) && fieldOffset(connType, "edges", edgesO, edgesF);

        std::string edgeType = haveConn ? edgesF["element"].value("struct", std::string()) : std::string();
        int edgeSize = haveConn ? typeSize(edgeType) : 0;
        size_t esO, eeO; json esF, eeF;
        bool haveEdge = edgeSize > 0 && fieldOffset(edgeType, "edgeStart", esO, esF) && fieldOffset(edgeType, "edgeEnd", eeO, eeF);

        for (uint32_t si = 0; secBase && si < secCount; ++si) {
            size_t se = secBase + (size_t)si * sectSize;
            MapNavGraphSection sect;
            sect.sectionUid = rd32(se + uidO);

            if (haveNodeFields) {
                uint32_t nn = 0; size_t nbase = arrayAt(se + nodesO, nn);
                if (nn > 1000000) nn = 1000000;
                for (uint32_t ni = 0; nbase && ni < nn; ++ni) {
                    size_t ne = nbase + (size_t)ni * nodeSize;
                    MapNavGraphNode node;
                    node.materialId = rd32(ne + matO);
                    for (int k = 0; k < 3; ++k) {
                        node.boundsMin[k] = rdf(ne + bmO + 4 * k);
                        node.boundsMax[k] = rdf(ne + bxO + 4 * k);
                        node.centroid[k] = rdf(ne + cenO + 4 * k);
                    }
                    sect.nodes.push_back(node);
                }
            }

            if (haveNc) {
                uint32_t ncn = 0; size_t ncbase = arrayAt(se + connO, ncn);
                if (ncn > 1000000) ncn = 1000000;
                for (uint32_t nci = 0; ncbase && nci < ncn; ++nci) {
                    size_t nce = ncbase + (size_t)nci * ncSize;
                    uint32_t fromNode = rd32(nce + niO);
                    if (!haveConn) continue;
                    uint32_t cn = 0; size_t cbase = arrayAt(nce + connsO, cn);
                    if (cn > 1000000) cn = 1000000;
                    for (uint32_t ci = 0; cbase && ci < cn; ++ci) {
                        size_t ce = cbase + (size_t)ci * connSize;
                        MapNavGraphConnection conn;
                        conn.fromNodeIndex = fromNode;
                        conn.targetSectionUid = rd32(ce + tsO);
                        conn.targetNodeIndex = rd32(ce + tnO);
                        if (haveEdge) {
                            uint32_t en = 0; size_t ebase = arrayAt(ce + edgesO, en);
                            if (en > 100000) en = 100000;
                            for (uint32_t ei = 0; ebase && ei < en; ++ei) {
                                size_t ee = ebase + (size_t)ei * edgeSize;
                                MapNavGraphEdge edge;
                                for (int k = 0; k < 3; ++k) {
                                    edge.start[k] = rdf(ee + esO + 4 * k);
                                    edge.end[k] = rdf(ee + eeO + 4 * k);
                                }
                                conn.edges.push_back(edge);
                            }
                        }
                        sect.connections.push_back(std::move(conn));
                    }
                }
            }
            out.sections.push_back(std::move(sect));
        }
        out.present = !out.sections.empty();
        return out;
    }

    /// @brief The materials alone (no geometry): the permutation named @p permutation, else the first.
    Model extractMaterials(uint64_t permutation = 0) {
        Model m;
        if (const size_t modl = findChunk("MODL")) parseMaterials(modl, m, permutation);
        return m;
    }

    // Parse the `prp2` chunk of an `area` packfile -> the list of placed props
    // (model + world transform). This is what turns a map into a coordinated set
    // of 3D models. Handles the three flat placement lists (propArray,
    // propAnimArray, propMetaArray) plus propInstanceArray (a prop reused at many
    // transforms). propToolArray (editor-only) and propVolumeArray (trigger
    // volumes, no drawable model) are deliberately skipped.
    std::vector<MapProp> parseMapProps() {
        std::vector<MapProp> out;
        std::string root; uint16_t ver = 0;
        size_t prp = findChunk("prp2", &root, &ver);
        if (!prp || root.empty()) return out;

        auto readProp = [&](const std::string& objType, size_t e, MapProp& p) {
            size_t o; json f;
            p.fileId = decodeFilename(objType, e);
            if (fieldOffset(objType, "position", o, f)) for (int k=0;k<3;++k) p.pos[k] = rdf(e+o+4*k);
            if (fieldOffset(objType, "rotation", o, f)) for (int k=0;k<3;++k) p.rot[k] = rdf(e+o+4*k);
            if (fieldOffset(objType, "scale", o, f)) p.scale = rdf(e+o);
            if (fieldOffset(objType, "bounds", o, f)) for (int k=0;k<4;++k) p.bounds[k] = rdf(e+o+4*k);
            if (fieldOffset(objType, "color", o, f)) for (int k=0;k<4;++k) p.color[k] = rd8(e+o+k);
            // token64 clip name; only PackMapPropObjAnimSeqV* (propAnimArray) has it.
            if (fieldOffset(objType, "animSequence", o, f)) p.animSequence = rd64(e+o);
            if (fieldOffset(objType, "guid", o, f) && f.value("kind", std::string()) == "qword") p.guid = rd64(e+o);
            if (fieldOffset(objType, "lod1", o, f)) p.lod1 = rdf(e+o);
            if (fieldOffset(objType, "lod2", o, f)) p.lod2 = rdf(e+o);
            if (fieldOffset(objType, "flags", o, f) && f.value("kind", std::string()) == "dword") p.flags = rd32(e+o);
            if (fieldOffset(objType, "blitTextures", o, f)) {
                uint32_t n = 0;
                const size_t b = arrayAt(e + o, n);
                p.blitCount = b ? std::min<uint32_t>(n, 8) : 0;
                for (uint32_t k = 0; k < p.blitCount; ++k) p.blit[k] = decodeFilenameAt(b + (size_t)k * ptr_);
            }
            if (fieldOffset(objType, "permutation", o, f) && f.value("kind", std::string()) == "qword") p.permutation = rd64(e+o);
            if (fieldOffset(objType, "sortLayer", o, f)) p.sortLayer = rd8(e+o);
            if (fieldOffset(objType, "byte", o, f)) p.byteValue = rd8(e+o);
            if (fieldOffset(objType, "glomType", o, f)) p.glomType = rd8(e+o);
            if (fieldOffset(objType, "layerMask", o, f)) p.layerMask = rd32(e+o);
            if (fieldOffset(objType, "constants", o, f) && f.contains("element") && f["element"].is_object()) {
                const std::string ct = f["element"].value("struct", std::string());
                const int cs = typeSize(ct);
                uint32_t n = 0;
                const size_t b = arrayAt(e + o, n);
                size_t to, vo, so; json tf, vf, sf;
                if (b && cs > 0 && n <= 256 && b + (size_t)n * cs <= n_ && fieldOffset(ct, "token", to, tf) &&
                    fieldOffset(ct, "constant", vo, vf)) {
                    const bool sub = fieldOffset(ct, "submodel", so, sf);
                    for (uint32_t k = 0; k < n; ++k) {
                        const size_t c = b + (size_t)k * cs;
                        typename MapProp::Constant pc;
                        pc.token = rd32(c + to);
                        for (int j = 0; j < 4; ++j) pc.value[j] = rdf(c + vo + 4 * j);
                        if (sub) pc.submodel = rd32(c + so);
                        p.constants.push_back(pc);
                    }
                }
            }
        };

        size_t off; json fj;
        // propArray / propAnimArray / propMetaArray -- one model instance each.
        // All three element structs (PackMapPropObj*V*) share the same leading
        // layout (filename..position..rotation..scale..), so readProp -- which
        // resolves every field by name through the packfile schema -- handles
        // them identically. Only propArray used to be read, which silently
        // dropped every animated prop (doors, windmills, banners) and every
        // meta/glom prop (the grouped set-dressing that makes up a lot of a
        // city map).
        for (const char* arrayName : {"propArray", "propAnimArray", "propMetaArray"}) {
            if (!fieldOffset(root, arrayName, off, fj)) continue;
            std::string objType = fj["element"].value("struct", std::string());
            int objSize = typeSize(objType);
            uint32_t n = 0; size_t base = arrayAt(prp + off, n);
            for (uint32_t i = 0; base && objSize > 0 && i < n; ++i) {
                MapProp p; readProp(objType, base + (size_t)i * objSize, p);
                p.group = arrayName;
                p.own = p.guid;
                if (p.fileId) out.push_back(p);
            }
        }
        // propInstanceArray -- a base prop plus a list of extra transforms.
        if (fieldOffset(root, "propInstanceArray", off, fj)) {
            std::string instType = fj["element"].value("struct", std::string());
            int instSize = typeSize(instType);
            uint32_t n = 0; size_t base = arrayAt(prp + off, n);
            for (uint32_t i = 0; base && instSize > 0 && i < n; ++i) {
                size_t e = base + (size_t)i * instSize;
                MapProp p; readProp(instType, e, p);
                p.group = "propInstanceArray";
                p.own = p.guid;
                if (!p.fileId) continue;
                out.push_back(p); // the base placement
                // Extra transforms[] (position/rotation/scale) reusing the same model.
                size_t to; json tf;
                if (fieldOffset(instType, "transforms", to, tf)) {
                    std::string trType = tf["element"].value("struct", std::string());
                    int trSize = typeSize(trType);
                    uint32_t tn = 0; size_t tb = arrayAt(e + to, tn);
                    const FieldArray own = fieldArray(instType, "origGuidArray", e);
                    for (uint32_t j = 0; tb && trSize > 0 && j < tn; ++j) {
                        size_t te = tb + (size_t)j * trSize;
                        MapProp q; q.fileId = p.fileId; q.group = p.group;
                        q.lod1 = p.lod1; q.lod2 = p.lod2; q.flags = p.flags;   // the transform struct has none
                        q.guid = p.guid;   // nor a guid: the laye chunk's layers are the base record's (2026-10-26)
                        if (own.stride == 8 && j < own.n) q.own = rd64(own.base + 8ull * j);
                        std::copy(std::begin(p.blit), std::end(p.blit), std::begin(q.blit));   // nor blits: the base's
                        q.blitCount = p.blitCount;
                        q.constants = p.constants;
                        q.permutation = p.permutation;
                        std::copy(std::begin(p.color), std::end(p.color), std::begin(q.color));
                        size_t o; json f;
                        if (fieldOffset(trType, "position", o, f)) for (int k=0;k<3;++k) q.pos[k] = rdf(te+o+4*k);
                        if (fieldOffset(trType, "rotation", o, f)) for (int k=0;k<3;++k) q.rot[k] = rdf(te+o+4*k);
                        if (fieldOffset(trType, "scale", o, f)) q.scale = rdf(te+o);
                        out.push_back(q);
                    }
                }
            }
        }
        return out;
    }

    // Walk the BGFX chunk (AmatMaterialV*) of an AMAT packfile: extract every
    // shader's DXBC + sampler bindings, then resolve the effect that draws this
    // material to its vertex+pixel shader pair -- by the engine's token rule
    // where the AMAT allows it, else by shader content.
    /// @brief Resolve an AMAT to the shader pair that draws one material.
    /// @param materialToken `ModelMaterialDataV*::token` -- the key the engine
    ///        matches against `AmatEffectV1::token`. 0 = unknown, which still
    ///        tries the engine's default token before any heuristic.
    AmatSet extractAmat(uint64_t materialToken = 0) {
        AmatSet out;
        std::string root; uint16_t ver = 0;
        size_t bgfx = findChunk("BGFX", &root, &ver);
        if (!bgfx || root.empty()) { out.error = "no BGFX chunk / schema"; return out; }
        size_t off; json fj;

        // shaders[] (inline AmatShaderV*)
        if (fieldOffset(root, "shaders", off, fj)) {
            uint32_t n = 0; size_t base = arrayAt(bgfx + off, n);
            std::string shType = fj["element"].value("struct", std::string());
            int shSize = typeSize(shType);
            for (uint32_t i = 0; base && i < n; ++i) {
                size_t se = base + (size_t)i * shSize;
                AmatShader sh;
                size_t o; json f;
                const uint32_t stageCode = fieldOffset(shType, "isPixelShader", o, f) ? rd32(se + o) : 0;
                if (fieldOffset(shType, "dx11Shader", o, f)) {
                    std::string bin = f.value("type", std::string());
                    size_t bs = se + o, o2; json f2;
                    if (fieldOffset(bin, "data", o2, f2)) {
                        uint32_t dn = 0; size_t db = arrayAt(bs + o2, dn);
                        if (db && dn && db + dn <= n_) sh.dxbc.assign(d_ + db, d_ + db + dn);
                    }
                    if (fieldOffset(bin, "samplers", o2, f2)) {
                        std::string smT = f2["element"].value("struct", std::string());
                        int smSize = typeSize(smT);
                        uint32_t sn = 0; size_t sb = arrayAt(bs + o2, sn);
                        for (uint32_t j = 0; sb && j < sn; ++j) {
                            size_t se2 = sb + (size_t)j * smSize; size_t o3; json f3;
                            AmatSamplerBind b;
                            // token64 is a fixed 8 bytes, independent of the packfile's
                            // pointer width -- rd64, not rdPtr. (AMATs happen to be
                            // 64-bit PF v5 so rdPtr read it correctly, but relying on
                            // that couples an 8-byte field to an unrelated property.)
                            if (fieldOffset(smT, "token", o3, f3)) b.token = rd64(se2 + o3);
                            if (fieldOffset(smT, "stateIndex", o3, f3)) b.stateIndex = rd32(se2 + o3);
                            if (fieldOffset(smT, "textureIndex", o3, f3)) b.textureIndex = rd32(se2 + o3);
                            if (fieldOffset(smT, "textureSlot", o3, f3)) b.textureSlot = rd32(se2 + o3);
                            sh.samplers.push_back(b);
                        }
                    }
                    // constants[] (AmatShaderConstantV*) -- ordered token32 list that
                    // pairs with the shader's material-constant uniforms.
                    if (fieldOffset(bin, "constants", o2, f2)) {
                        std::string cT = f2["element"].value("struct", std::string());
                        int cSize = typeSize(cT);
                        uint32_t cn = 0; size_t cb2 = arrayAt(bs + o2, cn);
                        for (uint32_t j = 0; cb2 && cSize > 0 && j < cn; ++j) {
                            size_t ce = cb2 + (size_t)j * cSize; size_t o3; json f3;
                            if (fieldOffset(cT, "token", o3, f3)) sh.constantTokens.push_back(rd32(ce + o3));
                        }
                    }
                }
                sh.stage = amatShaderStage(sh.dxbc, stageCode);
                sh.isPixel = sh.stage == AmatShaderStage::Pixel;
                classifyShader(sh);
                out.shaders.push_back(std::move(sh));
            }
        }

        // Enumerate ALL techniques[].passes[].effects[] and pick the effect
        // whose pixel shader has the MOST sampler bindings -- that's the color
        // pass (depth/shadow/pick pre-passes have few or no textures).
        auto iter = [&](const std::string& type, size_t start, const char* field,
                        std::string& elemType, int& elemSize, uint32_t& count) -> size_t {
            size_t o; json f; count = 0;
            if (!fieldOffset(type, field, o, f)) return 0;
            size_t base = arrayAt(start + o, count);
            elemType = f["element"].value("struct", std::string());
            elemSize = typeSize(elemType);
            return base;
        };
        // One plausible colour effect (see the tier selection after the walk).
        struct Cand {
            int ps, vs;
            int skinVs;      // the effect's variant-1 vertex shader when it reads grbones, else -1
            uint64_t rstate;
            uint32_t pflags; // effect's shaderPassFlags (write mask / depth bits)
            int nsamp;   // texture bindings -> permutation richness
            bool lit;    // pixel shader declares the SH sun/ambient rig
            bool blend;  // renderState carries real bgfx blend bits
            uint64_t tok;    // AmatEffectV1::token -- the engine's selection key
            int qrank;       // quality of the technique this came from (higher = better)
        };
        std::vector<Cand> normals;        // the effects of the normal pass, one or none per technique
        std::vector<Cand> cands, plain;   // plain: default effects without a material texture, for a material with no other
        bool paints = false;              // some effect writes colour
        {
            std::string sT; int sS = 0; uint32_t sN = 0; size_t o; json f;
            const size_t sb = iter(root, bgfx, "samplers", sT, sS, sN);
            if (sb && fieldOffset(sT, "state", o, f))
                for (uint32_t i = 0; i < sN; ++i) out.samplerStates.push_back(rd32(sb + (size_t)i * sS + o));
        }
        std::string tT, pT, eT, vT; int tS = 0, pS = 0, eS = 0, vS = 0; uint32_t tN = 0, pN = 0, eN = 0, vN = 0;
        size_t tb = iter(root, bgfx, "techniques", tT, tS, tN);
        for (uint32_t ti = 0; tb && ti < tN; ++ti) {
            // techniques[] are quality levels; remember which one each candidate
            // came from so the tier filter below can keep only the best.
            int qrank = 0;
            { size_t qo; json qf;
              if (fieldOffset(tT, "quality", qo, qf)) qrank = amatQualityRank(rd32(tb + (size_t)ti * tS + qo)); }
            size_t pb = iter(tT, tb + (size_t)ti * tS, "passes", pT, pS, pN);
            out.techniqueCount = tN;
            if (pN > out.maxPassCount) out.maxPassCount = pN;
            for (uint32_t pi = 0; pb && pi < pN; ++pi) {
                size_t eb = iter(pT, pb + (size_t)pi * pS, "effects", eT, eS, eN);
                out.effectCount += eN;
                for (uint32_t ei = 0; eb && ei < eN; ++ei) {
                    size_t ee = eb + (size_t)ei * eS; size_t o; json f;
                    int ps = -1, vs = -1;
                    if (fieldOffset(eT, "pixelShaderIndex", o, f)) ps = (int)rd32(ee + o);
                    uint32_t spf = 0;
                    if (fieldOffset(eT, "shaderPassFlags", o, f)) spf = rd32(ee + o);
                    paints = paints || !(spf & (kAmatPassNoColor | kAmatPassNoRGB));
                    uint64_t etok = 0;
                    if (fieldOffset(eT, "token", o, f)) etok = rd64(ee + o);
                    if (getenv("AMATDBG")) { uint64_t rsv=0; size_t ro; json rf;
                        if (fieldOffset(eT,"renderState",ro,rf)) rsv=rd64(ee+ro);
                        std::fprintf(stderr,"[amat] tech%u pass%u eff%u ps=%d renderState=0x%llx passFlags=0x%x\n",
                            ti,pi,ei,ps,(unsigned long long)rsv,spf); }
                    // An effect lists several vertex-shader VARIANTS -- the same
                    // material compiled for different vertex feeds (static, GPU-skinned
                    // via the `grbones` palette, instanced, ...). Taking variant 0
                    // blindly can land on the skinned one, whose bone palette we cannot
                    // fill: the renderer CPU-skins into a plain position/normal/uv
                    // buffer before drawing, so the STATIC variant is the correct pair.
                    // Prefer a variant that does not read `grbones`, and only fall back
                    // to the first one if every variant does.
                    size_t vb = iter(eT, ee, "vertexShaderVariants", vT, vS, vN);
                    size_t vsel = vb;
                    int skinVs = -1;
                    if (vb && vN && fieldOffset(vT, "vertexShaderIndex", o, f)) {
                        vs = (int)rd32(vb + o);
                        for (uint32_t vi = 0; vi < vN; ++vi) {
                            int cand = (int)rd32(vb + (size_t)vi * vS + o);
                            if (cand < 0 || cand >= (int)out.shaders.size()) continue;
                            if (!out.shaders[cand].usesBones) { vs = cand; vsel = vb + (size_t)vi * vS; break; }
                        }
                        // The skinned feed: variant id 1 (GrVsVariant kVsSkinned), kept
                        // only when its shader really reads the palette.
                        size_t vo2; json vf2;
                        if (fieldOffset(vT, "variant", vo2, vf2))
                            for (uint32_t vi = 0; vi < vN; ++vi) {
                                if (rd32(vb + (size_t)vi * vS + vo2) != 1) continue;
                                int cand = (int)rd32(vb + (size_t)vi * vS + o);
                                if (cand >= 0 && cand < (int)out.shaders.size() && out.shaders[cand].usesBones)
                                    skinVs = cand;
                                break;
                            }
                    }
                    if (ps >= 0 && ps < (int)out.shaders.size() && vs >= 0) {
                        int ns = (int)out.shaders[ps].samplers.size();
                        uint64_t eff=0, var=0; size_t eo=0, vo=0; bool ef=false, vf=false;
                        if ((ef=fieldOffset(eT, "renderState", o, f))) { eo=o; eff=rd64(ee + o); }
                        if (vsel && (vf=fieldOffset(vT, "renderState", o, f))) { vo=o; var=rd64(vsel + o); }
                        uint64_t rstate = eff ? eff : var; // prefer whichever carries a nonzero bgfx state
                        // An AMAT carries every shader the engine binds for this
                        // material across the WHOLE frame, not just the one that paints
                        // it. Collect the plausible colour candidates here and choose
                        // between them after the walk (see the tier logic below); a
                        // shader is out of the running entirely if it
                        //   * writes an encoded world normal -> deferred G-buffer
                        //     prepass. Drawing with it paints normals as RGB: the flat
                        //     green/yellow look. AMAT 135429's prepass (ps 22) samples
                        //     slot 0 and binds three textures, so every "most samplers"
                        //     heuristic picked it over the real lit shader.
                        //   * has no slot-0 sampler -> depth-only / depth-peel pass.
                        //     Choosing one renders the model INVISIBLE.
                        // hasShLighting overrides writesNormalEncode. The byte scan is a
                        // pattern match, so a long colour shader can trip it by chance
                        // (AMAT 626493 ps 16 is a real backlit material whose 128
                        // instructions happen to contain the literal pair mid-body). A
                        // shader carrying the SH rig is a colour shader by construction --
                        // 291 of 291 such shaders across 40 AMATs are -- so trusting the
                        // rig over the pattern removes that false positive without losing
                        // a single true prepass (all 91 in the same sample are unlit).
                        const AmatShader& psh = out.shaders[ps];
                        // shaderPassFlags & 0x4 = "colour write mask 0". The engine
                        // submits those effects with no render-target write at all
                        // (Gw2-64 sub_140AAFDB0), i.e. they are depth-only /
                        // shadow / pick passes. Drawing with one paints nothing --
                        // or, once its output is no longer masked off, garbage.
                        // AMAT 511755 ships two of them (eff05/eff08, flags 0x5)
                        // that pass every content-based test below, so this has to
                        // be filtered on the flag.
                        // An effect can declare a SRC_ALPHA blend over a pixel shader
                        // whose alpha is a constant StencilId rather than an opacity.
                        // Blending that multiplies the whole surface by an id -- which
                        // is what turned solid geometry uniformly see-through. The
                        // engine draws exactly this combination with blending OFF
                        // (sample1.rdc material pass, PS 17726 `mov o0.w, cb0[1].x`,
                        // blend disabled, mask 15), so drop the blend nibbles and let
                        // the effect be what it really is: opaque. Not when the constant is an
                        // opacity: AMAT 2419094 writes 0 over ONE / INV_SRC_ALPHA (it only adds
                        // light) and was drawn as a solid black-backed surface.
                        if (psh.alphaIsConstant && !psh.constantAlphaFades && blendReadsSrcAlpha(rstate)) rstate &= ~kBgfxBlendMask;
                        // 0x8 (no RGB) paints nothing visible either: what is left of
                        // the mask is alpha, a StencilId. AMAT 543769 (the Holographic
                        // Dawn blade) fills its whole pass 0 with 0x9 effects and
                        // paints only in pass 1; taking one of them drew it invisible.
                        if (etok == kAmatNormalEffectToken && pi == 0 && !(spf & (kAmatPassNoColor | kAmatPassNoRGB)))
                            normals.push_back({ps, vs, skinVs, 0, spf, ns, false, false, etok, qrank});
                        if (spf & (kAmatPassNoColor | kAmatPassNoRGB)) { /* depth / stencil pass */ }
                        else if (psh.samplesSlot0 && (psh.hasShLighting || !psh.writesNormalEncode))
                            cands.push_back({ps, vs, skinVs, rstate, spf, ns, psh.hasShLighting, isBlendState(rstate), etok, qrank});
                        // The engine takes the first pass's default effect whatever it samples: AMAT 46230
                        // paints one colour (light buffer x dcolor) and has no texture at all.
                        else if (pi == 0 && etok == kAmatDefaultEffectToken)
                            plain.push_back({ps, vs, skinVs, rstate, spf, ns, psh.hasShLighting, isBlendState(rstate), etok, qrank});
                        if (getenv("AMATDBG")) std::fprintf(stderr,
                            "[amat] effT=%s ef=%d@%zu=0x%llx  varT=%s vf=%d@%zu=0x%llx blend=%d "
                            "cand=%d normalPrepass=%d sh=%d slot0=%d nsamp=%d passFlags=0x%x\n",
                            eT.c_str(),ef,eo,(unsigned long long)eff, vT.c_str(),vf,vo,(unsigned long long)var,
                            (int)isBlendState(rstate), (int)(psh.samplesSlot0 && !psh.writesNormalEncode),
                            (int)psh.writesNormalEncode,(int)psh.hasShLighting,(int)psh.samplesSlot0,ns,spf);
                    }
                }
            }
        }

        out.paintsNothing = out.effectCount > 0 && !paints;

        // Choose between the candidates in two TIERS.
        //
        // Tier 1 -- any candidate whose pixel shader declares the SH sun/ambient rig.
        // That rig is what GW2's real forward material pass runs, and measured over
        // 40 AMATs / 999 pixel shaders not one shader carrying it is a prepass, so it
        // is a safe positive identification of "the shader that paints this material".
        //
        // Tier 2 -- only when the AMAT has no lit shader at all (unlit/effect
        // materials: additive particles, holograms, UI). Then fall back to sampler
        // count, as before. Restricting the fallback this way matters because the
        // leftovers are not harmless: AMAT 135429's ps 3 samples slot 0, is not a
        // normal prepass, and yet writes (depth, depth*depth, 0, 1) -- a shadow /
        // linear-depth moment pass that would draw the model as a flat depth ramp.
        // Ask the material's own normal-prepass shader whether it cuts. If several
        // prepass variants exist, any one that discards means the material is a
        // cutout material (the variants differ by quality, not by coverage).
        for (const auto& sh : out.shaders) {
            if (!sh.writesNormalEncode || sh.hasShLighting) continue;
            out.hasPrepass = true;
            if (sh.hasTextureDiscard) out.prepassTextureCutout = true;
            if (sh.hasDiscard) out.prepassCutout = true;
        }

        // Engine-order effect selection. `sub_140BFAD20` matches the material's own
        // token against the pass's effects; a miss walks the hardcoded remap chain
        // and then lands on the default token. Do the same here and hand the tier
        // logic below only the effects the engine would actually have considered.
        // A materialToken of 0 (caller has none) still tries the default, which is
        // strictly better than going straight to content heuristics.
        // The engine resolves the technique FIRST (by quality) and only then looks
        // the effect up by token inside that technique's pass. Order matters: an
        // AMAT repeats the same effect tokens at every quality level with different
        // shaders -- AMAT 19896 carries the default token 183330 in all three
        // (ps 3 / 46 / 94) -- so matching across a pooled candidate list would let a
        // `low` shader win the tie on sampler count.
        if (cands.empty()) cands = std::move(plain);
        int bestQ = -1;
        for (const auto& c : cands) if (c.qrank > bestQ) bestQ = c.qrank;
        out.selectedQuality = bestQ;
        for (const auto& c : normals)
            if (c.qrank == bestQ && out.normalPsIndex < 0) {
                out.normalPsIndex = c.ps; out.normalVsIndex = c.vs; out.normalSkinVsIndex = c.skinVs;
                out.normalPassFlags = c.pflags;
            }
        std::vector<Cand> tier;
        for (const auto& c : cands) if (c.qrank == bestQ) tier.push_back(c);

        std::vector<Cand> picked;
        for (uint64_t want = materialToken, hop = 0; hop < 3 && picked.empty(); ++hop) {
            if (want) for (const auto& c : tier) if (c.tok == want) picked.push_back(c);
            if (!picked.empty()) break;
            uint64_t next = amatRemapEffectToken(want);
            if (next == want) break;
            want = next;
        }
        out.tokenMatched = !picked.empty();
        // No token match at all -> the AMAT genuinely has nothing the engine's rule
        // would select, so fall back to the content heuristic within the same tier.
        const std::vector<Cand>& sel = picked.empty() ? tier : picked;

        bool anyLit = false;
        for (const auto& c : sel) if (c.lit) { anyLit = true; break; }
        auto better = [&](const Cand& a, const Cand& b) {
            if (a.lit != b.lit) return a.lit;          // lit always wins
            return a.nsamp > b.nsamp;                  // then the richest permutation
        };
        const Cand* bestOpaque = nullptr;
        const Cand* bestBlend = nullptr;
        for (const auto& c : sel) {
            if (anyLit && !c.lit) continue;
            const Cand*& slot = c.blend ? bestBlend : bestOpaque;
            if (!slot || better(c, *slot)) slot = &c;
        }
        // The opaque/blended split comes from the effect's own bgfx renderState blend
        // bits, NOT from shaderPassFlags -- see the isBlendState note above.
        if (bestOpaque) {
            out.psIndex = bestOpaque->ps; out.vsIndex = bestOpaque->vs; out.skinVsIndex = bestOpaque->skinVs;
            out.renderState = bestOpaque->rstate; out.passFlags = bestOpaque->pflags;
        }
        if (bestBlend) {
            out.hasTrans = true;
            out.transPsIndex = bestBlend->ps; out.transVsIndex = bestBlend->vs; out.transSkinVsIndex = bestBlend->skinVs;
            out.transRenderState = bestBlend->rstate; out.transPassFlags = bestBlend->pflags;
        }
        // Many AMATs define only one colour family. If it happens to be the blended
        // one, it is still this material's shader -- use it for the opaque path too
        // rather than leaving the material unrenderable.
        if (out.psIndex < 0 && out.hasTrans) {
            out.psIndex = out.transPsIndex; out.vsIndex = out.transVsIndex; out.skinVsIndex = out.transSkinVsIndex;
            out.renderState = out.transRenderState; out.passFlags = out.transPassFlags;
        }
        return out;
    }

    // -----------------------------------------------------------------------
    /// @brief Parse the AMAT's BGFX chunk into the whole technique/pass/effect
    ///        tree, deciding nothing.
    ///
    /// The counterpart to ::extractAmat, which flattens the same data down to
    /// one heuristically chosen vs/ps pair. Use this when you have the MODL
    /// material's token64 and can run the engine's own selection instead.
    // -----------------------------------------------------------------------
    AmatTree extractAmatTree() {
        AmatTree out;
        beginAmatBudget();
        const AmatChunkSpan chunk = findAmatChunk("BGFX");
        const std::string root = amatRootType(chunk);
        if (root.empty()) { out.error = "no BGFX chunk / schema"; return out; }
        const size_t bgfx = chunk.root;
        ChunkScope scope(*this, bgfx, chunk.end);

        // --- shaders[] -----------------------------------------------------
        {
            const auto shaders = amatArray(root, "shaders", bgfx, sizeof(AmatShaderRaw));

            // One AmatShaderBinaryV* -> AmatShaderBinaryRaw.
            auto readBinary = [&](const std::string& binType, size_t bs, AmatShaderBinaryRaw& dst) {
                const auto data = amatArray(binType, "data", bs, 1);
                if (data.n && data.stride == 1)
                    dst.data.assign(d_ + data.base, d_ + data.base + data.n);
                {
                    const auto constants = amatArray(binType, "constants", bs, sizeof(uint32_t));
                    size_t o3; json f3;
                    if (fieldOffset(constants.type, "token", o3, f3))
                        for (uint32_t j = 0; j < constants.n; ++j)
                            dst.constants.push_back(rd32(constants.base + (size_t)j * constants.stride + o3));
                }
                {
                    const auto samplers = amatArray(binType, "samplers", bs, sizeof(AmatSamplerBind));
                    for (uint32_t j = 0; j < samplers.n; ++j) {
                        size_t se = samplers.base + (size_t)j * samplers.stride, o3; json f3;
                        AmatSamplerBind b;
                        // token64 is a fixed 8 bytes regardless of the packfile's
                        // pointer width, so rd64 rather than rdPtr.
                        if (fieldOffset(samplers.type, "token", o3, f3))        b.token = rd64(se + o3);
                        if (fieldOffset(samplers.type, "stateIndex", o3, f3))   b.stateIndex = rd32(se + o3);
                        if (fieldOffset(samplers.type, "textureIndex", o3, f3)) b.textureIndex = rd32(se + o3);
                        if (fieldOffset(samplers.type, "textureSlot", o3, f3))  b.textureSlot = rd32(se + o3);
                        dst.samplers.push_back(b);
                    }
                }
            };

            for (uint32_t i = 0; i < shaders.n; ++i) {
                size_t se = shaders.base + (size_t)i * shaders.stride;
                AmatShaderRaw sh;
                size_t o; json f;
                if (fieldOffset(shaders.type, "isPixelShader", o, f))
                    sh.isPixelShaderRaw = rd32(se + o);
                if (fieldOffset(shaders.type, "dx11Shader", o, f))
                    readBinary(f.value("type", std::string()), se + o, sh.dx11Shader);
                if (fieldOffset(shaders.type, "osxShader", o, f))
                    readBinary(f.value("type", std::string()), se + o, sh.osxShader);
                sh.isPixelShader = amatShaderStage(sh.dx11Shader.data, sh.isPixelShaderRaw) == AmatShaderStage::Pixel;
                out.shaders.push_back(std::move(sh));
            }
        }

        // --- samplers[] (the shared sampler-state table) ---------------------
        {
            const auto states = amatArray(root, "samplers", bgfx, sizeof(uint32_t));
            size_t o; json f;
            const bool hasState = fieldOffset(states.type, "state", o, f);
            for (uint32_t i = 0; i < states.n; ++i)
                out.samplerStates.push_back(hasState ? rd32(states.base + (size_t)i * states.stride + o) : 0);
        }

        // --- techniques[] -> passes[] -> effects[] -> vertexShaderVariants[] --
        {
            const auto techniques = amatArray(root, "techniques", bgfx, sizeof(AmatTechniqueRaw));
            for (uint32_t ti = 0; ti < techniques.n; ++ti) {
                size_t te = techniques.base + (size_t)ti * techniques.stride;
                AmatTechniqueRaw tech;
                size_t o; json f;
                if (fieldOffset(techniques.type, "quality", o, f)) tech.quality = rd32(te + o);

                const auto passes = amatArray(techniques.type, "passes", te, sizeof(AmatPassRaw));
                for (uint32_t pi = 0; pi < passes.n; ++pi) {
                    size_t pe = passes.base + (size_t)pi * passes.stride;
                    AmatPassRaw pass;

                    const auto effects = amatArray(passes.type, "effects", pe, sizeof(AmatEffectRaw));
                    for (uint32_t ei = 0; ei < effects.n; ++ei) {
                        size_t ee = effects.base + (size_t)ei * effects.stride;
                        AmatEffectRaw eff;
                        if (fieldOffset(effects.type, "token", o, f))            eff.token = rd64(ee + o);
                        if (fieldOffset(effects.type, "renderState", o, f))      eff.renderState = rd64(ee + o);
                        if (fieldOffset(effects.type, "shaderPassFlags", o, f))  eff.shaderPassFlags = rd32(ee + o);
                        if (fieldOffset(effects.type, "pixelShaderIndex", o, f)) eff.pixelShaderIndex = rd32(ee + o);

                        const auto variants = amatArray(effects.type, "vertexShaderVariants", ee, sizeof(AmatVsVariantRaw));
                        for (uint32_t vi = 0; vi < variants.n; ++vi) {
                            size_t ve = variants.base + (size_t)vi * variants.stride;
                            AmatVsVariantRaw v;
                            if (fieldOffset(variants.type, "variant", o, f))           v.variant = rd32(ve + o);
                            if (fieldOffset(variants.type, "vertexShaderIndex", o, f)) v.vertexShaderIndex = rd32(ve + o);
                            eff.vertexShaderVariants.push_back(v);
                        }
                        pass.effects.push_back(std::move(eff));
                    }
                    tech.passes.push_back(std::move(pass));
                }
                out.techniques.push_back(std::move(tech));
            }
        }

        if (out.shaders.empty()) out.error = "BGFX chunk carried no shaders";
        return out;
    }

    // -----------------------------------------------------------------------
    /// @brief The AMAT's chunk list, `GRMT` header and `TOOL` parameters (see
    ///        ::AmatHeader). Missing chunks and fields are optional.
    // -----------------------------------------------------------------------
    AmatHeader extractAmatHeader() {
        AmatHeader out;
        beginAmatBudget();
        size_t pos = amatChunkStart();
        while (pos < n_) {
            if (out.chunks.size() == 64) throw std::runtime_error("too many AMAT chunks");
            out.chunks.push_back(nextAmatChunk(pos).header);
        }
        auto dword = [&](const std::string& t, const char* name, size_t base) -> uint32_t {
            size_t o; json f;
            return fieldOffset(t, name, o, f) ? rd32(base + o) : 0;
        };
        const auto grmt = findAmatChunk("GRMT");
        if (const std::string root = amatRootType(grmt); !root.empty()) {
            const size_t g = grmt.root;
            ChunkScope scope(*this, g, grmt.end);
            out.hasGrmt = true;
            out.texArrayRange = rdByteField(root, "texArrayRange", g);
            out.texCount = rdByteField(root, "texCount", g);
            out.sortOrder = rdByteField(root, "sortOrder", g);
            out.sortTri = rdByteField(root, "sortTri", g);
            out.procAnim = rdByteField(root, "procAnim", g);
            out.debugFlags = dword(root, "debugFlags", g);
            out.flags = dword(root, "flags", g);
            const auto tokens = amatArray(root, "texTokens", g, sizeof(uint64_t));
            if (tokens.stride == 8)
                for (uint32_t i = 0; i < tokens.n && i < 256; ++i)
                    out.texTokens.push_back(rd64(tokens.base + 8ull * i));
        }
        const auto tool = findAmatChunk("TOOL");
        if (const std::string root = amatRootType(tool); !root.empty()) {
            const size_t t = tool.root;
            ChunkScope scope(*this, t, tool.end);
            auto name = [&](const std::string& type, const char* field, size_t at) {
                auto str = rdWName(type, field, at);
                spendAmat(2ull * str.size());
                return str;
            };
            out.hasTool = true;
            out.toolDescription = name(root, "description", t);
            out.toolFlags = dword(root, "flags", t);
            out.texCoordCount = rdByteField(root, "texCoordCount", t);
            out.texTransformCount = rdByteField(root, "texTransformCount", t);
            {
                const auto a = amatArray(root, "textures", t, sizeof(AmatHeader::ToolTexture));
                for (uint32_t i = 0; i < a.n && i < 256; ++i) {
                    const size_t e = a.base + (size_t)i * a.stride;
                    AmatHeader::ToolTexture x;
                    x.name = name(a.type, "texName", e);
                    x.defaultFile = name(a.type, "texDefaultFile", e);
                    x.flags = dword(a.type, "flags", e);
                    out.toolTextures.push_back(std::move(x));
                }
            }
            {
                const auto a = amatArray(root, "constants", t, sizeof(AmatHeader::ToolConstant));
                for (uint32_t i = 0; i < a.n && i < 1024; ++i) {
                    const size_t e = a.base + (size_t)i * a.stride;
                    AmatHeader::ToolConstant x;
                    x.token = dword(a.type, "token", e);
                    x.displayName = name(a.type, "displayName", e);
                    x.flags = dword(a.type, "flags", e);
                    size_t fo; json ff;
                    if (fieldOffset(a.type, "defaultValue", fo, ff)) for (int k = 0; k < 4; ++k) x.defaultValue[k] = rdf(e + fo + 4ull * k);
                    if (fieldOffset(a.type, "minValue", fo, ff)) for (int k = 0; k < 4; ++k) x.minValue[k] = rdf(e + fo + 4ull * k);
                    if (fieldOffset(a.type, "maxValue", fo, ff)) for (int k = 0; k < 4; ++k) x.maxValue[k] = rdf(e + fo + 4ull * k);
                    out.toolConstants.push_back(std::move(x));
                }
            }
        }
        const auto bgfx = findAmatChunk("BGFX");
        if (const std::string root = amatRootType(bgfx); !root.empty()) {
            ChunkScope scope(*this, bgfx.root, bgfx.end);
            const auto a = amatArray(root, "shaders", bgfx.root, sizeof(uint32_t));
            size_t so; json sf;
            for (const char* name : {"osxShader", "pbrShader"})
                if (fieldOffset(a.type, name, so, sf)) { out.secondBinaryField = name; break; }
            if (!out.secondBinaryField.empty()) {
                const std::string bt = sf.value("type", std::string());
                for (uint32_t i = 0; i < a.n; ++i) {
                    const auto data = fieldArray(bt, "data", a.base + (size_t)i * a.stride + so);
                    out.secondBinarySizes.push_back(data.stride == 1 ? data.n : 0);
                }
            }
        }
        return out;
    }

    // -----------------------------------------------------------------------
    /// @brief Every geoset with its vertex buffer left undecoded.
    ///
    /// Same walk as ::extract's geometry pass, stopping before
    /// `decodeVertices`. See ::GeosetRaw for why not decoding is the point.
    // -----------------------------------------------------------------------
    std::vector<GeosetRaw> extractGeosetsRaw() {
        std::vector<GeosetRaw> out;
        std::string root; uint16_t ver = 0;
        size_t geomStart = findChunk("GEOM", &root, &ver);
        if (!geomStart || root.empty()) return out;
        size_t off; json fj;
        if (!fieldOffset(root, "meshes", off, fj)) return out;
        uint32_t count = 0;
        size_t base = arrayAt(geomStart + off, count);
        if (!base) return out;
        std::string meshType = fj["element"].value("struct", std::string());

        for (uint32_t i = 0; i < count; ++i) {
            size_t meshStart = follow(base + (size_t)i * ptr_);
            if (!meshStart) continue;
            try {
                out.push_back(parseGeosetRaw(meshType, meshStart));
                out.back().sourceIndex = (int)i;
            } catch (const std::exception&) { /* skip a bad geoset, keep going */ }
        }
        markFarCopies(out);
        return out;
    }

    /// @brief One GEOM mesh's blend shapes without its vertices: what `gw2dat_cli
    ///        morph-census` counts.
    struct MeshMorphs {
        int sourceIndex = -1;
        uint64_t meshToken = 0;
        uint32_t flags = 0, vertexCount = 0;
        uint32_t declared = 0;                 ///< the morphTargets count as stored, before any check
        std::vector<MorphTargetRaw> targets;
    };
    /// @brief Every GEOM mesh, in file order; empty without a GEOM chunk. @p version: the chunk's.
    std::vector<MeshMorphs> meshMorphs(uint16_t* version = nullptr) {
        std::vector<MeshMorphs> out;
        std::string root; uint16_t ver = 0;
        const size_t geom = findChunk("GEOM", &root, &ver);
        if (version) *version = ver;
        if (!geom || root.empty()) return out;
        size_t off; json fj;
        if (!fieldOffset(root, "meshes", off, fj)) return out;
        uint32_t count = 0;
        const size_t base = arrayAt(geom + off, count);
        const std::string meshType = fj["element"].value("struct", std::string());
        for (uint32_t i = 0; base && i < count && span(base + (size_t)i * ptr_, ptr_); ++i) {
            const size_t s = follow(base + (size_t)i * ptr_);
            if (!s) continue;
            MeshMorphs m;
            m.sourceIndex = (int)i;
            try {
                if (fieldOffset(meshType, "flags", off, fj)) m.flags = rd32(s + off);
                if (fieldOffset(meshType, "meshName", off, fj) && fj.value("kind", std::string()) == "token64")
                    m.meshToken = rd64(s + off);
                if (fieldOffset(meshType, "morphTargets", off, fj)) m.declared = rd32(s + off);
                if (fieldOffset(meshType, "geometry", off, fj)) {
                    const std::string geoType = fj["target"].value("struct", std::string());
                    const size_t g = follow(s + off);
                    size_t vo, co; json vf, cf;
                    if (g && fieldOffset(geoType, "verts", vo, vf) &&
                        fieldOffset(vf.value("type", std::string()), "vertexCount", co, cf))
                        m.vertexCount = rd32(g + vo + co);
                }
                m.targets = readMorphTargets(meshType, s, m.vertexCount);
            } catch (const std::exception&) {}
            out.push_back(std::move(m));
        }
        return out;
    }

    /// @brief One vertex buffer as the file declares it, undecoded: a GEOM mesh's
    ///        (::extractGeosetsRaw) or a clothData piece's proxy mesh (::parseCloth).
    struct VertexBufferInfo {
        bool cloth = false;
        uint32_t index = 0;         ///< mesh or cloth piece index, in file order
        uint32_t fvf = 0;
        uint32_t vertexCount = 0;   ///< 0 for cloth, which declares none
        uint32_t bytes = 0;         ///< the `vertices` byte array's length
    };

    /// @brief Every vertex buffer's FVF, declared count and byte length. Nothing is
    ///        decoded, so a buffer ::decodeVertices declines is still listed: this is
    ///        what `gw2dat_cli fvf-census` counts (docs/research/vertex-fvf.md §8).
    std::vector<VertexBufferInfo> vertexBuffers() {
        std::vector<VertexBufferInfo> out;
        const std::vector<GeosetRaw> geosets = extractGeosetsRaw();
        for (size_t i = 0; i < geosets.size(); ++i)
            out.push_back({false, (uint32_t)i, geosets[i].fvf, geosets[i].vertexCount,
                           (uint32_t)geosets[i].vertexBytes.size()});
        std::string root; uint16_t ver = 0;
        const size_t modl = findChunk("MODL", &root, &ver);
        size_t off; json f;
        if (!modl || root.empty() || !fieldOffset(root, "clothData", off, f)) return out;
        const std::string ct = f.contains("element") && f["element"].is_object()
                                   ? f["element"].value("struct", std::string()) : std::string();
        const int cs = ct.empty() ? 0 : typeSize(ct);
        uint32_t n = 0;
        const size_t base = arrayAt(modl + off, n);
        size_t o; json ff;
        if (!base || cs <= 0 || !fieldOffset(ct, "mesh", o, ff)) return out;
        const std::string pvt = ff.value("type", std::string());
        size_t fo, vo; json pf;
        if (!fieldOffset(pvt, "fvf", fo, pf) || !fieldOffset(pvt, "vertices", vo, pf)) return out;
        for (uint32_t i = 0; i < n; ++i) {
            const size_t ps = base + (size_t)i * cs + o;
            uint32_t vb = 0;
            if (!arrayAt(ps + vo, vb)) vb = 0;
            out.push_back({true, i, rd32(ps + fo), 0, vb});
        }
        return out;
    }

    // -----------------------------------------------------------------------
    /// @brief `mach` -- the model's animation-machine graph (states,
    /// transitions, action blocks), each action decoded from its variant.
    /// See ::AnimMachineSet and gw2dat_cli's `animmach` command.
    // -----------------------------------------------------------------------
    /// @brief `emoc` file, `anim` chunk: every emote and its per-model timings.
    std::vector<EmoteAnimation> parseEmotes() {
        std::vector<EmoteAnimation> out;
        std::string root; uint16_t ver = 0;
        size_t start = findChunk("anim", &root, &ver);
        if (!start || root.empty()) return out;
        size_t off; json fj;
        if (!fieldOffset(root, "Animation", off, fj)) return out;
        const std::string at = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
        const int as = at.empty() ? 0 : typeSize(at);
        uint32_t n = 0; size_t base = arrayAt(start + off, n);
        for (uint32_t i = 0; base && as > 0 && i < n; ++i) {
            const size_t e = base + (size_t)i * (size_t)as;
            EmoteAnimation em;
            size_t o; json f;
            if (fieldOffset(at, "Token", o, f)) em.token = rd64(e + o);
            if (fieldOffset(at, "Timing", o, f)) {
                const std::string tt = f.contains("element") ? f["element"].value("struct", std::string()) : std::string();
                const int ts = tt.empty() ? 0 : typeSize(tt);
                uint32_t tn = 0; size_t tb = arrayAt(e + o, tn);
                for (uint32_t k = 0; tb && ts > 0 && k < tn && k < 256; ++k) {
                    const size_t te = tb + (size_t)k * (size_t)ts;
                    EmoteAnimation::Timing t;
                    size_t fo; json ff;
                    if (fieldOffset(tt, "ModelFile", fo, ff)) t.modelFileId = decodeFilenameAt(te + fo);
                    t.blendIn = rdFloat1(tt, "BlendIn", te);
                    t.blendOut = rdFloat1(tt, "BlendOut", te);
                    t.intro = rdDword(tt, "IntroDuration", te);
                    t.loop = rdDword(tt, "LoopDuration", te);
                    t.outro = rdDword(tt, "OutroDuration", te);
                    t.startOffset = rdDword(tt, "StartOffset", te);
                    em.timings.push_back(t);
                }
            }
            out.push_back(std::move(em));
        }
        return out;
    }

    AnimMachineSet parseAnimMachines() {
        AnimMachineSet out;
        std::string root; uint16_t ver = 0;
        size_t start = findChunk("mach", &root, &ver);
        if (!start || root.empty()) return out;
        out.machineType = root;
        out.chunkVersion = ver;

        size_t off; json fj;
        if (fieldOffset(root, "machines", off, fj)) {
            std::string machType = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
            int machSize = machType.empty() ? 0 : typeSize(machType);
            uint32_t n = 0; size_t base = arrayAt(start + off, n);
            for (uint32_t i = 0; base && machSize > 0 && i < n; ++i)
                out.machines.push_back(parseAnimMachine(machType, base + (size_t)i * (size_t)machSize));
        }
        if (fieldOffset(root, "models", off, fj)) {
            std::string modType = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
            int modSize = modType.empty() ? 0 : typeSize(modType);
            uint32_t n = 0; size_t base = arrayAt(start + off, n);
            size_t o; json f;
            for (uint32_t i = 0; base && modSize > 0 && i < n; ++i) {
                size_t e = base + (size_t)i * (size_t)modSize;
                AnimMachineModelRef r;
                if (fieldOffset(modType, "modelFileId", o, f)) r.modelFileId = decodeFilenameAt(e + o);
                if (fieldOffset(modType, "machineIndex", o, f)) r.machineIndex = rd32(e + o);
                if (fieldOffset(modType, "listeners", o, f))
                    for (size_t k = 0; k < 4; ++k) {
                        const uint32_t part = rd32(e + o + 4 * k);
                        std::memcpy(r.listeners + 4 * k, &part, 4);
                    }
                out.models.push_back(r);
            }
        }
        return out;
    }

    /// @brief The ANIM bank's per-clip triggers, properties and variant fields, its
    ///        compound animations and its fallbacks (see ::AnimBankExtras). One clip
    ///        entry per bank animation, in Extractor::extract's clip order; a clip
    ///        whose tables fail to read keeps its token and the rest stays empty.
    AnimBankExtras parseAnimBankExtras() {
        AnimBankExtras out;
        beginModelBudget();
        std::string root; uint16_t ver = 0;
        const size_t anim = findChunk("ANIM", &root, &ver);
        if (!anim || root.empty()) return out;
        size_t off; json fj;
        std::string listType = root;
        size_t listStart = anim;
        if (!fieldOffset(listType, "animations", off, fj)) {   // the same walk as parseAnim
            if (!fieldOffset(root, "bank", off, fj)) return out;
            const std::string bankType = ptrTargetStruct(fj);
            const size_t bank = follow(anim + off);
            if (!bank || bankType.empty()) return out;
            listType = bankType; listStart = bank;
            if (!fieldOffset(listType, "animations", off, fj)) return out;
        }
        out.hasBank = true;
        const std::string clipType = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
        uint32_t an = 0;
        const size_t abase = arrayAt(listStart + off, an);
        if (an > 8192) an = 8192;
        for (uint32_t i = 0; abase && i < an; ++i) {
            const size_t clip = follow(abase + (size_t)i * ptr_);
            if (!clip) continue;
            AnimClipExtras c;
            try { if (!clipType.empty()) readClipExtras(clipType, clip, c); } catch (const std::exception&) {}
            out.clips.push_back(std::move(c));
        }
        try {
            const FieldArray ca = fieldArray(listType, "compoundAnimations", listStart);
            for (uint32_t i = 0; i < ca.n && !ca.type.empty(); ++i) {
                const size_t e = ca.base + (size_t)i * ca.stride;
                AnimCompound k;
                size_t o; json f;
                if (fieldOffset(ca.type, "token", o, f)) k.token = rd64(e + o);
                if (fieldOffset(ca.type, "start", o, f)) k.start = rd64(e + o);
                if (fieldOffset(ca.type, "loop", o, f)) k.loop = rd64(e + o);
                if (fieldOffset(ca.type, "end", o, f)) k.end = rd64(e + o);
                out.compounds.push_back(k);
            }
            const FieldArray fb = fieldArray(listType, "fallbacks", listStart);
            for (uint32_t i = 0; i < fb.n && fb.stride == 8; ++i) out.fallbacks.push_back(rd64(fb.base + 8ull * i));
        } catch (const std::exception&) {}
        return out;
    }

    /// @brief The anic file's `seqn`, `fall` and `cnfg` chunks (see ::AnimGraphExtras):
    ///        the sequences a machine's PlayAnimation names, with their steps and
    ///        triggers, the clip fallbacks, and the names of the IK setups.
    AnimGraphExtras parseAnimGraphExtras() {
        AnimGraphExtras out;
        std::string root;
        size_t s = findChunk("seqn", &root);
        if (s && !root.empty()) {
            out.hasSeqn = true;
            try {
                const FieldArray sa = fieldArray(root, "sequences", s);
                for (uint32_t i = 0; i < sa.n && !sa.type.empty(); ++i) {
                    const size_t e = sa.base + (size_t)i * sa.stride;
                    AnimSequence q;
                    size_t o; json f;
                    if (fieldOffset(sa.type, "sequence", o, f)) q.sequence = rd64(e + o);
                    const FieldArray da = fieldArray(sa.type, "animationData", e);
                    for (uint32_t k = 0; k < da.n && !da.type.empty(); ++k)
                        q.animationData.push_back(readSequenceData(da.type, da.base + (size_t)k * da.stride));
                    out.sequences.push_back(std::move(q));
                }
            } catch (const std::exception&) {}
        }
        root.clear();
        s = findChunk("fall", &root);
        if (s && !root.empty()) {
            out.hasFall = true;
            try {
                const FieldArray fa = fieldArray(root, "fallbacks", s);
                for (uint32_t i = 0; i < fa.n && !fa.type.empty(); ++i) {
                    const size_t e = fa.base + (size_t)i * fa.stride;
                    AnimFallback b;
                    size_t o; json f;
                    if (fieldOffset(fa.type, "sourceAnim", o, f)) b.source = rd64(e + o);
                    const FieldArray ta = fieldArray(fa.type, "targetAnims", e);
                    for (uint32_t k = 0; k < ta.n && ta.stride == 8; ++k) b.targets.push_back(rd64(ta.base + 8ull * k));
                    out.fallbacks.push_back(std::move(b));
                }
            } catch (const std::exception&) {}
        }
        root.clear();
        s = findChunk("cnfg", &root);
        if (s && !root.empty()) {
            out.hasCnfg = true;
            try {
                const auto names = [&](const char* field, std::vector<uint64_t>& into) {
                    const FieldArray a = fieldArray(root, field, s);
                    size_t o; json f;
                    if (a.type.empty() || !fieldOffset(a.type, "name", o, f)) return;
                    for (uint32_t i = 0; i < a.n; ++i) into.push_back(rd64(a.base + (size_t)i * a.stride + o));
                };
                names("aimIKConfigs", out.aimIkConfigs);
                names("chainGroups", out.ikChainGroups);
            } catch (const std::exception&) {}
        }
        return out;
    }

    // TEMPORARY debug aid for the character-model/race-gender browsing
    // investigation, to be removed once the layout is confirmed.
    struct DebugCompFileData { std::string name_hex; int type=0; uint32_t meshBase=0; };
    struct DebugCompRace { std::string name; uint32_t skeletonFile=0; std::vector<DebugCompFileData> files; };
    std::vector<DebugCompRace> debugDumpComposite() {
        std::vector<DebugCompRace> out;
        std::string root; uint16_t ver = 0;
        size_t start = findChunk("comp", &root, &ver);
        std::printf("[debugDumpComposite] root=%s ver=%u\n", root.c_str(), (unsigned)ver);
        if (!start || root.empty()) return out;
        size_t off; json fj;
        if (!fieldOffset(root, "raceSexData", off, fj)) return out;
        std::printf("[debugDumpComposite] raceSexData off=%zu\n", off);
        std::string raceType = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
        int raceSize = raceType.empty() ? 0 : typeSize(raceType);
        uint32_t n = 0; size_t base = arrayAt(start + off, n);
        std::printf("[debugDumpComposite] raceType=%s raceSize=%d base=%zu n=%u n_=%zu\n", raceType.c_str(),
                    raceSize, base, n, n_);
        for (uint32_t i = 0; base && raceSize > 0 && i < n; ++i) {
            size_t e = base + (size_t)i * (size_t)raceSize;
            std::printf("  [race %u] e=%zu\n", i, e);
            DebugCompRace r;
            size_t o; json f;
            if (fieldOffset(raceType, "name", o, f)) {
                std::printf("    name off=%zu ptr=%zu\n", o, follow(e + o));
                r.name = readWString(follow(e + o));
            }
            if (fieldOffset(raceType, "skeletonFile", o, f)) r.skeletonFile = rd32(e + o);
            if (fieldOffset(raceType, "fileData", o, f)) {
                std::string fdType = f.contains("element") ? f["element"].value("struct", std::string()) : std::string();
                int fdSize = fdType.empty() ? 0 : typeSize(fdType);
                uint32_t fn = 0; size_t fbase = arrayAt(e + o, fn);
                for (uint32_t k = 0; fbase && fdSize > 0 && k < fn; ++k) {
                    size_t fe = fbase + (size_t)k * (size_t)fdSize;
                    DebugCompFileData d;
                    size_t fo; json ff;
                    if (fieldOffset(fdType, "name", fo, ff)) {
                        uint64_t nm = rd64(fe + fo);
                        char buf[32]; std::snprintf(buf, sizeof buf, "0x%016llX", (unsigned long long)nm);
                        d.name_hex = buf;
                    }
                    if (fieldOffset(fdType, "type", fo, ff)) d.type = (int)rd8(fe + fo);
                    if (fieldOffset(fdType, "meshBase", fo, ff)) d.meshBase = rd32(fe + fo);
                    r.files.push_back(d);
                }
            }
            out.push_back(std::move(r));
        }
        return out;
    }

private:
    // Reads one ModelMeshIndexDataV* into a 16-bit index vector.
    std::vector<uint16_t> readIndexData(const std::string& idxType, size_t s) {
        std::vector<uint16_t> idx;
        size_t o; json f;
        if (!fieldOffset(idxType, "indices", o, f)) return idx;
        uint32_t n = 0; size_t b = arrayAt(s + o, n);
        idx.reserve(n);
        for (uint32_t i = 0; b && i < n; ++i) idx.push_back(rd16(b + 2u * i));
        return idx;
    }

    GeosetRaw parseGeosetRaw(const std::string& meshType, size_t s) {
        GeosetRaw g;
        size_t off; json fj;
        if (fieldOffset(meshType, "materialIndex", off, fj)) g.materialIndex = rd32(s + off);
        if (fieldOffset(meshType, "flags", off, fj)) g.flags = rd32(s + off);
        if (fieldOffset(meshType, "meshName", off, fj)) g.meshToken = rd64(s + off);
        if (fieldOffset(meshType, "visBone", off, fj)) g.visBone = rd64(s + off);
        if (fieldOffset(meshType, "minBound", off, fj)) for (int i=0;i<3;++i) g.minB[i]=rdf(s+off+4*i);
        if (fieldOffset(meshType, "maxBound", off, fj)) for (int i=0;i<3;++i) g.maxB[i]=rdf(s+off+4*i);
        if (fieldOffset(meshType, "boneBindings", off, fj)) {
            uint32_t bc = 0; size_t bb = arrayAt(s + off, bc);
            if (bc > 4096) bc = 4096;
            for (uint32_t i = 0; bb && i < bc; ++i) g.boneBindings.push_back(rd64(bb + 8u * i));
        }

        if (!fieldOffset(meshType, "geometry", off, fj)) throw std::runtime_error("no geometry field");
        size_t geo = follow(s + off);
        if (!geo) throw std::runtime_error("null geometry");
        std::string geoType = fj["target"].value("struct", std::string());

        // verts: inline ModelMeshVertexDataV* { vertexCount, mesh: PackVertexType }
        if (!fieldOffset(geoType, "verts", off, fj)) throw std::runtime_error("no verts");
        std::string vType = fj.value("type", std::string());
        size_t vs = geo + off, voff; json vfj;
        if (fieldOffset(vType, "vertexCount", voff, vfj)) g.vertexCount = rd32(vs + voff);
        if (!fieldOffset(vType, "mesh", voff, vfj)) throw std::runtime_error("no PackVertexType");
        std::string pvt = vfj.value("type", std::string());
        size_t ps = vs + voff, poff; json pfj;
        if (fieldOffset(pvt, "fvf", poff, pfj)) g.fvf = rd32(ps + poff);
        // `vertices` is array_ptr<byte>: the count is a BYTE LENGTH, not a
        // vertex count.
        if (fieldOffset(pvt, "vertices", poff, pfj)) {
            uint32_t vbytes = 0;
            size_t vbase = arrayAt(ps + poff, vbytes);
            if (vbase && vbytes && vbase + vbytes <= n_)
                g.vertexBytes.assign(d_ + vbase, d_ + vbase + vbytes);
        }

        if (fieldOffset(geoType, "indices", off, fj))
            g.indices = readIndexData(fj.value("type", std::string()), geo + off);

        if (fieldOffset(geoType, "lods", off, fj)) {
            uint32_t lcount = 0;
            size_t lbase = arrayAt(geo + off, lcount);
            std::string lodElem = fj.contains("element") && fj["element"].is_object()
                                      ? fj["element"].value("struct", std::string()) : std::string();
            size_t lodStride = lodElem.empty() ? 0 : (size_t)typeSize(lodElem);
            if (lbase && lodStride && lcount <= 16)
                for (uint32_t k = 0; k < lcount; ++k)
                    g.lodIndices.push_back(readIndexData(lodElem, lbase + (size_t)k * lodStride));
        }
        return g;
    }

    const uint8_t* d_;
    size_t n_;
    const json& tpl_;
    const json* types_ = nullptr;
    int ptr_ = 8;
    std::string container_;

    // The window every read and every pointer must stay in: the whole file, or one
    // chunk while a reader that must not leave it runs (ChunkScope, the AMSP readers).
    bool win_ = false;
    size_t winLo_ = 0, winHi_ = 0;
    // Copy budget for readers that may encounter multiple references to the same data.
    uint64_t modelRoom_ = UINT64_MAX;   // beginModelBudget()
    bool budgetSet_ = false, budgetHit_ = false;
    uint64_t budget_ = 0;

    // ---- low-level reads (bounds-checked) ----
    size_t lim() const { return win_ ? winHi_ : n_; }
    // Never `pos + k > n_`: a wild pos (a pointer that wrapped) makes the sum wrap
    // back into range and the read go through.
    void chk(size_t pos, size_t k) const {
        const size_t lo = win_ ? winLo_ : 0, hi = lim();
        if (pos < lo || pos > hi || k > hi - pos) throw std::runtime_error("read out of bounds");
    }
    /// The target of the self-relative pointer value @p s stored at @p p, when it lands
    /// inside the window; false otherwise. Signed arithmetic, checked: a backward
    /// pointer past the start, or one so large it wraps, never resolves.
    bool resolve(size_t p, uint64_t s, size_t& out) const {
        const size_t lo = win_ ? winLo_ : 0, hi = lim();
        int64_t t = 0;
        if (p > static_cast<size_t>(INT64_MAX) || __builtin_add_overflow(static_cast<int64_t>(p), static_cast<int64_t>(s), &t))
            return false;
        if (t < static_cast<int64_t>(lo) || static_cast<uint64_t>(t) >= hi) return false;
        out = static_cast<size_t>(t);
        return true;
    }
    /// Whether @p len bytes from @p base lie inside the window.
    bool span(size_t base, uint64_t len) const {
        const size_t lo = win_ ? winLo_ : 0, hi = lim();
        return base >= lo && base <= hi && len <= hi - base;
    }
    uint8_t  rd8(size_t p)  const { chk(p, 1); return d_[p]; }
    uint16_t rd16(size_t p) const { chk(p, 2); return d_[p] | (d_[p + 1] << 8); }
    uint32_t rd32(size_t p) const { chk(p, 4); return d_[p] | (d_[p+1]<<8) | (d_[p+2]<<16) | ((uint32_t)d_[p+3]<<24); }
    uint64_t rd64(size_t p) const { return (uint64_t)rd32(p) | ((uint64_t)rd32(p+4) << 32); }
    uint64_t rdPtr(size_t p) const {
        chk(p, ptr_);
        uint64_t v = 0;
        for (int i = 0; i < ptr_; ++i) v |= (uint64_t)d_[p + i] << (8 * i);
        // A pointer is a signed offset from its own field. An 8-byte one wraps
        // in size_t arithmetic by itself; a 4-byte one must be sign-extended,
        // or a backward pointer (data shared and stored earlier, e.g. the
        // light records of map 2499169) lands 4 GB past the file.
        if (ptr_ == 4 && (v & 0x80000000ull)) v |= 0xFFFFFFFF00000000ull;
        return v;
    }
    float rdf(size_t p) const { uint32_t u = rd32(p); float f; std::memcpy(&f, &u, 4); return f; }
    static float half2float(uint16_t h) {
        uint32_t s = (h >> 15) & 1, e = (h >> 10) & 0x1F, m = h & 0x3FF, out;
        if (e == 0) { if (m == 0) out = s << 31; else { while (!(m & 0x400)) { m <<= 1; --e; } ++e; m &= ~0x400u; out = (s<<31)|((e+112)<<23)|(m<<13); } }
        else if (e == 31) out = (s<<31)|0x7F800000|(m<<13);
        else out = (s<<31)|((e+112)<<23)|(m<<13);
        float f; std::memcpy(&f, &out, 4); return f;
    }

    // self-relative pointer at field position p -> absolute target (0 if null, or if it
    // leads outside the window)
    size_t follow(size_t p) const {
        const uint64_t s = rdPtr(p);
        size_t t = 0;
        return s && resolve(p, s, t) ? t : 0;
    }

    /// @brief Reads a null-terminated C string starting at absolute offset `p`
    ///        (already resolved via follow() -- a raw char_ptr field). Bounds
    ///        the scan to the packfile's own size and caps the length so a
    ///        corrupt/non-null-terminated field can't run away.
    std::string readCString(size_t p) const {
        if (!p || p >= lim()) return {};
        size_t end = p;
        size_t cap = std::min(lim(), p + 4096);
        while (end < cap && d_[end] != 0) ++end;
        return std::string(reinterpret_cast<const char*>(d_ + p), end - p);
    }
    // array_ptr header at p: out count + base offset of elements (0 if empty; 0 with
    // count 0 when the pointer leads outside the window)
    size_t arrayAt(size_t p, uint32_t& count) const {
        count = rd32(p);
        size_t pp = p + 4;
        uint64_t s = rdPtr(pp);
        if (!s || !count) return 0;
        size_t t = 0;
        if (!resolve(pp, s, t)) {
            count = 0;
            return 0;
        }
        return t;
    }

    // ---- template-driven type geometry ----
    //
    // "byte16" was missing here until this comment: fieldSize()'s fallback
    // (`scalarSize(k) < 0 ? 4 : ...`) silently treated an unrecognized scalar
    // kind as 4 bytes, so a struct with a trailing byte16 field (e.g.
    // PackAnimModelV1::listeners) came out 12 bytes short. typeSize() feeds
    // that wrong total straight into every array-of-this-struct stride, so
    // element 0 of such an array reads correctly (zero accumulated error) but
    // every later element is read from a progressively wrong offset --
    // exactly the "plausible first element, garbage after" pattern that
    // exposed this (AnimMachineSet::models: model[0] a real-looking fileId,
    // model[1] a ~3.4 billion garbage value, see gw2dat_cli's `animmach`).
    // dumps/packfile/gw2_packfile.json was audited for every other field
    // `kind` string it uses; byte16 was the only one this table didn't cover.
    int scalarSize(const std::string& k) const {
        static const std::pair<const char*, int> tbl[] = {
            {"byte",1},{"byte3",3},{"byte4",4},{"byte16",16},{"word",2},{"word3",6},{"dword",4},
            {"dword2",8},{"dword4",16},{"qword",8},{"float",4},{"float2",8},{"float3",12},
            {"float4",16},{"double",8},{"token32",4},{"token64",8}};
        for (auto& e : tbl) if (k == e.first) return e.second;
        return -1;
    }
    int fieldSize(const json& f) const {
        std::string k = f.value("kind", std::string("dword"));
        if (k == "ptr" || k == "char_ptr" || k == "wchar_ptr" || k == "filename" || k == "fileref") return ptr_;
        if (k == "array_ptr" || k == "ptr_array_ptr" || k == "variant") return 4 + ptr_;
        if (k == "struct") return typeSize(f.value("type", std::string()));
        if (k == "array") {
            int cnt = f.value("count", 0);
            static const json dword("dword");
            const json& el = f.contains("element") ? f["element"] : dword;
            int es = el.is_string() ? scalarSize(el.get<std::string>())
                                    : (el.is_object() && el.contains("struct") ? typeSize(el["struct"]) : 4);
            return cnt * (es < 0 ? 4 : es);
        }
        int s = scalarSize(k);
        return s < 0 ? 4 : s;
    }
    int typeSize(const std::string& typeName) const {
        const TypeLayout* L = layoutOf(typeName);
        return L ? L->size : 0;
    }
    // offset of a named field within a struct type + the field json
    bool fieldOffset(const std::string& typeName, const std::string& name, size_t& off, json& out) const {
        const FieldSlot* s = fieldSlot(typeName, name.c_str());
        if (!s) return false;
        off = s->off;
        out = *s->f;
        return true;
    }

    /// A struct type laid out once: each field's name, offset and template entry, and the
    /// type's size. The readers ask for the same few types thousands of times (a sound
    /// script reads some 150 fields a sound), and walking the template for each asked
    /// field summed every field before it again.
    struct FieldSlot { std::string name; size_t off = 0; const json* f = nullptr; };
    struct TypeLayout { std::vector<FieldSlot> fields; int size = 0; };
    mutable std::map<std::string, TypeLayout> layouts_;
    mutable int layoutDepth_ = 0;
    /// The layout of @p typeName; null for a type the template does not have. A type
    /// that embeds itself (a damaged template) stops at 32 levels with what it has.
    const TypeLayout* layoutOf(const std::string& typeName) const {
        if (auto it = layouts_.find(typeName); it != layouts_.end()) return &it->second;
        if (!types_->contains(typeName)) return nullptr;
        const json& t = (*types_)[typeName];
        TypeLayout L;
        if (layoutDepth_ < 32 && t.contains("fields")) {
            ++layoutDepth_;
            size_t o = 0;
            for (const auto& f : t["fields"]) {
                L.fields.push_back({f.value("name", std::string()), o, &f});
                o += static_cast<size_t>(fieldSize(f));
            }
            --layoutDepth_;
            L.size = static_cast<int>(o);
        }
        return &(layouts_[typeName] = std::move(L));
    }
    /// The (nth + 1)-th field named @p name of @p typeName; null when there is none.
    const FieldSlot* fieldSlot(const std::string& typeName, const char* name, int nth = 0) const {
        const TypeLayout* L = layoutOf(typeName);
        if (!L) return nullptr;
        for (const FieldSlot& s : L->fields)
            if (s.name == name && nth-- == 0) return &s;
        return nullptr;
    }

    /// As fieldOffset, for the (nth + 1)-th field of that name: RangeData names two fields
    /// `min` (a float, then a byte).
    bool fieldOffsetNth(const std::string& typeName, const std::string& name, int nth, size_t& off, json& out) const {
        const FieldSlot* s = fieldSlot(typeName, name.c_str(), nth);
        if (!s) return false;
        off = s->off;
        out = *s->f;
        return true;
    }

    /// @brief An `array_ptr` field resolved: element struct name (empty for a
    ///        scalar element), first element, count and stride.
    struct FieldArray { std::string type; size_t base = 0; uint32_t n = 0; int stride = 0; };
    /// Field `name` of struct `typeName` at `at`, by template name. Absent
    /// field, unknown element size, or a count that would run past the file:
    /// an empty FieldArray (n = 0).
    FieldArray fieldArray(const std::string& typeName, const char* name, size_t at) const {
        FieldArray a;
        size_t o = 0; json f;
        if (!fieldOffset(typeName, name, o, f) || f.value("kind", std::string()) != "array_ptr") return a;
        static const json none;
        const json& el = f.contains("element") ? f["element"] : none;
        if (el.is_object()) { a.type = el.value("struct", std::string()); a.stride = typeSize(a.type); }
        else if (el.is_string()) a.stride = scalarSize(el.get<std::string>());
        a.base = arrayAt(at + o, a.n);
        if (!a.base || a.stride <= 0 || !span(a.base, static_cast<uint64_t>(a.n) * static_cast<uint64_t>(a.stride))) {
            a.n = 0;
            a.base = 0;
        }
        return a;
    }

    /// While it lives, every read and every pointer stays inside [from, to): a reader
    /// that must not leave its chunk. The first one also sets the script budget, four
    /// times the chunk's size and 64 KiB: what the readers together may copy out of
    /// nested arrays (spend()). A script that shares nothing copies each array once.
    struct ChunkScope {
        Extractor& e;
        bool win;
        size_t lo, hi;
        ChunkScope(Extractor& x, size_t from, size_t to) : e(x), win(x.win_), lo(x.winLo_), hi(x.winHi_) {
            e.win_ = true;
            e.winLo_ = from;
            e.winHi_ = std::min(to, e.n_);
            if (!e.budgetSet_) {
                e.budgetSet_ = true;
                e.budget_ = 4ull * (e.winHi_ > e.winLo_ ? e.winHi_ - e.winLo_ : 0) + 65536;
            }
        }
        ~ChunkScope() {
            e.win_ = win;
            e.winLo_ = lo;
            e.winHi_ = hi;
        }
        ChunkScope(const ChunkScope&) = delete;
        ChunkScope& operator=(const ChunkScope&) = delete;
    };
    /// Takes nested array @p a out of the script budget before anything of it is copied:
    /// false, with nothing taken, when it would pass what is left. Many sounds may name
    /// one shared array; each copy is paid for. No budget set: always true.
    bool spend(const FieldArray& a) {
        return spend(static_cast<uint64_t>(a.n) * static_cast<uint64_t>(a.stride));
    }
    bool spend(uint64_t cost) {
        if (!budgetSet_) return true;
        if (cost > budget_) {
            budgetHit_ = true;
            return false;
        }
        budget_ -= cost;
        return true;
    }

    /// A model's lists each have bytes of their own. In a damaged file thousands of meshes or clips can name one
    /// long list: 265 KB took 6 GB and a minute. So what is read is paid for, four times the file's size at most.
    void beginModelBudget() {
        modelRoom_ = 4ull * n_ + (1u << 20);
    }
    void spendModel(uint64_t cost) {
        if (cost > modelRoom_) {
            modelRoom_ = 0;
            throw std::runtime_error("the model's lists lie over each other");
        }
        modelRoom_ -= cost;
    }

    void beginAmatBudget() {
        if (budgetSet_) return;
        // Shared by the header and tree. Charge for each visit to aliased data and
        // bound the total even if the file itself is large.
        budget_ = 65536 + 4ull * std::min<uint64_t>(n_, 16ull * 1024 * 1024);
        budgetSet_ = true;
    }

    void spendAmat(uint64_t cost) {
        if (!spend(cost)) throw std::runtime_error("AMAT work budget exceeded");
    }

    FieldArray amatArray(const std::string& type, const char* name, size_t at, size_t bytesPerItem) {
        FieldArray a = fieldArray(type, name, at);
        if (a.n) spendAmat(a.n * std::max<uint64_t>(bytesPerItem, a.stride));
        return a;
    }

    struct AmatChunkSpan {
        AmatHeader::Chunk header;
        size_t root = 0, end = 0;
    };

    size_t amatChunkStart() const {
        const size_t pos = rd16(6);
        if (pos < 12 || pos > n_) throw std::runtime_error("invalid AMAT packfile header size");
        return pos;
    }

    AmatChunkSpan nextAmatChunk(size_t& pos) const {
        if (n_ - pos < 16) throw std::runtime_error("truncated AMAT chunk header");
        const uint32_t size = rd32(pos + 4);
        const uint16_t headerSize = rd16(pos + 10);
        if (size < 8 || size > n_ - pos - 8 || headerSize < 16 || headerSize - 8u > size)
            throw std::runtime_error("invalid AMAT chunk extent or root offset");
        const std::string fourcc(reinterpret_cast<const char*>(d_ + pos), 4);
        AmatChunkSpan chunk{{fourcc, rd16(pos + 8), size}, pos + headerSize, pos + 8 + size};
        pos = chunk.end;
        return chunk;
    }

    AmatChunkSpan findAmatChunk(const char* fourcc) const {
        size_t pos = amatChunkStart();
        for (int i = 0; pos < n_ && i < 64; ++i) {
            auto chunk = nextAmatChunk(pos);
            if (chunk.header.fourcc == fourcc) return chunk;
        }
        return {};
    }

    std::string amatRootType(const AmatChunkSpan& chunk) const {
        if (!chunk.root) return {};
        std::string type = chunkType(chunk.header.fourcc, chunk.header.version);
        const int bytes = typeSize(type);
        if (!bytes) return {};
        if (bytes < 0 || static_cast<size_t>(bytes) > chunk.end - chunk.root)
            throw std::runtime_error("truncated AMAT " + chunk.header.fourcc + " root");
        return type;
    }

    /// Every field of struct `typeName` at `at` into `out`, as parseScriptDetails()
    /// describes them: scalars as stored, embedded structs flattened ("outer.inner",
    /// three levels at most), arrays by their count, pointers by whether they are set.
    void scriptFields(const std::string& typeName, size_t at, const std::string& prefix, int depth,
                      std::vector<ScriptField>& out) {
        if (!types_->contains(typeName)) return;
        size_t o = 0;
        std::vector<std::string> seen;
        for (const auto& f : (*types_)[typeName]["fields"]) {
            const std::string kind = f.value("kind", std::string("dword"));
            std::string name = f.value("name", std::string());
            const int same = (int)std::count(seen.begin(), seen.end(), name);
            seen.push_back(name);
            if (same) name += "#" + std::to_string(same + 1);
            const int size = fieldSize(f);
            const size_t p = at + o;
            o += (size_t)size;
            ScriptField sf;
            sf.name = prefix + name;
            sf.kind = kind;
            if (kind == "struct") {
                if (depth < 3) scriptFields(f.value("type", std::string()), p, sf.name + ".", depth + 1, out);
                continue;
            }
            if (kind == "array_ptr" || kind == "ptr_array_ptr") {
                sf.kind = "array";
                sf.bits = rd32(p);
            } else if (kind == "ptr" || kind == "char_ptr" || kind == "wchar_ptr") {
                sf.kind = "ptr";
                sf.bits = rdPtr(p) ? 1 : 0;
            } else if (kind == "filename" || kind == "fileref") {
                sf.kind = "filename";
                sf.bits = decodeFilenameAt(p);
            } else if (kind == "float" || kind == "float2" || kind == "float3" || kind == "float4") {
                sf.numbers = size / 4;
                for (int k = 0; k < sf.numbers; ++k) sf.number[k] = rdf(p + 4ull * k);
            } else if (kind == "byte" || kind == "word" || kind == "dword" || kind == "qword" || kind == "token32" ||
                       kind == "token64") {
                for (int k = 0; k < size; ++k) sf.bits |= (uint64_t)rd8(p + k) << (8 * k);
            } else {
                continue;   // a kind with no single value (byte3, dword4, variant, ...): not listed
            }
            out.push_back(std::move(sf));
        }
    }

    // Resolve a versioned struct name (`base` + "V<n>") to the exact variant for
    // `ver`, or the nearest lower version that exists (the template omits some
    // intermediate versions, e.g. GlobalV77). "" if none.
    std::string resolveVariant(const std::string& base, uint16_t ver) const {
        for (int v = (int)ver; v >= 0; --v) {
            std::string n = base + "V" + std::to_string(v);
            if (types_->contains(n)) return n;
        }
        return "";
    }

    // resolve the concrete versioned type key for a chunk fourcc
    std::string chunkType(const std::string& fourcc, uint16_t version) const {
        std::string vs = std::to_string(version);
        // A named empty object, so both arms are references: with a temporary in the other
        // arm, each call copied the template's whole table.
        static const json none = json::object();
        const json& ft = tpl_.contains("fileTypes") ? tpl_["fileTypes"] : none;
        if (ft.contains(container_) && ft[container_].contains(fourcc) && ft[container_][fourcc].contains(vs))
            return ft[container_][fourcc][vs].get<std::string>();
        const json& ch = tpl_.contains("chunks") ? tpl_["chunks"] : none;
        if (ch.contains(fourcc) && ch[fourcc].contains(vs)) return ch[fourcc][vs].get<std::string>();

        // `strucTabs` is the template's OTHER chunk registry -- one entry per
        // engine struct table, each carrying its own version map. Some chunks
        // appear only there: `fileTypes["MODL"]` lists MODL/ANIM/COLL/GR2S and
        // nothing else, so a model's SKEL chunk resolved to no type at all and
        // parseSkeleton bailed at its `root.empty()` guard before reading a
        // single bone -- every model came back with an empty skeleton even
        // though the chunk was right there (Deimos: SKEL v1, 56788 bytes).
        // That left the whole rig-dependent stack dead: no joints, no resolved
        // bone bindings, no skinning, no animation.
        //
        // A fourcc can be shared by several tabs (SKEL has a ModelFileSkeleton*
        // tab used by ROOT and a SceneFileSkeleton* tab used by PHYS).
        // Disambiguate on the chunks THIS file actually carries rather than on
        // tab order, which is arbitrary: a MODL model carries a ROOT chunk, a
        // PHYS scene carries a PHYS chunk. Tab order is only the last resort.
        const json& stabs = tpl_.contains("strucTabs") ? tpl_["strucTabs"] : none;
        if (stabs.contains(fourcc) && stabs[fourcc].is_array()) {
            const std::vector<std::string> present = chunkFourccs();
            const json* fallback = nullptr;
            for (const json& tab : stabs[fourcc]) {
                if (!tab.contains("versions") || !tab["versions"].contains(vs)) continue;
                if (!fallback) fallback = &tab;
                if (!tab.contains("usedBy") || !tab["usedBy"].is_array()) continue;
                for (const json& u : tab["usedBy"]) {
                    if (!u.is_string()) continue;
                    const std::string un = u.get<std::string>();
                    bool hit = (un == container_);
                    for (size_t i = 0; !hit && i < present.size(); ++i) hit = (present[i] == un);
                    if (hit) return tab["versions"][vs].get<std::string>();
                }
            }
            if (fallback) return (*fallback)["versions"][vs].get<std::string>();
        }
        return "";
    }

    // The fourcc of every chunk in this file, in file order. Used only to
    // disambiguate a strucTabs entry shared by several containers (chunkType).
    std::vector<std::string> chunkFourccs() const {
        std::vector<std::string> out;
        size_t pos = rd16(6); // headerSize
        while (pos + 16 <= n_) {
            char fourcc[5] = {0};
            std::memcpy(fourcc, d_ + pos, 4);
            const uint32_t chunkSize = rd32(pos + 4);
            out.emplace_back(fourcc);
            const size_t next = pos + 8 + chunkSize;
            if (next <= pos) break;
            pos = next;
        }
        return out;
    }

    // findChunk with the chunk's extent: `start` is its data start, `end` one past
    // its last byte as the chunk header states it (may be past the file: callers
    // check). False when there is no such chunk.
    bool findChunkSpan(const std::string& want, size_t& start, size_t& end, uint16_t& version) const {
        size_t pos = rd16(6); // headerSize
        while (pos + 16 <= n_) {
            char fourcc[5] = {0};
            std::memcpy(fourcc, d_ + pos, 4);
            const uint32_t chunkSize = rd32(pos + 4);
            if (want == fourcc) {
                version = rd16(pos + 8);
                start = pos + rd16(pos + 10);
                end = pos + 8 + (size_t)chunkSize;
                return true;
            }
            size_t next = pos + 8 + chunkSize;
            if (next <= pos) break;
            pos = next;
        }
        return false;
    }

    // walk chunks; return the data-start offset of the first matching fourcc (0 if none)
    // endOut: where the chunk ends (its declared size, cut to the file)
    size_t findChunk(const std::string& want, std::string* typeKeyOut = nullptr, uint16_t* verOut = nullptr,
                     size_t* endOut = nullptr) const {
        size_t pos = rd16(6); // headerSize
        while (pos + 16 <= n_) {
            char fourcc[5] = {0};
            std::memcpy(fourcc, d_ + pos, 4);
            uint32_t chunkSize = rd32(pos + 4);
            uint16_t version = rd16(pos + 8);
            uint16_t chunkHdr = rd16(pos + 10);
            if (want == fourcc) {
                if (typeKeyOut) *typeKeyOut = chunkType(fourcc, version);
                if (verOut) *verOut = version;
                if (endOut) *endOut = std::min<uint64_t>(n_, static_cast<uint64_t>(pos) + 8 + chunkSize);
                return pos + chunkHdr;
            }
            size_t next = pos + 8 + chunkSize;
            if (next <= pos) break;
            pos = next;
        }
        return 0;
    }

    // ---- geometry ----
    void parseGeometry(size_t geomStart, Model& out) {
        std::string root; uint16_t ver;
        (void)findChunk("GEOM", &root, &ver);
        if (root.empty()) return;
        size_t off; json fj;
        if (!fieldOffset(root, "meshes", off, fj)) return;
        uint32_t count = 0;
        size_t base = arrayAt(geomStart + off, count);
        if (!base) return;
        // meshes is ptr_array_ptr: array of pointers to ModelMeshData*
        std::string meshType = fj["element"].value("struct", std::string());
        for (uint32_t i = 0; i < count && modelRoom_; ++i) {
            size_t elemPtrPos = base + (size_t)i * ptr_;
            size_t meshStart = follow(elemPtrPos);
            if (!meshStart) continue;
            try {
                spendModel(sizeof(uint64_t));
                out.meshes.push_back(parseMesh(meshType, meshStart));
                out.meshes.back().sourceIndex = (int)i;
            } catch (const std::exception&) { /* skip a bad mesh, keep going */ }
        }
    }

    // {index, float3} records, or an index array beside a vector array: the moved vertices of
    // one target that name a vertex of the mesh, finite numbers only.
    void readMorphVerts(const std::string& targetType, size_t at, const char* records, const char* indices,
                        uint32_t vertexCount, std::vector<MorphTargetRaw::Vert>& out, uint32_t& dropped) {
        const FieldArray rec = fieldArray(targetType, records, at);
        const FieldArray idx = fieldArray(targetType, indices, at);
        size_t io = 0, vo = 0; json f;
        const bool joined = !rec.type.empty();
        if (joined ? !fieldOffset(rec.type, "index", io, f) || !fieldOffset(rec.type, "vector", vo, f)
                   : idx.stride != 2 || rec.stride != 12)
            return;
        const uint32_t n = joined ? rec.n : std::min(rec.n, idx.n);
        // A target moves a vertex once, so more records than vertices is damage: the rest is left out.
        const uint32_t take = std::min(n, vertexCount);
        spendModel(take * uint64_t(joined ? rec.stride : 14));
        dropped += n - take;
        out.reserve(take);
        for (uint32_t i = 0; i < take; ++i) {
            const size_t e = rec.base + (size_t)i * rec.stride;
            MorphTargetRaw::Vert v;
            v.index = joined ? rd16(e + io) : rd16(idx.base + 2ull * i);
            for (int k = 0; k < 3; ++k) v.v[k] = rdf(e + vo + 4 * k);
            if (v.index < vertexCount && std::isfinite(v.v[0]) && std::isfinite(v.v[1]) && std::isfinite(v.v[2]))
                out.push_back(v);
            else
                ++dropped;
        }
    }

    // ModelMeshDataV17+.morphTargets of the mesh at `s`. The count is checked against the file
    // (fieldArray) and capped: a glTF viewer or a renderer has no use for thousands.
    std::vector<MorphTargetRaw> readMorphTargets(const std::string& meshType, size_t s, uint32_t vertexCount) {
        std::vector<MorphTargetRaw> out;
        const FieldArray a = fieldArray(meshType, "morphTargets", s);
        for (uint32_t i = 0; i < a.n && i < 1024 && !a.type.empty(); ++i) {
            const size_t e = a.base + (size_t)i * a.stride;
            MorphTargetRaw t;
            size_t o; json f;
            if (fieldOffset(a.type, "mesh", o, f) && f.value("kind", std::string()) == "token64") t.token = rd64(e + o);
            if (fieldOffset(a.type, "meshName", o, f)) t.name = readCString(follow(e + o));
            readMorphVerts(a.type, e, "positions", "positionIndices", vertexCount, t.positions, t.dropped);
            readMorphVerts(a.type, e, "normals", "normalIndices", vertexCount, t.normals, t.dropped);
            out.push_back(std::move(t));
        }
        return out;
    }

    Mesh parseMesh(const std::string& meshType, size_t s) {
        Mesh mesh;
        size_t off; json fj;
        if (fieldOffset(meshType, "materialIndex", off, fj)) mesh.materialIndex = rd32(s + off);
        if (fieldOffset(meshType, "flags", off, fj)) mesh.flags = rd32(s + off);
        if (fieldOffset(meshType, "meshName", off, fj)) {
            const uint64_t tok = rd64(s + off);
            mesh.meshToken = tok;
            mesh.meshName = detokenizeName64(tok);
            mesh.meshLabel = labelName64(tok);
        }
        if (fieldOffset(meshType, "visBone", off, fj)) mesh.visBone = rd64(s + off);
        if (fieldOffset(meshType, "materialName", off, fj)) {
            size_t strAt = follow(s + off);
            if (strAt) mesh.materialName = readCString(strAt);
        }
        if (fieldOffset(meshType, "minBound", off, fj)) for (int i=0;i<3;++i) mesh.minB[i]=rdf(s+off+4*i);
        if (fieldOffset(meshType, "maxBound", off, fj)) for (int i=0;i<3;++i) mesh.maxB[i]=rdf(s+off+4*i);
        // boneBindings: token64[] -- vertex BlendIndices index into this table.
        if (fieldOffset(meshType, "boneBindings", off, fj)) {
            uint32_t bc = 0; size_t bb = arrayAt(s + off, bc);
            if (bc > 4096) bc = 4096;
            if (bb) spendModel(8ull * bc);
            for (uint32_t i = 0; bb && i < bc; ++i) mesh.boneBindings.push_back(rd64(bb + 8u * i));
        }
        if (!fieldOffset(meshType, "geometry", off, fj)) throw std::runtime_error("no geometry field");
        size_t geo = follow(s + off);
        if (!geo) throw std::runtime_error("null geometry");
        std::string geoType = fj["target"].value("struct", std::string());
        parseGeom(geoType, geo, mesh);
        try {
            mesh.morphTargets = readMorphTargets(meshType, s, static_cast<uint32_t>(mesh.vertices.size()));
        } catch (const std::exception&) { /* damaged shapes: the mesh itself still shows */ }
        return mesh;
    }

    void parseGeom(const std::string& geoType, size_t g, Mesh& mesh) {
        size_t off; json fj;
        // verts (inline struct ModelMeshVertexDataV1)
        if (!fieldOffset(geoType, "verts", off, fj)) throw std::runtime_error("no verts");
        std::string vType = fj.value("type", std::string());
        size_t vs = g + off;
        size_t voff; json vfj;
        fieldOffset(vType, "vertexCount", voff, vfj);
        mesh.vertexCount = rd32(vs + voff);
        fieldOffset(vType, "mesh", voff, vfj); // PackVertexType (inline)
        std::string pvt = vfj.value("type", std::string());
        size_t ps = vs + voff;
        size_t poff; json pfj;
        fieldOffset(pvt, "fvf", poff, pfj);
        mesh.fvf = rd32(ps + poff);
        fieldOffset(pvt, "vertices", poff, pfj); // array_ptr<byte>, count = byte length
        uint32_t vbytes = 0;
        size_t vbase = arrayAt(ps + poff, vbytes);
        if (vbase) spendModel(vbytes);

        // indices (inline struct ModelMeshIndexDataV1)
        std::string iType;
        if (fieldOffset(geoType, "indices", off, fj)) {
            iType = fj.value("type", std::string());
            size_t is = g + off, ioff; json ifj;
            if (fieldOffset(iType, "indices", ioff, ifj)) {
                uint32_t icount = 0;
                size_t ibase = arrayAt(is + ioff, icount);
                if (ibase) spendModel(2ull * icount);
                if (ibase)
                    for (uint32_t i = 0; i < icount; ++i) mesh.indices.push_back(rd16(ibase + 2u * i));
            }
        }

        // Additional LOD index buffers: ModelMeshGeometryV1.lods is
        // array_ptr<ModelMeshIndexDataV1>, each an alternative (lower-detail) index
        // set over the same verts. LOD0 is `indices` above; lods[k] = LOD(k+1).
        if (fieldOffset(geoType, "lods", off, fj)) {
            uint32_t lcount = 0;
            size_t lbase = arrayAt(g + off, lcount);
            std::string lodElem = fj.contains("element") && fj["element"].is_object()
                                      ? fj["element"].value("struct", std::string())
                                      : std::string();
            size_t lodStride = lodElem.empty() ? 0 : (size_t)typeSize(lodElem);
            if (lbase && lodStride && lcount <= 16) {
                size_t lioff; json lifj;
                for (uint32_t k = 0; k < lcount; ++k) {
                    size_t elem = lbase + (size_t)k * lodStride;
                    std::vector<uint32_t> idx;
                    if (fieldOffset(lodElem, "indices", lioff, lifj)) {
                        uint32_t ic = 0; size_t ib = arrayAt(elem + lioff, ic);
                        if (ib) spendModel(2ull * ic);
                        if (ib) for (uint32_t i = 0; i < ic; ++i) idx.push_back(rd16(ib + 2u * i));
                    }
                    mesh.lods.push_back(std::move(idx)); // keep even if empty to preserve LOD numbering
                }
            }
        }

        if (mesh.vertexCount) decodeVertices(vbase, vbytes, mesh);
    }

    // ModelFileData.lodOverride (float[2], V16+) -> Model.lodOverride, as stored.
    void parseLodOverride(size_t modl, Model& out) {
        std::string root; uint16_t ver = 0;
        (void)findChunk("MODL", &root, &ver);
        if (root.empty()) return;
        size_t off; json f;
        if (!fieldOffset(root, "lodOverride", off, f)) return;
        if (modl + off + 8 > n_) return;
        out.lodOverride[0] = rdf(modl + off);
        out.lodOverride[1] = rdf(modl + off + 4);
        out.hasLodOverride = true;
    }

    // ModelFileData.boneOffsetData -> Model.boneOffsets. Older files name the move `offset` and have no turn.
    // Their `boneInverseOffset` (what takes the move back out of a skinned mesh) is not needed: nothing here
    // skins a mesh to a moved bone.
    void parseBoneOffsets(size_t modl, Model& out) {
        std::string root;
        (void)findChunk("MODL", &root, nullptr);
        size_t off, at; json f, ff;
        if (root.empty() || !fieldOffset(root, "boneOffsetData", off, f)) return;
        const std::string type = f.contains("element") && f["element"].is_object() ? f["element"].value("struct", std::string()) : std::string();
        const int size = type.empty() ? 0 : typeSize(type);
        uint32_t n = 0;
        const size_t base = arrayAt(modl + off, n);
        if (!base || size <= 0 || !fieldOffset(type, "bone", at, ff)) return;
        size_t move = 0, turn = 0;
        const bool moves = fieldOffset(type, "translation", move, ff) || fieldOffset(type, "offset", move, ff);
        const bool turns = fieldOffset(type, "rotation", turn, ff);
        for (uint32_t i = 0; moves && i < n; ++i) {
            const size_t e = base + (size_t)i * size;
            BoneOffset o;
            o.bone = rd64(e + at);
            bool good = true;
            for (int k = 0; k < 3; ++k) good = std::isfinite(o.move[k] = rdf(e + move + 4 * (size_t)k)) && good;
            for (int k = 0; turns && k < 4; ++k) good = std::isfinite(o.turn[k] = rdf(e + turn + 4 * (size_t)k)) && good;
            if (good) out.boneOffsets.push_back(o);
        }
    }

    // Parse ModelFileData.clothData -> Model.clothPieces. Each piece carries its
    // own proxy vertex mesh (PackVertexType, decoded like the render geometry),
    // triangle indices, distance constraints and sim params. See ClothPiece.
    void parseCloth(size_t modl, Model& out) {
        std::string root; uint16_t ver = 0;
        (void)findChunk("MODL", &root, &ver);
        out.modlVersion = ver;
        if (root.empty()) return;
        size_t off; json f;
        if (!fieldOffset(root, "clothData", off, f)) return;
        std::string ct = f.contains("element") && f["element"].is_object()
                             ? f["element"].value("struct", std::string()) : std::string();
        int cs = ct.empty() ? 0 : typeSize(ct);
        uint32_t n = 0; size_t base = arrayAt(modl + off, n);
        size_t o; json ff;
        for (uint32_t i = 0; base && cs > 0 && i < n; ++i) {
            size_t e = base + (size_t)i * cs;
            ClothPiece cp;
            if (fieldOffset(ct, "materialIndex", o, ff)) cp.materialIndex = rd32(e + o);
            if (fieldOffset(ct, "drag", o, ff))            cp.drag = rdf(e + o);
            if (fieldOffset(ct, "gravity", o, ff))         cp.gravity = rdf(e + o);
            if (fieldOffset(ct, "wind", o, ff))            cp.wind = rdf(e + o);
            if (fieldOffset(ct, "weight", o, ff))          cp.weight = rdf(e + o);
            if (fieldOffset(ct, "translateWeight", o, ff)) cp.translateWeight = rdf(e + o);
            if (fieldOffset(ct, "rigidness", o, ff))       cp.rigidness = (float)rd8(e + o); // byte
            if (fieldOffset(ct, "lockCount", o, ff))       cp.lockCount = rd16(e + o);
            if (fieldOffset(ct, "visBone", o, ff) && ff.value("kind", std::string()) == "token64") cp.visBone = rd64(e + o);
            if (fieldOffset(ct, "barycentricIndices", o, ff)) cp.barycentricCount = rd32(e + o);
            if (fieldOffset(ct, "barycentricCoords", o, ff)) cp.barycentricCoordCount = rd32(e + o);
            if (fieldOffset(ct, "lod1VertexCount", o, ff)) cp.lod1VertexCount = rd16(e + o);

            Mesh tmp;
            tmp.materialIndex = cp.materialIndex;
            // The UV repair and cloth simulation use the same proxy topology.
            if (fieldOffset(ct, "indices", o, ff)) {
                uint32_t ic = 0; size_t ib = arrayAt(e + o, ic);
                for (uint32_t k = 0; ib && k < ic; ++k)
                    tmp.indices.push_back(rd16(ib + 2u * k));
            }
            // mesh: inline PackVertexType (fvf + vertices byte-array) -> decode.
            if (fieldOffset(ct, "mesh", o, ff)) {
                std::string pvt = ff.value("type", std::string());
                size_t ps = e + o, po; json pf;
                if (fieldOffset(pvt, "fvf", po, pf)) tmp.fvf = rd32(ps + po);
                if (fieldOffset(pvt, "vertices", po, pf)) {
                    uint32_t vb = 0; size_t vbase = arrayAt(ps + po, vb);
                    // Cloth has no declared vertex count. Derive it from the span.
                    if (vb) decodeVertices(vbase, vb, tmp);
                }
            }
            clothFrames(e, ct, tmp);
            cp.fvf = tmp.fvf;
            cp.hasColor = tmp.hasColor;
            cp.verts = std::move(tmp.vertices);
            cp.indices = std::move(tmp.indices);
            // A bad weight table costs the piece its weights, never the piece.
            try { parseClothGroups(e, ct, cp); } catch (const std::exception&) { clearClothWeights(cp); }
            // lod0Constraints: array_ptr<ModelClothConstraintV*> {distance(half),relationship,vertIndexA,vertIndexB}
            if (fieldOffset(ct, "lod0Constraints", o, ff)) {
                std::string kt = ff.contains("element") && ff["element"].is_object()
                                     ? ff["element"].value("struct", std::string()) : std::string();
                int ks = kt.empty() ? 0 : typeSize(kt);
                uint32_t cn = 0; size_t cb = arrayAt(e + o, cn);
                size_t da = 0, ra = 0, va = 0, vbo = 0; json jj;
                bool okF = fieldOffset(kt, "distance", da, jj) && fieldOffset(kt, "relationship", ra, jj)
                        && fieldOffset(kt, "vertIndexA", va, jj) && fieldOffset(kt, "vertIndexB", vbo, jj);
                for (uint32_t c = 0; okF && cb && ks > 0 && c < cn; ++c) {
                    size_t ce = cb + (size_t)c * ks;
                    ClothEdge ed;
                    ed.restLength   = half2float(rd16(ce + da));
                    ed.relationship = rd16(ce + ra);
                    ed.a = rd16(ce + va); ed.b = rd16(ce + vbo);
                    cp.edges.push_back(ed);
                }
            }
            out.clothPieces.push_back(std::move(cp));
        }
    }

    /// Normals and tangents of a piece at rest. The archive's cloth has positions and UVs alone (all 9,210 pieces,
    /// 2026-12-29): the client makes the rest from the faces each frame, except for the vertices pinned to the
    /// skeleton, whose frame the file keeps apart (`lockedNormals` ..., packed as in a mesh). Those equal the frame of
    /// the plain mesh the cloth hangs on, so the light runs on over the seam.
    void clothFrames(size_t piece, const std::string& type, Mesh& mesh) {
        using namespace castlemist::tangent_frame;
        std::vector<Vertex>& verts = mesh.vertices;
        const auto each = [&](const char* name, const auto& set) {
            const FieldArray a = fieldArray(type, name, piece);
            for (uint32_t i = 0; a.stride == 4 && i < a.n && i < verts.size(); ++i) {
                const size_t p = a.base + 4u * (size_t)i;
                Direction d{d_[p + 2] / 127.5f - 1.0f, d_[p + 1] / 127.5f - 1.0f, d_[p] / 127.5f - 1.0f};
                if (normalize(d)) set(verts[i], d);
            }
        };
        if (!(mesh.fvf & (0x8 | 0x80))) {
            const auto position = [](const Vertex& v) -> Direction { return {v.px, v.py, v.pz}; };
            std::vector<Direction> own(verts.size(), Direction{0, 0, 0});
            const auto add = [](Direction& to, const Direction& d) { to.x += d.x, to.y += d.y, to.z += d.z; };
            for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                const uint32_t a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
                if (std::max({a, b, c}) >= verts.size()) continue;
                const Direction at = position(verts[a]), face = cross(position(verts[b]) - at, position(verts[c]) - at);
                if (std::isfinite(dot(face, face))) for (uint32_t v : {a, b, c}) add(own[v], face);
            }
            // The vertices of one place (a UV seam) share their normal, but not with a back side.
            std::map<std::array<float, 3>, std::vector<uint32_t>> places;
            for (uint32_t i = 0; i < verts.size(); ++i)
                if (std::isfinite(verts[i].px + verts[i].py + verts[i].pz)) places[{verts[i].px, verts[i].py, verts[i].pz}].push_back(i);
            for (const auto& [at, here] : places)
                for (uint32_t i : here) {
                    Direction n{0, 0, 0};
                    const Direction mine = own[i];
                    for (uint32_t k : here)
                        if (dot(mine, own[k]) >= -0.5f * std::sqrt(dot(mine, mine) * dot(own[k], own[k]))) add(n, own[k]);
                    n = unit_normal(n);
                    verts[i].nx = n.x, verts[i].ny = n.y, verts[i].nz = n.z;
                }
            each("lockedNormals", [](Vertex& v, const Direction& d) { v.nx = d.x, v.ny = d.y, v.nz = d.z; });
        }
        if (mesh.hasTangents) return;
        repairTangentFrames(mesh, std::vector<bool>(verts.size(), true));
        for (const char* name : {"lockedTangents", "lockedTanegents"})   // the second is the client's own spelling
            each(name, [](Vertex& v, const Direction& d) { v.tx = d.x, v.ty = d.y, v.tz = d.z; });
        each("lockedBitangents", [](Vertex& v, const Direction& d) { v.bx = d.x, v.by = d.y, v.bz = d.z; });
    }

    static void clearClothWeights(ClothPiece& cp) {
        cp.hasWeights = false;
        cp.boneBindings.clear();
        for (Vertex& v : cp.verts) {
            for (int k = 0; k < 4; ++k) { v.boneIdx[k] = 0; v.boneWt[k] = k == 0 ? 1.0f : 0.0f; }
        }
    }

    // ModelClothData.groups -> per-vertex bone weights. Group g belongs to proxy vertex g; each group
    // lists {token64 bone, byte weight} (V20+; V19 stores a word index we cannot name, so it gets no
    // weights). A vertex keeps its four heaviest bones, renormalised. Any count that does not fit the
    // file, more groups than vertices, or more than 256 distinct bones leaves the piece without
    // weights. Ported from upstream castlemist 92f9ed7 parseClothGroups
    // (Ridwan Hidayatullah, MIT); this one bounds every array and keeps the heaviest four.
    void parseClothGroups(size_t piece, const std::string& type, ClothPiece& cp) {
        size_t o = 0; json f;
        if (fieldOffset(type, "groupBindings", o, f)) cp.groupBindingCount = rd32(piece + o);
        const FieldArray groups = fieldArray(type, "groups", piece);
        cp.groupCount = groups.n;
        if (!groups.n || groups.type.empty() || groups.n > cp.verts.size()) return;
        size_t tokOff = 0, wOff = 0, wArr = 0; json jf;
        if (!fieldOffset(groups.type, "weights", wArr, jf)) return;
        const std::string wt = jf.contains("element") && jf["element"].is_object()
                                   ? jf["element"].value("struct", std::string()) : std::string();
        if (wt.empty() || !fieldOffset(wt, "token", tokOff, jf) || jf.value("kind", std::string()) != "token64" ||
            !fieldOffset(wt, "weight", wOff, jf))
            return;
        const int ws = typeSize(wt);
        if (ws <= 0) return;
        std::unordered_map<uint64_t, uint8_t> slots;
        std::vector<std::pair<uint64_t, uint32_t>> inf;
        for (uint32_t i = 0; i < groups.n; ++i) {
            uint32_t wn = 0;
            const size_t wb = arrayAt(groups.base + (size_t)i * groups.stride + wArr, wn);
            if (!wb || !span(wb, (uint64_t)wn * (uint64_t)ws)) wn = 0;
            // No vertex in the archive names more than 4 bones. A damaged count must not cost a
            // search per entry: past 64 the piece goes without weights.
            if (wn > 64) { clearClothWeights(cp); return; }
            inf.clear();
            uint32_t sum = 0;
            for (uint32_t j = 0; j < wn; ++j) {
                const size_t p = wb + (size_t)j * (size_t)ws;
                const uint64_t tok = rd64(p + tokOff);
                const uint32_t wv = rd8(p + wOff);
                if (!wv || !tok) continue;
                sum += wv;
                auto it = std::find_if(inf.begin(), inf.end(), [&](const auto& q) { return q.first == tok; });
                if (it != inf.end()) it->second += wv;
                else inf.emplace_back(tok, wv);
            }
            cp.maxInfluences = std::max<uint32_t>(cp.maxInfluences, (uint32_t)inf.size());
            if (sum != 255) ++cp.offSumVerts;
            Vertex& v = cp.verts[i];
            for (int k = 0; k < 4; ++k) { v.boneIdx[k] = 0; v.boneWt[k] = 0.0f; }
            if (inf.empty()) { ++cp.unweightedVerts; continue; }
            std::stable_sort(inf.begin(), inf.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
            if (inf.size() > 4) inf.resize(4);
            uint32_t kept = 0;
            for (const auto& q : inf) kept += q.second;
            for (size_t k = 0; k < inf.size(); ++k) {
                auto it = slots.find(inf[k].first);
                if (it == slots.end()) {
                    if (slots.size() >= 256) { clearClothWeights(cp); return; }
                    it = slots.emplace(inf[k].first, (uint8_t)slots.size()).first;
                    cp.boneBindings.push_back(inf[k].first);
                }
                v.boneIdx[k] = it->second;
                v.boneWt[k] = (float)inf[k].second / (float)kept;
            }
        }
        // A vertex with no bone rides the piece's first bone, so every vertex sums to 1.
        if (cp.boneBindings.empty()) { clearClothWeights(cp); return; }
        for (Vertex& v : cp.verts)
            if (v.boneWt[0] + v.boneWt[1] + v.boneWt[2] + v.boneWt[3] <= 0.0f) v.boneWt[0] = 1.0f;
        cp.weightedVerts = groups.n;
        // Fewer groups than vertices (about 1 piece in 14): group g is vertex g and the last vertices
        // have none (measured: docs/research/gw2-cloth-weights.md). Those take the bones of the nearest
        // vertex that has a group. That part is our guess, not the file's.
        const size_t n = cp.verts.size();
        if ((uint64_t)(n - groups.n) * groups.n > 200000000ull) { clearClothWeights(cp); cp.weightedVerts = 0; return; }
        for (size_t i = groups.n; i < n; ++i) {
            Vertex& v = cp.verts[i];
            size_t best = 0; float bestD = std::numeric_limits<float>::max();
            for (size_t k = 0; k < groups.n; ++k) {
                const Vertex& w = cp.verts[k];
                const float dx = w.px - v.px, dy = w.py - v.py, dz = w.pz - v.pz;
                const float d = dx * dx + dy * dy + dz * dz;
                if (d < bestD) { bestD = d; best = k; }
            }
            for (int k = 0; k < 4; ++k) { v.boneIdx[k] = cp.verts[best].boneIdx[k]; v.boneWt[k] = cp.verts[best].boneWt[k]; }
        }
        cp.hasWeights = true;
    }

    // Rebuild only the frames marked bad (cloth: every one). Use the largest usable incident face
    // per vertex so opposing charts cannot cancel one another at a UV mirror.
    static void repairTangentFrames(Mesh& mesh, const std::vector<bool>& bad) {
        using namespace castlemist::tangent_frame;
        struct Frame { Direction t{}, b{}; float area = 0; bool fromUV = false; };
        std::vector<Frame> frames(mesh.vertices.size());
        const auto position = [](const Vertex& v) -> Direction { return {v.px, v.py, v.pz}; };
        const auto& indices = mesh.indices;
        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            const uint32_t ia = indices[i], ib = indices[i + 1], ic = indices[i + 2];
            if (std::max({ia, ib, ic}) >= frames.size() || !(bad[ia] || bad[ib] || bad[ic]))
                continue;
            const auto& a = mesh.vertices[ia];
            const auto& b = mesh.vertices[ib];
            const auto& c = mesh.vertices[ic];
            const Direction ab = position(b) - position(a), ac = position(c) - position(a);
            const Direction face = cross(ab, ac);
            const float area = dot(face, face);
            const float du1 = b.u - a.u, dv1 = b.v - a.v, du2 = c.u - a.u, dv2 = c.v - a.v;
            const float det = du1 * dv2 - du2 * dv1;
            if (!std::isfinite(area) || area <= 0) continue;
            // The sign restores +u/+v on a mirrored UV triangle. Length cancels
            // during normalization, so avoid dividing by a small determinant.
            // Both tests are relative to the triangle's own scale: a small but
            // well-shaped triangle has small numerators, not a degenerate chart.
            // The UV edges must not be collinear to float precision.
            const float sign = det < 0 ? -1.0f : 1.0f;
            Direction du = (ab * dv2 - ac * dv1) * sign;
            Direction dv = (ac * du1 - ab * du2) * sign;
            const float uvEdges = std::hypot(du1, dv1) * std::hypot(du2, dv2);
            const bool fromUV = std::isfinite(det) && std::isfinite(uvEdges) &&
                                std::abs(det) > 1e-6f * uvEdges && normalize_direction(du) &&
                                normalize_direction(dv);
            const std::array corners{ia, ib, ic};
            if (!fromUV) {
                // Collapsed UVs have no pair of derivatives. A valid corner of
                // this face still supplies its chart's orientation.
                const auto good = std::find_if(corners.begin(), corners.end(),
                                               [&](uint32_t index) { return !bad[index]; });
                if (good == corners.end()) continue;
                const Vertex& neighbor = mesh.vertices[*good];
                du = {neighbor.tx, neighbor.ty, neighbor.tz};
                dv = {neighbor.bx, neighbor.by, neighbor.bz};
            }
            for (uint32_t index : corners) {
                auto& prior = frames[index];
                if (!bad[index] || (prior.fromUV == fromUV ? prior.area >= area : prior.fromUV))
                    continue;
                const auto& v = mesh.vertices[index];
                const Direction n = unit_normal({v.nx, v.ny, v.nz});
                Direction t = du - n * dot(n, du);
                if (!normalize(t)) continue;
                Direction b = cross(n, t);
                const float alignment = dot(b, dv);
                if (std::abs(alignment) <= 1e-6f) continue;
                prior = {t, b * (alignment < 0 ? -1.0f : 1.0f), area, fromUV};
            }
        }
        for (size_t i = 0; i < frames.size(); ++i) {
            if (!bad[i]) continue;
            auto& v = mesh.vertices[i];
            auto [t, b, area, fromUV] = frames[i];
            if (area == 0) {
                // No usable incident UV triangle (e.g. an unused vertex).
                // Use a surviving direction if possible, then a stable axis.
                const Direction n = unit_normal({v.nx, v.ny, v.nz});
                const Direction storedT{v.tx, v.ty, v.tz}, storedB{v.bx, v.by, v.bz};
                t = storedT - n * dot(n, storedT);
                if (!normalize(t)) {
                    t = cross(storedB, n);
                    if (!normalize(t)) t = perpendicular(n);
                }
                b = cross(n, t);
                if (dot(b, storedB) < 0) b = b * -1.0f;
            }
            v.tx = t.x; v.ty = t.y; v.tz = t.z;
            v.bx = b.x; v.by = b.y; v.bz = b.z;
        }
    }

    // ---- FVF decode (GrFvf, GW2_Vertex_FVF_Notes.md) ----
    void decodeVertices(size_t base, uint32_t vbytes, Mesh& mesh) {
        uint32_t fvf = mesh.fvf;
        const auto drop = [&](const char* why) {
            std::fprintf(stderr, "MODL vertex buffer dropped (mesh '%s', material %u, FVF 0x%08x): %s\n",
                         mesh.meshName.c_str(), mesh.materialIndex, fvf, why);
        };
        // The compressed-normal and six-byte position layouts need their own
        // decoders. Reading float3 there would consume bytes from the next field.
        if (fvf & (0x04000000 | 0x10000000)) return drop("unsupported position or normal layout");
        // Bits 24, 25 and 29 add on-disk bytes (48, 4, 12 by the client's DDI stride) whose place in
        // the vertex is unknown, and 30-31 are undocumented. None occurs in shipped meshes (fvf-census,
        // docs/research/vertex-fvf.md §8); if one ever does, decline it rather than read at a short stride.
        if (fvf & kFvfBitsWithoutDecoder) return drop("FVF bits 24, 25 or 29-31 have no decoder");
        if (!base || base > n_ || vbytes > n_ - base) return drop("invalid vertex byte span");
        int stride = 0;
        int posOff = -1, nrmOff = -1, tanOff = -1, bitanOff = -1, tfOff = -1;
        int wtOff = -1, idxOff = -1, colOff = -1;
        int uvOffN[8]; bool uvHalfN[8]; for(int c=0;c<8;++c){uvOffN[c]=-1;uvHalfN[c]=false;} // 8 UV channels (GrFvf TEXCOORD0..7)
        auto add = [&](int sz) { int o = stride; stride += sz; return o; };
        if (fvf & 0x1)  posOff = add((fvf & 0x08000000) ? 16 : 12);
        if (fvf & 0x2)  wtOff  = add(4);                      // blend weights (4 x u8 norm)
        if (fvf & 0x4)  idxOff = add(4);                      // blend indices (4 x u8 -> boneBindings)
        if (fvf & 0x8)  nrmOff = add(12);                      // normal
        if (fvf & 0x10) colOff = add(4);                      // color BGRA
        // GrFvf_BuildVertexLayout: tangent, then bitangent, both xyz float32 LE.
        if (fvf & 0x20) tanOff = add(12);
        if (fvf & 0x40) bitanOff = add(12);
        if (fvf & 0x80) tfOff = add(12);                      // tangent frame (N,T,B as u8x4)
        for (int i = 0; i < 8; ++i) {
            // A UV channel is present if EITHER its F32 presence bit (0x100<<i)
            // OR its F16 bit (0x10000<<i) is set; the F16 bit alone means the
            // channel exists as 2xHalf (4B). (F32/F16 are mutually exclusive.)
            bool f32 = (fvf & (0x100u << i)) != 0;
            bool f16 = (fvf & (0x10000u << i)) != 0;
            if (f32 || f16) {
                bool h = f16;
                int o = add(h ? 4 : 8);
                uvOffN[i] = o; uvHalfN[i] = h;   // all 8 channels
            }
        }
        if (!stride || vbytes % stride != 0) return drop("byte span does not match FVF stride");
        uint32_t vc = vbytes / (uint32_t)stride;
        if (!vc || vc < mesh.vertexCount) return drop("vertex count exceeds available data");
        if (mesh.vertexCount) vc = mesh.vertexCount;

        mesh.hasSkin = (wtOff >= 0 && idxOff >= 0);
        mesh.hasColor = (colOff >= 0);
        const bool hasFloatFrame = tfOff < 0 && tanOff >= 0 && bitanOff >= 0;
        std::vector<bool> badFrames;
        mesh.vertices.reserve(vc);
        auto u8n = [&](size_t p) { return d_[p] / 127.5f - 1.0f; }; // u8 [0,255] -> [-1,1]
        auto readDirection = [&](size_t v, int offset, float& x, float& y, float& z) {
            if (offset < 0) return false;
            x = rdf(v + offset); y = rdf(v + offset + 4); z = rdf(v + offset + 8);
            // Reject non-finite vectors and lengths <= 1e-6 before use as directions.
            float length2 = x*x + y*y + z*z;
            if (std::isfinite(length2) && length2 > 1e-12f) return true;
            x = y = z = 0;
            return false;
        };
        for (uint32_t i = 0; i < vc; ++i) {
            size_t v = base + (size_t)i * stride;
            Vertex out{};
            if (posOff >= 0) { out.px = rdf(v + posOff); out.py = rdf(v + posOff + 4); out.pz = rdf(v + posOff + 8); }
            if (tfOff >= 0) {
                // tangent frame: 3 x (4 x u8 norm) = Normal, Tangent, Bitangent, each stored BGRA
                // like a D3DCOLOR (measured 2026-10-22: read as RGB, 45-100% of normals were > 45 deg
                // off every adjacent face; as BGR, 0% flipped and a mean 0.3-6 deg from the faces).
                out.nx = u8n(v + tfOff + 2);  out.ny = u8n(v + tfOff + 1); out.nz = u8n(v + tfOff);
                out.tx = u8n(v + tfOff + 6);  out.ty = u8n(v + tfOff + 5); out.tz = u8n(v + tfOff + 4);
                out.bx = u8n(v + tfOff + 10); out.by = u8n(v + tfOff + 9); out.bz = u8n(v + tfOff + 8);
            } else {
                if (nrmOff >= 0) {
                    out.nx = rdf(v + nrmOff);
                    out.ny = rdf(v + nrmOff + 4);
                    out.nz = rdf(v + nrmOff + 8);
                    // A few files store "not a number" on a handful of vertices (77450, 76833).
                    if (!std::isfinite(out.nx + out.ny + out.nz)) out.nx = out.ny = 0, out.nz = 1;
                } else out.nz = 1.0f;
                if (tanOff >= 0 || bitanOff >= 0) {
                    bool tangent = readDirection(v, tanOff, out.tx, out.ty, out.tz);
                    bool bitangent = readDirection(v, bitanOff, out.bx, out.by, out.bz);
                    if (hasFloatFrame && !(tangent && bitangent)) {
                        if (badFrames.empty()) badFrames.resize(vc);
                        badFrames[i] = true;
                    }
                }
            }
            // read all present UV channels (0..7); missing channels fall back to
            // UV0 so a shader that samples UV1..7 still gets sane coords.
            float uvs[8][2];
            for (int c = 0; c < 8; ++c) {
                if (uvOffN[c] >= 0) {
                    if (uvHalfN[c]) { uvs[c][0] = half2float(rd16(v + uvOffN[c])); uvs[c][1] = half2float(rd16(v + uvOffN[c] + 2)); }
                    else { uvs[c][0] = rdf(v + uvOffN[c]); uvs[c][1] = rdf(v + uvOffN[c] + 4); }
                    for (float& x : uvs[c]) if (!std::isfinite(x)) x = 0;   // stored so in 92308
                } else { uvs[c][0] = 1e30f; uvs[c][1] = 1e30f; } // sentinel: fall back below
            }
            if (uvOffN[0] < 0) { uvs[0][0] = uvs[0][1] = 0; }
            out.u = uvs[0][0]; out.v = uvs[0][1];
            if (idxOff >= 0) for (int c = 0; c < 4; ++c) out.boneIdx[c] = d_[v + idxOff + c];
            if (colOff >= 0) {
                out.color[0] = d_[v + colOff + 2]; out.color[1] = d_[v + colOff + 1];
                out.color[2] = d_[v + colOff];     out.color[3] = d_[v + colOff + 3];
            }
            if (wtOff >= 0) {
                int sum = 0; for (int c = 0; c < 4; ++c) sum += d_[v + wtOff + c];
                if (sum <= 0) { out.boneWt[0] = 1; for (int c = 1; c < 4; ++c) out.boneWt[c] = 0; }
                else for (int c = 0; c < 4; ++c) out.boneWt[c] = d_[v + wtOff + c] / (float)sum;
            }
            for (int c = 1; c < 8; ++c) {
                bool have = (uvOffN[c] >= 0);
                out.uv[c-1][0] = have ? uvs[c][0] : out.u;
                out.uv[c-1][1] = have ? uvs[c][1] : out.v;
            }
            mesh.vertices.push_back(out);
        }
        if (!badFrames.empty()) repairTangentFrames(mesh, badFrames);
        mesh.hasTangents = tfOff >= 0 || hasFloatFrame;
    }

    // ::markNamedFarCopies by the first set of materials, whatever set is asked for: a mesh is a
    // far copy in every look. The materials are read only when a name asks for it, which few do.
    template <class M>
    void markFarCopies(std::vector<M>& meshes) {
        if (std::none_of(meshes.begin(), meshes.end(), [](const M& m) {
                return !(m.flags & 0x5) && (nameSaysLod(m.meshToken) || nameSaysLod(m.visBone));
            }))
            return;
        Model first;
        try {
            if (const size_t modl = findChunk("MODL")) parseMaterials(modl, first);
        } catch (const std::exception&) { return; }
        markNamedFarCopies(meshes, first.materials);
    }

    // ---- materials / textures ----
    // The materials of the permutation named @p permutation; of the first one when no
    // permutation has that name (0 = none asked for).
    void parseMaterials(size_t modlStart, Model& out, uint64_t permutation = 0) {
        std::string root; (void)findChunk("MODL", &root);
        if (root.empty()) return;
        size_t off; json fj;
        if (!fieldOffset(root, "permutations", off, fj)) return;
        uint32_t pcount = 0;
        size_t pbase = arrayAt(modlStart + off, pcount);
        if (!pbase || !pcount) return;
        std::string permType = fj["element"].value("struct", std::string());
        size_t perm = pbase; // array_ptr<struct>: elements are inline structs back-to-back
        const int permSize = typeSize(permType);
        size_t toff; json tfj;
        const bool named = permSize > 0 && fieldOffset(permType, "token", toff, tfj);
        for (uint32_t i = 0; named && i < pcount && i < 256; ++i) {
            const size_t e = pbase + (size_t)i * permSize;
            const uint64_t token = rd64(e + toff);
            out.permutations.push_back(token);
            if (permutation && token == permutation) { perm = e; permutation = 0; out.permutation = token; }
        }
        size_t moff; json mfj;
        if (!fieldOffset(permType, "materials", moff, mfj)) return;
        uint32_t mcount = 0;
        size_t mbase = arrayAt(perm + moff, mcount); // ptr_array_ptr
        if (!mbase) return;
        std::string matType = mfj["element"].value("struct", std::string());
        for (uint32_t i = 0; i < mcount; ++i) {
            size_t matPtr = follow(mbase + (size_t)i * ptr_);
            if (!matPtr) continue;
            Material mat; mat.index = i;
            size_t off; json fj;
            // token64 is 8 bytes regardless of the packfile's pointer width, so read
            // it with rd64 -- rdPtr would truncate to 4 on a 32-bit-ptr MODL (v65 is).
            if (fieldOffset(matType, "token", off, fj))         mat.token         = rd64(matPtr + off);
            if (fieldOffset(matType, "materialId", off, fj))    mat.materialId    = rd32(matPtr + off);
            if (fieldOffset(matType, "materialFlags", off, fj)) mat.materialFlags = rd32(matPtr + off);
            if (fieldOffset(matType, "sortOrder", off, fj))     mat.sortOrder     = rd32(matPtr + off);
            if (fieldOffset(matType, "sortLayer", off, fj))     mat.sortLayer     = rd32(matPtr + off);
            mat.materialFile = decodeFilename(matType, matPtr); // the material's own 'filename' field

            // textures[] -- fileId + sampler token + flags + uv channel
            if (fieldOffset(matType, "textures", off, fj)) {
                uint32_t tcount = 0;
                size_t tbase = arrayAt(matPtr + off, tcount);
                std::string texType = fj["element"].value("struct", std::string());
                int texSize = typeSize(texType);
                for (uint32_t t = 0; tbase && t < tcount; ++t) {
                    size_t texElem = tbase + (size_t)t * texSize;
                    MatTexture mt;
                    mt.fileId = decodeFilename(texType, texElem);
                    size_t so; json sfj;
                    // MODL v65 is a 32-bit-pointer PF, so rdPtr truncated this 8-byte
                    // token64 to its low half (MODL 143917 texture 0 reads
                    // 0x0060B401_67531924, of which rdPtr returned only 0x67531924).
                    if (fieldOffset(texType, "token", so, sfj)) mt.token = rd64(texElem + so);
                    if (fieldOffset(texType, "textureFlags", so, sfj)) mt.flags = rd32(texElem + so);
                    if (fieldOffset(texType, "uvPSInputIndex", so, sfj)) mt.uvIndex = (uint8_t)rd8(texElem + so);
                    if (fieldOffset(texType, "uvAnimId", so, sfj)) mt.uvAnimId = rd8(texElem + so);
                    if (fieldOffset(texType, "blitId", so, sfj)) mt.blitId = rd64(texElem + so);
                    mat.textures.push_back(mt);
                }
            }
            // constants[] -- tint/parameter float4 by token32 name
            if (fieldOffset(matType, "constants", off, fj)) {
                uint32_t ccount = 0;
                size_t cbase = arrayAt(matPtr + off, ccount);
                std::string cType = fj["element"].value("struct", std::string());
                int cSize = typeSize(cType);
                for (uint32_t c = 0; cbase && c < ccount; ++c) {
                    size_t cElem = cbase + (size_t)c * cSize;
                    MatConstant mc;
                    size_t so; json sfj;
                    if (fieldOffset(cType, "name", so, sfj)) mc.name = rd32(cElem + so);
                    if (fieldOffset(cType, "value", so, sfj)) for (int k = 0; k < 4; ++k) mc.value[k] = rdf(cElem + so + 4 * k);
                    mat.constants.push_back(mc);
                }
            }
            // matConstLinks[] -- token64 + token32 per entry; token64 is 8 bytes on
            // any pointer width (rd64, as `token` above).
            if (fieldOffset(matType, "matConstLinks", off, fj)) {
                uint32_t lcount = 0;
                size_t lbase = arrayAt(matPtr + off, lcount);
                std::string lType = fj["element"].value("struct", std::string());
                int lSize = typeSize(lType);
                for (uint32_t l = 0; lbase && lSize > 0 && l < lcount; ++l) {
                    size_t lElem = lbase + (size_t)l * lSize;
                    MatConstLink ml;
                    size_t so; json sfj;
                    if (fieldOffset(lType, "linkToken", so, sfj)) ml.linkToken = rd64(lElem + so);
                    if (fieldOffset(lType, "constantToken", so, sfj)) ml.constantToken = rd32(lElem + so);
                    mat.constLinks.push_back(ml);
                }
            }
            // texTransforms[] -- static per-UV-set scroll/flipbook, read by field
            // name from the element's own version. A count that would run past
            // the file is garbage: no entries.
            if (fieldOffset(matType, "texTransforms", off, fj)) {
                try { readTexTransforms(fj, matPtr + off, mat.texTransforms); }
                catch (const std::exception&) { mat.texTransforms.clear(); }
            }
            out.materials.push_back(std::move(mat));
        }
    }

    // One material's `texTransforms` array_ptr (field json `fj`, header at `at`)
    // -> entries. ModelMaterialTexTransformV63+ name two float fields `rotate`;
    // they are told apart by position, as parseTerrainMaterials does its two
    // `flags`. V45-V62 store `random` (byte) where V63+ store `flags`, so flags
    // stays 0 there.
    void readTexTransforms(const json& fj, size_t at, std::vector<MatTexTransform>& outTT) {
        const std::string tt = (fj.contains("element") && fj["element"].is_object())
                                   ? fj["element"].value("struct", std::string()) : std::string();
        const int ts = typeSize(tt);
        uint32_t n = 0; size_t base = arrayAt(at, n);
        if (!base || ts <= 0 || base + (uint64_t)n * ts > n_) return;
        size_t oRot[2] = {0, 0}; int nRot = 0;
        {
            size_t o = 0;
            for (const auto& f : (*types_)[tt]["fields"]) {
                if (nRot < 2 && f.value("name", std::string()) == "rotate") oRot[nRot++] = o;
                o += fieldSize(f);
            }
        }
        outTT.reserve(n);
        for (uint32_t i = 0; i < n; ++i) {
            const size_t e = base + (size_t)i * ts;
            MatTexTransform t;
            size_t a; json f;
            t.flags = rdDword(tt, "flags", e);
            if (fOff(tt, "uvIndex", e, a, f)) t.uvIndex = rd8(a);
            if (fOff(tt, "columns", e, a, f)) t.columns = rd8(a);
            if (fOff(tt, "rows", e, a, f))    t.rows = rd8(a);
            if (fOff(tt, "count", e, a, f))   t.count = rd16(a);
            t.fps = rdFloat1(tt, "fps", e);
            rdFloat2(tt, "scroll", e, t.scroll);
            rdFloat2(tt, "scrollFreq", e, t.scrollFreq);
            rdFloat2(tt, "scale", e, t.scale);
            rdFloat2(tt, "scaleFreq", e, t.scaleFreq);
            if (nRot > 0) t.rotate = rdf(e + oRot[0]);
            if (nRot > 1) t.rotate2 = rdf(e + oRot[1]);
            outTT.push_back(t);
        }
    }

    // decode a "filename" field of a struct -> fileId (0 if none/invalid).
    // `field` names the field; a few structs call theirs otherwise (zon2 `materialname`).
    uint32_t decodeFilename(const std::string& typeName, size_t structStart, const char* field = "filename") {
        size_t off; json fj;
        if (!fieldOffset(typeName, field, off, fj)) return 0;
        size_t t = follow(structStart + off);
        if (!t) return 0;
        uint16_t lo = rd16(t), hi = rd16(t + 2);
        uint16_t third = (t + 6 <= n_) ? rd16(t + 4) : 0;
        uint16_t fourth = (t + 8 <= n_) ? rd16(t + 6) : 0;
        if (lo < 0x100 || hi < 0x100 || (third != 0 && (third < 0x100 || fourth != 0))) return 0;
        return (uint32_t)(0xFF00L * hi + lo - 0xFF00FF);
    }

    // ---- particle clouds + effect lights (MODL cloudData / lightData) ----
    // small field-read helpers scoped to a struct type + base offset
    bool fOff(const std::string& t, const char* name, size_t base, size_t& abs, json& fj) const {
        size_t off; if (!fieldOffset(t, name, off, fj)) return false; abs = base + off; return true;
    }
    void rdFloat2(const std::string& t, const char* name, size_t base, float o[2]) const {
        size_t a; json fj; if (fOff(t, name, base, a, fj)) { o[0] = rdf(a); o[1] = rdf(a + 4); }
    }
    float rdFloat1(const std::string& t, const char* name, size_t base, float def = 0) const {
        size_t a; json fj; return fOff(t, name, base, a, fj) ? rdf(a) : def;
    }
    uint32_t rdDword(const std::string& t, const char* name, size_t base, uint32_t def = 0) const {
        size_t a; json fj; return fOff(t, name, base, a, fj) ? rd32(a) : def;
    }
    // read a lifetime curve (array_ptr<float2> of (t,value)) into keys
    void rdCurve(const std::string& emType, const char* name, size_t base,
                 std::vector<std::pair<float,float>>& keys) const {
        size_t a; json fj;
        if (!fOff(emType, name, base, a, fj)) return;
        size_t curve = follow(a);
        if (!curve) return;
        std::string ct = ptrTargetStruct(fj);           // ModelParticleCurveV*
        size_t ka; json kf;
        if (ct.empty() || !fOff(ct, "keys", curve, ka, kf)) return;
        uint32_t n = 0; size_t kb = arrayAt(ka, n);
        for (uint32_t i = 0; kb && i < n && i < 64; ++i)
            keys.emplace_back(rdf(kb + 8u*i), rdf(kb + 8u*i + 4));
    }

    void parseEffects(Model& out) {
        std::string root; uint16_t ver = 0;
        size_t modl = findChunk("MODL", &root, &ver);
        if (!modl || root.empty()) return;
        parseCloudData(root, modl, out);
        parseLightData(root, modl, out);
        parseLightningData(root, modl, out);
        parseStreakData(root, modl, out);
        parseObstacles(root, modl, out);
        parseWindData(root, modl, out);
    }

    // an array_ptr<word> field (index lists) into @p o
    void rdWords(const std::string& t, const char* name, size_t base, std::vector<uint16_t>& o) const {
        size_t a; json fj;
        if (!fOff(t, name, base, a, fj)) return;
        uint32_t n = 0; size_t b = arrayAt(a, n);
        for (uint32_t i = 0; b && i < n && i < 1024 && b + 2u * i + 2 <= n_; ++i)
            o.push_back(static_cast<uint16_t>(d_[b + 2u * i] | (d_[b + 2u * i + 1] << 8)));
    }
    // the elements of the array_ptr field @p name of struct @p t at @p base
    template <class F>
    void eachElement(const std::string& t, const char* name, size_t base, uint32_t cap, F f) const {
        size_t a; json fj;
        if (!fOff(t, name, base, a, fj)) return;
        std::string et = fj["element"].value("struct", std::string());
        int es = typeSize(et);
        uint32_t n = 0; size_t b = arrayAt(a, n);
        for (uint32_t i = 0; b && es > 0 && i < n && i < cap; ++i) f(et, b + (size_t)i * es);
    }

    void parseLightningData(const std::string& root, size_t modl, Model& out) {
        size_t a; json fj;
        if (!fOff(root, "lightningData", modl, a, fj)) return;
        size_t ld = follow(a);
        if (!ld) return;
        std::string t = ptrTargetStruct(fj);              // ModelLightningDataV*
        if (t.empty()) return;
        CloudSystem& fx = out.effects;
        auto rdTok = [&](const std::string& st, size_t e) {
            size_t o; json f2; return fOff(st, "bone", e, o, f2) ? rd64(o) : uint64_t(0);
        };
        eachElement(t, "systems", ld, 64, [&](const std::string& st, size_t e) {
            LightningSystem s;
            s.bone = rdTok(st, e);
            rdWords(st, "boltIndices", e, s.bolts);
            s.flags = rdDword(st, "flags", e);
            s.materialIndex = rdDword(st, "materialIndex", e);
            fx.lightningSystems.push_back(std::move(s));
        });
        eachElement(t, "bolts", ld, 256, [&](const std::string& st, size_t e) {
            LightningBolt b;
            b.bone = rdTok(st, e);
            rdWords(st, "nodeIndices", e, b.nodes);
            size_t o; json f2;
            if (fOff(st, "colorBegin", e, o, f2)) for (int k = 0; k < 3; ++k) b.colorBegin[k] = rd32(o + 4u * k);
            if (fOff(st, "colorEnd", e, o, f2)) for (int k = 0; k < 3; ++k) b.colorEnd[k] = rd32(o + 4u * k);
            b.flags = rdDword(st, "flags", e);
            rdFloat2(st, "lifetime", e, b.lifetime);
            rdFloat2(st, "opacity", e, b.opacity);
            b.texOffset = rdFloat1(st, "texOffset", e);
            rdFloat2(st, "texRange", e, b.texRange);
            b.texScale = rdFloat1(st, "texScale", e);
            b.texSpeed = rdFloat1(st, "texSpeed", e);
            rdFloat2(st, "thicknessRange", e, b.thicknessRange);
            b.variance = rdFloat1(st, "variance", e);
            b.noise = rdFloat1(st, "noise", e);
            if (fOff(st, "numSegments", e, o, f2) && o + 2 <= n_) b.numSegments = static_cast<uint16_t>(d_[o] | (d_[o + 1] << 8));
            if (fOff(st, "type", e, o, f2) && o < n_) b.type = d_[o];
            b.colorPeriod = rdFloat1(st, "colorPeriod", e);
            rdFloat2(st, "colorFalloff", e, b.colorFalloff);
            b.fps = rdFloat1(st, "fps", e);
            b.frequency = rdFloat1(st, "frequency", e);
            b.probability = rdFloat1(st, "probability", e, 100.0f);
            b.groupMin = rdDword(st, "groupMin", e);
            b.groupMax = rdDword(st, "groupMax", e);
            const auto byte = [&](const char* name) { return fOff(st, name, e, o, f2) && o < n_ ? d_[o] : uint8_t(0); };
            b.opacityPreset = byte("opacityPreset");
            b.thicknessPreset = byte("thicknessPreset");
            b.variancePreset = byte("variancePreset");
            b.flipbook = readFlipbook(st, e);
            fx.lightningBolts.push_back(std::move(b));
        });
        eachElement(t, "nodes", ld, 1024, [&](const std::string& st, size_t e) {
            LightningNode nd;
            nd.bone = rdTok(st, e);
            rdWords(st, "childrenIndices", e, nd.children);
            nd.flags = rdDword(st, "flags", e);
            size_t o; json f2;
            if (fOff(st, "shape", e, o, f2) && o < n_) nd.shape = d_[o];
            rdFloat2(st, "radius", e, nd.radius);
            nd.probability = rdFloat1(st, "probability", e, 100.0f);
            nd.updatePos = rdFloat1(st, "updatePos", e);
            fx.lightningNodes.push_back(std::move(nd));
        });
    }

    void parseCloudData(const std::string& root, size_t modl, Model& out) {
        size_t a; json fj;
        if (!fOff(root, "cloudData", modl, a, fj)) return;
        size_t cd = follow(a);
        if (!cd) return;
        std::string cdType = ptrTargetStruct(fj);         // ModelCloudDataV*
        if (cdType.empty()) return;

        // emitters[] first (clouds reference them by index)
        size_t ea; json ef;
        if (fOff(cdType, "emitters", cd, ea, ef)) {
            std::string emType = ef["element"].value("struct", std::string());
            int es = typeSize(emType);
            uint32_t n = 0; size_t base = arrayAt(ea, n);
            for (uint32_t i = 0; base && es > 0 && i < n && i < 256; ++i)
                out.effects.emitters.push_back(parseEmitter(emType, base + (size_t)i * es));
        }
        // clouds[]
        size_t ca; json cf;
        if (fOff(cdType, "clouds", cd, ca, cf)) {
            std::string clType = cf["element"].value("struct", std::string());
            int cs = typeSize(clType);
            uint32_t n = 0; size_t base = arrayAt(ca, n);
            for (uint32_t i = 0; base && cs > 0 && i < n && i < 128; ++i) {
                size_t e = base + (size_t)i * cs;
                ParticleCloud pc;
                pc.materialIndex = rdDword(clType, "materialIndex", e);
                pc.flags = rdDword(clType, "flags", e);
                pc.fvf = rdDword(clType, "fvf", e);
                pc.drag = rdFloat1(clType, "drag", e);
                size_t o; json f2;
                if (fOff(clType, "bone", e, o, f2)) pc.bone = rd64(o);
                if (fOff(clType, "acceleration", e, o, f2)) { pc.acceleration[0]=rdf(o); pc.acceleration[1]=rdf(o+4); pc.acceleration[2]=rdf(o+8); }
                if (fOff(clType, "velocity", e, o, f2))     { pc.velocity[0]=rdf(o); pc.velocity[1]=rdf(o+4); pc.velocity[2]=rdf(o+8); }
                if (fOff(clType, "emitterIndices", e, o, f2)) {
                    uint32_t en = 0; size_t eb = arrayAt(o, en);
                    for (uint32_t k = 0; eb && k < en && k < 256; ++k) pc.emitterIndices.push_back(rd32(eb + 4u*k));
                }
                if (fOff(clType, "obstacleIndices", e, o, f2)) {
                    uint32_t on = 0; size_t ob = arrayAt(o, on);
                    for (uint32_t k = 0; ob && k < on && k < 128 && ob + 4u*k + 4 <= n_; ++k) pc.obstacleIndices.push_back(rd32(ob + 4u*k));
                }
                out.effects.clouds.push_back(std::move(pc));
            }
        }
    }

    ParticleEmitter parseEmitter(const std::string& t, size_t e) {
        ParticleEmitter em;
        em.spawnPeriod = rdFloat1(t, "spawnPeriod", e);
        em.spawnProbability = rdFloat1(t, "spawnProbability", e, 1.0f);
        rdFloat2(t, "spawnGroupSize", e, em.spawnGroupSize);
        rdFloat2(t, "spawnRadius", e, em.spawnRadius);
        rdFloat2(t, "lifetime", e, em.lifetime);
        rdFloat2(t, "colorFalloff", e, em.colorFalloff);
        em.colorPeriod = rdFloat1(t, "colorPeriod", e);
        em.offset = rdFloat1(t, "offset", e);
        em.emitterFlags = rdDword(t, "emitterFlags", e);
        em.flags = rdDword(t, "flags", e);
        em.drag = rdFloat1(t, "drag", e);
        size_t o; json fj;
        if (fOff(t, "spawnShape", e, o, fj)) em.spawnShape = rd8(o);
        if (fOff(t, "bone", e, o, fj)) em.bone = rd64(o);
        // velocity/acceleration: inline array[4] of float2
        if (fOff(t, "velocity", e, o, fj))
            for (int r = 0; r < 4; ++r) { em.velocity[r][0]=rdf(o+8*r); em.velocity[r][1]=rdf(o+8*r+4); }
        if (fOff(t, "acceleration", e, o, fj))
            for (int r = 0; r < 4; ++r) { em.acceleration[r][0]=rdf(o+8*r); em.acceleration[r][1]=rdf(o+8*r+4); }
        // colorBegin/colorEnd. Two layouts: V>=70 = array[2] float4 ({min, max}: the client loads
        // base = min, span = max - min, GrCloud.cpp FUN_140ac8c40);
        // V<=66 = a single float4 begin/end color (no random span: min = max).
        auto readColor = [&](const char* name, float dst[2][4]) {
            size_t co; json cf;
            if (!fOff(t, name, e, co, cf)) return;
            bool isArr = cf.value("kind", std::string()) == "array";
            if (isArr) for (int r = 0; r < 2; ++r) for (int c = 0; c < 4; ++c) dst[r][c] = rdf(co + 16*r + 4*c);
            else { for (int c = 0; c < 4; ++c) dst[0][c] = dst[1][c] = rdf(co + 4*c); }   // one colour: min = max
        };
        readColor("colorBegin", em.colorBegin);
        readColor("colorEnd", em.colorEnd);
        em.opacityCurvePreset = rdDword(t, "opacityCurvePreset", e);
        em.scaleCurvePreset = rdDword(t, "scaleCurvePreset", e);
        rdCurve(t, "opacityCurve", e, em.opacityCurve);
        rdCurve(t, "scaleCurve", e, em.scaleCurve);
        // wind (both layouts have these directly on the emitter)
        rdFloat2(t, "spawnWindEmit", e, em.spawnWindEmit);
        rdFloat2(t, "spawnWindSpeed", e, em.spawnWindSpeed);
        if (fOff(t, "windInfluence", e, o, fj)) em.windInfluence = rd8(o);
        // transform (ptr -> ModelMatrix43, 3 rows of float4)
        if (fOff(t, "transform", e, o, fj)) {
            size_t m = follow(o);
            if (m) { for (int k = 0; k < 12; ++k) em.transform[k] = rdf(m + 4*k); em.hasTransform = true; }
        }
        // Billboard (plane) settings. V>=67: a planeEmitterSettings sub-struct.
        // V<=66: the same fields (alignment/rotation/scale/flipbook) live DIRECTLY
        // on the emitter -- read them from `t` at `e`.
        if (fOff(t, "planeEmitterSettings", e, o, fj)) {
            size_t p = follow(o);
            std::string pt = ptrTargetStruct(fj);
            if (p && !pt.empty()) parsePlane(pt, p, em);
        } else if (types_->contains(t) && (*types_)[t].contains("fields")) {
            bool hasDirectPlane = false;
            for (const auto& f : (*types_)[t]["fields"])
                if (f.value("name", std::string()) == "scaleInitial") { hasDirectPlane = true; break; }
            if (hasDirectPlane) parsePlane(t, e, em); // emitter itself carries the plane fields
        }
        // mesh emitter settings (mesh particles) -- V>=67 only
        if (fOff(t, "meshEmitterSettings", e, o, fj)) {
            size_t p = follow(o);
            std::string mt = ptrTargetStruct(fj);
            if (p && !mt.empty()) {
                em.hasMesh = true; em.meshFileId = decodeFilename(mt, p);
                // the rest of the mesh settings are optional: a failed read keeps the emitter
                try { parseMeshSettings(mt, p, em.mesh); }
                catch (const std::exception&) { em.mesh = {}; em.mesh.present = true; }
                em.mesh.fileId = em.meshFileId;
            }
        }
        // V70 additions
        if (fOff(t, "velocityInherit", e, o, fj)) try {
            em.hasV70Extras = true;
            rdFloat2(t, "velocityInherit", e, em.velocityInherit);
            rdFloat2(t, "accelerationDistRange", e, em.accelerationDistRange);
            rdFloat2(t, "accelerationDistSpeed", e, em.accelerationDistSpeed);
            rdFloat2(t, "velocityDistRange", e, em.velocityDistRange);
            rdFloat2(t, "velocityDistSpeed", e, em.velocityDistSpeed);
            em.affinity = rdDword(t, "affinity", e);
        } catch (const std::exception&) { em.hasV70Extras = false; }   // optional: keep the emitter
        return em;
    }

    // MeshEmitterSettingsV*: arrays of float2 pairs, as stored.
    void parseMeshSettings(const std::string& t, size_t p, ParticleEmitter::MeshEmitter& m) {
        m.present = true;
        m.alignment = rdDword(t, "alignment", p);
        m.bankThreshold = rdFloat1(t, "bankThreshold", p);
        m.bankScale = rdFloat1(t, "bankScale", p);
        m.obstacleRadius = rdFloat1(t, "obstacleRadius", p);
        size_t o; json fj;
        auto pairs3 = [&](const char* name, float dst[3][2]) {
            if (fOff(t, name, p, o, fj)) for (int r = 0; r < 3; ++r) { dst[r][0] = rdf(o + 8*r); dst[r][1] = rdf(o + 8*r + 4); }
        };
        pairs3("rotation", m.rotation);
        pairs3("scaleChange", m.scaleChange);
        pairs3("scaleInitial", m.scaleInitial);
        pairs3("spin", m.spin);
        if (fOff(t, "rotationDrag", p, o, fj)) for (int k = 0; k < 3; ++k) m.rotationDrag[k] = rdf(o + 4*k);
    }

    void parseStreakData(const std::string& root, size_t modl, Model& out) {
        size_t a; json fj;
        if (!fOff(root, "streakData", modl, a, fj)) return;
        size_t sd = follow(a);
        std::string t = ptrTargetStruct(fj);              // ModelStreakDataV*
        if (!sd || t.empty()) return;
        CloudSystem& fx = out.effects;
        eachElement(t, "streaks", sd, 256, [&](const std::string& st, size_t e) {
            Streak s;
            size_t o; json f2;
            if (fOff(st, "bone", e, o, f2)) s.bone = rd64(o);
            if (fOff(st, "acceleration", e, o, f2)) for (int k = 0; k < 3; ++k) s.acceleration[k] = rdf(o + 4*k);
            if (fOff(st, "velocity", e, o, f2)) for (int k = 0; k < 3; ++k) s.velocity[k] = rdf(o + 4*k);
            if (fOff(st, "anchorIndices", e, o, f2)) {
                uint32_t n = 0; size_t b = arrayAt(o, n);
                for (uint32_t k = 0; b && k < n && k < 1024 && b + 4u*k + 4 <= n_; ++k) s.anchorIndices.push_back(rd32(b + 4u*k));
            }
            s.flags = rdDword(st, "flags", e);
            s.materialIndex = rdDword(st, "materialIndex", e);
            s.jitter = rdFloat1(st, "jitter", e);
            s.noise = rdFloat1(st, "noise", e);
            s.spawnDist = rdFloat1(st, "spawnDist", e);
            s.texScale = rdFloat1(st, "texScale", e);
            s.wind = rdFloat1(st, "wind", e);
            fx.streaks.push_back(std::move(s));
        });
        eachElement(t, "anchors", sd, 1024, [&](const std::string& st, size_t e) {
            StreakAnchor an;
            size_t o; json f2;
            if (fOff(st, "bone", e, o, f2)) an.bone = rd64(o);
            an.colorStart = rdDword(st, "colorStart", e);
            an.colorEnd = rdDword(st, "colorEnd", e);
            an.falloff = rdFloat1(st, "falloff", e);
            an.lifetime = rdFloat1(st, "lifetime", e);
            an.flags = rdDword(st, "flags", e);
            an.texV = rdFloat1(st, "texV", e);
            fx.streakAnchors.push_back(an);
        });
    }

    void parseObstacles(const std::string& root, size_t modl, Model& out) {
        eachElement(root, "obstacles", modl, 128, [&](const std::string& st, size_t e) {
            Obstacle ob;
            size_t o; json f2;
            if (fOff(st, "bone", e, o, f2)) ob.bone = rd64(o);
            ob.affinity = rdDword(st, "affinity", e);
            ob.flags = rdDword(st, "flags", e);
            if (fOff(st, "type", e, o, f2) && o < n_) ob.type = d_[o];
            if (fOff(st, "response", e, o, f2) && o < n_) ob.response = d_[o];
            ob.dragCoef = rdFloat1(st, "dragCoef", e);
            ob.gravityCoef = rdFloat1(st, "gravityCoef", e);
            ob.length = rdFloat1(st, "length", e);
            ob.width = rdFloat1(st, "width", e);
            ob.height = rdFloat1(st, "height", e);
            ob.radius = rdFloat1(st, "radius", e);
            if (fOff(st, "transform", e, o, f2)) {
                size_t m = follow(o);
                if (m && m + 48 <= n_) { for (int k = 0; k < 12; ++k) ob.transform[k] = rdf(m + 4*k); ob.hasTransform = true; }
            }
            out.effects.obstacles.push_back(ob);
        });
    }

    void parseWindData(const std::string& root, size_t modl, Model& out) {
        size_t a; json fj;
        if (!fOff(root, "windData", modl, a, fj)) return;
        size_t wd = follow(a);
        std::string t = ptrTargetStruct(fj);              // ModelWindDataV*
        if (!wd || t.empty()) return;
        eachElement(t, "effectWind", wd, 64, [&](const std::string& st, size_t e) {
            EffectWind w;
            size_t o; json f2;
            if (fOff(st, "bone", e, o, f2)) w.bone = rd64(o);
            w.farDistance = rdFloat1(st, "farDistance", e);
            w.intensity = rdFloat1(st, "intensity", e);
            w.nearDistance = rdFloat1(st, "nearDistance", e);
            out.effects.winds.push_back(w);
        });
    }

    void parsePlane(const std::string& t, size_t p, ParticleEmitter& em) {
        em.hasPlane = true;
        size_t o; json fj;
        if (fOff(t, "alignmentType", p, o, fj)) em.alignmentType = rd8(o);
        if (fOff(t, "alignmentDir", p, o, fj)) { em.alignmentDir[0]=rdf(o); em.alignmentDir[1]=rdf(o+4); em.alignmentDir[2]=rdf(o+8); }
        rdFloat2(t, "rotationInitial", p, em.rotationInitial);
        rdFloat2(t, "rotationChange", p, em.rotationChange);
        em.rotationDrag = rdFloat1(t, "rotationDrag", p);
        if (fOff(t, "scaleInitial", p, o, fj))
            for (int r = 0; r < 2; ++r) { em.scaleInitial[r][0]=rdf(o+8*r); em.scaleInitial[r][1]=rdf(o+8*r+4); }
        if (fOff(t, "scaleChange", p, o, fj))
            for (int r = 0; r < 2; ++r) { em.scaleChange[r][0]=rdf(o+8*r); em.scaleChange[r][1]=rdf(o+8*r+4); }
        if (fOff(t, "texCoordRect", p, o, fj)) for (int k = 0; k < 4; ++k) em.texCoordRect[k] = rdf(o + 4*k);
        if (const ParticleFlipbook fb = readFlipbook(t, p); fb.present) em.flipbook = fb;
    }

    // the flipbook pointer of struct @p t at @p p; not present when it is null
    ParticleFlipbook readFlipbook(const std::string& t, size_t p) const {
        ParticleFlipbook out;
        size_t o; json fj;
        if (!fOff(t, "flipbook", p, o, fj)) return out;
        const size_t fb = follow(o);
        const std::string ft = ptrTargetStruct(fj);
        if (!fb || ft.empty()) return out;
        size_t a2; json f2;
        out.present = true;
        if (fOff(ft, "columns", fb, a2, f2)) out.columns = rd8(a2);
        if (fOff(ft, "count", fb, a2, f2)) out.count = rd8(a2);
        if (fOff(ft, "rows", fb, a2, f2)) out.rows = rd8(a2);
        if (fOff(ft, "start", fb, a2, f2)) out.start = rd8(a2);
        out.fps = rdFloat1(ft, "fps", fb);
        return out;
    }

    void parseLightData(const std::string& root, size_t modl, Model& out) {
        size_t a; json fj;
        if (!fOff(root, "lightData", modl, a, fj)) return;
        size_t ld = follow(a);
        if (!ld) return;
        std::string ldType = ptrTargetStruct(fj);         // ModelLightDataV*
        if (ldType.empty()) return;
        size_t la; json lf;
        if (!fOff(ldType, "effectLights", ld, la, lf)) return;
        std::string lt = lf["element"].value("struct", std::string());
        int ls = typeSize(lt);
        uint32_t n = 0; size_t base = arrayAt(la, n);
        for (uint32_t i = 0; base && ls > 0 && i < n && i < 128; ++i) {
            size_t e = base + (size_t)i * ls;
            EffectLight L;
            size_t o; json f2;
            if (fOff(lt, "bone", e, o, f2)) L.bone = rd64(o);
            if (fOff(lt, "color", e, o, f2)) {   // B, G, R, as the client reads it (docs/research/gw2-map-lighting.md)
                const uint8_t stored[3] = {rd8(o), rd8(o + 1), rd8(o + 2)};
                lightColorFromStored(stored, L.color);
            }
            L.intensity = rdFloat1(lt, "intensity", e, 1.0f);
            L.nearDistance = rdFloat1(lt, "nearDistance", e);
            L.farDistance = rdFloat1(lt, "farDistance", e, 1.0f);
            out.effects.lights.push_back(L);
        }
    }

    // ---- skeleton ----
    std::string readCStr(size_t p, size_t cap = 256) const {
        std::string s;
        for (size_t i = 0; i < cap && p + i < n_; ++i) {
            char c = (char)d_[p + i];
            if (!c) break;
            s.push_back(c);
        }
        return s;
    }
    // struct target of a "ptr" field ("" if it isn't a struct ptr)
    static std::string ptrTargetStruct(const json& f) {
        if (f.contains("target") && f["target"].is_object() && f["target"].contains("struct"))
            return f["target"]["struct"].get<std::string>();
        return "";
    }
    // 3x3 inverse of a row-major matrix; false if singular.
    static bool inv3x3(const float m[9], float o[9]) {
        float a=m[0],b=m[1],c=m[2],d=m[3],e=m[4],f=m[5],g=m[6],h=m[7],i=m[8];
        float det = a*(e*i-f*h) - b*(d*i-f*g) + c*(d*h-e*g);
        if (std::abs(det) < 1e-20f) return false;
        float id = 1.0f/det;
        o[0]=(e*i-f*h)*id; o[1]=(c*h-b*i)*id; o[2]=(b*f-c*e)*id;
        o[3]=(f*g-d*i)*id; o[4]=(a*i-c*g)*id; o[5]=(c*d-a*f)*id;
        o[6]=(d*h-e*g)*id; o[7]=(b*g-a*h)*id; o[8]=(a*e-b*d)*id;
        return true;
    }

    void parseSkeleton(Model& out) {
        std::string root; uint16_t ver = 0;
        size_t skel = findChunk("SKEL", &root, &ver);
        if (!skel || root.empty()) return;
        out.skeleton.fileVersion = (int)ver;
        size_t off; json fj;
        // Optional external skeleton reference (this .modl uses another rig).
        if (fieldOffset(root, "fileReference", off, fj)) out.skeleton.externalRef = decodeFilenameAt(skel + off);
        if (fieldOffset(root, "overrides", off, fj)) {
            const std::string t = ptrTargetStruct(fj);
            if (const size_t at = t.empty() ? 0 : follow(skel + off)) out.skeleton.springOverrides = readSprings(at, t);
            for (SpringBone& s : out.skeleton.springOverrides) s.own = true;
        }
        if (!fieldOffset(root, "skeletonData", off, fj)) return;
        std::string sdType = ptrTargetStruct(fj);
        out.skeleton.skelDataType = sdType;
        size_t sd = follow(skel + off);
        if (!sd || sdType.empty()) return; // inline data absent (external rig)

        if (!fieldOffset(sdType, "grannyModel", off, fj)) return;
        std::string gmType = ptrTargetStruct(fj);
        size_t gm = follow(sd + off);
        if (!gm || gmType.empty()) return;

        if (!fieldOffset(gmType, "Skeleton", off, fj)) return;
        std::string gsType = ptrTargetStruct(fj);
        size_t gs = follow(gm + off);
        if (!gs || gsType.empty()) return;

        if (!fieldOffset(gsType, "Bones", off, fj)) return;
        std::string boneType = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
        if (boneType.empty()) return;
        int boneSize = typeSize(boneType);
        uint32_t bn = 0;
        size_t bbase = arrayAt(gs + off, bn);
        if (bn > 4096) bn = 4096; // sanity guard
        for (uint32_t i = 0; bbase && boneSize > 0 && i < bn; ++i) {
            size_t be = bbase + (size_t)i * boneSize;
            Bone bone;
            size_t o; json f;
            if (fieldOffset(boneType, "Name", o, f)) { size_t s = follow(be + o); if (s) bone.name = readCStr(s); }
            if (fieldOffset(boneType, "ParentIndex", o, f)) bone.parent = (int32_t)rd32(be + o);
            if (fieldOffset(boneType, "LocalTransform", o, f)) {
                std::string tt = f.value("type", std::string());
                size_t ts = be + o, to; json tf;
                if (fieldOffset(tt, "Position", to, tf))    for (int k=0;k<3;++k) bone.localPos[k]  = rdf(ts+to+4*k);
                if (fieldOffset(tt, "Orientation", to, tf)) for (int k=0;k<4;++k) bone.localQuat[k] = rdf(ts+to+4*k);
                if (fieldOffset(tt, "ScaleShear", to, tf))  for (int k=0;k<9;++k) bone.scaleShear[k]= rdf(ts+to+4*k);
            }
            if (fieldOffset(boneType, "InverseWorld4x4", o, f)) for (int k=0;k<16;++k) bone.invWorld[k] = rdf(be+o+4*k);
            out.skeleton.bones.push_back(std::move(bone));
        }
        readBoneFlags(sd, sdType, out.skeleton.bones);
        computeBonePositions(out.skeleton);
        for (Bone& bone : out.skeleton.bones) fillUnsetTransform(bone);
        applySpringOverrides(out.skeleton, readSprings(sd, sdType));
        applySpringOverrides(out.skeleton, out.skeleton.springOverrides);
        out.skeleton.present = !out.skeleton.bones.empty();
    }

    // One number per bone, or no list at all. The client stops on a list of another length; here it is left out.
    void readBoneFlags(size_t skeletonData, const std::string& type, std::vector<Bone>& bones) {
        size_t off; json f;
        uint32_t n = 0;
        if (!fieldOffset(type, "boneFlags", off, f)) return;
        const size_t at = arrayAt(skeletonData + off, n);
        if (!at || n != bones.size()) return;
        for (uint32_t i = 0; i < n; ++i) bones[i].flags = rd32(at + (size_t)i * 4);
    }

    // The `boneConstraints` list of the struct of type @p type at @p at (skeletonData or overrides).
    std::vector<SpringBone> readSprings(size_t at, const std::string& type) const {
        std::vector<SpringBone> out;
        const FieldArray list = fieldArray(type, "boneConstraints", at);
        if (list.type.empty()) return out;
        for (uint32_t i = 0; i < list.n && i < 4096; ++i) {
            const size_t e = list.base + (size_t)i * list.stride;
            const std::string& t = list.type;
            using V = SpringValue;
            SpringBone s;
            size_t o; json f;
            if (fieldOffset(t, "token", o, f)) s.bone = rd64(e + o);
            if (fieldOffset(t, "flags", o, f)) s.flags = rd16(e + o);
            const auto one = [&](V v, const char* name) { s[v] = rdFloat1(t, name, e); };
            const auto two = [&](V v, const char* name) { rdFloat2(t, name, e, &s[v]); };   // start and stop are neighbours
            const auto curve = [&](const char* name) -> uint8_t { return fieldOffset(t, name, o, f) ? rd8(e + o) : 0; };
            one(V::AnimBlend, "animBlend"); one(V::CollisionRadius, "collisionRadius"); one(V::Drag, "drag");
            one(V::EllipseRatio, "ellipseRatio"); one(V::Gravity, "gravity"); one(V::TwistOffset, "twistOffset"); one(V::Wind, "wind");
            two(V::AngleStart, "angle"); one(V::AngleStrength, "angleStrength"); s.angleCurve = curve("angleType");
            two(V::InnerStart, "distanceInner"); one(V::InnerStrength, "distanceInnerStrength"); s.innerCurve = curve("distanceInnerType");
            two(V::OuterStart, "distanceOuter"); one(V::OuterStrength, "distanceOuterStrength"); s.outerCurve = curve("distanceOuterType");
            two(V::TwistStart, "twist"); one(V::TwistStrength, "twistStrength"); s.twistCurve = curve("twistType");
            for (float& v : s.value) if (!std::isfinite(v)) v = 0;
            const FieldArray links = fieldArray(t, "links", e);
            for (uint32_t k = 0; k < links.n && k < 4 && !links.type.empty(); ++k) {   // the client holds four at most
                const size_t l = links.base + (size_t)k * links.stride;
                SpringLink link;
                if (fieldOffset(links.type, "token", o, f)) link.bone = rd64(l + o);
                link.angle = rdFloat1(links.type, "angle", l);
                link.azimuth = rdFloat1(links.type, "azimuth", l);
                rdFloat2(links.type, "distance", l, link.distance);
                s.links.push_back(link);
            }
            out.push_back(std::move(s));
        }
        return out;
    }

    // decode a raw "filename" pointer field at position p (like decodeFilename but by offset)
    uint32_t decodeFilenameAt(size_t p) {
        size_t t = follow(p);
        if (!t) return 0;
        uint16_t lo = rd16(t), hi = rd16(t + 2);
        uint16_t third = (t + 6 <= lim()) ? rd16(t + 4) : 0;
        uint16_t fourth = (t + 8 <= lim()) ? rd16(t + 6) : 0;
        if (lo < 0x100 || hi < 0x100 || (third != 0 && (third < 0x100 || fourth != 0))) return 0;
        return (uint32_t)(0xFF00L * hi + lo - 0xFF00FF);
    }

    // Bind-pose joint origin = translation of inverse(InverseWorld). Each bone's
    // InverseWorld is the exact model->bone bind matrix used to skin the mesh, so
    // its inverse translation is the joint position in the very space the mesh is
    // in -- no hierarchy accumulation, guaranteed to line up with the geometry.
    // Falls back to hierarchical local-transform composition if a matrix is
    // singular (e.g. all-zero InverseWorld on a helper bone).
    void computeBonePositions(Skeleton& sk) {
        bool anyGood = false;
        std::vector<bool> ok(sk.bones.size(), false);
        for (size_t i = 0; i < sk.bones.size(); ++i) {
            const float* IW = sk.bones[i].invWorld;
            float R[9] = {IW[0],IW[1],IW[2], IW[4],IW[5],IW[6], IW[8],IW[9],IW[10]};
            float t[3] = {IW[12],IW[13],IW[14]};
            float Ri[9];
            if (inv3x3(R, Ri)) {
                // worldPos = -t * Ri (t as a row vector)
                for (int j = 0; j < 3; ++j)
                    sk.bones[i].worldPos[j] = -(t[0]*Ri[0+j] + t[1]*Ri[3+j] + t[2]*Ri[6+j]);
                ok[i] = anyGood = true;
            }
        }
        if (anyGood) {
            // Patch any singular bones with their parent's position (visual only).
            for (size_t i = 0; i < sk.bones.size(); ++i)
                if (!ok[i]) {
                    int p = sk.bones[i].parent;
                    if (p >= 0 && p < (int)sk.bones.size() && ok[p])
                        for (int j = 0; j < 3; ++j) sk.bones[i].worldPos[j] = sk.bones[p].worldPos[j];
                }
            return;
        }
        // No usable InverseWorld anywhere: compose local translations down the
        // hierarchy (rotation-free approximation; good enough to see the rig).
        for (size_t i = 0; i < sk.bones.size(); ++i) {
            int p = sk.bones[i].parent;
            float base[3] = {0,0,0};
            if (p >= 0 && p < (int)i) for (int j=0;j<3;++j) base[j] = sk.bones[p].worldPos[j];
            for (int j = 0; j < 3; ++j) sk.bones[i].worldPos[j] = base[j] + sk.bones[i].localPos[j];
        }
    }

    // ---- embedded animation bank ----
    void readSpringTracks(const std::string& clipType, size_t clip, AnimClip& c) {
        const FieldArray bones = fieldArray(clipType, "bcAnim", clip);
        for (uint32_t i = 0; i < bones.n && !bones.type.empty() && i < 4096; ++i) {
            const size_t e = bones.base + (size_t)i * bones.stride;
            size_t o; json f;
            const uint64_t bone = fieldOffset(bones.type, "bone", o, f) ? rd64(e + o) : 0;
            const FieldArray tracks = fieldArray(bones.type, "bcTrackData", e);
            spendModel(bones.stride + uint64_t(tracks.stride) * std::min(tracks.n, 256u));
            for (uint32_t k = 0; k < tracks.n && !tracks.type.empty() && k < 256; ++k) {
                const size_t r = tracks.base + (size_t)k * tracks.stride;
                AnimClip::SpringTrack t;
                t.bone = bone;
                if (fieldOffset(tracks.type, "type", o, f)) t.value = rd8(r + o);
                t.trackGroup = rdDword(tracks.type, "trackGroupIndex", r);
                t.vectorTrack = rdDword(tracks.type, "vectorTrackIndex", r);
                t.initial = rdFloat1(tracks.type, "initialValue", r);
                if (t.value < kSpringValues && std::isfinite(t.initial)) c.springTracks.push_back(t);
            }
        }
    }
    // A clip's effect tracks: cloudAnim, lightAnimData, streakAnim (its anchorAnim entries),
    // lightningAnim, windAnimData; each entry is {bone, <x>TrackData: ModelTrackTypeData[]}.
    void readEffectTracks(const std::string& clipType, size_t clip, AnimClip& c) {
        auto tracks = [&](const std::string& et, size_t e, const char* listName, uint8_t target) {
            size_t bo, lo; json bf, lf;
            const uint64_t bone = fieldOffset(et, "bone", bo, bf) ? rd64(e + bo) : 0;
            if (!fieldOffset(et, listName, lo, lf)) return;
            const std::string tt = lf.contains("element") ? lf["element"].value("struct", std::string()) : std::string();
            const int ts = tt.empty() ? 0 : typeSize(tt);
            uint32_t tn = 0; size_t tb = arrayAt(e + lo, tn);
            size_t o; json f;
            if (tb && ts > 0) spendModel(uint64_t(ts) * std::min(tn, 256u));
            for (uint32_t k = 0; tb && ts > 0 && k < tn && k < 256; ++k) {
                const size_t r = tb + (size_t)k * ts;
                AnimClip::EffectTrack t;
                t.target = target; t.bone = bone;
                if (fieldOffset(tt, "type", o, f) && r + o < n_) t.type = d_[r + o];
                if (fieldOffset(tt, "trackGroupIndex", o, f)) t.trackGroup = rd32(r + o);
                if (fieldOffset(tt, "vectorTrackIndex", o, f)) t.vectorTrack = rd32(r + o);
                if (fieldOffset(tt, "initialValue", o, f)) for (int q = 0; q < 4; ++q) t.initial[q] = rdf(r + o + 4 * q);
                c.effectTracks.push_back(t);
            }
        };
        auto each = [&](const char* field, auto fn) {
            size_t o; json f;
            if (!fieldOffset(clipType, field, o, f)) return;
            const std::string et = f.contains("element") ? f["element"].value("struct", std::string()) : std::string();
            const int es = et.empty() ? 0 : typeSize(et);
            uint32_t n = 0; size_t b = arrayAt(clip + o, n);
            if (b && es > 0) spendModel(uint64_t(es) * std::min(n, 1024u));
            for (uint32_t k = 0; b && es > 0 && k < n && k < 1024; ++k) fn(et, b + (size_t)k * es);
        };
        each("cloudAnim", [&](const std::string& et, size_t e) { tracks(et, e, "cloudTrackData", 0); });
        each("lightAnimData", [&](const std::string& et, size_t e) { tracks(et, e, "lightTrackData", 1); });
        each("lightningAnim", [&](const std::string& et, size_t e) { tracks(et, e, "lightningTrackData", 3); });
        each("windAnimData", [&](const std::string& et, size_t e) { tracks(et, e, "windTrackData", 4); });
        each("streakAnim", [&](const std::string& et, size_t e) {
            size_t ao; json af;
            if (!fieldOffset(et, "anchorAnim", ao, af)) return;
            const std::string at = af.contains("element") ? af["element"].value("struct", std::string()) : std::string();
            const int as = at.empty() ? 0 : typeSize(at);
            uint32_t an = 0; size_t ab = arrayAt(e + ao, an);
            if (ab && as > 0) spendModel(uint64_t(as) * std::min(an, 1024u));
            for (uint32_t k = 0; ab && as > 0 && k < an && k < 1024; ++k) tracks(at, ab + (size_t)k * as, "anchorTrackData", 2);
        });
    }

    // A clip's uvAnimData (AnimClip::UvAnim): {uvAnimId, uvTransformData: ModelTrackTypeData[]}.
    void readUvAnims(const std::string& clipType, size_t clip, AnimClip& c) {
        size_t o; json f;
        if (!fieldOffset(clipType, "uvAnimData", o, f)) return;
        const std::string ut = f.contains("element") ? f["element"].value("struct", std::string()) : std::string();
        const int us = ut.empty() ? 0 : typeSize(ut);
        uint32_t un = 0; size_t ub = arrayAt(clip + o, un);
        if (ub && us > 0) spendModel(uint64_t(us) * std::min(un, 256u));
        for (uint32_t k = 0; ub && us > 0 && k < un && k < 256; ++k) {
            const size_t e = ub + (size_t)k * us;
            size_t fo; json ff;
            uint32_t id = 0;
            if (fieldOffset(ut, "uvAnimId", fo, ff)) id = rd32(e + fo);
            if (!fieldOffset(ut, "uvTransformData", fo, ff)) continue;
            const std::string tt = ff.contains("element") ? ff["element"].value("struct", std::string()) : std::string();
            const int ts = tt.empty() ? 0 : typeSize(tt);
            uint32_t tn = 0; size_t tb = arrayAt(e + fo, tn);
            if (tb && ts > 0) spendModel(uint64_t(ts) * std::min(tn, 64u));
            for (uint32_t q = 0; tb && ts > 0 && q < tn && q < 64; ++q) {
                const size_t te = tb + (size_t)q * ts;
                AnimClip::UvAnim u;
                u.uvAnimId = id;
                size_t go; json gf;
                if (fieldOffset(tt, "type", go, gf)) u.type = rd8(te + go);
                if (fieldOffset(tt, "trackGroupIndex", go, gf)) u.trackGroup = rd32(te + go);
                if (fieldOffset(tt, "vectorTrackIndex", go, gf)) u.vectorTrack = rd32(te + go);
                if (fieldOffset(tt, "initialValue", go, gf)) for (int w = 0; w < 4; ++w) u.initial[w] = rdf(te + go + 4 * w);
                c.uvAnims.push_back(u);
            }
        }
    }

    void parseAnim(Model& out) {
        std::string root; uint16_t ver = 0;
        size_t anim = findChunk("ANIM", &root, &ver);
        if (!anim) return;
        out.anim.present = true;
        out.anim.chunkVersion = ver;
        out.anim.typeKey = root;
        if (root.empty()) return;
        size_t off; json fj;
        // The clip list ("animations") lives directly in older ModelFileAnimation*
        // / *Bank* types, but newer ModelFileAnimationV24/V25 wrap it in a `bank`
        // pointer -> ModelFileAnimationBankV*; follow that first when present.
        std::string listType = root;
        size_t listStart = anim;
        if (!fieldOffset(listType, "animations", off, fj)) {
            if (!fieldOffset(root, "bank", off, fj)) return;
            std::string bankType = ptrTargetStruct(fj);
            size_t bank = follow(anim + off);
            // No bank at all: an animation-only .modl, whose single Granny
            // animation sits in the chunk itself. This is the common shape --
            // 15k+ files in the DAT carry an ANIM chunk and nothing else.
            if (!bank || bankType.empty()) { parseInlineGrannyAnim(out, root, anim); return; }
            listType = bankType; listStart = bank;
            if (!fieldOffset(listType, "animations", off, fj)) return;
        }
        std::string clipType = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
        uint32_t an = 0;
        size_t abase = arrayAt(listStart + off, an);
        if (an > 8192) an = 8192;
        const uint64_t aimPresetId = tokenizeBoneName("aimikpreset"), legChainsId = tokenizeBoneName("ikenabled");
        for (uint32_t i = 0; abase && i < an; ++i) {
            size_t clip = follow(abase + (size_t)i * ptr_); // ptr_array_ptr: array of pointers
            if (!clip) continue;
            AnimClip c;
            c.ptrSize = ptr_;   // granny blob pointers match the packfile's width
            size_t o; json f;
            if (!clipType.empty()) {
                if (fieldOffset(clipType, "token", o, f)) c.token = rd64(clip + o);
                if (fieldOffset(clipType, "moveSpeed", o, f)) c.moveSpeed = rdf(clip + o);
                c.aimPreset = clipToken(clipType, clip, aimPresetId);
                bool said = false;
                if (const uint64_t on = clipToken(clipType, clip, legChainsId, 0, &said); said) c.legChains = uint32_t(on) != 0;
                if (fieldOffset(clipType, "visTrackData", o, f)) {
                    const std::string vt = f.contains("element") ? f["element"].value("struct", std::string()) : std::string();
                    const int vs = vt.empty() ? 0 : typeSize(vt);
                    uint32_t vn = 0; size_t vb = arrayAt(clip + o, vn);
                    size_t bo, ko; json bf, kf;
                    const bool tok = fieldOffset(vt, "boneToken", bo, bf) || fieldOffset(vt, "token", bo, bf);
                    for (uint32_t k = 0; vb && vs > 0 && tok && k < vn && k < 1024; ++k) {
                        const size_t e = vb + (size_t)k * vs;
                        spendModel(vs);
                        AnimClip::VisTrack t;
                        t.bone = rd64(e + bo);
                        if (fieldOffset(vt, "keys", ko, kf)) {
                            uint32_t kn = 0; size_t kb = arrayAt(e + ko, kn);
                            if (kb) spendModel(4ull * std::min(kn, 256u));
                            for (uint32_t q = 0; kb && q < kn && q < 256 && kb + 4u * q + 4 <= n_; ++q) t.keys.push_back(rdf(kb + 4u * q));
                        }
                        c.visTracks.push_back(std::move(t));
                    }
                }
                if (fieldOffset(clipType, "matConstAnim", o, f)) {
                    const std::string mt = f.contains("element") ? f["element"].value("struct", std::string()) : std::string();
                    const int ms = mt.empty() ? 0 : typeSize(mt);
                    uint32_t mn = 0; size_t mb = arrayAt(clip + o, mn);
                    if (mb && ms > 0) spendModel(uint64_t(ms) * std::min(mn, 4096u));
                    for (uint32_t k = 0; mb && ms > 0 && k < mn && k < 4096; ++k) {
                        const size_t e = mb + (size_t)k * ms;
                        AnimClip::MatConstAnim m;
                        size_t fo; json ff;
                        if (fieldOffset(mt, "materialId", fo, ff)) m.materialId = rd32(e + fo);
                        if (fieldOffset(mt, "constToken", fo, ff)) m.constToken = rd32(e + fo);
                        if (fieldOffset(mt, "trackGroupIndex", fo, ff)) m.trackGroup = rd32(e + fo);
                        if (fieldOffset(mt, "vectorTrackIndex", fo, ff)) m.vectorTrack = rd32(e + fo);
                        if (fieldOffset(mt, "initialValue", fo, ff)) for (int q = 0; q < 4; ++q) m.initial[q] = rdf(e + fo + 4 * q);
                        c.matConstAnims.push_back(m);
                    }
                }
                // optional research data: a failed read keeps the clip and the clips after it
                try { readEffectTracks(clipType, clip, c); } catch (const std::exception&) { c.effectTracks.clear(); }
                // uvAnimData's entries are ModelTrackTypeData too: the same containment
                try { readUvAnims(clipType, clip, c); } catch (const std::exception&) { c.uvAnims.clear(); }
                try { c.morphGroups = readMorphGroups(clipType, clip); } catch (const std::exception&) {}
                try { readSpringTracks(clipType, clip, c); } catch (const std::exception&) { c.springTracks.clear(); }
                try { readMarks(clipType, clip, c); } catch (const std::exception&) { c.marks.clear(); }
                // data (PackGrannyAnimationType*) -> raw granny blob + fixup table
                if (fieldOffset(clipType, "data", o, f)) readGrannyBlob(f.value("type", std::string()), clip + o, c);
                // animLod -> the full clip's file, and the reduced clip as a stand-in
                if (fieldOffset(clipType, "animLod", o, f)) {
                    const size_t lod = follow(clip + o);
                    const std::string lt = ptrTargetStruct(f);
                    size_t lo; json lf;
                    if (lod && !lt.empty()) {
                        if (fieldOffset(lt, "fileFull", lo, lf)) c.lodFileId = decodeFilenameAt(lod + lo);
                        if (c.rawGranny.empty() && fieldOffset(lt, "data", lo, lf)) {
                            readGrannyBlob(lf.value("type", std::string()), lod + lo, c);
                            c.lodOnly = !c.rawGranny.empty();
                        }
                    }
                }
            }
            out.anim.clips.push_back(std::move(c));
        }
        parseAnimImports(out, listType, listStart);
    }

    // A PackGrannyAnimationType struct of type `gt` at `gs` -> c's blob + fixups.
    void readGrannyBlob(const std::string& gt, size_t gs, AnimClip& c) {
        if (gt.empty()) return;
        size_t go; json gf;
        if (fieldOffset(gt, "animation", go, gf)) {
            uint32_t bn = 0; size_t bb = arrayAt(gs + go, bn);
            if (bb && bn && bb + bn <= n_) {
                spendModel(bn);
                c.rawGranny.assign(d_ + bb, d_ + bb + bn);
                c.grannyFileOffset = bb;
            }
        }
        if (fieldOffset(gt, "pointers", go, gf)) {
            uint32_t pn = 0; size_t pb = arrayAt(gs + go, pn);
            c.fixups.clear();
            if (pb) spendModel(4ull * std::min<uint64_t>(pn, n_ / 4));
            for (uint32_t k = 0; pb && k < pn && pb + 4u*k + 4 <= n_; ++k)
                c.fixups.push_back(rd32(pb + 4u*k));
        }
    }

    // An animation-only .modl has ModelFileAnimation.bank == null and stores its
    // one Granny animation directly in `anim`
    // (PackGrannyAnimationType{ animation: byte[], pointers: dword[] }) -- the
    // same blob+fixup pair a banked clip keeps under ModelAnimationData.data.
    //
    // The engine takes this branch too: ModelFile_LoadAnimations @0x140CFF8A0
    // rebases the blob in place when the chunk has no bank pointer. Without
    // this, every animation-only file parses to zero clips.
    void parseInlineGrannyAnim(Model& out, const std::string& rootType, size_t anim) {
        size_t off; json fj;
        if (!fieldOffset(rootType, "anim", off, fj)) return;
        std::string gt = fj.value("type", std::string());
        if (gt.empty()) return;

        size_t gs = anim + off, go; json gf;
        if (!fieldOffset(gt, "animation", go, gf)) return;
        uint32_t bn = 0; size_t bb = arrayAt(gs + go, bn);
        if (!bb || !bn || bb + bn > n_) return;

        AnimClip c;
        c.ptrSize = ptr_;              // blob pointer width follows the packfile
        c.token = 0;                   // no bank entry, so no token64 name; the
                                       // clip's name lives inside the Granny blob
        c.rawGranny.assign(d_ + bb, d_ + bb + bn);
        c.grannyFileOffset = bb;
        if (fieldOffset(gt, "pointers", go, gf)) {
            uint32_t pn = 0; size_t pb = arrayAt(gs + go, pn);
            for (uint32_t k = 0; pb && k < pn && pb + 4ull * k + 4 <= n_; ++k)
                c.fixups.push_back(rd32(pb + 4ull * k));
        }
        out.anim.clips.push_back(std::move(c));
    }

    // ---- external animation banks (ModelFileAnimationBank.imports) ----
    //
    // Records the references only; nothing is loaded here, because the extractor
    // holds one packfile and has no archive handle. resolveAnimImports() (below,
    // outside the class) does the loading with a caller-supplied fetch.
    //
    // Field drift: up to ModelAnimationImportDataV24 an import lists bare clip
    // names (`sequenceTokens`: token64[]); from V25 it lists
    // `sequences`: ModelAnimationImportSequenceV*{ name, duration }[]. Both are
    // handled -- ANIM v25 is what a live client ships, older DATs hit the first.
    void parseAnimImports(Model& out, const std::string& bankType, size_t bank) {
        size_t off; json fj;
        if (fieldOffset(bankType, "modelReference", off, fj))
            out.anim.modelReference = decodeFilenameAt(bank + off);
        if (!fieldOffset(bankType, "imports", off, fj)) return;
        std::string impType = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
        int impSize = impType.empty() ? 0 : typeSize(impType);
        if (impSize <= 0) return;

        uint32_t n = 0;
        size_t base = arrayAt(bank + off, n);
        if (n > 4096) n = 4096;   // sanity clamp, same spirit as the clip cap
        for (uint32_t i = 0; base && i < n; ++i) {
            size_t e = base + (size_t)i * (size_t)impSize;
            if (e + (size_t)impSize > n_) break;
            AnimImport imp;
            size_t o; json f;
            if (fieldOffset(impType, "filename", o, f)) imp.fileId = decodeFilenameAt(e + o);
            if (!imp.fileId) continue;   // a null ref is not a bank

            if (fieldOffset(impType, "sequenceTokens", o, f)) {          // <= V24
                uint32_t sn = 0; size_t sb = arrayAt(e + o, sn);
                if (sb) spendModel(8ull * std::min<uint64_t>(sn, n_ / 8));
                for (uint32_t k = 0; sb && k < sn && sb + 8ull * k + 8 <= n_; ++k)
                    imp.sequences.push_back({rd64(sb + 8ull * k), 0.0f});
            } else if (fieldOffset(impType, "sequences", o, f)) {        // >= V25
                std::string seqType = f.contains("element") ? f["element"].value("struct", std::string()) : std::string();
                int seqSize = seqType.empty() ? 0 : typeSize(seqType);
                size_t no = 0, dofs = 0; json nf, df;
                bool hasName = seqSize > 0 && fieldOffset(seqType, "name", no, nf);
                bool hasDur  = seqSize > 0 && fieldOffset(seqType, "duration", dofs, df);
                uint32_t sn = 0; size_t sb = arrayAt(e + o, sn);
                for (uint32_t k = 0; sb && seqSize > 0 && k < sn; ++k) {
                    size_t se = sb + (size_t)k * (size_t)seqSize;
                    if (se + (size_t)seqSize > n_) break;
                    spendModel(seqSize);
                    AnimImportSequence s;
                    if (hasName) s.token = rd64(se + no);
                    if (hasDur)  s.duration = rdf(se + dofs);
                    imp.sequences.push_back(s);
                }
            }
            out.anim.imports.push_back(std::move(imp));
        }
    }

    // Map every mesh's boneBindings token -> skeleton bone index, using the
    // engine's bone-name tokenizer. This is what lets the per-vertex BlendIndices
    // (which index boneBindings) resolve to skeleton bones for skinning.
    void resolveBoneBindings(Model& out) {
        if (out.skeleton.bones.empty()) return;
        std::unordered_map<uint64_t, int> tokMap;
        tokMap.reserve(out.skeleton.bones.size() * 2);
        for (size_t i = 0; i < out.skeleton.bones.size(); ++i)
            tokMap[tokenizeBoneName(out.skeleton.bones[i].name)] = (int)i;
        for (auto& mesh : out.meshes) {
            mesh.boneBindingSkelIndex.assign(mesh.boneBindings.size(), -1);
            for (size_t k = 0; k < mesh.boneBindings.size(); ++k) {
                auto it = tokMap.find(bindingToken(mesh, k, out.meshes));
                if (it != tokMap.end()) mesh.boneBindingSkelIndex[k] = it->second;
            }
        }
        for (auto& cp : out.clothPieces) {
            cp.boneBindingSkelIndex.assign(cp.boneBindings.size(), -1);
            for (size_t k = 0; k < cp.boneBindings.size(); ++k) {
                auto it = tokMap.find(cp.boneBindings[k]);
                if (it != tokMap.end()) cp.boneBindingSkelIndex[k] = it->second;
            }
        }
    }

    // ---- animation events, see ::parseAnimBankExtras and ::parseAnimGraphExtras ----

    // One ModelAnimationData* at `clip` -> the fields parseAnim leaves out.
    // The value a clip's property `id` holds when it is of type `want` (2 a token, 0 a whole number), or 0.
    uint64_t clipToken(const std::string& clipType, size_t clip, uint64_t id, uint32_t want = 2, bool* found = nullptr) {
        size_t o; json f;
        try {
            const FieldArray pr = fieldArray(clipType, "properties", clip);
            for (uint32_t k = 0; k < pr.n && !pr.type.empty() && k < 4096; ++k) {
                const size_t e = pr.base + (size_t)k * pr.stride;
                spendModel(pr.stride);
                if (fieldOffset(pr.type, "id", o, f) && rd64(e + o) == id && rdDword(pr.type, "type", e) == want &&
                    fieldOffset(pr.type, "val", o, f)) {
                    if (found) *found = true;
                    return rd64(e + o);
                }
            }
        } catch (const std::exception&) {}
        return 0;
    }

    // A clip's morphTrackGroups (AnimClip::morphGroups); @p declared: how many the file says.
    std::vector<uint16_t> readMorphGroups(const std::string& clipType, size_t clip, uint32_t* declared = nullptr) {
        std::vector<uint16_t> out;
        const FieldArray mg = fieldArray(clipType, "morphTrackGroups", clip);
        if (declared) *declared = mg.n;
        if (mg.stride == 2) spendModel(2ull * std::min(mg.n, 4096u));
        for (uint32_t k = 0; k < mg.n && mg.stride == 2 && k < 4096; ++k) out.push_back(rd16(mg.base + 2ull * k));
        return out;
    }

    // Of a clip's triggers those at which a foot or a hand leaves something behind (AnimClip::marks).
    void readMarks(const std::string& clipType, size_t clip, AnimClip& c) {
        static const uint64_t kinds[] = {tokenizeBoneName("lfootdown"), tokenizeBoneName("rfootdown"), tokenizeBoneName("lfootup"),
                                         tokenizeBoneName("rfootup"), tokenizeBoneName("lhandsplash"), tokenizeBoneName("rhandsplash")};
        const FieldArray tk = fieldArray(clipType, "triggerTokens", clip);
        if (tk.n == 0 || tk.stride != 8) return;
        const FieldArray tt = fieldArray(clipType, "triggerTimes", clip);
        if (tt.stride == 4) spendModel(12ull * std::min({tk.n, tt.n, 4096u}));
        for (uint32_t k = 0; k < tk.n && k < tt.n && tt.stride == 4 && k < 4096; ++k) {
            const uint64_t token = rd64(tk.base + 8ull * k);
            const float at = rdf(tt.base + 4ull * k);
            if (std::find(std::begin(kinds), std::end(kinds), token) != std::end(kinds) && at >= 0 && at <= 1) c.marks.push_back({token, at});
        }
    }

    void readClipExtras(const std::string& clipType, size_t clip, AnimClipExtras& c) {
        size_t o; json f;
        if (fieldOffset(clipType, "token", o, f)) c.token = rd64(clip + o);
        for (const char* list : {"triggerTimes", "triggerTokens", "properties", "tokenMapAnims", "bcAnim"}) {
            const FieldArray a = fieldArray(clipType, list, clip);
            spendModel(uint64_t(a.stride > 0 ? a.stride : 0) * std::min(a.n, 4096u));
        }
        const FieldArray tt = fieldArray(clipType, "triggerTimes", clip);
        for (uint32_t k = 0; k < tt.n && tt.stride == 4 && k < 4096; ++k) c.triggerTimes.push_back(rdf(tt.base + 4ull * k));
        const FieldArray tk = fieldArray(clipType, "triggerTokens", clip);
        for (uint32_t k = 0; k < tk.n && tk.stride == 8 && k < 4096; ++k) c.triggerTokens.push_back(rd64(tk.base + 8ull * k));
        const FieldArray pr = fieldArray(clipType, "properties", clip);
        for (uint32_t k = 0; k < pr.n && !pr.type.empty() && k < 4096; ++k) {
            const size_t e = pr.base + (size_t)k * pr.stride;
            AnimClipProperty p;
            if (fieldOffset(pr.type, "id", o, f)) p.id = rd64(e + o);
            p.type = rdDword(pr.type, "type", e);
            p.time = rdFloat1(pr.type, "time", e);
            if (fieldOffset(pr.type, "val", o, f)) p.val = rd64(e + o);
            if (fieldOffset(pr.type, "strVal", o, f)) p.strFile = decodeFilenameAt(e + o);
            c.properties.push_back(p);
        }
        c.isAdditive = rdDword(clipType, "isAdditive", clip);
        c.variantCount = rdDword(clipType, "variantCount", clip);
        if (fieldOffset(clipType, "variantIndices", o, f) && f.value("count", 0) >= 3)
            for (int q = 0; q < 3; ++q) c.variantIndices[q] = rd32(clip + o + 4 * q);
        if (fieldOffset(clipType, "center", o, f))
            for (int q = 0; q < 3; ++q) c.center[q] = rdf(clip + o + 4 * q);
        c.radius = rdFloat1(clipType, "radius", clip);
        const FieldArray tm = fieldArray(clipType, "tokenMapAnims", clip);
        if (!tm.type.empty() && fieldOffset(tm.type, "linkToken", o, f))
            for (uint32_t k = 0; k < tm.n && k < 4096; ++k) c.tokenMapLinks.push_back(rd64(tm.base + (size_t)k * tm.stride + o));
        const FieldArray bc = fieldArray(clipType, "bcAnim", clip);
        if (!bc.type.empty() && fieldOffset(bc.type, "bone", o, f))
            for (uint32_t k = 0; k < bc.n && k < 4096; ++k) c.constraintBones.push_back(rd64(bc.base + (size_t)k * bc.stride + o));
        c.morphGroups = readMorphGroups(clipType, clip, &c.morphTrackGroups);
        c.lightAnims = fieldArray(clipType, "lightAnimData", clip).n;
        c.cloudAnims = fieldArray(clipType, "cloudAnim", clip).n;
        c.streakAnims = fieldArray(clipType, "streakAnim", clip).n;
        c.lightningAnims = fieldArray(clipType, "lightningAnim", clip).n;
        c.windAnims = fieldArray(clipType, "windAnimData", clip).n;
    }

    // One PackAnimSequenceData* at `s`.
    AnimSequenceData readSequenceData(const std::string& t, size_t s) {
        AnimSequenceData d;
        size_t o; json f;
        if (fieldOffset(t, "token", o, f)) d.token = rd64(s + o);
        d.flags = rdDword(t, "flags", s);
        d.blendInTime = rdFloat1(t, "blendInTime", s);
        d.blendOutTime = rdFloat1(t, "blendOutTime", s);
        const FieldArray cs = fieldArray(t, "chargeStages", s);
        for (uint32_t k = 0; k < cs.n && !cs.type.empty() && k < 256; ++k) {
            const size_t e = cs.base + (size_t)k * cs.stride;
            AnimSequenceChargeStage c;
            if (fieldOffset(cs.type, "duration", o, f)) c.duration = rd16(e + o);
            if (fieldOffset(cs.type, "endingChargeLevel", o, f)) c.endingChargeLevel = rd8(e + o);
            d.chargeStages.push_back(c);
        }
        const FieldArray st = fieldArray(t, "steps", s);
        for (uint32_t k = 0; k < st.n && !st.type.empty() && k < 1024; ++k) {
            const size_t e = st.base + (size_t)k * st.stride;
            AnimSequenceStep p;
            if (fieldOffset(st.type, "type", o, f)) p.type = rd8(e + o);
            p.animationSpeed = rdFloat1(st.type, "animationSpeed", e);
            p.flags = rdDword(st.type, "flags", e);
            if (fieldOffset(st.type, "action", o, f)) {
                const size_t a = follow(e + o);
                const std::string at = ptrTargetStruct(f);
                if (a && !at.empty()) { p.hasAction = true; p.actionDuration = rdDword(at, "duration", a); }
            }
            if (fieldOffset(st.type, "move", o, f)) {
                const size_t m = follow(e + o);
                const std::string mt = ptrTargetStruct(f);
                if (m && !mt.empty()) {
                    p.hasMove = true;
                    p.moveDuration = rdDword(mt, "duration", m);
                    size_t a; json ff;
                    if (fOff(mt, "moveRotation", m, a, ff)) for (int q = 0; q < 4; ++q) p.moveRotation[q] = rdf(a + 4 * q);
                    if (fOff(mt, "facingRotation", m, a, ff)) for (int q = 0; q < 4; ++q) p.facingRotation[q] = rdf(a + 4 * q);
                    rdFloat2(mt, "velocity", m, p.velocity);
                }
            }
            d.steps.push_back(p);
        }
        const FieldArray tr = fieldArray(t, "triggers", s);
        for (uint32_t k = 0; k < tr.n && !tr.type.empty() && k < 1024; ++k) {
            const size_t e = tr.base + (size_t)k * tr.stride;
            AnimSequenceTrigger g;
            if (fieldOffset(tr.type, "trigger", o, f)) g.trigger = rd8(e + o);
            g.time = rdDword(tr.type, "time", e);
            g.flags = rdDword(tr.type, "flags", e);
            d.triggers.push_back(g);
        }
        return d;
    }

    // ---- animation machine ("mach") walk, see ::parseAnimMachines ----

    // UTF-16LE wchar_ptr string read at an already-resolved absolute offset
    // (see follow()). Non-ASCII code units become '?', matching
    // BinaryParser::gwString's generic wchar_ptr handling.
    std::string readWString(size_t p) const {
        if (!p || !span(p, 2)) return {};
        std::string s;
        size_t q = p;
        const size_t cap = p + std::min<size_t>(lim() - p, 8192);
        while (q + 1 < cap) {
            uint16_t c = rd16(q);
            q += 2;
            if (!c) break;
            s += (c < 128) ? (char)c : '?';
        }
        return s;
    }

    // One `variant` field at `at` ({u32 index; ptr}) into `a`. The struct is
    // alternatives[index]; its fields are read by template name, so a missing
    // field just stays zero.
    void readActionVariant(const json& field, size_t at, AnimMachineAction& a) const {
        a.kind = rd32(at);
        const size_t p = follow(at + 4);
        const json alts = field.value("alternatives", json::array());
        if (!p || a.kind >= alts.size() || !alts[a.kind].is_string()) return;
        a.type = alts[a.kind].get<std::string>();
        size_t o; json f;
        if (fOff(a.type, "sequence", p, o, f) || fOff(a.type, "blendTreeAlias", p, o, f)) a.sequence = rd64(o);
        if (fOff(a.type, "blendTree", p, o, f)) {
            chk(o, 16);
            std::memcpy(a.blendTree, d_ + o, 16);
        }
        a.blendInTime = rdFloat1(a.type, "blendInTime", p);
        a.blendOutTime = rdFloat1(a.type, "blendOutTime", p);
        a.flags = rdDword(a.type, "flags", p);
        if (fOff(a.type, "rotation", p, o, f))
            for (int i = 0; i < 4; ++i) a.rotation[i] = rdf(o + 4 * i);
    }

    // PackAnimMachineActionBlockV*.actions -> decoded actionData variants.
    std::vector<AnimMachineAction> readActionBlock(const std::string& blockType, size_t blockStart) {
        std::vector<AnimMachineAction> out;
        if (blockType.empty()) return out;
        size_t off; json fj;
        if (!fieldOffset(blockType, "actions", off, fj)) return out;
        std::string elemType = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
        int elemSize = elemType.empty() ? 0 : typeSize(elemType);
        if (elemSize <= 0) return out;
        uint32_t n = 0; size_t base = arrayAt(blockStart + off, n);
        size_t o; json f;
        for (uint32_t i = 0; base && i < n; ++i) {
            size_t e = base + (size_t)i * (size_t)elemSize;
            AnimMachineAction a;
            if (fieldOffset(elemType, "actionData", o, f)) readActionVariant(f, e + o, a);
            out.push_back(a);
        }
        return out;
    }

    // Shared shape { qword token; ptr<ActionBlock> actionBlock; }, used by both
    // PackAnimMachineActionVariantV* (fieldName "actionVariants") and
    // PackAnimMachineTransitionVariantV* (fieldName "variants") -- the element
    // struct name differs but the field layout is identical, so one walk
    // handles both, resolved entirely from the template (no hardcoding).
    std::vector<AnimMachineActionVariant> readVariantArray(const std::string& parentType, const char* fieldName, size_t parentStart) {
        std::vector<AnimMachineActionVariant> out;
        size_t off; json fj;
        if (!fieldOffset(parentType, fieldName, off, fj)) return out;
        std::string elemType = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
        int elemSize = elemType.empty() ? 0 : typeSize(elemType);
        if (elemSize <= 0) return out;
        uint32_t n = 0; size_t base = arrayAt(parentStart + off, n);
        size_t o; json f;
        for (uint32_t i = 0; base && i < n; ++i) {
            size_t e = base + (size_t)i * (size_t)elemSize;
            AnimMachineActionVariant v;
            if (fieldOffset(elemType, "token", o, f)) v.token = rd64(e + o);
            if (fieldOffset(elemType, "actionBlock", o, f)) {
                size_t blk = follow(e + o);
                if (blk) v.actions = readActionBlock(ptrTargetStruct(f), blk);
            }
            out.push_back(std::move(v));
        }
        return out;
    }

    std::vector<AnimMachineTransition> readTransitionArray(const std::string& parentType, size_t parentStart) {
        std::vector<AnimMachineTransition> out;
        size_t off; json fj;
        if (!fieldOffset(parentType, "transitions", off, fj)) return out;
        std::string elemType = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
        int elemSize = elemType.empty() ? 0 : typeSize(elemType);
        if (elemSize <= 0) return out;
        uint32_t n = 0; size_t base = arrayAt(parentStart + off, n);
        for (uint32_t i = 0; base && i < n; ++i)
            out.push_back(parseAnimMachineTransition(elemType, base + (size_t)i * (size_t)elemSize));
        return out;
    }

    AnimMachineTransition parseAnimMachineTransition(const std::string& transType, size_t s) {
        AnimMachineTransition t;
        size_t off; json fj;
        if (fieldOffset(transType, "name", off, fj)) t.name = readWString(follow(s + off));
        if (fieldOffset(transType, "targetStateName", off, fj)) t.targetStateName = readWString(follow(s + off));
        if (fieldOffset(transType, "actionBlock", off, fj)) {
            size_t blk = follow(s + off);
            if (blk) t.actions = readActionBlock(ptrTargetStruct(fj), blk);
        }
        t.variants = readVariantArray(transType, "variants", s); // PackAnimMachineTransitionVariantV*
        return t;
    }

    AnimMachineStateVariant parseAnimMachineStateVariant(const std::string& varType, size_t s) {
        AnimMachineStateVariant v;
        size_t off; json fj;
        if (fieldOffset(varType, "token", off, fj)) v.token = rd64(s + off);
        if (fieldOffset(varType, "actionBlock", off, fj)) {
            size_t blk = follow(s + off);
            if (blk) v.actions = readActionBlock(ptrTargetStruct(fj), blk);
        }
        if (fieldOffset(varType, "actionVariantBlock", off, fj)) {
            size_t vb = follow(s + off);
            std::string vbType = ptrTargetStruct(fj);
            if (vb && !vbType.empty()) v.actionVariants = readVariantArray(vbType, "actionVariants", vb);
        }
        v.transitions = readTransitionArray(varType, s);
        return v;
    }

    AnimMachineState parseAnimMachineState(const std::string& stateType, size_t s) {
        AnimMachineState st;
        size_t off; json fj;
        if (fieldOffset(stateType, "name", off, fj)) st.name = readWString(follow(s + off));
        if (fieldOffset(stateType, "actionBlock", off, fj)) {
            size_t blk = follow(s + off);
            if (blk) st.actions = readActionBlock(ptrTargetStruct(fj), blk);
        }
        if (fieldOffset(stateType, "actionVariantBlock", off, fj)) {
            size_t vb = follow(s + off);
            std::string vbType = ptrTargetStruct(fj);
            if (vb && !vbType.empty()) st.actionVariants = readVariantArray(vbType, "actionVariants", vb);
        }
        st.transitions = readTransitionArray(stateType, s);
        if (fieldOffset(stateType, "variants", off, fj)) {
            std::string elemType = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
            int elemSize = elemType.empty() ? 0 : typeSize(elemType);
            uint32_t n = 0; size_t base = arrayAt(s + off, n);
            for (uint32_t i = 0; base && elemSize > 0 && i < n; ++i)
                st.variants.push_back(parseAnimMachineStateVariant(elemType, base + (size_t)i * (size_t)elemSize));
        }
        return st;
    }

    AnimMachine parseAnimMachine(const std::string& machType, size_t s) {
        AnimMachine m;
        size_t off; json fj;
        if (!fieldOffset(machType, "states", off, fj)) return m;
        std::string elemType = fj.contains("element") ? fj["element"].value("struct", std::string()) : std::string();
        int elemSize = elemType.empty() ? 0 : typeSize(elemType);
        uint32_t n = 0; size_t base = arrayAt(s + off, n);
        for (uint32_t i = 0; base && elemSize > 0 && i < n; ++i)
            m.states.push_back(parseAnimMachineState(elemType, base + (size_t)i * (size_t)elemSize));
        return m;
    }
};

// Human-readable breakdown of a GrFvf bitmask: one label per present vertex
// component (with its byte size + offset) and the total per-vertex stride.
// Mirrors Extractor::decodeVertices' layout -- keep the two in sync. It still
// describes the half3-position and packed-normal layouts, which decodeVertices
// declines (no vertices) until those have decoders.
inline std::vector<std::string> describeFvf(uint32_t fvf, int* strideOut = nullptr) {
    std::vector<std::string> comps;
    int stride = 0;
    auto add = [&](const char* label, int sz) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%s (%dB @%d)", label, sz, stride);
        comps.emplace_back(buf);
        stride += sz;
    };
    if (fvf & 0x1)
        add((fvf & 0x08000000) ? "Position float4" : (fvf & 0x10000000) ? "Position half3" : "Position float3",
            (fvf & 0x08000000) ? 16 : (fvf & 0x10000000) ? 6 : 12);
    if (fvf & 0x2)  add("BlendWeights", 4);
    if (fvf & 0x4)  add("BlendIndices", 4);
    if (fvf & 0x8)  add((fvf & 0x04000000) ? "Normal packed" : "Normal float3", (fvf & 0x04000000) ? 4 : 12);
    if (fvf & 0x10) add("Color BGRA", 4);
    if (fvf & 0x20) add("Tangent float3", 12);
    if (fvf & 0x40) add("Bitangent float3", 12);
    if (fvf & 0x80) add("TangentFrame u8x12", 12);
    for (int i = 0; i < 8; ++i) {
        bool f32 = (fvf & (0x100u << i)) != 0;
        bool f16 = (fvf & (0x10000u << i)) != 0;
        if (f32 || f16) {
            char label[32];
            std::snprintf(label, sizeof label, "UV%d %s", i, f16 ? "half2" : "float2");
            add(label, f16 ? 4 : 8);
        }
    }
    if (strideOut) *strideOut = stride;
    return comps;
}

// Load every animation bank named in `model.anim.imports` and merge its clips
// into `model.anim.clips`, tagging each with AnimClip::bankFileId. Returns the
// number of clips merged.
//
// `loadById(uint32_t fileId) -> std::vector<uint8_t>` fetches a decompressed
// MODL from wherever the caller keeps the archive (the extractor holds one
// packfile and knows nothing about the DAT). Return empty to skip an import;
// throwing is fine too, it is caught per file.
//
// Semantics chosen to match the engine's bank chain:
//   * root bank first -- a clip token already present is NOT overwritten by an
//     import, because Model_AnimateIsNeeded walks m_animationBanks from the
//     head and stops at the first bank that answers.
//   * no recursion. Model_CreateAnimationBanksFromImports only reads the ROOT
//     bank's imports, so an imported bank's own imports are ignored, exactly as
//     in the client.
//   * every clip in an imported bank is taken, not just the ones its
//     `sequences` list declares. That list is the engine's early-out hint
//     (ModelAnimBankDir_SetImportSequences @0x140CF3E70), not a filter on the
//     bank's contents.
//   * a clip whose animation is streamed (AnimClip::lodFileId, and no inline
//     blob or only the reduced one) gets the full clip from that file. Imported
//     banks store every clip this way; a player race's banks name ~1900.
//
// `each(n, fn)`, when given, calls fn(0..n-1) on several threads: the files are then read
// ahead with it (`loadById` must allow that) and merged after, with the same result.
using EachIndex = std::function<void(size_t, const std::function<void(size_t)>&)>;
template <class LoadModlById>
inline int resolveAnimImports(Model& model, const json& tpl, LoadModlById&& loadById,
                              size_t maxFiles = 256, const EachIndex& each = {}) {
    struct Bank { bool read = false, ok = false; Model model; };   // read: the file has bytes
    auto readBank = [&](uint32_t fileId) {
        Bank b;
        std::vector<uint8_t> bytes;
        try { bytes = loadById(fileId); } catch (const std::exception&) { return b; }
        b.read = !bytes.empty();
        if (!b.read) return b;
        try { b.model = Extractor(bytes, tpl).extract(); b.ok = true; } catch (const std::exception&) {}
        return b;
    };
    const std::vector<AnimImport>& imports = model.anim.imports;
    std::vector<Bank> banks(each ? std::min(imports.size(), maxFiles) : 0);
    if (each)
        each(banks.size(), [&](size_t i) { if (imports[i].fileId) banks[i] = readBank(imports[i].fileId); });

    // The streamed clips the merge below asks for: every one no earlier clip shadows.
    std::unordered_map<uint32_t, AnimClip> ahead;
    if (each) {
        std::unordered_map<uint64_t, char> have;
        std::vector<std::pair<uint32_t, AnimClip*>> want;
        auto look = [&](const std::vector<AnimClip>& clips, bool local) {
            for (const AnimClip& c : clips) {
                if (!local && c.token && have.count(c.token)) continue;
                if (c.token && (local || !c.rawGranny.empty())) have.emplace(c.token, 1);
                if (c.lodFileId && (c.rawGranny.empty() || c.lodOnly))
                    if (const auto [it, fresh] = ahead.try_emplace(c.lodFileId); fresh)
                        want.emplace_back(c.lodFileId, &it->second);
            }
        };
        look(model.anim.clips, true);
        for (const Bank& b : banks) look(b.model.anim.clips, false);
        each(want.size(), [&](size_t i) {
            Bank full = readBank(want[i].first);
            for (AnimClip& f : full.model.anim.clips)
                if (!f.rawGranny.empty()) { *want[i].second = std::move(f); return; }
        });
    }
    // The streamed full clip: an animation-only file, one inline blob. The bank
    // entry keeps its token, moveSpeed and tracks; only the blob is replaced.
    auto loadFull = [&](AnimClip& c) {
        if (!c.lodFileId || (!c.rawGranny.empty() && !c.lodOnly)) return;
        auto take = [&](const AnimClip& f) {
            if (f.rawGranny.empty()) return false;
            c.rawGranny = f.rawGranny;
            c.fixups = f.fixups;
            c.grannyFileOffset = f.grannyFileOffset;
            c.ptrSize = f.ptrSize;
            c.lodOnly = false;
            return true;
        };
        if (const auto it = ahead.find(c.lodFileId); it != ahead.end()) { take(it->second); return; }
        const Bank full = readBank(c.lodFileId);
        for (const AnimClip& f : full.model.anim.clips)
            if (take(f)) return;
    };
    for (AnimClip& c : model.anim.clips) loadFull(c);
    if (model.anim.imports.empty()) return 0;
    // Token identity is what shadowing works on, so a clip WITHOUT a token
    // never shadows and is never shadowed. Animation-only files are exactly
    // that case (no bank entry, hence no token64), and they are most of what an
    // import list points at -- deduping them would collapse 55 banks into one.
    std::unordered_map<uint64_t, char> seen;
    seen.reserve(model.anim.clips.size() * 2 + 16);
    for (const AnimClip& c : model.anim.clips)
        if (c.token) seen.emplace(c.token, 1);

    int merged = 0;
    size_t opened = 0;
    for (size_t i = 0; i < imports.size(); ++i) {
        const AnimImport& imp = imports[i];
        if (!imp.fileId || opened >= maxFiles) continue;
        Bank bank = i < banks.size() ? std::move(banks[i]) : readBank(imp.fileId);
        if (!bank.read) continue;
        ++opened;
        if (!bank.ok) continue;
        for (AnimClip& c : bank.model.anim.clips) {
            if (c.token && seen.count(c.token)) continue;   // shadowed by an earlier bank
            loadFull(c);
            if (c.rawGranny.empty()) continue;
            if (c.token) seen.emplace(c.token, 1);
            c.bankFileId = imp.fileId;
            model.anim.clips.push_back(std::move(c));
            ++merged;
        }
    }
    return merged;
}

} // namespace castlemist::model
#endif
