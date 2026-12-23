/// @file
/// @brief The shell's font viewers (shell_font.h): the FontView global's data and
///        callbacks, and the worker that reads the documents and draws them.

#include "shell_font.h"

#include "image_view.h"
#include "shell_app.h"
#include "shell_pane_viewers.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_tools.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string_view>

namespace castlemist::shell {

namespace fontfmt = castlemist::format::font;

namespace {

using std::chrono::milliseconds;

const char kSep[] = "  \xC2\xB7  ";
const float kSizes[] = {14, 20, 28, 40, 64};
const char kSample[] = "The quick brown fox jumps over the lazy dog 0123456789";

slint::SharedString ss(const std::string& s) { return slint::SharedString(std::string_view(s)); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

slint::Image image_of(const cm::ImagePixels& p) {
    if (!p.valid()) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.width), static_cast<uint32_t>(p.height));
    static_assert(sizeof(slint::Rgba8Pixel) == 4, "RGBA8 pixels are four bytes");
    std::memcpy(buf.begin(), p.rgba->data(), static_cast<size_t>(p.width) * static_cast<size_t>(p.height) * 4);
    return slint::Image(buf);
}

std::string upper_first(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

std::wstring page_file_name(uint32_t base, size_t page, size_t pages) {
    wchar_t b[64];
    if (pages > 1) std::swprintf(b, 64, L"glyphs-%u-page-%03u.png", base, static_cast<unsigned>(page + 1));
    else std::swprintf(b, 64, L"glyphs-%u.png", base);
    return b;
}

} // namespace

struct FontViewer::Doc {
    cm::FontDoc kind = cm::FontDoc::None;
    uint32_t base = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    std::string error;
    // An outline font.
    cm::FontOpened font;
    // The font table; for a glyph file, the archive's table when it has one.
    fontfmt::AfntTable table;
    uint32_t table_base = 0;
    // A glyph file.
    std::shared_ptr<const fontfmt::GlyphFile> glyphs;
    cm::GlyphPaging paging;
    cm::GlyphPlace place;
    bool all_zero = false;
};

FontViewer::FontViewer(App& app) : app_(app), sample_(kSample) {
    if (app_.pane_viewers) image_slot_ = app_.pane_viewers->images().add();
    worker_ = std::thread([this] { run(); });
    wire();
}

FontViewer::~FontViewer() { shutdown(); }

void FontViewer::shutdown() {
    alive_.reset();
    ++want_doc_;
    ++want_lines_;
    ++want_grid_;
    ++want_page_;
    rest_.stop();
    {
        std::lock_guard<std::mutex> lock(m_);
        quit_ = true;
        jobs_.clear();
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    doc_.reset();
}

void FontViewer::wire() {
    const auto& v = app_.ui->global<FontView>();
    v.set_samples(samples_);
    v.set_fonts(fonts_);
    v.set_slots(slots_);
    v.set_image_slot(std::max(0, image_slot_));
    v.set_sample(ss(sample_));
    v.on_sample_edited([this](slint::SharedString t) { set_sample(str(t)); });
    v.on_view_width([this](float w) { set_view_width(w); });
    v.on_grid_step([this](int step) { grid_step(step); });
    v.on_font_clicked([this](int i) { pick_font(i); });
    v.on_slot_open([this](int i) { open_slot(i); });
    v.on_page_step([this](int step) { page_step(step); });
    v.on_save_page([this] { save_page(); });
    v.on_save_all([this] { save_all(); });
    v.on_open_table([this] { open_table(); });
}

void FontViewer::post(std::function<void()> work, std::function<void()> failed) {
    const std::weak_ptr<bool> alive = alive_;
    auto job = [alive, work = std::move(work), failed = std::move(failed)]() mutable {
        try {
            work();
        } catch (...) {
            slint::invoke_from_event_loop([alive, failed = std::move(failed)] {
                if (!alive.expired()) failed();
            });
        }
    };
    {
        std::lock_guard<std::mutex> lock(m_);
        if (quit_) return;
        jobs_.push_back(std::move(job));
    }
    cv_.notify_one();
}

void FontViewer::run() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [this] { return quit_ || !jobs_.empty(); });
            if (quit_) return;
            job = std::move(jobs_.front());
            jobs_.pop_front();
            ++in_hand_;
        }
        job();
        job = nullptr;   // what it held (a font) goes before the worker counts as idle
        std::lock_guard<std::mutex> lock(m_);
        --in_hand_;
    }
}

