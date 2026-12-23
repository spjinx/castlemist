/// @file
/// @brief A hand-made CINP for the cinematic viewer's tests: a packfile writer that lays
///        out SceneDataV6..V36 field by field from the template, at either pointer width.
///
/// The offsets here are written out from the packfile template, not taken from the
/// reader under test: each record is the template's field list for that version, in
/// its order, and a field's offset is the sum of the sizes before it. The scene record
/// comes first, then every array, string and file reference after it, each pointer
/// self-relative as the format stores it.

#pragma once

#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::test::cine {

/// A lower-case name as a token64: 5 bits a letter (a..z = 1..26), first letter lowest.
inline uint64_t tok(const char* s) {
    uint64_t v = 0;
    for (int i = 0; s[i] && i < 12; ++i) v |= uint64_t(s[i] == ' ' ? 0 : s[i] - 'a' + 1) << (5 * i);
    return v;
}

/// One record of the template: its fields in order, each with its size in bytes.
struct Record {
    std::vector<std::pair<std::string, size_t>> fields;
    bool has(const char* name) const {
        for (const auto& f : fields)
            if (f.first == name) return true;
        return false;
    }
    /// The offset of @p name; throws when this version's record has no such field.
    size_t at(const char* name) const {
        size_t off = 0;
        for (const auto& f : fields) {
            if (f.first == name) return off;
            off += f.second;
        }
        throw std::logic_error(std::string("no field ") + name);
    }
    size_t size() const {
        size_t n = 0;
        for (const auto& f : fields) n += f.second;
        return n;
    }
};

class Writer {
public:
    Writer(int version, bool wide) : version_(version), P_(wide ? 8 : 4), A_(4 + P_) {
        const int v = version;
        const size_t P = P_, A = A_;
        // SceneDataV<v> and its ResourceData, flattened.
        scene_rec.fields = {{"startingSequence", 8}, {"sequence", A}};
        if (v >= 9 && v <= 33) scene_rec.fields.push_back({"crc", 4});
        scene_rec.fields.push_back({"ambientLightResource", A});
        if (v >= 8) scene_rec.fields.push_back({"fileNameRef", A});
        scene_rec.fields.push_back({"script", A});
        scene_rec.fields.push_back({"textResource", A});
        if (v >= 34) scene_rec.fields.push_back({"speciesResource", A});
        if (v >= 21) scene_rec.fields.push_back({"trackGroup", P});
        // SequenceDataV<v>.
        if (v <= 11)
            seq.fields = {{"name", 8}, {"length", 4}, {"environmentMap", P}, {"map", P}, {"clientMap", P}, {"trackGroup", A}};
        else if (v <= 14)
            seq.fields = {{"name", 8}, {"environmentMap", P}, {"map", P}, {"clientMap", P}, {"length", 4}, {"trackGroup", A}};
        else if (v <= 22)
            seq.fields = {{"name", 8},      {"environmentMap", P}, {"map", P},   {"clientMap", P},
                          {"updateScript", 8}, {"length", 4},         {"trackGroup", A}};
        else if (v == 23)
            seq.fields = {{"name", 8},   {"updateScript", 8}, {"environmentMap", P}, {"map", P}, {"clientMap", P},
                          {"length", 4}, {"flags", 4},        {"trackGroup", A}};
        else
            seq.fields = {{"name", 8},      {"playScript", 8}, {"updateScript", 8}, {"environmentMap", P}, {"map", P},
                          {"clientMap", P}, {"length", 4},     {"flags", 4},        {"trackGroup", A}};
        // TrackGroupData, PropertyData and TrackData: v12 moved the type byte last.
        if (v <= 11) {
            group.fields = {{"name", 8}, {"type", 1}, {"flags", 4}, {"prop", A}, {"track", A}};
            prop.fields = {{"type", 1}, {"value", 8}, {"pathVal", P}};
            track.fields = {{"name", 8}, {"type", 1}, {"curveKey", A}, {"flagKey", A}, {"triggerKey", A}};
            color.fields = {{"color", 3}, {"intensity", 4}};
        } else {
            group.fields = {{"name", 8}, {"flags", 4}, {"prop", A}, {"track", A}, {"type", 1}};
            prop.fields = {{"value", 8}, {"pathVal", P}, {"type", 1}};
            track.fields = {{"name", 8}, {"curveKey", A}, {"flagKey", A}, {"triggerKey", A}, {"type", 1}};
            color.fields = {{"intensity", 4}, {"color", 3}};
        }
        // TextResourceData.
        if (v == 29) text.fields.push_back({"guid", 16});
        text.fields.push_back({"name", 8});
        text.fields.push_back({"id", 4});
        if (v >= 14) text.fields.push_back({"voiceId", 4});
        text.fields.push_back({"textEntry", A});
        // SpeciesResourceData.
        species.fields = {{"speciesId", 16}};
        if (v >= 35) species.fields.push_back({"name", 8});
        species.fields.push_back({"modelId", 8});
        species.fields.push_back({"modelVariant", 8});

        d_ = {'P', 'F', uint8_t(wide ? 0x0E : 0x0A), 0, 0, 0, 12, 0, 'C', 'I', 'N', 'P', 'C', 'S', 'C', 'N', 0, 0, 0, 0};
        u16v(uint16_t(version));
        u16v(16);
        u32v(0);
        scene_ = alloc(scene_rec.size());
    }

