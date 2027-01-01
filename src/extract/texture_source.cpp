/// @file
/// @brief Reading and decoding model textures out of the archive.

#include "internal.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <fstream>
#include <span>
#include <string>

#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2_atex.hpp"

#include "castlemist/core/packfile.h"
#include "castlemist/format/dds.h"

namespace castlemist::extract {

// Texture resolution preference. GW2 stores many textures as a full/reduced pair
// at consecutive file ids (F = the exact-half version, F+1 = full resolution, same
// format; their MFT rows can be anywhere). A material may reference EITHER member of the pair, so the
// "full" texture is sometimes the file it names and sometimes the next file
// id. When true (default) we load the full-resolution member; when false the reduced
// one (faster / less VRAM). Read on the bg thread; set from the UI.
static std::atomic<bool> g_tex_full_res{true};

// Decompress one MFT entry (by 0-based array index) into its raw ATEX/CTEX bytes.
static bool read_mft_atex_bytes(Gw2Dat& dat, size_t i0, std::vector<uint8_t>& bytes) {
    if (i0 >= dat.mft_data_list.size()) return false;
    const MftData& e = dat.mft_data_list[i0];
    try {
        std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, e);
        bytes = castlemist::cmp::decode_entry(raw, e.compression_flag != 0);
        if (bytes.size() >= 4 && bytes[0] == 'C') bytes[0] = 'A'; // CTEX -> ATEX alias
        return bytes.size() >= 12;
    } catch (const std::exception&) {
        return false;
    }
}

bool parse_atex_header(const uint8_t* data, size_t n, AtexHeader& out) {
    if (n < 12) return false;
    uint8_t head[8];
    std::memcpy(head, data, 8);
    if (head[0] == 'C') head[0] = 'A';   // CTEX -> ATEX alias
    static const char* MAG[] = {"ATEX", "ATTX", "ATEC", "ATEP", "ATEU", "ATET"};
    bool ok = false;
    for (auto* m : MAG) if (!std::memcmp(head, m, 4)) ok = true;
    if (!ok) return false;
    const int fe = castlemist::atex::fourcc_to_enum(head + 4);
    if (fe < 0) return false;
    out.fmt = castlemist::atex::format_name(fe);
    out.width = data[8] | (data[9] << 8);
    out.height = data[10] | (data[11] << 8);
    out.firstMipSize = 0;
    if (n >= 16) std::memcpy(&out.firstMipSize, data + 12, 4);
    return out.width > 0 && out.height > 0;
}

int estimate_mip_count(const AtexHeader& h, size_t totalSize) {
    // parse_atex_header only accepts block formats.
    const int side = std::min(h.width, h.height);
    if (side < 4) return 0;
    if (h.firstMipSize >= 8 && static_cast<size_t>(12) + h.firstMipSize + 8 > totalSize) return 1;
    int n = 0;
    for (int m = side; m >= 4; m >>= 1) ++n;
    return n;
}

// Header of an entry's ATEX without reading or inflating the whole thing: the
// first 0x10000 raw bytes only, and for compressed entries just the first few
// output bytes of the bitstream. Any
// failure falls back to the full read, so the answer never differs.
static bool peek_mft_header(Gw2Dat& dat, size_t i0, AtexHeader& h, size_t* totalSize = nullptr) {
    if (i0 >= dat.mft_data_list.size()) return false;
    const MftData& e = dat.mft_data_list[i0];
    try {
        if (e.size > 8) {
            const size_t want = std::min<size_t>(e.size, 0x10000);
            std::vector<uint8_t> raw(want);
            std::ifstream file(dat.file_info.file_path, std::ios::binary);
            if (file.is_open()) {
                file.seekg(static_cast<std::streamoff>(e.offset));
                file.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(want));
                if (file.gcount() == static_cast<std::streamsize>(want)) {
                    const bool compressed = e.compression_flag != 0;
                    const auto head = castlemist::cmp::decode_entry(raw, compressed, 16);
                    // A plain DDS is no ATEX whatever the rest of it holds: no full read to learn that.
                    if (head.size() >= 4 && std::memcmp(head.data(), "DDS ", 4) == 0) return false;
                    if (parse_atex_header(head.data(), head.size(), h)) {
                        if (totalSize) {
                            *totalSize = compressed
                                ? castlemist::cmp::compressed_entry_size(raw)
                                : castlemist::cmp::unframed_size(e.size);
                        }
                        return true;
                    }
                }
            }
        }
    } catch (const std::exception&) { /* fall through to the full read */ }
    std::vector<uint8_t> bytes;
    if (!read_mft_atex_bytes(dat, i0, bytes)) return false;
    if (!parse_atex_header(bytes.data(), bytes.size(), h)) return false;
    if (totalSize) *totalSize = bytes.size();
    return true;
}