bool FontViewer::settled() const {
    std::lock_guard<std::mutex> lock(m_);
    return !loading_ && busy_ == 0 && !saving_ && in_hand_ == 0 && jobs_.empty();
}

cm::FontDoc FontViewer::kind() const { return doc_ ? doc_->kind : cm::FontDoc::None; }
std::string FontViewer::error() const { return str(app_.ui->global<FontView>().get_error()); }
float FontViewer::scale() const { return std::clamp(app_.ui->window().scale_factor(), 1.0f, 4.0f); }

void FontViewer::entry_opened() {
    if (doc_ || loading_ || !error().empty()) close();
}

void FontViewer::close() {
    want_doc_.store(++doc_gen_);
    want_lines_.store(++lines_gen_);
    want_grid_.store(++grid_gen_);
    want_page_.store(++page_gen_);
    doc_.reset();   // the font goes with it (a drawing still in hand keeps it until it ends)
    loading_ = false;
    busy_ = 0;
    grid_page_ = 0;
    font_ = -1;
    page_ = 0;
    rest_.stop();
    samples_->clear();
    fonts_->clear();
    slots_->clear();
    slot_bases_.clear();
    const auto& v = app_.ui->global<FontView>();
    v.set_loading(false);
    v.set_error("");
    v.set_kind(0);
    v.set_title("");
    v.set_tag("");
    v.set_summary("");
    v.set_detail("");
    v.set_sample_note("");
    v.set_grid_glyphs({});
    v.set_grid_frame({});
    v.set_grid_width(0);
    v.set_grid_height(0);
    v.set_grid_label("");
    v.set_grid_page(0);
    v.set_grid_pages(0);
    v.set_current_font(-1);
    v.set_font_title("");
    v.set_font_facts("");
    v.set_font_key("");
    v.set_used_by("");
    v.set_page_label("");
    v.set_page(0);
    v.set_pages(0);
    v.set_has_table(false);
    v.set_save_note("");
    if (app_.pane_viewers && image_used_) app_.pane_viewers->images().clear(image_slot_);
    image_used_ = false;
}

void FontViewer::entry_applied(uint32_t) {
    cm::FontDocEntry e = cm::font_doc_entry();
    if (e.kind == cm::FontDoc::None) {
        if (doc_ || loading_) close();
        return;
    }
    close();
    loading_ = true;
    const uint64_t gen = doc_gen_;
    const auto& v = app_.ui->global<FontView>();
    v.set_kind(static_cast<int>(e.kind));
    v.set_loading(true);

    const std::weak_ptr<bool> alive = alive_;
    post([this, alive, gen, e = std::move(e)]() mutable {
        if (gen != want_doc_.load()) return;
        auto doc = std::make_shared<Doc>();
        doc->kind = e.kind;
        doc->base = e.base;
        doc->bytes = e.bytes;
        const uint8_t* d = e.bytes->data();
        const size_t n = e.bytes->size();
        if (e.kind == cm::FontDoc::Outline) {
            doc->font = cm::font_open(d, n);
            if (!doc->font.font) doc->error = doc->font.error;
        } else if (e.kind == cm::FontDoc::Table) {
            doc->table = fontfmt::read_afnt(d, n);
            if (!doc->table.ok) doc->error = doc->table.error;
        } else {
            doc->glyphs = e.glyphs ? e.glyphs : std::make_shared<const fontfmt::GlyphFile>(fontfmt::read_glyph_file(d, n));
            if (!doc->glyphs->ok) doc->error = doc->glyphs->error;
            if (doc->glyphs->ok) {
                doc->paging = cm::glyph_paging(*doc->glyphs);
                doc->all_zero = std::all_of(d, d + n, [](uint8_t b) { return b == 0; });
            }
        }
        if (gen != want_doc_.load()) return;
        slint::invoke_from_event_loop([this, alive, gen, doc = std::move(doc)]() mutable {
            if (!alive.expired()) land_doc(gen, std::move(doc));
        });
    }, [this, gen] {
        if (gen != doc_gen_) return;
        loading_ = false;
        const auto& v = app_.ui->global<FontView>();
        v.set_error("The reader stopped while opening this file.");
        v.set_loading(false);
    });
}

