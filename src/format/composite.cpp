#include "castlemist/format/composite.h"

#include <bit>
#include <cstring>

#include "castlemist/format/content_schema.h"

namespace castlemist::composite {
namespace {

// PackCompositeV20 field offsets (packed structs; see the research note).
constexpr size_t kRoot = 28;               // 12-byte PF header + 16-byte chunk header
constexpr size_t kRootArmorColorIds = 0;
constexpr size_t kRootBlitRects = 12;
constexpr size_t kRootBoneScales = 24;
constexpr size_t kRootRaceSexData = 36;
constexpr size_t kRootConfigVersion = 48;
constexpr size_t kBlitSetSize = 40;        // name w, size u32x2, rectIndex a, rectArray a
constexpr size_t kRaceSize = 224;
constexpr size_t kRaceNameToken = 8;
constexpr size_t kRaceBaseHeadToken = 16;
constexpr size_t kRaceBeards = 24;
constexpr size_t kRaceBodyBoneScales = 36;
constexpr size_t kRaceBodyBoneScaleFiles = 48;
constexpr size_t kRaceEars = 60;
constexpr size_t kRaceEyeColorPalette = 72;
constexpr size_t kRaceFaceBoneScales = 80;
constexpr size_t kRaceFaces = 92;
constexpr size_t kRaceFileData = 104;
constexpr size_t kRaceFlags = 116;
constexpr size_t kRaceHairStyles = 120;
constexpr size_t kRaceHairColorPalette = 132;
constexpr size_t kRaceSkeleton = 140;
constexpr size_t kRaceSkinPatterns = 148;  // 48-byte records: 6 filerefs
constexpr size_t kRaceSkinColorPalette = 160;
constexpr size_t kRaceSkinPatternPalette = 168;
constexpr size_t kRaceSkinStyles = 176;  // {chest, feet, hands, legs} u64 each
constexpr size_t kRaceType = 188;
constexpr size_t kRaceVariantRefRace = 192;
constexpr size_t kRaceVariants = 200;
constexpr size_t kRaceAnimOverrides = 212;
constexpr size_t kAnimOverrideSize = 16;     // u64 animRole, fileref filepath
constexpr size_t kVariantSize = 57;           // packed: u64, u32, array, 5 colours, 2 x u32
constexpr size_t kVariantComponentSize = 28;  // packed: u64 token, 4 colours
constexpr size_t kFileDataSize = 103;
constexpr size_t kBoneScaleSubSize = 53;  // packed: u64 bone, u8 flag, f32 max, f32 min, 9 x f32
constexpr size_t kMorphWeightSize = 12;   // packed: u64 name, f32 value

struct Reader {
    std::span<const uint8_t> d;
    bool ok = true;