// Peek an entry's ATEX dimensions + format from the header only (no pixel decode).
static bool peek_mft_atex(Gw2Dat& dat, size_t i0, int& w, int& h, std::string& fmt) {
    AtexHeader hd;
    if (!peek_mft_header(dat, i0, hd)) return false;
    w = hd.width; h = hd.height; fmt = hd.fmt;
    return true;
}

// The header fields of a plain "DDS " entry that the pair rule reads (DDS_HEADER, little endian).
struct DdsHead {
    int width = 0, height = 0;
    uint32_t mips = 0;       ///< dwMipMapCount as stored: 0 or 1 = the top level only
    uint32_t flags = 0;      ///< ddspf.dwFlags
    uint32_t fourcc = 0;     ///< ddspf.dwFourCC
    uint32_t bits = 0;       ///< ddspf.dwRGBBitCount
    uint32_t mask[4] = {};   ///< R, G, B, A
    uint32_t caps2 = 0;      ///< cube / volume bits
};

// Header of an entry's DDS from its first bytes only, as peek_mft_header does for ATEX; any failure
// of the short read falls back to the full one.
static bool peek_mft_dds(Gw2Dat& dat, size_t i0, DdsHead& d) {
    if (i0 >= dat.mft_data_list.size()) return false;
    const MftData& e = dat.mft_data_list[i0];
    std::vector<uint8_t> head;
    try {
        if (e.size > 8) {
            const size_t want = std::min<size_t>(e.size, 0x10000);
            std::vector<uint8_t> raw(want);
            std::ifstream file(dat.file_info.file_path, std::ios::binary);
            if (file.is_open()) {
                file.seekg(static_cast<std::streamoff>(e.offset));
                file.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(want));
                if (file.gcount() == static_cast<std::streamsize>(want))
                    head = castlemist::cmp::decode_entry(raw, e.compression_flag != 0, 128);
            }
        }
    } catch (const std::exception&) { head.clear(); }
    if (head.size() < 128 && !read_mft_atex_bytes(dat, i0, head)) return false;
    if (head.size() < 128 || std::memcmp(head.data(), "DDS ", 4) != 0) return false;
    auto u32 = [&](size_t at) { uint32_t v = 0; std::memcpy(&v, head.data() + at, 4); return v; };
    if (u32(4) != 124 || u32(76) != 32) return false;   // DDS_HEADER and DDS_PIXELFORMAT sizes
    const uint32_t h = u32(12), w = u32(16);
    if (w == 0 || h == 0 || w > 16384 || h > 16384) return false;
    d.height = static_cast<int>(h);
    d.width = static_cast<int>(w);
    d.mips = u32(28);
    d.flags = u32(80);
    d.fourcc = u32(84);
    d.bits = u32(88);
    for (int k = 0; k < 4; ++k) d.mask[k] = u32(92 + 4 * static_cast<size_t>(k));
    d.caps2 = u32(112);
    return true;
}

