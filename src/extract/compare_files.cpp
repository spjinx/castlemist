/// @file
/// @brief Two files side by side (castlemist/extract/compare_files.h).

#include "castlemist/extract/compare_files.h"

#include <algorithm>
#include <cstdio>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/entry_identity.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/format/sdk_image.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2_atex.hpp"
#include "internal.h"

namespace castlemist::extract {
namespace {

/// The texture in @p bytes, the largest mip.
bool read_picture(const std::vector<uint8_t>& bytes, ComparePicture& out) {
    const auto keep = [&](int w, int h, int mips, std::string format, std::vector<uint8_t> rgba) {
        if (w <= 0 || h <= 0 || rgba.size() < static_cast<size_t>(w) * h * 4) return false;
        out.width = w, out.height = h, out.mips = mips;
        out.format = std::move(format);
        out.rgba = std::make_shared<const std::vector<uint8_t>>(std::move(rgba));
        return true;
    };
    try {
        if (is_atex_family(bytes)) {
            const castlemist::atex::Texture t = castlemist::atex::parse(bytes.data(), bytes.size());
            castlemist::atex::Image im = castlemist::atex::decode(t, 0);
            return keep(im.width, im.height, static_cast<int>(t.mips.size()), t.fmt_name, std::move(im.rgba));
        }
        if (starts_with_magic(bytes, "DDS ")) {
            ModelTextureCPU t;
            return decode_dds_bytes(bytes, 0, t) && keep(t.width, t.height, t.mipCount, t.fmt, std::move(t.rgba));
        }
        if (castlemist::img::is_image(bytes.data(), bytes.size()))
            if (auto img = castlemist::img::decode(bytes.data(), bytes.size()))
                return keep(static_cast<int>(img->width), static_cast<int>(img->height), 1, img->format, std::move(img->rgba));
    } catch (const std::exception&) {
    }
    return false;
}

const char* view_word(CompareView v) {
    switch (v) {
    case CompareView::Model: return "a model";
    case CompareView::Picture: return "a texture";
    case CompareView::Fields: return "a structure file";
    default: return "another file";
    }
}

} // namespace

std::string count_words(uint64_t n) {
    std::string s = std::to_string(n);
    for (size_t i = s.size(); i > 3;) s.insert(i -= 3, 1, ',');
    return s;
}

std::string size_words(uint64_t bytes) {
    if (bytes < 10000) return count_words(bytes) + (bytes == 1 ? " byte" : " bytes");
    char text[48];
    if (bytes < 1000 * 1000) std::snprintf(text, sizeof text, "%.1f KB", static_cast<double>(bytes) / 1024);
    else std::snprintf(text, sizeof text, "%.1f MB", static_cast<double>(bytes) / (1024 * 1024));
    return text;
}

std::shared_ptr<const CompareSide> read_compare_side(Gw2Dat& dat, uint32_t base_id, const CompareReadOptions& options, std::string& error) {
    error.clear();
    const auto stopped = [&] { return options.stop && options.stop(); };
    if (!base_id || base_id > dat.mft_data_list.size()) {
        error = "There is no file " + std::to_string(base_id) + ".";
        return nullptr;
    }
    auto side = std::make_shared<CompareSide>();
    side->base_id = base_id;
    const std::vector<uint32_t> ids = get_by_file_id(dat, base_id);
    if (!ids.empty()) side->file_id = *std::ranges::min_element(ids);
    side->stored = dat.mft_data_list[base_id - 1].size;
    std::vector<uint8_t> raw;
    try {
        raw = decompress_by_index(dat, base_id - 1);
    } catch (const std::exception&) {
        raw.clear();
    }
    if (raw.empty()) {
        error = "File " + std::to_string(base_id) + (side->stored ? " could not be read." : " is empty.");
        return nullptr;
    }
    if (stopped()) return nullptr;
    const auto bytes = std::make_shared<const std::vector<uint8_t>>(std::move(raw));
    side->bytes = bytes;
    const auto tpl = castlemist::tpl::get_or_auto_load();
    const EntryIdentity id = identify_payload(*bytes, tpl.get());
    side->label = id.label;
    if (bytes->size() >= 12 && (*bytes)[0] == 'P' && (*bytes)[1] == 'F') {
        side->pack.assign(reinterpret_cast<const char*>(bytes->data()) + 8, 4);
        if (tpl) side->view = CompareView::Fields;
    }

    if (side->pack == "MODL" && id.input.geom && side->file_id) {
        ModelLoadOptions load;
        load.wantGame = options.for_view;
        load.decodeTextures = options.for_view;
        load.blendShapes = options.for_view;
        load.clothMeshes = options.for_view;
        load.parallel = true;
        load.stop = options.stop;
        side->model = load_model_by_fileid(dat, side->file_id, load);
        if (stopped()) return nullptr;
        if (side->model && !side->model->meshes.empty()) {
            ModelPrint print;
            if (!tpl || read_model_print(*bytes, *tpl, print) != GuessRead::Ok) print.meshes.clear();
            side->facts = model_facts(*side->model, std::move(print.meshes));
            side->view = CompareView::Model;
        } else {
            side->model.reset();
        }
    } else if (side->pack == "PIMG") {
        try {
            ExtractedEntry e = extract_entry(dat, base_id - 1);
            if (e.is_image && e.preview_dxgi_format == 28 && e.preview_pixels.size() >= size_t{e.preview_width} * e.preview_height * 4) {
                side->picture.width = static_cast<int>(e.preview_width);
                side->picture.height = static_cast<int>(e.preview_height);
                side->picture.mips = 1;
                side->picture.format = e.preview_format_label;
                side->picture.rgba = std::make_shared<const std::vector<uint8_t>>(std::move(e.stored_pixels.empty() ? e.preview_pixels : e.stored_pixels));
                side->view = CompareView::Picture;
            }
        } catch (const std::exception&) {
        }
    } else if (side->pack.empty() && read_picture(*bytes, side->picture)) {
        side->view = CompareView::Picture;
    }
    return side;
}

FileCompare compare_sides(const CompareSide& a, const CompareSide& b) {
    FileCompare c;
    c.same_file = a.base_id == b.base_id;
    c.same_bytes = c.same_file || *a.bytes == *b.bytes;
    c.fields = !a.pack.empty() && a.pack == b.pack && castlemist::tpl::get_or_auto_load() != nullptr;
    // A model with meshes and one without are both MODL: their fields can be compared.
    c.view = a.view == b.view && a.view != CompareView::Fields ? a.view : c.fields ? CompareView::Fields : CompareView::Bytes;
    c.same_kind = c.view != CompareView::Bytes || (a.view == CompareView::Bytes && b.view == CompareView::Bytes && a.label == b.label);

    const auto row = [&](const char* name, std::string l, std::string r) {
        const bool differs = l != r;
        c.facts.push_back({name, std::move(l), std::move(r), differs});
    };
    const auto numbers = [&](const char* name, uint64_t l, uint64_t r) { row(name, count_words(l), count_words(r)); };
    row("Kind", a.label, b.label);
    if (c.view == CompareView::Model) {
        const ModelFacts &x = a.facts, &y = b.facts;
        c.model = compare_models(x, y);
        numbers("Meshes", x.meshes, y.meshes);
        numbers("Vertices", x.vertices, y.vertices);
        numbers("Triangles", x.triangles, y.triangles);
        numbers("Materials", x.materials, y.materials);
        numbers("Textures", x.textures.size(), y.textures.size());
        numbers("Bones", x.bones.size(), y.bones.size());
        numbers("Clips", x.clips.size(), y.clips.size());
    } else if (c.view == CompareView::Picture) {
        const ComparePicture &x = a.picture, &y = b.picture;
        c.picture = compare_pictures(x, y);
        const auto size = [](const ComparePicture& p) { return std::to_string(p.width) + " \u00D7 " + std::to_string(p.height); };
        row("Picture size", size(x), size(y));
        row("Format", x.format, y.format);
        numbers("Mips", static_cast<uint64_t>(x.mips), static_cast<uint64_t>(y.mips));
    }
    row("Size", size_words(a.bytes->size()), size_words(b.bytes->size()));
    c.facts.back().differs = a.bytes->size() != b.bytes->size();
    if (c.facts.back().differs && c.facts.back().left == c.facts.back().right)
        c.facts.back().left = count_words(a.bytes->size()) + " bytes", c.facts.back().right = count_words(b.bytes->size()) + " bytes";
    row("In the archive", size_words(a.stored), size_words(b.stored));

    if (c.same_file) c.words = "Both sides are the same file";
    else if (c.same_bytes) c.words = "Same bytes";
    else if (c.model) c.words = model_words(*c.model);
    else if (c.picture) c.words = picture_words(a.picture, b.picture, *c.picture);
    else if (!c.same_kind)
        c.words = a.label != b.label ? "Two kinds of file: " + a.label + " and " + b.label
                                     : std::string("Two kinds of file: ") + view_word(a.view) + " and " + view_word(b.view);
    return c;
}

std::shared_ptr<StructCompare> compare_fields(const CompareSide& a, const CompareSide& b, std::string& error, CompareProgress* progress) {
    return compare_structs(a.bytes, b.bytes, castlemist::tpl::get_or_auto_load(), error, progress);
}

std::string field_words(const StructCompare& c) {
    const FieldDiff& r = c.root;
    const std::string part = c.too_big ? "In the first part of these large files, " : "";
    if (!r.differ) return part.empty() ? (c.bytes_differ ? "Same fields, other bytes between them" : "Same bytes") : part + "all fields are the same";
    if (c.unknown && c.unknown >= r.differ)
        return part + (r.differ == 1 ? "1 part differs, but its fields are not known. See Bytes"
                                     : count_words(r.differ) + " parts differ, but their fields are not known. See Bytes");
    const std::string of = count_words(r.differ) + " of " + count_words(r.fields);
    return part + of + (r.fields == 1 ? " field" : " fields") + (r.differ == 1 ? " differs" : " differ");
}

std::string byte_words(const ByteCompare& c) {
    if (c.same) return "Same bytes";
    std::string out = c.cut ? "More than " + count_words(c.changes.size()) + " places differ"
                            : count_words(c.changes.size()) + (c.changes.size() == 1 ? " place differs" : " places differ");
    std::string parts;
    const auto add = [&](size_t n, const char* what) {
        if (n) parts += (parts.empty() ? ": " : ", ") + count_words(n) + (parts.empty() ? n == 1 ? " byte " : " bytes " : " ") + what;
    };
    add(c.differ, "changed");
    add(c.only_left, "only on the left");
    add(c.only_right, "only on the right");
    return out + parts;
}

} // namespace castlemist::extract
