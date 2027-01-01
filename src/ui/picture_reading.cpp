/// @file
/// @brief Reading the pictures Search by picture compares, without its window (castlemist/ui/shell_picture_search.h).

#include "castlemist/ui/shell_picture_search.h"

#include "detail/texture_gallery.h"

#include <algorithm>
#include <exception>
#include <fstream>

#include "castlemist/db/index_db.h"
#include "castlemist/format/sdk_image.h"

namespace castlemist::ui::shell {

using extract::PicturePixels;

namespace {

PicturePixels taken(gallery::Rgba&& r) { return {r.width, r.height, std::move(r.px)}; }

} // namespace

PicturePixels at_most(PicturePixels p, int side) {
    if (std::max(p.width, p.height) <= side) return p;
    return taken(gallery::shrunk({p.width, p.height, std::move(p.rgba)}, side));
}

extract::PictureDecoder picture_decoder() {
    return [](std::vector<uint8_t> bytes, int min_side, PicturePixels& out) {
        gallery::Rgba got;
        if (!gallery::decode_image(std::move(bytes), min_side, got)) return false;
        out = taken(std::move(got));
        return true;
    };
}

PicturePixels read_texture(const std::string& dat_path, const MftData& e, const extract::PictureDecoder& decode, int min_side) {
    PicturePixels p;
    try {
        std::ifstream file(dat_path, std::ios::binary);
        if (!decode(gallery::read_whole(file, e), min_side, p)) return {};
        // One that is see-through all over keeps something else there: its colours are the picture.
        bool seen = false;
        for (size_t i = 3; i < p.rgba.size() && !seen; i += 4) seen = p.rgba[i] != 0;
        for (size_t i = 3; i < p.rgba.size() && !seen; i += 4) p.rgba[i] = 255;
    } catch (const std::exception&) {
        return {};
    }
    return p;
}

PicturePixels read_picture(const std::vector<uint8_t>& file, std::string& error) {
    error.clear();
    try {
        std::optional<img::Image> im = file.empty() ? std::nullopt : img::decode(file.data(), file.size(), 16384);
        if (im && im->width && im->height) {
            bool seen = false;
            for (size_t i = 3; i < im->rgba.size() && !seen; i += 4) seen = im->rgba[i] != 0;
            for (size_t i = 3; i < im->rgba.size() && !seen; i += 4) im->rgba[i] = 255;   // a pasted one often has no alpha
            return at_most({static_cast<int>(im->width), static_cast<int>(im->height), std::move(im->rgba)}, kPictureKept);
        }
        error = "Castlemist cannot read this picture.";
    } catch (const std::bad_alloc&) {
        error = "There is not enough memory for this picture.";
    } catch (const std::exception&) {
        error = "Castlemist cannot read this picture.";
    }
    return {};
}

std::vector<uint32_t> indexed_pictures() {
    std::vector<uint32_t> out;
    db::load_magics({"texture", "dds", "png", "webp", "riff", "jpeg"}, [&](uint32_t base, const char*, const char*) { out.push_back(base); });
    return out;
}

} // namespace castlemist::ui::shell