void FontViewer::land_doc(uint64_t gen, std::shared_ptr<Doc> doc) {
    if (gen != doc_gen_) return;
    doc_ = std::move(doc);
    loading_ = false;
    const auto& v = app_.ui->global<FontView>();
    v.set_loading(false);
    v.set_error(ss(doc_->error));
    if (!doc_->error.empty()) return;

    switch (doc_->kind) {
        case cm::FontDoc::Outline: {
            v.set_title(ss(cm::font_title(doc_->font)));
            v.set_summary(ss(cm::font_summary(doc_->font)));
            v.set_detail(ss(cm::font_notice(doc_->font)));
            v.set_grid_pages(static_cast<int>(cm::font_grid_pages(doc_->font.info.chars.size())));
            draw_lines();
            draw_grid();
            break;
        }
        case cm::FontDoc::Table: {
            v.set_title("Bitmap font table");
            v.set_tag("AFNT");
            v.set_summary(ss(cm::font_table_summary(doc_->table)));
            v.set_detail("Each font has up to 13 character ranges. Each range is one glyph file. The table does not name its fonts.");
            std::vector<FontTableItem> items;
            items.reserve(doc_->table.fonts.size());
            for (size_t i = 0; i < doc_->table.fonts.size(); ++i) {
                const cm::FontTableRow r = cm::font_table_row(doc_->table, i);
                FontTableItem it{};
                it.name = ss(r.name);
                it.group = ss(r.group);
                it.cell = ss(r.cell);
                it.files = ss(r.files);
                items.push_back(std::move(it));
            }
            fonts_->set_vector(std::move(items));
            if (!doc_->table.fonts.empty()) {
                v.set_current_font(0);
                pick_font(0);
            }
            break;
        }
        case cm::FontDoc::Glyphs: {
            place_glyphs();
            v.set_pages(static_cast<int>(doc_->paging.pages));
            show_page();
            break;
        }
        default: break;
    }
}

// ---------------------------------------------------------- outline fonts --

void FontViewer::set_sample(const std::string& text) {
    if (text == sample_) return;
    sample_ = text;
    draw_lines();
}

void FontViewer::set_view_width(float width) {
    if (width == view_w_) return;
    view_w_ = width;
    if (!doc_ || doc_->kind != cm::FontDoc::Outline) return;
    // Once the pane rests: a drag of the splitter does not draw at every step.
    rest_.start(slint::TimerMode::SingleShot, milliseconds(90), [this] {
        draw_lines();
        draw_grid();
    });
}

void FontViewer::grid_step(int step) {
    if (!doc_ || doc_->kind != cm::FontDoc::Outline) return;
    const size_t pages = cm::font_grid_pages(doc_->font.info.chars.size());
    if (pages == 0) return;
    const size_t next = step < 0 ? (grid_page_ > 0 ? grid_page_ - 1 : 0) : std::min(pages - 1, grid_page_ + 1);
    if (next == grid_page_) return;
    grid_page_ = next;
    draw_grid();
}