    Record scene_rec, seq, group, prop, track, text, color, species;

    int version() const { return version_; }
    size_t P() const { return P_; }
    size_t A() const { return A_; }
    size_t scene() const { return scene_; }
    size_t seq_field() const { return scene_ + scene_rec.at("sequence"); }
    size_t ambient_field() const { return scene_ + scene_rec.at("ambientLightResource"); }
    size_t files_field() const { return scene_ + scene_rec.at("fileNameRef"); }       ///< v8 on
    size_t scripts_field() const { return scene_ + scene_rec.at("script"); }
    size_t texts_field() const { return scene_ + scene_rec.at("textResource"); }
    size_t species_field() const { return scene_ + scene_rec.at("speciesResource"); }  ///< v34 on
    size_t scene_group_field() const { return scene_ + scene_rec.at("trackGroup"); }   ///< v21 on

    size_t seq_stride() const { return seq.size(); }
    size_t group_stride() const { return group.size(); }
    size_t prop_stride() const { return prop.size(); }
    size_t track_stride() const { return track.size(); }
    size_t text_stride() const { return text.size(); }
    size_t entry_stride() const { return P_ + 1; }
    size_t file_stride() const { return 8 + P_; }
    size_t script_stride() const { return 8 + A_; }

    size_t alloc(size_t n) {
        const size_t at = d_.size();
        d_.resize(at + n, 0);
        return at;
    }
    void u8(size_t at, uint8_t v) { d_[at] = v; }
    void u32(size_t at, uint32_t v) { std::memcpy(&d_[at], &v, 4); }
    void u64(size_t at, uint64_t v) { std::memcpy(&d_[at], &v, 8); }
    void f32(size_t at, float v) { std::memcpy(&d_[at], &v, 4); }
    /// A self-relative pointer at @p field to @p target.
    void ptr(size_t field, size_t target) {
        const int64_t rel = int64_t(target) - int64_t(field);
        if (P_ == 8) std::memcpy(&d_[field], &rel, 8);
        else {
            const int32_t r32 = int32_t(rel);
            std::memcpy(&d_[field], &r32, 4);
        }
    }
    /// An array_ptr: the count, then a pointer relative to itself.
    void arr(size_t field, uint32_t count, size_t first) {
        u32(field, count);
        if (count) ptr(field + 4, first);
    }
    /// Allocates @p count elements of @p stride and points @p field at them.
    size_t array(size_t field, uint32_t count, size_t stride) {
        const size_t at = alloc(count * stride);
        arr(field, count, at);
        return at;
    }
    /// A wchar_ptr field pointing at a fresh NUL-terminated string.
    void wstr(size_t field, const std::u16string& s) {
        const size_t at = alloc((s.size() + 1) * 2);
        for (size_t i = 0; i < s.size(); ++i) {
            d_[at + 2 * i] = uint8_t(s[i]);
            d_[at + 2 * i + 1] = uint8_t(s[i] >> 8);
        }
        ptr(field, at);
    }
    /// A filename field pointing at a fresh {u16 lo, u16 hi, u16 0} reference for @p fileId.
    void file(size_t field, uint32_t fileId) {
        const uint64_t v = uint64_t(fileId) + 0xFF00FFull;
        const uint32_t hi = uint32_t(v / 0xFF00ull), lo = uint32_t(v % 0xFF00ull);
        const size_t at = alloc(6);
        d_[at] = uint8_t(lo);
        d_[at + 1] = uint8_t(lo >> 8);
        d_[at + 2] = uint8_t(hi);
        d_[at + 3] = uint8_t(hi >> 8);
        ptr(field, at);
    }