// Given the entry a fileId resolved to (i0), find the full/reduced member of its
// pair: the same-format texture at the next / previous fileId with exactly
// double / half dimensions (reduced = F, full = F+1). Returns i0 unchanged if there
// is no paired sibling.
// The two entries hold consecutive fileIds (reduced F, full F+1). A same-format,
// double-size neighbour alone is not enough: the MFT order can put an unrelated
// texture next to it (sylvari male hair mask 151249 sits beside 151234, a different
// 1024x1024 mask, while its real full copy is 151250 elsewhere in the table).
static bool consecutive_files(Gw2Dat& dat, size_t lower, size_t upper) {
    const std::vector<uint32_t> a = get_by_file_id(dat, static_cast<uint32_t>(lower + 1));
    const std::vector<uint32_t> b = get_by_file_id(dat, static_cast<uint32_t>(upper + 1));
    for (uint32_t x : a)
        for (uint32_t y : b)
            if (y == x + 1) return true;
    return false;
}

static size_t find_entry_of_file(Gw2Dat& dat, uint32_t file_id) {
    const uint32_t base = get_by_base_id(dat, file_id);
    return base == 0 ? SIZE_MAX : static_cast<size_t>(base - 1);
}

// An entry's picture as a gx x gy grid of RGBA cell means, from mip 0 (empty on failure). Not from a
// small mip: compared at their small mips, 37 real pairs of the census textures (347481 / 347486, ...)
// failed the test, which their mip 0 pass.
static std::vector<float> coarse_grid(Gw2Dat& dat, size_t i0, int gx, int gy) {
    std::vector<uint8_t> bytes;
    if (!read_mft_atex_bytes(dat, i0, bytes)) return {};
    try {
        castlemist::atex::Image im;
        if (bytes.size() >= 4 && std::memcmp(bytes.data(), "DDS ", 4) == 0) {
            // A plain 32-bit 2D DDS, read as the views read it (X8 padding = opaque). Any other DDS
            // gives no grid, so it is never one of a pair.
            const std::optional<castlemist::dds::DdsTexture2D> dds =
                castlemist::dds::parse_texture_2d(bytes.data(), bytes.size());
            if (!dds || dds->block_compressed) return {};
            im.width = static_cast<int>(dds->info.width);
            im.height = static_cast<int>(dds->info.height);
            im.rgba = castlemist::dds::rgba8_mip(bytes.data(), bytes.size(), *dds, 0);
        } else {
            castlemist::atex::Texture t = castlemist::atex::parse(bytes.data(), bytes.size());
            if (t.mips.empty()) return {};
            im = castlemist::atex::decode(t, 0);
        }
        if (im.width <= 0 || im.height <= 0 || im.rgba.size() < static_cast<size_t>(im.width) * im.height * 4) return {};
        std::vector<float> sum(static_cast<size_t>(gx) * gy * 4, 0.f), n(static_cast<size_t>(gx) * gy, 0.f);
        for (int y = 0; y < im.height; ++y)
            for (int x = 0; x < im.width; ++x) {
                const int c = (y * gy / im.height) * gx + (x * gx / im.width);
                const uint8_t* p = &im.rgba[(static_cast<size_t>(y) * im.width + x) * 4];
                for (int k = 0; k < 4; ++k) sum[c * 4 + k] += p[k];
                n[c] += 1.f;
            }
        for (int c = 0; c < gx * gy; ++c)
            for (int k = 0; k < 4; ++k) sum[c * 4 + k] /= std::max(n[c], 1.f);
        return sum;
    } catch (const std::exception&) {
        return {};
    }
}

// Do two entries hold the same picture? A same-format, double-size texture at the next fileId is
// not always the full copy: particle atlas 1692685 (256 x 256 DXT5, lightning / smoke cells, AMAT
// 19116 of Engineer effect 1764172, MFT entry 58887) carries several fileIds; the F+1 of the first
// is an unrelated 512 x 512 opaque hexagon (entry 58890), that of a later one the real copy (58894).
// Taking the hexagon as the "full" atlas drew every cell as an opaque square (2026-11-07). Compared
// on a grid of up to 16 x 16 cell means (mean |diff| per channel, 0..255): real pairs 0..13 (48760,
// 151449, 151249, 2585044, 58887 / 58894), 58887 / 58890 98 (RGB) and over 200 (alpha).
static bool same_picture(Gw2Dat& dat, size_t lo, size_t hi, int w, int h) {   // w, h: the reduced one's size
    static std::mutex m;
    static std::map<std::pair<size_t, size_t>, bool> seen;   // decoded once per pair
    {
        std::lock_guard<std::mutex> g(m);
        auto it = seen.find({lo, hi});
        if (it != seen.end()) return it->second;
    }
    const bool same = [&] {
        if (w <= 0 || h <= 0) return false;
        const int gx = std::min(16, w), gy = std::min(16, h);   // an 8 x 8 texture: 8 x 8 cells, none empty
        const std::vector<float> a = coarse_grid(dat, lo, gx, gy), b = coarse_grid(dat, hi, gx, gy);
        if (a.empty() || a.size() != b.size()) return false;
        double d[4] = {0, 0, 0, 0};
        for (size_t i = 0; i < a.size(); ++i) d[i % 4] += std::abs(a[i] - b[i]);
        const double cells = static_cast<double>(a.size() / 4);
        for (double x : d)
            if (x / cells > 24.0) return false;
        return true;
    }();
    std::lock_guard<std::mutex> g(m);
    seen[{lo, hi}] = same;
    return same;
}