void FontViewer::draw_lines() {
    if (!doc_ || doc_->kind != cm::FontDoc::Outline || !doc_->font.font) return;
    const uint64_t gen = ++lines_gen_, asked = doc_gen_;
    want_lines_.store(gen);
    ++busy_;
    const float s = scale();
    // The room beside the size labels (font.slint OutlineDoc's paddings).
    const float room = (view_w_ > 0 ? view_w_ : 640.0f) - 16 - 28 - 32;
    const int max_width = static_cast<int>(std::max(64.0f, room) * s);
    const std::weak_ptr<bool> alive = alive_;
    std::shared_ptr<const Doc> doc = doc_;
    post([this, alive, gen, asked, doc, s, max_width, text = sample_] {
        struct Line {
            float size = 0;
            cm::ImagePixels pixels;
        };
        auto lines = std::make_shared<std::vector<Line>>();
        auto missing = std::make_shared<int>(0);
        if (gen == want_lines_.load()) {
            const std::u32string chars = cm::font_text_chars(text);
            for (float size : kSizes) {
                Line line;
                line.size = size;
                int none = 0;
                if (!cm::font_draw_line(*doc->font.font, chars, size * s, max_width, line.pixels, &none)) break;
                *missing = none;
                lines->push_back(std::move(line));
            }
        }
        slint::invoke_from_event_loop([this, alive, gen, asked, lines, missing, s] {
            if (alive.expired()) return;
            if (asked == doc_gen_) --busy_;   // close() starts the count again
            if (gen != lines_gen_) return;
            std::vector<FontSampleItem> items;
            for (const auto& line : *lines) {
                FontSampleItem it{};
                char b[16];
                std::snprintf(b, sizeof b, "%d", static_cast<int>(line.size));
                it.size = b;
                it.picture = image_of(line.pixels);
                it.width = static_cast<float>(line.pixels.width) / s;
                it.height = static_cast<float>(line.pixels.height) / s;
                items.push_back(std::move(it));
            }
            samples_->set_vector(std::move(items));
            const auto& v = app_.ui->global<FontView>();
            v.set_sample_note(ss(*missing == 0 ? std::string()
                                 : *missing == 1 ? std::string("1 character is not in this font. It is shown as an empty box.")
                                                 : std::to_string(*missing) + " characters are not in this font. They are shown as empty boxes."));
        });
    }, [this, asked] {
        if (asked == doc_gen_) --busy_;
    });
}

void FontViewer::draw_grid() {
    if (!doc_ || doc_->kind != cm::FontDoc::Outline || !doc_->font.font) return;
    const uint64_t gen = ++grid_gen_, asked = doc_gen_;
    want_grid_.store(gen);
    ++busy_;
    const float s = scale();
    const size_t total = doc_->font.info.chars.size();
    const size_t first = std::min(total, grid_page_ * cm::kFontGridPage);
    const size_t count = std::min(cm::kFontGridPage, total - first);
    const float room = (view_w_ > 0 ? view_w_ : 640.0f) - 16 - 28;
    const cm::FontGrid grid = cm::font_grid_layout(count, static_cast<int>(std::max(64.0f, room) * s), s);
    const auto& v = app_.ui->global<FontView>();
    v.set_grid_page(static_cast<int>(grid_page_));
    v.set_grid_label(ss(total == 0 ? std::string("The font maps no characters.")
                        : total <= cm::kFontGridPage ? cm::font_count_label(total) + (total == 1 ? " character" : " characters")
                                                     : "Characters " + cm::font_count_label(first + 1) + " to " +
                                                           cm::font_count_label(first + count) + " of " + cm::font_count_label(total)));
    const std::weak_ptr<bool> alive = alive_;
    std::shared_ptr<const Doc> doc = doc_;
    post([this, alive, gen, asked, doc, s, grid, first, count] {
        auto glyphs = std::make_shared<cm::ImagePixels>();
        auto frame = std::make_shared<cm::ImagePixels>();
        if (gen == want_grid_.load() && count)
            cm::font_draw_grid(*doc->font.font, doc->font.info.chars.data() + first, count, grid, s, *glyphs, *frame);
        slint::invoke_from_event_loop([this, alive, gen, asked, glyphs, frame, s] {
            if (alive.expired()) return;
            if (asked == doc_gen_) --busy_;   // close() starts the count again
            if (gen != grid_gen_) return;
            const auto& v = app_.ui->global<FontView>();
            v.set_grid_glyphs(image_of(*glyphs));
            v.set_grid_frame(image_of(*frame));
            v.set_grid_width(static_cast<float>(glyphs->width) / s);
            v.set_grid_height(static_cast<float>(glyphs->height) / s);
        });
    }, [this, asked] {
        if (asked == doc_gen_) --busy_;
    });
}

// ------------------------------------------------------------- font table --