    bool has(size_t at, size_t n) {
        if (at > d.size() || n > d.size() - at) ok = false;
        return ok;
    }
    uint32_t u32(size_t at) {
        if (!has(at, 4)) return 0;
        uint32_t v;
        std::memcpy(&v, d.data() + at, 4);
        return v;
    }
    uint64_t u64(size_t at) {
        if (!has(at, 8)) return 0;
        uint64_t v;
        std::memcpy(&v, d.data() + at, 8);
        return v;
    }
    uint8_t u8(size_t at) { return has(at, 1) ? d[at] : 0; }
    float f32(size_t at) { return std::bit_cast<float>(u32(at)); }
    // i64 self-relative pointer at `at`; 0 = null.
    size_t ptr(size_t at) {
        const int64_t rel = std::bit_cast<int64_t>(u64(at));
        if (!ok || rel == 0) return 0;
        if (rel <= -static_cast<int64_t>(at) || rel >= static_cast<int64_t>(d.size() - at)) {
            ok = false;
            return 0;
        }
        return static_cast<size_t>(static_cast<int64_t>(at) + rel);
    }
    // {u32 count, i64 rel}; the elements must fit in the buffer.
    std::pair<uint32_t, size_t> arr(size_t at, size_t elem_size) {
        uint32_t n = u32(at);
        if (!ok || n == 0) return {0, 0};
        size_t p = ptr(at + 4);
        if (!ok || !p || n > (d.size() - p) / elem_size) {
            ok = false;
            return {0, 0};
        }
        return {n, p};
    }
    std::string wstr(size_t at) {
        size_t p = ptr(at);
        std::string s;
        for (; p && has(p, 2) && s.size() < 256; p += 2) {
            uint32_t c = d[p] | (d[p + 1] << 8);
            if (!c) break;
            s += c < 0x80 ? static_cast<char>(c) : '?';
        }
        return s;
    }
    uint32_t fileref(size_t at) {
        size_t p = ptr(at);
        if (!p || !has(p, 4)) return 0;
        return cschema::decode_fileref_pair(d, p);
    }
};

VariantColor read_color(Reader& r, size_t p) {
    return {r.u8(p), r.u8(p + 1), r.u8(p + 2), r.u8(p + 3), r.u8(p + 4)};
}

CompositeVariant read_variant(Reader& r, size_t p) {
    CompositeVariant v;
    v.token = r.u64(p);
    v.bone_scale_index = r.u32(p + 8);
    auto [nc, pc] = r.arr(p + 12, kVariantComponentSize);
    for (uint32_t k = 0; k < nc && r.ok; ++k) {
        const size_t e = pc + kVariantComponentSize * k;
        VariantComponent comp;
        comp.token = r.u64(e);
        for (size_t m = 0; m < 4; ++m) comp.colors[m] = read_color(r, e + 8 + 5 * m);
        v.components.push_back(comp);
    }
    v.eye = read_color(r, p + 24);
    v.hair = read_color(r, p + 29);
    v.hair2 = read_color(r, p + 34);
    v.pattern = read_color(r, p + 39);
    v.skin = read_color(r, p + 44);
    v.skin_index = r.u32(p + 49);
    v.skin_style = r.u32(p + 53);
    return v;
}

CompositeFileData read_file_data(Reader& r, size_t p) {
    CompositeFileData f;
    f.token = r.u64(p + 0);
    f.type = r.u8(p + 8);
    f.flags = r.u8(p + 9);
    f.anim_role_override = r.u64(p + 10);
    f.mesh_base = r.fileref(p + 18);
    f.mesh_overlap = r.fileref(p + 26);
    for (size_t i = 0; i < 4; ++i) f.mask_dye[i] = r.fileref(p + 34 + 8 * i);
    f.mask_cut = r.fileref(p + 66);
    f.texture_base = r.fileref(p + 74);
    f.texture_normal = r.fileref(p + 82);
    f.dye_flags = r.u32(p + 90);
    f.hide_flags = r.u32(p + 94);
    f.skin_flags = r.u32(p + 98);
    f.blit_set = r.u8(p + 102);
    return f;
}

// An array_ptr<PackCompositeBoneScaleV20> at @p at: physique / face presets, or the
// root's shared bone scales. Morph weights have their own bounds state.
std::vector<BoneScalePreset> read_presets(Reader& r, size_t at) {
    std::vector<BoneScalePreset> out;
    auto [n, p] = r.arr(at, 24);
    for (uint32_t k = 0; k < n && r.ok; ++k) {
        BoneScalePreset pre;
        const size_t rec = p + 24 * k;
        auto [ng, pg] = r.arr(rec, 24);
        Reader morphs{r.d};
        auto [nw, pw] = morphs.arr(rec + 12, kMorphWeightSize);
        for (uint32_t m = 0; m < nw; ++m) {
            const size_t e = pw + m * kMorphWeightSize;
            pre.morph_weights.push_back({morphs.u64(e), morphs.f32(e + 8)});
        }
        for (uint32_t g = 0; g < ng && r.ok; ++g) {
            BoneScaleGroup grp;
            const size_t e = pg + 24 * g;
            grp.token = r.u64(e);
            grp.weight = r.f32(e + 8);
            auto [ns, psub] = r.arr(e + 12, kBoneScaleSubSize);
            for (uint32_t s2 = 0; s2 < ns && r.ok; ++s2) {
                BoneScaleSub sub;
                const size_t b = psub + kBoneScaleSubSize * s2;
                sub.bone = r.u64(b);
                sub.flag = r.u8(b + 8);
                sub.max = r.f32(b + 9);
                sub.min = r.f32(b + 13);
                for (size_t f = 0; f < sub.values.size(); ++f) sub.values[f] = r.f32(b + 17 + 4 * f);
                grp.subs.push_back(sub);
            }
            pre.groups.push_back(std::move(grp));
        }
        out.push_back(std::move(pre));
    }
    return out;
}

} // namespace

const CompositeRace* Composite::race(std::string_view name) const {
    for (const CompositeRace& r : races)
        if (r.name == name) return &r;
    return nullptr;
}

namespace {

// A name 5-bit packed the way Composite tokens are (a = 1 ... z = 26, first letter lowest, 12 letters at most).
uint64_t pack_name(std::string_view name) {
    uint64_t t = 0;
    for (size_t i = 0; i < name.size() && i < 12; ++i) {
        const char c = static_cast<char>(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
        if (c < 'a' || c > 'z') return 0;
        t |= static_cast<uint64_t>(c - 'a' + 1) << (5 * i);
    }
    return t;
}

} // namespace

const CompositeRace* Composite::shared_race(const CompositeRace& of) const {
    const uint64_t name = of.variant_ref_race & ((uint64_t{1} << 60) - 1);   // the top nibble is a variant digit
    if (!name) return nullptr;
    for (const CompositeRace& r : races)
        if (pack_name(r.name) == name) return &r == &of ? nullptr : &r;
    return nullptr;
}

const CompositeFileData* Composite::piece(const CompositeRace& race, uint64_t token) const {
    if (const auto it = race.file_data.find(token); it != race.file_data.end()) return &it->second;
    if (const CompositeRace* shared = shared_race(race))
        if (const auto it = shared->file_data.find(token); it != shared->file_data.end()) return &it->second;
    return nullptr;
}

std::optional<Composite> parse_composite(std::span<const uint8_t> d, std::string* error) {
    if (error) error->clear();
    if (d.size() < kRoot || std::memcmp(d.data(), "PF", 2) != 0 || !(d[2] & 4) ||
        std::memcmp(d.data() + 8, "cmpc", 4) != 0 || std::memcmp(d.data() + 12, "comp", 4) != 0) {
        if (error) *error = "invalid Composite packfile header";
        return std::nullopt;
    }
    const unsigned version = d[20] | (unsigned{d[21]} << 8);
    if (version != 19) {
        if (error) *error = "comp chunk v" + std::to_string(version) + ", parser knows v19";
        return std::nullopt;
    }
    if (d.size() < kRoot + 50) {
        if (error) *error = "truncated Composite root";
        return std::nullopt;
    }
    Reader r{d};
    Composite c;
    c.chunk_version = version;
    c.config_version = r.u8(kRoot + kRootConfigVersion) | (unsigned{r.u8(kRoot + kRootConfigVersion + 1)} << 8);
    {
        // Overview-only fields: a broken one is left empty and never fails the parse.
        Reader colors{d};
        auto [ncol, pcol] = colors.arr(kRoot + kRootArmorColorIds, 4);
        for (uint32_t k = 0; k < ncol && colors.ok; ++k) c.armor_color_ids.push_back(colors.u32(pcol + 4 * k));
        if (!colors.ok) c.armor_color_ids.clear();
        Reader shared{d};
        c.bone_scales = read_presets(shared, kRoot + kRootBoneScales);
        if (!shared.ok) c.bone_scales.clear();
    }

    auto [nsets, psets] = r.arr(kRoot + kRootBlitRects, kBlitSetSize);
    for (uint32_t i = 0; i < nsets && r.ok; ++i) {
        size_t q = psets + i * kBlitSetSize;
        BlitRectSet s;
        s.name = r.wstr(q);
        s.width = r.u32(q + 8);
        s.height = r.u32(q + 12);
        auto [nidx, pidx] = r.arr(q + 16, 1);
        for (uint32_t k = 0; k < nidx && r.ok; ++k) s.rect_index.push_back(r.u8(pidx + k));
        auto [nrect, prect] = r.arr(q + 28, 16);
        for (uint32_t k = 0; k < nrect && r.ok; ++k) {
            size_t e = prect + k * 16;
            s.rects.push_back({r.u32(e), r.u32(e + 4), r.u32(e + 8), r.u32(e + 12)});
        }
        c.blit_sets.push_back(std::move(s));
    }

    auto [nraces, praces] = r.arr(kRoot + kRootRaceSexData, kRaceSize);
    for (uint32_t i = 0; i < nraces && r.ok; ++i) {
        size_t q = praces + i * kRaceSize;
        CompositeRace race;
        race.name = r.wstr(q);
        race.name_token = r.u64(q + kRaceNameToken);
        race.base_head_token = r.u64(q + kRaceBaseHeadToken);
        race.flags = r.u32(q + kRaceFlags);
        race.type = r.u32(q + kRaceType);
        race.skeleton_file = r.fileref(q + kRaceSkeleton);
        // Display-only fields have their own bounds state. A broken field is
        // omitted independently of the data assembly needs.
        auto palette = [&](size_t field) {
            Reader info{d};
            auto name = info.wstr(q + field);
            return info.ok ? name : std::string{};
        };
        race.eye_color_palette = palette(kRaceEyeColorPalette);
        race.hair_color_palette = palette(kRaceHairColorPalette);
        race.skin_color_palette = palette(kRaceSkinColorPalette);
        race.skin_pattern_palette = palette(kRaceSkinPatternPalette);
        auto tokens = [&](size_t field) {
            std::vector<uint64_t> out;
            auto [n, p] = r.arr(q + field, 8);
            for (uint32_t k = 0; k < n && r.ok; ++k) out.push_back(r.u64(p + 8 * k));
            return out;
        };
        race.faces = tokens(kRaceFaces);
        race.hair_styles = tokens(kRaceHairStyles);
        race.ears = tokens(kRaceEars);
        race.beards = tokens(kRaceBeards);
        Reader files{d};
        auto [nfiles, pfiles] = files.arr(q + kRaceBodyBoneScaleFiles, 8);
        for (uint32_t k = 0; k < nfiles && files.ok; ++k)
            race.body_bone_scale_files.push_back(files.wstr(pfiles + 8 * k));
        if (!files.ok) race.body_bone_scale_files.clear();

        Reader anims{d};
        auto [na, pa] = anims.arr(q + kRaceAnimOverrides, kAnimOverrideSize);
        for (uint32_t k = 0; k < na && anims.ok; ++k) {
            const size_t e = pa + k * kAnimOverrideSize;
            race.anim_overrides.push_back({anims.u64(e), anims.fileref(e + 8)});
        }
        if (!anims.ok) race.anim_overrides.clear();
        auto [npat, ppat] = r.arr(q + kRaceSkinPatterns, 48);
        for (uint32_t k = 0; k < npat && r.ok; ++k) {
            std::array<uint32_t, 6> files{};
            for (size_t m = 0; m < 6; ++m) files[m] = r.fileref(ppat + 48 * k + 8 * m);
            race.skin_patterns.push_back(files);
        }
        auto [ns, ps] = r.arr(q + kRaceSkinStyles, 32);
        for (uint32_t k = 0; k < ns && r.ok; ++k)
            race.skin_styles.push_back({r.u64(ps + 32 * k), r.u64(ps + 32 * k + 8), r.u64(ps + 32 * k + 16),
                                        r.u64(ps + 32 * k + 24)});
        race.body_bone_scales = read_presets(r, q + kRaceBodyBoneScales);
        race.face_bone_scales = read_presets(r, q + kRaceFaceBoneScales);
        auto [nfd, pfd] = r.arr(q + kRaceFileData, kFileDataSize);
        race.file_data.reserve(nfd);
        race.file_data_entries.reserve(nfd);
        for (uint32_t k = 0; k < nfd && r.ok; ++k) {
            CompositeFileData f = read_file_data(r, pfd + k * kFileDataSize);
            race.file_data_entries.push_back(f);
            race.file_data.emplace(f.token, f);
        }
        // Additive: a malformed variants table leaves `variants` empty and never fails the
        // parse, but it must not hide a failure from the reads above.
        const bool ok_before_variants = r.ok;
        if (ok_before_variants) {
            race.variant_ref_race = r.u64(q + kRaceVariantRefRace);
            auto [nvar, pvar] = r.arr(q + kRaceVariants, kVariantSize);
            if (r.ok) {
                race.variants.reserve(nvar);
                for (uint32_t k = 0; k < nvar && r.ok; ++k)
                    race.variants.push_back(read_variant(r, pvar + k * kVariantSize));
            }
            if (!r.ok) {
                race.variant_ref_race = 0;
                race.variants.clear();
                r.ok = true;  // only the variants read failed
            }
        }
        c.races.push_back(std::move(race));
    }
    if (!r.ok) {
        if (error) *error = "invalid Composite data (truncated field or out-of-bounds pointer)";
        return std::nullopt;
    }
    return c;
}

} // namespace castlemist::composite
