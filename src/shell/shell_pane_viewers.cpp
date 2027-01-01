/// @file
/// @brief The preview pane's own Slint viewers (shell_pane_viewers.h).

#include "shell_pane_viewers.h"

#include "image_view.h"
#include "shell_app.h"
#include "shell_textpack.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "text_view.h"

#include "castlemist/ui/shell_paged.h"
#include "castlemist/ui/shell_tools.h"

#include "castlemist/ui/shell_image.h"
#include "castlemist/ui/shell_map_pictures.h"
#include "castlemist/ui/shell_text.h"

namespace castlemist::shell {

PaneViewers::PaneViewers(App& app) : app_(app) {
    images_ = ImageHub::create(app_.ui);
    images_->on_save([this](int slot, float x, float y) { save_map(slot, x, y); });
    texts_ = TextHub::create(app_.ui);
    packs_ = TextPackPane::create(app_);
    texts_->set_copy([this](const std::string& utf8) {
        const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
        if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), w.data(), n);
        if (!w.empty()) copy_text(app_.top, w);
    });
}

PaneViewers::~PaneViewers() { shutdown(); }

void PaneViewers::entry_opened() {
    // The views keep the last entry until the next one is ready; the classic pane
    // does the same. A voice line playing stops.
    if (packs_) packs_->entry_opened();
}

void PaneViewers::entry_applied(uint32_t /*base*/, int kind) {
    if (kind == 20) {
        cm::ImageEntry e = cm::image_entry();
        image_base_ = e.base;
        if (e.paged) {
            // A map too large for one picture: the viewer loads its pages as it needs
            // them, on its own threads. Nothing of it is decoded here.
            images_->set_paged(kImageSlot, e.paged, e.dat_path);
        } else if (!e.decodable) {
            images_->clear(kImageSlot, "This image's format is shown by the classic view");
        } else {
            images_->set_image(kImageSlot, std::move(e.raw));
        }
        // The inspector's "512 x 512  |  10 mip levels": the corner already has the size.
        std::string mips(app_.ui->get_image_mips().data(), app_.ui->get_image_mips().size());
        const size_t bar = mips.rfind('|');
        if (bar != std::string::npos) {
            const size_t from = mips.find_first_not_of(' ', bar + 1);
            mips = from == std::string::npos ? std::string() : mips.substr(from);
        }
        image_mips_ = std::move(mips);
        image_on_ = true;
        names_changed();
    } else if (image_on_) {
        images_->clear(kImageSlot);   // let go of the pixels
        image_on_ = false;
    }
    bool pack = false;
    if (kind == 21) {
        cm::TextEntry e = cm::text_entry();
        if (e.raw) {
            texts_->set_bytes(kTextSlot, std::move(e.bytes));
        } else if (e.textpack) {
            // Its own view: lines a page at a time, read on that view's worker.
            pack = true;
            texts_->clear(kTextSlot);
            packs_->show(std::move(e.bytes), std::move(e.dat_path));
        } else {
            // Castlemist's own words about the file: plain, never coloured.
            cm::TextOptions o;
            o.detect = false;
            texts_->set_text(kTextSlot, std::move(e.summary), o);
        }
        text_on_ = true;
    } else if (text_on_) {
        texts_->clear(kTextSlot);
        text_on_ = false;
    }
    if (!pack) packs_->hide();
}

void PaneViewers::names_changed() {
    if (!image_on_) return;
    std::string note = image_mips_;
    // The header says what a map picture is. Here only that it is not known yet: once it is, the
    // picture is drawn again.
    if (app_.cat) {
        const auto row = app_.cat->row_of_base.find(image_base_);
        if (row != app_.cat->row_of_base.end() && app_.cat->kind_of_row(row->second) == cm::Kind::MapTiles)
            if (const std::string why = cm::map_pictures_status(); !why.empty()) note += (note.empty() ? "" : "  \xC2\xB7  ") + why;
    }
    images_->set_note(kImageSlot, note);
}

void PaneViewers::apply_palette(bool dark) { images_->set_dark(dark); }