void FontViewer::pick_font(int index) {
    if (!doc_ || doc_->kind != cm::FontDoc::Table) return;
    if (index < 0 || static_cast<size_t>(index) >= doc_->table.fonts.size()) return;
    font_ = index;
    const fontfmt::AfntFont& f = doc_->table.fonts[static_cast<size_t>(index)];
    const cm::FontTableRow row = cm::font_table_row(doc_->table, static_cast<size_t>(index));
    const auto& v = app_.ui->global<FontView>();
    v.set_font_title(ss(row.name));
    v.set_font_facts(ss(row.group + kSep + "cell " + row.cell + " pixels"));
    v.set_font_key(ss(row.files + kSep + "style " + row.key));
    std::vector<FontSlotItem> items;
    slot_bases_.clear();
    for (const cm::FontSlotRow& r : cm::font_slot_rows(f)) {
        const uint32_t base = r.file_id ? cm::base_of_file_id(r.file_id) : 0;
        FontSlotItem it{};
        it.range = ss(r.range);
        it.codes = ss(r.codes);
        it.count = ss(r.count);
        it.file = ss(r.file_id == 0 ? std::string("no file") : base ? "file " + std::to_string(r.file_id) : "file " + std::to_string(r.file_id) + " is missing");
        it.has_file = base != 0;
        items.push_back(std::move(it));
        slot_bases_.push_back(base);
    }
    slots_->set_vector(std::move(items));
}

void FontViewer::open_slot(int slot) {
    if (slot < 0 || static_cast<size_t>(slot) >= slot_bases_.size()) return;
    const uint32_t base = slot_bases_[static_cast<size_t>(slot)];
    if (base) app_.open_base(base);   // this document closes with the entry
}

// ------------------------------------------------------------ glyph pages --

void FontViewer::catalog_changed(bool failed) {
    catalog_failed_ = failed;
    // A glyph file opened before the file list was read (from the command line, at
    // startup) could not find the font table then: look again.
    if (!doc_ || doc_->kind != cm::FontDoc::Glyphs || !doc_->error.empty() || doc_->table_base != 0) return;
    place_glyphs();
    app_.ui->global<FontView>().set_page_label(
        ss(cm::glyph_page_label(doc_->place, doc_->paging, doc_->glyphs->glyphs.size(), page_)));
}

// A glyph file says nothing of itself: the archive's font table says which range it
// holds and which fonts use it. The table is a few kilobytes, read here on the UI
// thread. It is found through the catalogue, which needs the index: until that is
// read, the card says so instead of "no font".
void FontViewer::place_glyphs() {
    if (!doc_ || doc_->kind != cm::FontDoc::Glyphs || !doc_->glyphs || !doc_->glyphs->ok) return;
    enum { Found, Waiting, NoIndex, NoTable, BadTable } state = Found;
    fontfmt::AfntUse use;
    doc_->table = {};
    doc_->table_base = 0;
    if (!app_.cat || !app_.cat->indexed) {
        state = app_.catalog_loading || (!app_.cat && !catalog_failed_) ? Waiting : NoIndex;
    } else {
        const uint32_t row = app_.cat->first_row_of_kind(cm::Kind::FontTable);
        if (row >= app_.cat->rows()) {
            state = NoTable;
        } else {
            const uint32_t table_base = app_.cat->base_id[row];
            const std::vector<uint8_t> bytes = cm::font_read_entry(table_base);
            doc_->table = fontfmt::read_afnt(bytes.data(), bytes.size());
            if (!doc_->table.ok) {
                state = BadTable;
            } else {
                doc_->table_base = table_base;
                for (uint32_t id : cm::file_ids_of_base(doc_->base)) {
                    const fontfmt::AfntUse u = fontfmt::afnt_use_of(doc_->table, id);
                    use.slots.insert(use.slots.end(), u.slots.begin(), u.slots.end());
                    use.fonts.insert(use.fonts.end(), u.fonts.begin(), u.fonts.end());
                }
                for (auto* list : {&use.slots, &use.fonts}) {
                    std::sort(list->begin(), list->end());
                    list->erase(std::unique(list->begin(), list->end()), list->end());
                }
                use.slot = use.slots.size() == 1 ? use.slots[0] : -1;
            }
        }
    }
    doc_->place = cm::glyph_place(*doc_->glyphs, use);
    const cm::GlyphPlace& place = doc_->place;

    const auto& v = app_.ui->global<FontView>();
    v.set_title(ss(place.slot >= 0 ? cm::glyph_range_name(place) : std::string("Bitmap font glyphs")));
    v.set_tag(ss(cm::glyph_range_codes(place)));
    std::string summary = cm::glyph_file_summary(*doc_->glyphs);
    if (doc_->paging.pages > 1)
        summary += kSep + std::string("pages of ") + std::to_string(doc_->paging.cols) + " \xC3\x97 " + std::to_string(doc_->paging.rows);
    v.set_summary(ss(summary));
    v.set_detail(ss(doc_->all_zero ? std::string("This file is empty: all its bytes are zero.")
                    : place.slot < 0 ? "The range is not certain. It is one of: " + cm::glyph_range_name(place) + "."
                    : !place.from_table ? std::string("Range found by counting the glyphs.")
                                        : std::string()));
    const std::string used = cm::glyph_fonts_label(place);
    v.set_used_by(ss(!used.empty() ? upper_first(used) + "."
                     : state == Found ? std::string("No font uses this file.")
                     : state == Waiting ? std::string("Still reading the file list. The fonts that use this file will show here.")
                     : state == NoIndex ? std::string("Build the index to see which fonts use this file.")
                     : state == NoTable ? std::string("This archive has no font table.")
                                        : std::string("The font table did not read.")));
    v.set_has_table(doc_->table_base != 0);
}