// The same choice for a plain "DDS " entry. 1,497 DDS files have a DDS of exactly double size at the
// next fileId (2026-12 archive); compared pixel by pixel (the larger one box-halved, alpha included,
// X8 padding as opaque) 1,380 of them are the same picture, and those are exactly the ones where the
// reduced file stores its mip chain and the double-size file stores its top level only -- the full
// copy is the reduced one's source, stripped of its mips. On same_picture's grid they measure
// 0..12.3; the 117 others measure 37 and up: 114 are neighbours in a run of single-level interface
// pictures (3240740 ...), two have the chain on the larger file (196650 another picture; 3004230 a
// redrawn one, 16 a channel), one is a cube pair (293602). So the rule is that file property, checked
// from the two headers, and same_picture on top of it as for ATEX. Only the 32-bit layouts
// dds::parse_texture_2d reads count: the six V8U8 pairs (1601536 ...) stay on the file the material
// names, since their full copy would reach Game 1:1 through bimg with no mips at all.
static size_t resolve_dds_index(Gw2Dat& dat, size_t i0, bool wantFull, const DdsHead& d0) {
    auto plain = [](const DdsHead& d) {   // 32-bit RGB(A), one 2D surface: no fourCC, cube or volume
        return d.fourcc == 0 && d.bits == 32 && (d.flags & 0x40u) != 0 && (d.caps2 & 0x00200200u) == 0;
    };
    if (!plain(d0)) return i0;
    const bool chain = d0.mips > 1;       // a stored chain: this file can only be the reduced one
    if (chain && !wantFull) return i0;    // ... and the reduced one is wanted: nothing more to read
    auto is_pair = [&](size_t lo, const DdsHead& l, size_t hi, const DdsHead& h) {   // lo reduced, hi full
        return plain(l) && plain(h) && l.mips > 1 && h.mips <= 1 && h.width == 2 * l.width &&
               h.height == 2 * l.height && l.flags == h.flags &&
               std::memcmp(l.mask, h.mask, sizeof l.mask) == 0 && consecutive_files(dat, lo, hi) &&
               same_picture(dat, lo, hi, l.width, l.height);
    };
    for (uint32_t fid : get_by_file_id(dat, static_cast<uint32_t>(i0 + 1))) {
        DdsHead other;
        if (chain) {
            const size_t up = find_entry_of_file(dat, fid + 1);
            if (up != SIZE_MAX && up < dat.mft_data_list.size() && peek_mft_dds(dat, up, other) &&
                is_pair(i0, d0, up, other))
                return up;
        } else if (fid > 1) {
            const size_t down = find_entry_of_file(dat, fid - 1);
            if (down != SIZE_MAX && down < dat.mft_data_list.size() && peek_mft_dds(dat, down, other) &&
                is_pair(down, other, i0, d0))
                return wantFull ? i0 : down;
        }
    }
    return i0;
}