void PaneViewers::save_map(int slot, float x, float y) {
    const auto map = images_->paged_map(slot);
    if (!map) return;
    // While a save runs the button reads "Cancel save".
    if (saving_->load()) {
        save_stop_->store(true);
        images_->set_save_state(save_name_ + ": stopping the save", true);
        return;
    }
    // Every size, with its pixels: the user picks, nothing is cut down unasked.
    const std::vector<cm::PagedExportSize> sizes = cm::paged_export_sizes(*map);
    std::vector<std::string> labels;
    for (const auto& s : sizes) labels.push_back(s.label() + (s.level == 0 ? "  (full size)" : ""));
    std::vector<const char*> items;
    for (const auto& l : labels) items.push_back(l.c_str());
    const POINT at = tool_to_screen(app_.top, app_.ui->window().scale_factor(), x, y);
    const int pick = pick_from_menu(app_.top, items, -1, at);
    if (pick < 0 || pick >= static_cast<int>(sizes.size())) return;
    const cm::PagedExportSize size = sizes[static_cast<size_t>(pick)];
    const uint32_t base = image_base_;
    const std::wstring name = L"map_" + std::to_wstring(base) + L"_" + std::to_wstring(size.width) + L"x" +
                              std::to_wstring(size.height) + L".png";
    const auto path = cm::pick_save_file(
        app_.top, size.parts() > 1 ? L"Save the map pictures (a row and column number is added to each name)" : L"Save the map picture",
        L"PNG picture (*.png)\0*.png\0All files\0*.*\0", L"png", name);
    // The menu and the dialog ran the loop: the pane may show something else by now.
    if (!path || images_->paged_map(slot) != map || saving_->load()) return;
    // The dialog asked about the one name it knows. The numbered parts are asked about here, once.
    if (const int there = cm::paged_export_existing(*path, size); there > 0) {
        const std::wstring q = std::to_wstring(there) + L" of the " + std::to_wstring(size.parts()) +
                               (there == 1 ? L" pictures is already in this folder. Replace it?"
                                           : L" pictures are already in this folder. Replace them?");
        if (MessageBoxW(app_.top, q.c_str(), L"castlemist", MB_ICONQUESTION | MB_YESNO) != IDYES) return;
        if (images_->paged_map(slot) != map || saving_->load()) return;
    }
    const std::string dat = images_->paged_dat_path(slot);
    if (save_thread_.joinable()) save_thread_.join();   // the one before: it has ended (saving_ is false)
    saving_->store(true);
    save_stop_->store(false);
    save_name_ = "map " + std::to_string(base);
    images_->set_save_state(save_name_ + (size.parts() > 1 ? ": saving picture 1 of " + std::to_string(size.parts()) : ": saving the picture"),
                            true);
    // The thread owns all it touches (the map, the names, the two flags), so shutdown
    // need not wait for a PNG it is encoding. Its words go to the hub, which keeps
    // them whatever the pane shows.
    std::weak_ptr<ImageHub> weak = images_;
    auto saving = saving_;
    auto stop = save_stop_;
    auto writing = save_writing_;
    auto gone = save_gone_;
    auto say = [weak, stop, gone](std::string text, bool still_saving) {
        if (gone->load() || (stop->load() && still_saving)) return;
        try {
            slint::invoke_from_event_loop([weak, text = std::move(text), still_saving] {
                if (auto h = weak.lock()) h->set_save_state(text, still_saving);
            });
        } catch (...) {
        }
    };
    save_thread_ = std::thread([map, dat, size, file = *path, saving, stop, writing, say, name = save_name_] {
        const int total = size.parts();
        const cm::PagedExportResult r = cm::paged_export(
            *map, dat, size, file,
            [&](int done, int) {
                if (done < total) say(name + ": saving picture " + std::to_string(done + 1) + " of " + std::to_string(total), true);
            },
            stop.get(), 0, writing.get());
        const std::string of = std::to_string(r.files) + " of " + std::to_string(total) + (total == 1 ? " picture" : " pictures");
        std::string text;
        if (r.ok) {
            text = total == 1 ? "saved the picture" : "saved " + std::to_string(r.files) + " pictures";
            if (r.pages_missing > 0) text += ", " + std::to_string(r.pages_missing) + (r.pages_missing == 1 ? " page" : " pages") + " could not be read";
        } else if (r.cancelled) {
            text = "save stopped, " + of + " written";
        } else {
            text = "not saved (" + of + " written): " + r.error;
        }
        saving->store(false);
        say(name + ": " + text, false);
    });
}

void PaneViewers::shutdown() {
    // A save is told to stop. Drawing a part stops within a page; only the PNG
    // encoding of the part in hand cannot be cut short (seconds for a large one), so
    // the window does not wait for that: the thread is left to end on its own. It
    // touches nothing of the app's, and a file is written whole or not at all. A file
    // being written gets longer, so no temporary file is left on a slow drive.
    save_gone_->store(true);
    save_stop_->store(true);
    if (save_thread_.joinable()) {
        for (int i = 0; saving_->load() && i < (save_writing_->load() ? 400 : 40); ++i) Sleep(25);
        if (saving_->load())
            save_thread_.detach();
        else
            save_thread_.join();
    }
    if (images_) images_->shutdown();
    if (texts_) texts_->shutdown();
    if (packs_) packs_->shutdown();
}

bool PaneViewers::settled() const { return images_->settled() && texts_->settled() && packs_->settled(); }

} // namespace castlemist::shell