void FontViewer::page_step(int step) {
    if (!doc_ || doc_->kind != cm::FontDoc::Glyphs || doc_->paging.pages == 0) return;
    const size_t last = doc_->paging.pages - 1;
    const size_t next = step <= -2 ? 0 : step >= 2 ? last : step < 0 ? (page_ > 0 ? page_ - 1 : 0) : std::min(last, page_ + 1);
    if (next == page_) return;
    page_ = next;
    show_page();
}

void FontViewer::show_page() {
    if (!doc_ || doc_->kind != cm::FontDoc::Glyphs || !doc_->glyphs || !doc_->glyphs->ok) return;
    const uint64_t gen = ++page_gen_, asked = doc_gen_;
    want_page_.store(gen);
    ++busy_;
    const auto& v = app_.ui->global<FontView>();
    v.set_page(static_cast<int>(page_));
    v.set_page_label(ss(cm::glyph_page_label(doc_->place, doc_->paging, doc_->glyphs->glyphs.size(), page_)));
    v.set_save_note("");
    const std::weak_ptr<bool> alive = alive_;
    std::shared_ptr<const Doc> doc = doc_;
    post([this, alive, gen, asked, doc, page = page_] {
        auto pixels = std::make_shared<cm::ImagePixels>();
        bool ok = false;
        // Only the newest page counts: holding Next does not draw every page passed.
        if (gen == want_page_.load())
            ok = cm::glyph_page_image(doc->bytes->data(), doc->bytes->size(), *doc->glyphs, doc->paging, page, *pixels);
        slint::invoke_from_event_loop([this, alive, gen, asked, pixels, ok] {
            if (alive.expired()) return;
            if (asked == doc_gen_) --busy_;   // close() starts the count again
            if (gen != page_gen_) return;
            if (!app_.pane_viewers) return;
            if (ok) app_.pane_viewers->images().set_pixels(image_slot_, std::move(*pixels));
            else app_.pane_viewers->images().clear(image_slot_, "This page did not draw.");
            image_used_ = true;
        });
    }, [this, asked] {
        if (asked == doc_gen_) --busy_;
    });
}

