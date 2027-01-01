/// @file
/// @brief The shell's Texture Gallery (ui/gallery.slint) over the classic gallery
///        (shell_popups.h): the cells on show, and their thumbnails as Slint images.

#include "drawn_side.h"
#include "shell_popups.h"

#include "shell_popups_util.h"

namespace castlemist::shell {

using namespace popup_util;
using P = cm::Popup;

namespace {

/// How many thumbnails are kept as Slint images (a 128 px one is 64 KiB): a few
/// screens of them, so scrolling back is instant.
constexpr size_t kThumbsKept = 900;

} // namespace

void Popups::create_gallery() {
    gallery_ = GalleryPopup::create();
    const auto& ui = *gallery_;
    ui->set_ctl(ctl_[static_cast<size_t>(P::Gallery)]);
    ui->set_cells(gallery_cells_);
    ui->on_chosen([this](int key, int index) {
        chosen(P::Gallery, key, index);
        gallery_dirty_ = true;
    });
    ui->on_cell_clicked([this](int pos, bool ctrl, bool shift) { gallery_click(pos, ctrl, shift); });
    ui->on_key([this](int key) {
        // On the loop's next turn: Ctrl+E opens the folder picker.
        later([this, key] {
            if (!cm::popup_open(P::Gallery) || key < 0 || key > 3) return;
            cm::gallery_key(static_cast<cm::GalleryKey>(key));
            refresh();
        });
    });
    ui->global<Theme>().on_rescaled([this] {
        later([this] {
            gallery_dirty_ = true;
            if (shown_[static_cast<size_t>(P::Gallery)] && cm::popup_open(P::Gallery)) refresh_gallery();
        });
    });
    ui->on_view_changed([this] {
        gallery_dirty_ = true;
        if (shown_[static_cast<size_t>(P::Gallery)] && cm::popup_open(P::Gallery)) refresh_gallery();
    });
}

int Popups::gallery_ready() const {
    int n = 0;
    for (size_t i = 0; i < gallery_cells_->row_count(); ++i) n += gallery_cells_->row_data(i)->state != 0 ? 1 : 0;
    return n;
}

void Popups::gallery_click(int pos, bool ctrl, bool shift) {
    if (pos < 0 || !cm::popup_open(P::Gallery)) return;
    // The classic click: the selection, and the texture opens in the preview pane.
    cm::gallery_click(static_cast<size_t>(pos), ctrl, shift);
    refresh();
}

slint::Image Popups::gallery_thumb(const cm::GalleryCell& c) {
    const int side = drawn_side(*gallery_, (*gallery_)->get_box());
    auto it = gallery_thumbs_.find(c.base_id);
    if (it != gallery_thumbs_.end() && it->second.side != side) {
        gallery_thumbs_.erase(it);
        it = gallery_thumbs_.end();
    }
    if (it == gallery_thumbs_.end()) {
        if (gallery_thumbs_.size() >= kThumbsKept) {
            // Drop the quarter used longest ago.
            std::vector<uint64_t> used;
            used.reserve(gallery_thumbs_.size());
            for (const auto& [id, t] : gallery_thumbs_) used.push_back(t.used);
            std::nth_element(used.begin(), used.begin() + static_cast<std::ptrdiff_t>(used.size() / 4), used.end());
            const uint64_t limit = used[used.size() / 4];
            for (auto e = gallery_thumbs_.begin(); e != gallery_thumbs_.end();)
                e = e->second.used < limit ? gallery_thumbs_.erase(e) : std::next(e);
        }
        const size_t bytes = static_cast<size_t>(std::max(0, c.width)) * static_cast<size_t>(std::max(0, c.height)) * 4;
        const auto fits = castlemist::ui::fit_picture(c.width, c.height, std::vector<uint8_t>(c.bgra, c.bgra + bytes), side, side);
        it = gallery_thumbs_.emplace(c.base_id, Thumb{image_of(fits.px.data(), fits.w, fits.h, true), 0, side}).first;
    }
    it->second.used = ++gallery_clock_;
    return it->second.image;
}

void Popups::refresh_gallery() {
    refresh_controls(P::Gallery);
    const auto& ui = *gallery_;
    const size_t count = cm::gallery_count();
    const int cols = std::max(1, ui->get_cols());
    const int rows = std::max(1, ui->get_rows_visible());
    if (const uint64_t stamp = cm::gallery_list_stamp(); stamp != gallery_list_stamp_) {
        gallery_list_stamp_ = stamp;
        gallery_dirty_ = true;
        ui->set_count(static_cast<int>(count));
        ui->set_empty_note(text_of(cm::gallery_empty_note()));
        // The list changed under the view: stay on the entry that was first on show.
        if (gallery_top_id_) ui->invoke_scroll_to_row(static_cast<int>(cm::gallery_kept_position(gallery_top_id_)) / cols);
    }
    if (const uint64_t stamp = cm::gallery_cell_stamp(); stamp != gallery_cell_stamp_) {
        gallery_cell_stamp_ = stamp;
        gallery_dirty_ = true;
    }
    const int first = std::max(0, ui->get_top_row()) * cols;
    if (first != gallery_first_ || cols != gallery_cols_ || rows != gallery_rows_) gallery_dirty_ = true;
    if (!gallery_dirty_) return;
    gallery_dirty_ = false;
    gallery_first_ = first;
    gallery_cols_ = cols;
    gallery_rows_ = rows;

    const size_t shown = static_cast<size_t>(rows) * static_cast<size_t>(cols);
    cm::gallery_want(static_cast<size_t>(first), shown);
    std::vector<TgCell> cells;
    cells.reserve(shown);
    uint32_t top_id = 0;
    for (size_t pos = static_cast<size_t>(first); pos < count && pos < static_cast<size_t>(first) + shown; ++pos) {
        const cm::GalleryCell c = cm::gallery_cell(pos);
        if (!top_id) top_id = c.base_id;
        TgCell t{};
        t.pos = static_cast<int>(pos);
        t.id = ss(std::to_string(c.base_id));
        t.size = text_of(c.size);
        t.format = text_of(c.format);
        t.selected = c.selected;
        t.anchor = c.anchor;
        t.state = c.thumb;
        if (c.thumb == 1 && c.bgra) {
            t.thumb = gallery_thumb(c);
            t.tw = c.width;
            t.th = c.height;
        } else if (c.thumb == 1) {
            t.state = 0;
        }
        cells.push_back(std::move(t));
    }
    gallery_top_id_ = top_id;
    sync(*gallery_cells_, cells);
}

} // namespace castlemist::shell
