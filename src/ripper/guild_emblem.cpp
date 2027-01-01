/// @file
/// @brief Guild emblems (castlemist/ripper/guild_emblem.h).

#include "castlemist/ripper/guild_emblem.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <mutex>
#include <utility>

#include <nlohmann/json.hpp>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/content_objects.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/look.h"

namespace castlemist::ripper {

namespace {

constexpr uint32_t kEmblemImagesType = 18;
constexpr uint32_t kUsualPack = 25;     ///< from the root pack on, in the 2026-12 archive
constexpr uint32_t kMostImages = 4096;
constexpr uint32_t kMostFiles = 16;

/// A number out of a pack's content; nothing past its end.
template <typename T>
std::optional<T> at(std::span<const uint8_t> d, uint64_t pos) {
    if (pos > d.size() || d.size() - pos < sizeof(T)) return std::nullopt;
    T v;
    std::memcpy(&v, d.data() + pos, sizeof v);
    return v;
}

std::vector<uint8_t> read_file(Gw2Dat& dat, uint32_t file_id) {
    const uint32_t base = get_by_base_id(dat, file_id);
    if (base == 0 || base > dat.mft_data_list.size()) return {};
    try {
        return read_entry(dat.file_info.file_path, dat.mft_data_list[base - 1]);
    } catch (const std::exception&) {
        return {};
    }
}

uint8_t mix(uint8_t a, uint8_t b, uint8_t w) { return static_cast<uint8_t>((a * (255 - w) + b * w + 127) / 255); }

} // namespace

const std::array<uint8_t, 16> kEmblemBackgrounds{0x1d, 0x3b, 0x43, 0xc0, 0x4f, 0x3e, 0x50, 0x47, 0x99, 0x9a, 0xa8, 0xc9, 0xd7, 0x25, 0xde, 0x6f};
const std::array<uint8_t, 16> kEmblemForegrounds{0xeb, 0x7b, 0x03, 0xb7, 0x2c, 0x5c, 0xec, 0x40, 0x95, 0xba, 0x60, 0x31, 0x76, 0xc4, 0xeb, 0xc5};

std::vector<EmblemImage> read_emblem_images(std::span<const uint8_t> pack, std::span<const uint32_t> file_refs,
                                            const std::array<uint8_t, 16>& guid) {
    const std::span<const uint8_t> d = cschema::content_bytes(pack);
    for (auto from = d.begin();;) {
        const auto hit = std::search(from, d.end(), guid.begin(), guid.end());
        if (hit == d.end()) return {};
        from = hit + 1;
        const auto object = static_cast<uint64_t>(hit - d.begin());
        if (at<uint32_t>(d, object + 16) != kEmblemImagesType) continue;   // another object that names it
        const auto list = at<uint64_t>(d, object + 40);
        const auto count = at<uint32_t>(d, object + 48);
        if (!list || !count || *count > kMostImages || *list >= d.size()) return {};
        std::vector<EmblemImage> out;
        for (uint32_t i = 0; i < *count; ++i) {
            const uint64_t entry = *list + uint64_t{i} * 24;
            const auto files = at<uint64_t>(d, entry);
            const auto n = at<uint32_t>(d, entry + 8), id = at<uint32_t>(d, entry + 16);
            if (!files || !n || !id || *n > kMostFiles || *files >= d.size()) return {};
            EmblemImage image{*id, {}};
            for (uint32_t f = 0; f < *n; ++f) {
                const auto slot = at<uint32_t>(d, *files + uint64_t{f} * 8);
                if (!slot) return {};
                image.files.push_back(*slot < file_refs.size() ? file_refs[*slot] : 0);
            }
            out.push_back(std::move(image));
        }
        return out;
    }
}

EmblemLists load_emblem_lists(Gw2Dat& dat) {
    constexpr uint32_t root = cschema::CONTENT_ROOT_FILE_ID;
    const std::vector<uint32_t> refs = cschema::read_content_file_refs(read_file(dat, root));
    EmblemLists out;
    const auto look = [&](uint32_t n) {
        const std::vector<uint8_t> bytes = read_file(dat, root + n);
        if (cschema::content_bytes(bytes).empty()) return false;
        if (out.backgrounds.empty()) out.backgrounds = read_emblem_images(bytes, refs, kEmblemBackgrounds);
        if (out.foregrounds.empty()) out.foregrounds = read_emblem_images(bytes, refs, kEmblemForegrounds);
        return true;
    };
    if (refs.empty()) return out;
    look(kUsualPack);
    for (uint32_t n = 0; !out.complete() && look(n); ++n) {}
    return out;
}

std::vector<uint8_t> shrink_picture(const std::vector<uint8_t>& rgba, int from, int to) {
    if (from == to || to <= 0 || from % to != 0 || rgba.size() < static_cast<size_t>(from) * static_cast<size_t>(from) * 4) return rgba;
    const size_t k = static_cast<size_t>(from / to), wide = static_cast<size_t>(from), side = static_cast<size_t>(to);
    std::vector<uint8_t> out(side * side * 4);
    for (size_t y = 0; y < side; ++y)
        for (size_t x = 0; x < side; ++x) {
            uint32_t sum[3]{}, plain[3]{}, alpha = 0;
            for (size_t j = 0; j < k; ++j)
                for (size_t i = 0; i < k; ++i) {
                    const uint8_t* p = &rgba[((y * k + j) * wide + x * k + i) * 4];
                    for (size_t c = 0; c < 3; ++c) sum[c] += uint32_t{p[c]} * p[3], plain[c] += p[c];
                    alpha += p[3];
                }
            uint8_t* o = &out[(y * side + x) * 4];
            const auto n = static_cast<uint32_t>(k * k);
            // By alpha: what is clear has no color to give.
            for (size_t c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>(alpha ? sum[c] / alpha : plain[c] / n);
            o[3] = static_cast<uint8_t>(alpha / n);
        }
    return out;
}

bool load_emblem_layers(Gw2Dat& dat, const EmblemImage* background, const EmblemImage* foreground, int size, EmblemLayers& out) {
    out = {};
    out.size = size;
    const auto read = [&](uint32_t file, std::vector<uint8_t>& to) {
        ModelTextureCPU t;
        if (!file || !(size > 128 ? decode_texture_full(dat, file, t) : decode_texture_rgba(dat, file, t))) return false;
        if (t.width != t.height || t.width < size || t.width % size != 0) return false;
        to = shrink_picture(t.rgba, t.width, size);
        return to.size() == static_cast<size_t>(size) * static_cast<size_t>(size) * 4;
    };
    if (background && !background->files.empty() && !read(background->files.front(), out.background)) return false;
    if (!foreground || foreground->files.empty()) return true;
    if (!read(foreground->files.front(), out.picture)) return false;
    for (size_t i = 1; i < foreground->files.size(); ++i)
        if (!read(foreground->files[i], out.masks.emplace_back())) return false;
    return true;
}

ColorMatrix emblem_dye(const cmap::PaletteColor& color, bool lift) {
    if (color.materials.empty()) return dye_matrix({});
    cmap::ColorShift s = color.materials.front();
    if (lift) s.brightness = std::min(s.brightness + 0.2f * 128, 128.0f);
    return dye_matrix(to_dye_shift(s));
}

std::vector<uint8_t> draw_emblem(const EmblemLayers& layers, const std::array<ColorMatrix, 3>& dyes, uint8_t flips) {
    const auto n = static_cast<size_t>(std::max(layers.size, 0));
    const size_t bytes = n * n * 4;
    std::vector<uint8_t> out(bytes);
    const auto from = [n](size_t x, size_t y, bool fx, bool fy) { return ((fy ? n - 1 - y : y) * n + (fx ? n - 1 - x : x)) * 4; };
    if (bytes && layers.background.size() >= bytes)
        for (size_t y = 0; y < n; ++y)
            for (size_t x = 0; x < n; ++x) {
                const uint8_t* s = &layers.background[from(x, y, flips & kFlipBackgroundX, flips & kFlipBackgroundY)];
                const std::array<uint8_t, 3> c = apply_dye(dyes[0], {s[0], s[1], s[2]});
                uint8_t* o = &out[(y * n + x) * 4];
                std::copy(c.begin(), c.end(), o);
                o[3] = s[3];
            }
    if (!bytes || layers.picture.size() < bytes) return out;
    for (size_t y = 0; y < n; ++y)
        for (size_t x = 0; x < n; ++x) {
            const size_t at = from(x, y, flips & kFlipForegroundX, flips & kFlipForegroundY);
            const uint8_t* s = &layers.picture[at];
            uint8_t* o = &out[(y * n + x) * 4];
            for (size_t m = 0; m < layers.masks.size(); ++m) {
                if (layers.masks[m].size() < bytes) continue;
                const uint8_t w = layers.masks[m][at];
                if (!w) continue;
                std::array<uint8_t, 3> c{s[0], s[1], s[2]};
                if (m < 2) c = apply_dye(dyes[m + 1], c);   // a third mask shows the picture's own color
                for (size_t i = 0; i < 3; ++i) o[i] = mix(o[i], c[i], w);
            }
            if (s[3] >= 128) o[3] = s[3];
            else if (o[3] < 128) o[3] = static_cast<uint8_t>((255 - o[3]) * s[3] / 255 + o[3]);
        }
    return out;
}

std::shared_ptr<const std::vector<uint8_t>> emblem_picture(Gw2Dat& dat, const Emblem& e) {
    struct Kept {
        std::string dat;
        Emblem emblem;
        std::shared_ptr<const std::vector<uint8_t>> picture;
    };
    static std::mutex mutex;
    static std::vector<Kept> kept;
    static std::pair<std::string, EmblemLists> lists;
    constexpr size_t kMost = 8;
    if (!e.any()) return nullptr;
    const cmap::Palette* dyes = dye_palette();
    if (!dyes) return nullptr;
    const std::string of = dat.file_info.file_path + '|' + std::to_string(dat.mft_data_list.size());
    const std::lock_guard lock(mutex);
    for (const Kept& k : kept)
        if (k.dat == of && k.emblem == e) return k.picture;
    if (lists.first != of || !lists.second.complete()) lists = {of, load_emblem_lists(dat)};
    const auto find = [](const std::vector<EmblemImage>& in, uint32_t id) -> const EmblemImage* {
        const auto it = std::find_if(in.begin(), in.end(), [&](const EmblemImage& i) { return i.id == id; });
        return it == in.end() ? nullptr : &*it;
    };
    const EmblemImage* background = find(lists.second.backgrounds, e.background);
    const EmblemImage* foreground = find(lists.second.foregrounds, e.foreground);
    if ((e.background && !background) || (e.foreground && !foreground)) return nullptr;
    std::array<ColorMatrix, 3> colors;
    for (size_t i = 0; i < 3; ++i) {
        const auto it = std::find_if(dyes->colors.begin(), dyes->colors.end(), [&](const cmap::PaletteColor& c) { return c.id == e.colors[i]; });
        colors[i] = emblem_dye(it == dyes->colors.end() ? cmap::PaletteColor{} : *it);
    }
    EmblemLayers layers;
    if (!load_emblem_layers(dat, background, foreground, kEmblemSize, layers)) return nullptr;
    if (kept.size() >= kMost) kept.erase(kept.begin());
    kept.push_back({of, e, std::make_shared<const std::vector<uint8_t>>(draw_emblem(layers, colors, e.flips))});
    return kept.back().picture;
}

void solid_emblem(std::vector<uint8_t>& rgba) {
    for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = static_cast<uint8_t>(std::min(255, rgba[i] * 2));
}

void lay_on(std::vector<uint8_t>& rgba, std::array<uint8_t, 3> under) {
    for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
        for (size_t c = 0; c < 3; ++c) rgba[i + c] = mix(under[c], rgba[i + c], rgba[i + 3]);
        rgba[i + 3] = 255;
    }
}

bool put_emblem_on(ModelPreview& model, const std::vector<uint8_t>& rgba) {
    if (rgba.size() != static_cast<size_t>(kEmblemSize) * kEmblemSize * 4) return false;
    int texture = -1;
    for (GameMaterial& m : model.gameMaterials)
        for (GameSamplerCPU& s : m.samplers) {
            if (s.engineRole || !s.role.starts_with("emblem")) continue;
            if (texture < 0) texture = s.gameTex >= 0 && s.fileId == 0 ? s.gameTex : static_cast<int>(model.textures.size());
            s.gameTex = texture;
            s.global = 0;
            s.fileId = 0;   // ours, not the game's stand-in picture
        }
    if (texture < 0) return false;
    if (static_cast<size_t>(texture) == model.textures.size()) model.textures.emplace_back();
    ModelTextureCPU& t = model.textures[static_cast<size_t>(texture)];
    t.width = t.height = kEmblemSize;
    t.mipCount = 1;
    t.fmt = "RGBA8";
    t.channels = "RGBA";
    t.rgba = rgba;
    return true;
}

std::string guild_id_from_search(std::string_view json) {
    const nlohmann::json j = nlohmann::json::parse(json, nullptr, false);
    if (!j.is_array() || j.empty() || !j.front().is_string()) return {};
    const std::string id = j.front().get<std::string>();
    // It goes into the next address: only what a guild id is made of.
    return castlemist::character::is_guild_id(id) ? id : std::string();
}

} // namespace castlemist::ripper
