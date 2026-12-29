/// @file
/// @brief One picture of an archive entry (detail/entry_picture.h).

#include "detail/entry_picture.h"

#include "detail/texture_gallery.h"

#include <fstream>
#include <memory>
#include <utility>
#include <vector>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ripper/thumbnail.h"

namespace castlemist::ui {

EntryPicture draw_entry_picture(Gw2Dat& dat, const MftData& entry, uint32_t file_id, bool model, int side) {
    EntryPicture out;
    if (model) {
        std::shared_ptr<ModelPreview> m;
        if (file_id) {
            ModelLoadOptions options;
            options.wantGame = false;
            options.resolveAnimImports = false;
            options.clothMeshes = true;
            m = load_model_by_fileid(dat, file_id, options);
        } else {
            m = extract_entry(dat.file_info.file_path, entry).model;
        }
        if (m && !m->meshes.empty()) {
            ripper::ThumbnailView view = ripper::three_quarter_top_view();
            view.frame_drawn = true;
            out.picture = ripper::render_thumbnail(*m, side, view);
        }
        return out;
    }
    std::ifstream file(dat.file_info.file_path, std::ios::binary);
    std::vector<uint8_t> bytes = gallery::read_whole(file, entry);
    if (const auto h = gallery::read_header(bytes.data(), bytes.size()); h.image)
        out.pixels = std::to_string(h.width) + " x " + std::to_string(h.height);
    gallery::Rgba img;
    if (!gallery::decode_image(std::move(bytes), side, img)) return out;
    gallery::Thumb t = gallery::make_thumb(img, side);
    out.picture = {t.width, t.height, std::move(t.bgra)};
    for (size_t i = 0; i + 3 < out.picture.px.size(); i += 4) std::swap(out.picture.px[i], out.picture.px[i + 2]);
    return out;
}

EntryPicture draw_file_picture(Gw2Dat& dat, uint32_t file_id, bool model, int side) {
    uint32_t base = 0, row = 0;
    if (!mft_row_of_file_id(dat, file_id, base, row)) return {};
    return draw_entry_picture(dat, dat.mft_data_list[row], file_id, model, side);
}

} // namespace castlemist::ui
