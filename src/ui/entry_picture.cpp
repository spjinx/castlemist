/// @file
/// @brief One picture of an archive entry (detail/entry_picture.h).

#include "detail/entry_picture.h"

#include "castlemist/ui/picture_side.h"

#include "detail/app_state.h"
#include "detail/texture_gallery.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <memory>
#include <utility>
#include <vector>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_map_pictures.h"

namespace castlemist::ui {
namespace {

constexpr size_t kTextShown = 1500;   // characters of a text file

// The first characters, ending on a whole one, without carriage returns.
std::string beginning(const std::wstring& w) {
    std::wstring head;
    for (wchar_t c : w) {
        if (head.size() >= kTextShown) break;
        if (c && c != L'\r') head += c == L'\t' ? L' ' : c;
    }
    const bool cut = head.size() >= kTextShown;
    if (!head.empty() && head.back() >= 0xD800 && head.back() < 0xDC00) head.pop_back();
    return wide_to_utf8(head) + (cut ? "..." : "");
}

} // namespace

EntryPicture draw_entry_picture(Gw2Dat& dat, const MftData& entry, uint32_t file_id, bool model, int side, ripper::ListHead head, bool ask_holes) {
    EntryPicture out;
    if (model) {
        std::shared_ptr<ModelPreview> m;
        if (file_id) {
            ModelLoadOptions options;
            options.wantGame = false;
            options.resolveAnimImports = false;
            options.clothMeshes = true;
            MaterialBlendWords words;
            if (ask_holes) options.blendWords = &words;
            m = load_model_by_fileid(dat, file_id, options);
        } else {
            m = extract_entry(dat.file_info.file_path, entry).model;
        }
        if (m && !m->meshes.empty()) out.picture = ripper::render_list_picture(*m, side, head);
        return out;
    }
    std::ifstream file(dat.file_info.file_path, std::ios::binary);
    std::vector<uint8_t> bytes = gallery::read_whole(file, entry);
    if (const auto h = gallery::read_header(bytes.data(), bytes.size()); h.image)
        out.pixels = std::to_string(h.width) + " x " + std::to_string(h.height);
    gallery::Rgba img;
    if (!gallery::decode_image(std::move(bytes), side, img)) return out;
    if (shell::map_picture_water(*castlemist::format::loaded_map_pictures(), {file_id})) castlemist::format::paint_map_water(img.px.data(), img.px.size() / 4);
    gallery::Thumb t = gallery::make_thumb(img, side);
    out.picture = {t.width, t.height, std::move(t.bgra)};
    for (size_t i = 0; i + 3 < out.picture.px.size(); i += 4) std::swap(out.picture.px[i], out.picture.px[i + 2]);
    return out;
}

EntryPicture draw_file_picture(Gw2Dat& dat, uint32_t file_id, bool model, int side, ripper::ListHead head, bool ask_holes) {
    uint32_t base = 0, row = 0;
    if (!mft_row_of_file_id(dat, file_id, base, row)) return {};
    return draw_entry_picture(dat, dat.mft_data_list[row], file_id, model, side, head, ask_holes);
}

ripper::ImageRgba draw_file_icon(Gw2Dat& dat, uint32_t file_id, int side) {
    uint32_t base = 0, row = 0;
    gallery::Rgba img;
    if (!mft_row_of_file_id(dat, file_id, base, row)) return {};
    std::ifstream file(dat.file_info.file_path, std::ios::binary);
    if (!gallery::decode_image(gallery::read_whole(file, dat.mft_data_list[row]), side, img)) return {};
    // One that is see-through all over keeps something else there: its colours are the picture.
    bool seen = false;
    for (size_t i = 3; i < img.px.size() && !seen; i += 4) seen = img.px[i] != 0;
    for (size_t i = 3; i < img.px.size() && !seen; i += 4) img.px[i] = 255;
    img = gallery::shrunk(img, side);
    return {img.width, img.height, std::move(img.px)};
}

ripper::ImageRgba fit_picture(int w, int h, std::vector<uint8_t> px, int box_w, int box_h) {
    const double k = w > 0 && h > 0 ? std::min(static_cast<double>(box_w) / w, static_cast<double>(box_h) / h) : 1;
    if (k >= 1) return {w, h, std::move(px)};
    gallery::Rgba img;
    img.width = w, img.height = h, img.px = std::move(px);
    img = gallery::shrunk(img, std::max(1, static_cast<int>(std::max(w, h) * k + 0.5)));
    return {img.width, img.height, std::move(img.px)};
}

EntryLook look_at_entry(Gw2Dat& dat, uint32_t row, bool sound) {
    EntryLook look;
    const ExtractedEntry e = extract_entry_indexed(dat.file_info.file_path, dat.mft_data_list[row], row);
    if (!sound) {
        look.text = beginning(e.text_preview);
        return look;
    }
    const auto clip = std::ranges::find_if(e.audio_clips, [](const AudioClipCPU& a) { return a.playable(); });
    const bool many = e.audio_clips.size() > 1;
    if (many) look.caption = shell::format_count(e.audio_clips.size()) + " sounds. ";
    if (clip == e.audio_clips.end() || !snd::decode(clip->data.data(), clip->data.size(), look.sound, size_t(1) << 25)) {
        look.caption += "This sound cannot be played here.";
        return look;
    }
    char length[32];
    std::snprintf(length, sizeof length, "%.1f seconds", look.sound.seconds());
    look.caption += (many ? "The first: " : "") + clip->codec + ", " + length;
    return look;
}

} // namespace castlemist::ui