static size_t resolve_res_index(Gw2Dat& dat, size_t i0, bool wantFull) {
    int w0, h0; std::string f0;
    if (!peek_mft_atex(dat, i0, w0, h0, f0)) {
        DdsHead d0;
        return peek_mft_dds(dat, i0, d0) ? resolve_dds_index(dat, i0, wantFull, d0) : i0;
    }
    auto is_pair = [&](size_t lo, size_t hi) {  // lo reduced, hi full
        int wl, hl, wh, hh; std::string fl, fh;
        return peek_mft_atex(dat, lo, wl, hl, fl) && peek_mft_atex(dat, hi, wh, hh, fh) && fl == fh &&
               wh == 2 * wl && hh == 2 * hl && consecutive_files(dat, lo, hi) && same_picture(dat, lo, hi, wl, hl);
    };
    // The sibling by fileId: F+1 is the full copy of F, F-1 the reduced one of F.
    for (uint32_t fid : get_by_file_id(dat, static_cast<uint32_t>(i0 + 1))) {
        const size_t up = find_entry_of_file(dat, fid + 1);
        if (up != SIZE_MAX && up < dat.mft_data_list.size() && is_pair(i0, up)) return wantFull ? up : i0;
        if (fid > 1) {
            const size_t down = find_entry_of_file(dat, fid - 1);
            if (down != SIZE_MAX && down < dat.mft_data_list.size() && is_pair(down, i0)) return wantFull ? i0 : down;
        }
    }
    return i0;
}

// Does this texture's alpha channel act as GW2's alpha-test coverage mask?
//
// The game's opaque material (and normal-prepass) pixel shaders discard where the
// diffuse alpha is below 0.25 -- they spell it `saturate(2a) < 0.5`. Applying that
// blindly is unsafe: plenty of opaque materials ship a diffuse whose alpha is
// uniformly 0 because the shader variant they use never reads it, and cutting those
// out would erase the mesh. So require the alpha channel to genuinely partition the
// image: a real-but-minority set of texels below the threshold, and a solid majority
// above it. Fully-opaque maps (the common case) return false and cost nothing.
static bool compute_alpha_cutout(const std::vector<uint8_t>& rgba) {
    if (rgba.size() < 4) return false;
    size_t n = rgba.size() / 4;
    size_t step = n > 65536 ? n / 65536 : 1;   // cap the scan at ~64k samples
    size_t below = 0, sampled = 0;
    for (size_t p = 0; p < n; p += step) {
        if (rgba[p * 4 + 3] < 64) below++;      // 64/255 ~= the 0.25 threshold
        sampled++;
    }
    if (sampled == 0) return false;
    double frac = static_cast<double>(below) / static_cast<double>(sampled);
    return frac > 0.005 && frac < 0.95;
}

// Which channels of the decoded RGBA actually carry information.
//
// The container format is only an upper bound: every BCn decode lands in an
// RGBA8888 buffer, and plenty of DXT5 diffuses ship a uniformly-opaque alpha, so
// "DXT5" alone would report RGBA for what is really an RGB texture. Measure it
// from the pixels instead, with one format-driven exception: a BC5/3Dc normal map
// stores only two channels and the decoder *synthesises* blue, so reporting RGB
// for it would be a lie about the file.
//
// Alpha counts as a channel only when it varies. A constant alpha -- all 255
// (opaque) or all 0 (the "shader never reads it" case that `compute_alpha_cutout`
// also guards against) -- carries nothing.
static std::string compute_channels(const std::vector<uint8_t>& rgba, bool isNormal) {
    if (rgba.size() < 4) return "";
    size_t n = rgba.size() / 4;
    size_t step = n > 65536 ? n / 65536 : 1;   // cap the scan at ~64k samples
    bool colored = false;
    uint8_t aMin = 255, aMax = 0;
    for (size_t p = 0; p < n; p += step) {
        const uint8_t* t = &rgba[p * 4];
        if (t[0] != t[1] || t[1] != t[2]) colored = true;
        aMin = std::min(aMin, t[3]);
        aMax = std::max(aMax, t[3]);
    }
    std::string ch = isNormal ? "RG" : (colored ? "RGB" : "R");
    if (aMin != aMax) ch += "A";
    return ch;
}