    /// The finished packfile: the records, then an empty pointer table the chunk header
    /// names (the reader takes the records to stop there); the chunk size covers both.
    std::vector<uint8_t> bytes() const {
        std::vector<uint8_t> out = d_;
        const uint32_t table = uint32_t(out.size() - scene_);
        out.insert(out.end(), 4, 0);
        const uint32_t size = uint32_t(out.size() - scene_ + 8);
        std::memcpy(&out[16], &size, 4);
        std::memcpy(&out[24], &table, 4);
        return out;
    }

private:
    void u16v(uint16_t v) {
        d_.push_back(uint8_t(v));
        d_.push_back(uint8_t(v >> 8));
    }
    void u32v(uint32_t v) {
        for (int i = 0; i < 4; ++i) d_.push_back(uint8_t(v >> (8 * i)));
    }

    int version_;
    size_t P_, A_;
    std::vector<uint8_t> d_;
    size_t scene_ = 0;
};

/// The scene every viewer test uses; a field its version does not have is left out:
///   sequence 0 "intro", 12.5 s, flags 3 (v23 on), play script "play" (v24 on), update
///   script "tick" (v15 on), environment map 777, map "Lion's Arch":
///     group 0 "texta" (type 12, text), flags 1, one property (value 5, no file):
///       track 42 (type 7): curve keys (0, 1) and (2, 3, tangents 0.5); flag keys
///       (1, 0) (2, 1) (5, 0); one trigger at 1.5 s loading text "hello" with token2
///       "normal", flags 1 2 3 4 and values 1 2 3 4.
///     group 1 "modela" (type 9, model), properties naming files 123456 and 777:
///       track 7 (type 3): one curve key (4, 0.25).
///   sequence 1 "outro", 3 s, no groups; the starting sequence.
///   A scene-level group "cameraa" (type 2) with one empty track (v21 on).
///   Texts "hello" (index 3, voice 4567 from v14, language 0 "Hello there") and "bye"
///   (voice 0, no entries, no trigger loads it).
///   File names "skybox" -> 2222 and 9 -> 123456 (v8 on); script "play" of 3 bytes;
///   species "human" (v34 on; its name v35 on); ambient light "ambienta".
inline std::vector<uint8_t> scene(int version, bool wide) {
    Writer w(version, wide);
    const size_t P = w.P(), A = w.A();
    w.u64(w.scene(), tok("outro"));

    const size_t seq = w.array(w.seq_field(), 2, w.seq_stride());
    w.u64(seq + w.seq.at("name"), tok("intro"));
    if (w.seq.has("playScript")) w.u64(seq + w.seq.at("playScript"), tok("play"));
    if (w.seq.has("updateScript")) w.u64(seq + w.seq.at("updateScript"), tok("tick"));
    w.file(seq + w.seq.at("environmentMap"), 777);
    w.wstr(seq + w.seq.at("map"), u"Lion's Arch");
    w.f32(seq + w.seq.at("length"), 12.5f);
    if (w.seq.has("flags")) w.u32(seq + w.seq.at("flags"), 3);
    const size_t groups = w.array(seq + w.seq.at("trackGroup"), 2, w.group_stride());
    const size_t seq1 = seq + w.seq_stride();
    w.u64(seq1 + w.seq.at("name"), tok("outro"));
    w.f32(seq1 + w.seq.at("length"), 3.0f);

    // group 0: text
    const size_t g0 = groups;
    w.u64(g0 + w.group.at("name"), tok("texta"));
    w.u32(g0 + w.group.at("flags"), 1);
    w.u8(g0 + w.group.at("type"), 12);
    const size_t p0 = w.array(g0 + w.group.at("prop"), 1, w.prop_stride());
    w.u64(p0 + w.prop.at("value"), 5);
    w.u8(p0 + w.prop.at("type"), 2);
    const size_t t0 = w.array(g0 + w.group.at("track"), 1, w.track_stride());
    w.u64(t0 + w.track.at("name"), 42);
    w.u8(t0 + w.track.at("type"), 7);
    const size_t c0 = w.array(t0 + w.track.at("curveKey"), 2, 16);
    const float curve[] = {0.f, 1.f, 0.f, 0.f, 2.f, 3.f, 0.5f, 0.5f};
    for (int i = 0; i < 8; ++i) w.f32(c0 + 4 * i, curve[i]);
    const size_t f0 = w.array(t0 + w.track.at("flagKey"), 3, 8);
    const float flags[] = {1.f, 0.f, 2.f, 1.f, 5.f, 0.f};
    for (int i = 0; i < 6; ++i) w.f32(f0 + 4 * i, flags[i]);
    const size_t k0 = w.array(t0 + w.track.at("triggerKey"), 1, 40);
    w.f32(k0, 1.5f);
    for (int i = 0; i < 4; ++i) w.u8(k0 + 4 + i, uint8_t(i + 1));
    w.u64(k0 + 8, tok("hello"));
    w.u64(k0 + 16, tok("normal"));
    for (int i = 0; i < 4; ++i) w.f32(k0 + 24 + 4 * i, float(i + 1));

    // group 1: model
    const size_t g1 = groups + w.group_stride();
    w.u64(g1 + w.group.at("name"), tok("modela"));
    w.u8(g1 + w.group.at("type"), 9);
    const size_t p1 = w.array(g1 + w.group.at("prop"), 2, w.prop_stride());
    w.file(p1 + w.prop.at("pathVal"), 123456);
    w.file(p1 + w.prop_stride() + w.prop.at("pathVal"), 777);
    const size_t t1 = w.array(g1 + w.group.at("track"), 1, w.track_stride());
    w.u64(t1 + w.track.at("name"), 7);
    w.u8(t1 + w.track.at("type"), 3);
    const size_t c1 = w.array(t1 + w.track.at("curveKey"), 1, 16);
    w.f32(c1, 4.f);
    w.f32(c1 + 4, 0.25f);

    // scene-level group
    if (w.scene_rec.has("trackGroup")) {
        const size_t sg = w.alloc(w.group_stride());
        w.ptr(w.scene_group_field(), sg);
        w.u64(sg + w.group.at("name"), tok("cameraa"));
        w.u8(sg + w.group.at("type"), 2);
        w.array(sg + w.group.at("track"), 1, w.track_stride());
    }

    // resources
    const size_t texts = w.array(w.texts_field(), 2, w.text_stride());
    if (w.text.has("guid")) w.u8(texts, 0xEE);
    w.u64(texts + w.text.at("name"), tok("hello"));
    w.u32(texts + w.text.at("id"), 3);
    if (w.text.has("voiceId")) w.u32(texts + w.text.at("voiceId"), 4567);
    const size_t e0 = w.array(texts + w.text.at("textEntry"), 1, w.entry_stride());
    w.wstr(e0, u"Hello there");
    w.u64(texts + w.text_stride() + w.text.at("name"), tok("bye"));
    if (w.scene_rec.has("fileNameRef")) {
        const size_t files = w.array(w.files_field(), 2, w.file_stride());
        w.u64(files, tok("skybox"));
        w.file(files + 8, 2222);
        w.u64(files + w.file_stride(), 9);
        w.file(files + w.file_stride() + 8, 123456);
    }
    const size_t scripts = w.array(w.scripts_field(), 1, w.script_stride());
    w.u64(scripts, tok("play"));
    w.array(scripts + 8, 3, 1);
    if (w.scene_rec.has("speciesResource")) {
        const size_t sp = w.array(w.species_field(), 1, w.species.size());
        w.u8(sp, 0xAB);
        if (w.species.has("name")) w.u64(sp + w.species.at("name"), tok("human"));
        w.u64(sp + w.species.at("modelId"), tok("norn"));
    }
    const size_t amb = w.array(w.ambient_field(), 1, 4 * w.color.size() + 8);
    w.f32(amb + w.color.at("intensity"), 0.5f);
    w.u8(amb + w.color.at("color"), 0x11);
    w.u8(amb + w.color.at("color") + 1, 0x22);
    w.u8(amb + w.color.at("color") + 2, 0x33);
    w.u64(amb + 4 * w.color.size(), tok("ambienta"));
    (void)P;
    (void)A;
    return w.bytes();
}

} // namespace castlemist::test::cine