void FontViewer::save_page() {
    if (!doc_ || doc_->kind != cm::FontDoc::Glyphs || saving_) return;
    // The entry may change while the dialog is open: this page of this file is saved.
    const std::shared_ptr<const Doc> doc = doc_;
    const size_t page = page_;
    const uint64_t gen = doc_gen_;
    const auto path = cm::pick_save_file(app_.top, L"Save the glyph page", L"PNG image (*.png)\0*.png\0All files\0*.*\0", L"png",
                                         page_file_name(doc->base, page, doc->paging.pages));
    if (!path || saving_) return;
    saving_ = true;
    app_.ui->global<FontView>().set_saving(true);
    const std::weak_ptr<bool> alive = alive_;
    auto done = [this, gen](const std::string& why) {
        saving_ = false;
        app_.ui->global<FontView>().set_saving(false);
        if (gen != doc_gen_) return;
        app_.ui->global<FontView>().set_save_note(ss(why.empty() ? std::string("Saved the page.") : "The page was not saved: " + why + "."));
    };
    post([alive, doc, page, path = *path, done] {
        cm::ImagePixels pixels;
        std::string why;
        if (!cm::glyph_page_image(doc->bytes->data(), doc->bytes->size(), *doc->glyphs, doc->paging, page, pixels))
            why = "the page did not draw";
        else if (!cm::font_save_png(pixels, path, why) && why.empty())
            why = "the file could not be written";
        slint::invoke_from_event_loop([alive, done, why] {
            if (!alive.expired()) done(why);
        });
    }, [done] { done("the writer stopped"); });
}

void FontViewer::save_all() {
    if (!doc_ || doc_->kind != cm::FontDoc::Glyphs || saving_) return;
    const std::shared_ptr<const Doc> doc = doc_;
    const uint64_t gen = doc_gen_;
    const auto folder = cm::pick_folder(app_.top, L"The folder the pages are saved into:");
    if (!folder || saving_ || gen != doc_gen_) return;
    size_t there = 0;
    for (size_t page = 0; page < doc->paging.pages; ++page) {
        std::error_code ec;
        there += std::filesystem::exists(std::filesystem::path(*folder) / page_file_name(doc->base, page, doc->paging.pages), ec);
    }
    if (there && MessageBoxW(app_.top, (std::to_wstring(there) + L" of the pages are already in this folder. Replace them?").c_str(),
                             L"castlemist", MB_ICONQUESTION | MB_YESNO) != IDYES)
        return;
    if (saving_ || gen != doc_gen_) return;
    saving_ = true;
    const auto& v = app_.ui->global<FontView>();
    v.set_saving(true);
    v.set_save_note("Saving the pages.");
    const std::weak_ptr<bool> alive = alive_;
    auto done = [this, gen](size_t saved, const std::string& why) {
        saving_ = false;
        const auto& v = app_.ui->global<FontView>();
        v.set_saving(false);
        if (gen != doc_gen_) return;
        v.set_save_note(ss(why.empty() ? "Saved " + cm::font_count_label(saved) + (saved == 1 ? " page." : " pages.")
                                       : "Stopped after " + cm::font_count_label(saved) + (saved == 1 ? " page: " : " pages: ") + why + "."));
    };
    post([this, alive, gen, doc, folder = *folder, done] {
        size_t saved = 0;
        std::string why;
        for (size_t page = 0; page < doc->paging.pages; ++page) {
            if (gen != want_doc_.load()) {
                why = "another file was opened";
                break;
            }
            cm::ImagePixels pixels;
            if (!cm::glyph_page_image(doc->bytes->data(), doc->bytes->size(), *doc->glyphs, doc->paging, page, pixels)) {
                why = "a page did not draw";
                break;
            }
            std::wstring path = folder;
            if (!path.empty() && path.back() != L'\\' && path.back() != L'/') path += L'\\';
            path += page_file_name(doc->base, page, doc->paging.pages);
            if (!cm::font_save_png(pixels, path, why)) break;
            ++saved;
        }
        slint::invoke_from_event_loop([alive, done, saved, why] {
            if (!alive.expired()) done(saved, why);
        });
    }, [done] { done(0, "the writer stopped"); });
}

void FontViewer::open_table() {
    if (!doc_ || doc_->kind != cm::FontDoc::Glyphs || doc_->table_base == 0) return;
    app_.open_base(doc_->table_base);
}

} // namespace castlemist::shell
