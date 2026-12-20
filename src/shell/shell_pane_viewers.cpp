/// @file
/// @brief The preview pane's own Slint viewers (shell_pane_viewers.h).

#include "shell_pane_viewers.h"

#include "image_view.h"
#include "shell_app.h"
#include "shell_win32.h"
#include "text_view.h"

#include "castlemist/ui/shell_image.h"
#include "castlemist/ui/shell_text.h"

namespace castlemist::shell {

PaneViewers::PaneViewers(App& app) : app_(app) {
    images_ = ImageHub::create(app_.ui);
    texts_ = TextHub::create(app_.ui);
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
    // does the same.
}

void PaneViewers::entry_applied(uint32_t /*base*/, int kind) {
    if (kind == 20) {
        cm::ImageEntry e = cm::image_entry();
        if (!e.decodable) {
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
        images_->set_note(kImageSlot, mips);
        image_on_ = true;
    } else if (image_on_) {
        images_->clear(kImageSlot);   // let go of the pixels
        image_on_ = false;
    }
    if (kind == 21) {
        cm::TextEntry e = cm::text_entry();
        if (e.raw) {
            texts_->set_bytes(kTextSlot, std::move(e.bytes));
        } else if (e.textpack) {
            // Every record under its own heading, resolved on the worker.
            cm::TextOptions o;
            o.detect = false;
            auto entry = std::make_shared<cm::TextEntry>(std::move(e));
            texts_->set_source(kTextSlot, [entry] {
                std::wstring s = cm::text_entry_listing(*entry);
                return s.empty() ? entry->summary : s;
            }, o);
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
}

void PaneViewers::apply_palette(bool dark) { images_->set_dark(dark); }

void PaneViewers::shutdown() {
    if (images_) images_->shutdown();
    if (texts_) texts_->shutdown();
}

bool PaneViewers::settled() const { return images_->settled() && texts_->settled(); }

} // namespace castlemist::shell