// Decode the ATEX at a 0-based MFT index to RGBA.
static bool decode_mft_atex(Gw2Dat& dat, size_t i0, ModelTextureCPU& out) {
    std::vector<uint8_t> bytes;
    if (!read_mft_atex_bytes(dat, i0, bytes)) return false;
    try {
        castlemist::atex::Texture t = castlemist::atex::parse(bytes.data(), bytes.size());
        castlemist::atex::Image im = castlemist::atex::decode(t, 0);
        if (im.width <= 0 || im.height <= 0 || im.rgba.empty()) return false;
        out.width = im.width;
        out.height = im.height;
        out.fmt = t.fmt_name;
        out.mipCount = static_cast<int>(t.mips.size());
        out.baseId = static_cast<uint32_t>(i0 + 1);   // MFT array index -> baseId
        out.rgba = std::move(im.rgba);
        out.isNormal = is_normal_format(t.fmt_name);
        out.channels = compute_channels(out.rgba, out.isNormal);
        out.hasCutout = !out.isNormal && compute_alpha_cutout(out.rgba);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// Decompress one MFT entry addressed by fileId, then decode its ATEX to RGBA,
// choosing the full- or reduced-resolution member of its pair per g_tex_full_res.
// Returns false if the fileId isn't found or isn't a decodable texture.
bool decode_texture_by_fileid(Gw2Dat& dat, uint32_t fileId, ModelTextureCPU& out) {
    return decode_texture_by_fileid_res(dat, fileId, out, g_tex_full_res.load());
}

bool decode_texture_exact(Gw2Dat& dat, uint32_t fileId, ModelTextureCPU& out) {
    uint32_t base = get_by_base_id(dat, fileId);
    if (base == 0 || base - 1 >= dat.mft_data_list.size()) return false;
    if (!decode_mft_atex(dat, base - 1, out)) return false;
    out.fileId = fileId;
    return true;
}

bool decode_texture_full_res(Gw2Dat& dat, uint32_t fileId, ModelTextureCPU& out, int* exact_width) {
    uint32_t base = get_by_base_id(dat, fileId);
    if (base == 0 || base - 1 >= dat.mft_data_list.size()) return false;
    if (exact_width) {
        int w = 0, h = 0;
        std::string fmt;
        *exact_width = peek_mft_atex(dat, base - 1, w, h, fmt) ? w : 0;
    }
    const size_t i0 = resolve_res_index(dat, base - 1, /*wantFull=*/true);
    if (!decode_mft_atex(dat, i0, out)) {
        // A plain "DDS " entry: the same full copy the views load (resolve_dds_index).
        std::vector<uint8_t> bytes;
        if (!read_mft_atex_bytes(dat, i0, bytes) || !decode_dds_bytes(bytes, i0, out)) return false;
        if (exact_width) {
            DdsHead d;
            *exact_width = peek_mft_dds(dat, base - 1, d) ? d.width : 0;
        }
    }
    out.fileId = fileId;
    return true;
}

bool peek_texture_by_fileid(Gw2Dat& dat, uint32_t fileId, ModelTextureCPU& out) {
    uint32_t base = get_by_base_id(dat, fileId);
    if (base == 0 || base - 1 >= dat.mft_data_list.size()) return false;
    AtexHeader hd;
    size_t total = 0;
    if (!peek_mft_header(dat, base - 1, hd, &total)) {
        // A plain "DDS " entry (ruling P9; the 64 x 64 ramp 23493 of 1998356 / 574526): its size
        // comes from decoding it, as decode_texture_capped does.
        std::vector<uint8_t> bytes;
        if (!read_mft_atex_bytes(dat, base - 1, bytes) || !decode_dds_bytes(bytes, base - 1, out)) return false;
        out.fileId = fileId;
        return true;
    }
    out.fileId = fileId;
    out.baseId = base;
    out.width = hd.width;
    out.height = hd.height;
    out.fmt = hd.fmt;
    out.mipCount = estimate_mip_count(hd, total);
    out.isNormal = is_normal_format(hd.fmt);
    return true;
}

bool decode_texture_by_fileid_res(Gw2Dat& dat, uint32_t fileId, ModelTextureCPU& out, bool want_full) {
    uint32_t base = get_by_base_id(dat, fileId);
    if (base == 0 || base - 1 >= dat.mft_data_list.size()) {
        return false;
    }
    size_t i0 = resolve_res_index(dat, base - 1, want_full);
    if (!decode_mft_atex(dat, i0, out)) {
        std::vector<uint8_t> bytes;   // a plain "DDS " entry (ruling P9), the member of its pair asked for
        if (!read_mft_atex_bytes(dat, i0, bytes) || !decode_dds_bytes(bytes, i0, out)) return false;
    }
    out.fileId = fileId;
    return true;
}

void halve_rgba(const std::vector<uint8_t>& in, int w, int h, std::vector<uint8_t>& out, int& ow, int& oh) {
    if (w <= 0 || h <= 0 || in.size() < static_cast<size_t>(w) * h * 4) {
        out.assign(4, 0);   // invalid input: one transparent texel, no reads
        ow = oh = 1;
        return;
    }
    ow = std::max(1, w / 2);
    oh = std::max(1, h / 2);
    std::vector<uint8_t> res(static_cast<size_t>(ow) * oh * 4);
    for (int y = 0; y < oh; ++y) {
        const int y0 = std::min(2 * y, h - 1), y1 = std::min(2 * y + 1, h - 1);
        for (int x = 0; x < ow; ++x) {
            const int x0 = std::min(2 * x, w - 1), x1 = std::min(2 * x + 1, w - 1);
            const size_t a = (static_cast<size_t>(y0) * w + x0) * 4, b = (static_cast<size_t>(y0) * w + x1) * 4;
            const size_t c = (static_cast<size_t>(y1) * w + x0) * 4, d = (static_cast<size_t>(y1) * w + x1) * 4;
            uint8_t* o = &res[(static_cast<size_t>(y) * ow + x) * 4];
            for (int k = 0; k < 4; ++k)
                o[k] = static_cast<uint8_t>((in[a + k] + in[b + k] + in[c + k] + in[d + k] + 2) >> 2);
        }
    }
    out = std::move(res);   // after the loop: `out` may alias `in`
}

std::vector<std::vector<uint8_t>> build_mips(std::vector<uint8_t> level0, int w, int h) {
    std::vector<std::vector<uint8_t>> mips;
    if (w <= 0 || h <= 0 || level0.size() < static_cast<size_t>(w) * h * 4) return mips;
    mips.push_back(std::move(level0));
    while (w > 4 || h > 4) {
        std::vector<uint8_t> next;
        int nw = 0, nh = 0;
        halve_rgba(mips.back(), w, h, next, nw, nh);
        mips.push_back(std::move(next));
        w = nw;
        h = nh;
    }
    return mips;
}

} // namespace castlemist::extract

// ---- public API (declared in castlemist/extract/entry_extractor.h) ----

using namespace castlemist::extract;

// Public texture-resolution API (g_tex_full_res lives in the anonymous namespace
// above but is reachable throughout this translation unit).
void set_texture_full_res(bool full) { g_tex_full_res.store(full); }
bool texture_full_res() { return g_tex_full_res.load(); }

MissingTextureReason missing_texture_reason(Gw2Dat& dat, uint32_t fileId) {
    if (fileId == 0) return MissingTextureReason::NoSource;
    const uint32_t base = get_by_base_id(dat, fileId);
    return base == 0 || base - 1 >= dat.mft_data_list.size()
        ? MissingTextureReason::NotInDat : MissingTextureReason::DecodeFailed;
}

bool castlemist::extract::dds_row_size(Gw2Dat& dat, size_t row, int& w, int& h) {
    DdsHead d;
    if (!peek_mft_dds(dat, row, d)) return false;
    w = static_cast<int>(d.width);
    h = static_cast<int>(d.height);
    return true;
}

size_t texture_entry(Gw2Dat& dat, uint32_t file_id, bool full) {
    const uint32_t base = get_by_base_id(dat, file_id);
    if (base == 0 || base - 1 >= dat.mft_data_list.size()) return SIZE_MAX;
    return resolve_res_index(dat, base - 1, full);
}

bool castlemist::extract::decode_dds_bytes(const std::vector<uint8_t>& bytes, size_t i0, ModelTextureCPU& out) {
    if (bytes.size() < 4 || std::memcmp(bytes.data(), "DDS ", 4) != 0) return false;
    try {
        uint32_t w = 0, h = 0;
        std::vector<uint8_t> rgba;
        if (!castlemist::dds::decode_rgba8(bytes.data(), bytes.size(), w, h, rgba)) return false;
        if (w == 0 || h == 0 || rgba.size() < static_cast<size_t>(w) * h * 4) return false;
        out.width = static_cast<int>(w);
        out.height = static_cast<int>(h);
        out.fmt = "DDS";
        out.mipCount = 1;
        out.baseId = static_cast<uint32_t>(i0 + 1);   // MFT array index -> baseId
        out.rgba = std::move(rgba);
        out.isNormal = false;
        out.channels = compute_channels(out.rgba, false);
        out.hasCutout = compute_alpha_cutout(out.rgba);
        return true;
    } catch (...) {
        return false;
    }
}

bool castlemist::extract::read_dds_cube_by_fileid(Gw2Dat& dat, uint32_t fileId, std::vector<uint8_t>& bytes) {
    try {
        const uint32_t base = get_by_base_id(dat, fileId);
        if (base == 0 || base - 1 >= dat.mft_data_list.size()) return false;
        if (!read_mft_atex_bytes(dat, base - 1, bytes)) return false;
        // DDS_HEADER: dwCaps2 at byte 112 (4 magic + 108); 0x200 = DDSCAPS2_CUBEMAP.
        if (bytes.size() < 128 || std::memcmp(bytes.data(), "DDS ", 4) != 0) return false;
        uint32_t caps2 = 0;
        std::memcpy(&caps2, bytes.data() + 112, 4);
        return (caps2 & 0x200u) != 0;
    } catch (...) {
        return false;
    }
}

std::shared_ptr<const std::vector<uint8_t>> castlemist::extract::read_material_cube(Gw2Dat& dat, uint32_t fileId) {
    std::vector<uint8_t> bytes;
    if (!read_dds_cube_by_fileid(dat, fileId, bytes)) return nullptr;
    return std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
}

bool cap_texture(std::vector<uint8_t> px, int w, int h, int maxSize, CappedTexture& out) {
    if (maxSize <= 0 || w <= 0 || h <= 0 || px.size() < static_cast<size_t>(w) * h * 4) return false;
    while (std::max(w, h) > maxSize && (w > 1 || h > 1)) {
        std::vector<uint8_t> next;
        int nw = 0, nh = 0;
        halve_rgba(px, w, h, next, nw, nh);
        px = std::move(next);
        w = nw;
        h = nh;
    }
    out.mips = build_mips(std::move(px), w, h);
    out.width = w;
    out.height = h;
    return !out.mips.empty();
}

bool decode_texture_capped(Gw2Dat& dat, uint32_t fileId, int maxSize, CappedTexture& out, bool full) {
    out = CappedTexture{};
    out.fileId = fileId;
    if (maxSize <= 0) return false;
    try {
        const size_t i0 = texture_entry(dat, fileId, full);
        if (i0 == SIZE_MAX) return false;
        ModelTextureCPU tex;
        if (!decode_mft_atex(dat, i0, tex)) {   // sets tex.baseId = i0 + 1
            // Ruling P9: a plain "DDS " entry (e.g. the water bump 186359).
            std::vector<uint8_t> bytes;
            if (!read_mft_atex_bytes(dat, i0, bytes) || !decode_dds_bytes(bytes, i0, tex)) return false;
        }
        if (!cap_texture(std::move(tex.rgba), tex.width, tex.height, maxSize, out)) return false;
        out.baseId = tex.baseId;
        out.isNormal = tex.isNormal;
        out.hasCutout = !out.isNormal && compute_alpha_cutout(out.mips[0]);
        out.looksLikeEffect = looks_like_effect(out.mips[0]);
        return true;
    } catch (...) {
        const uint32_t id = out.fileId;
        out = CappedTexture{};
        out.fileId = id;
        return false;
    }
}
