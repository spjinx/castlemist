/// @file
/// @brief The shell's web browser viewers (shell_web.h): the WebView global's data and
///        callbacks, the worker that reads documents and the entries picked in them.

#include "shell_web.h"

#include "image_view.h"
#include "shell_app.h"
#include "shell_pane_viewers.h"
#include "shown_text.h"
#include "text_view.h"

#include <algorithm>
#include <cstdio>
#include <string_view>

namespace castlemist::shell {

namespace web = castlemist::format::web;

namespace {

using std::chrono::milliseconds;

const char kSep[] = "  \xC2\xB7  ";

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

/// What a pick produces on the worker, for the UI thread to hand on.
struct Item {
    int view = 0;               ///< 0 message, 1 image, 2 text
    std::string title, facts, message;
    bool can_hex = true;
    cm::ImagePixels pixels;
    bool as_bytes = false;      ///< text from bytes of unknown encoding
    std::string text;
    std::wstring utf16;
    std::vector<uint8_t> bytes;
    cm::TextLang lang = cm::TextLang::Plain;
};

std::string plural(size_t n, const char* one, const char* many) { return cm::web_count_label(n) + " " + (n == 1 ? one : many); }

} // namespace

struct WebViewer::Doc {
    cm::WebDoc kind = cm::WebDoc::None;
    uint32_t base = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    web::IcuData icu;
    web::PakFile pak;
    web::V8Snapshot v8;
    web::SwfMovie swf;
    std::string swf_outline, swf_note;
    std::vector<cm::WebFact> swf_facts;
    std::vector<cm::WebChip> chips;
    std::string error;
};

class WebViewer::RowModel : public slint::Model<WebRowItem> {
public:
    size_t row_count() const override { return indices.size(); }
    std::optional<WebRowItem> row_data(size_t i) const override {
        if (i >= indices.size()) return std::nullopt;
        const cm::WebRow r = doc_->kind == cm::WebDoc::Icu ? cm::icu_row(doc_->icu, indices[i])
                                                          : cm::pak_row(doc_->pak, indices[i]);
        WebRowItem item{};
        item.name = ss(r.name);
        item.kind = ss(r.kind);
        item.size = ss(r.size);
        item.note = ss(r.note);
        item.muted = r.muted;
        return item;
    }
    void reset(std::shared_ptr<const Doc> doc, std::vector<size_t> rows = {}) {
        doc_ = std::move(doc);
        indices = std::move(rows);
        notify_reset();
    }
    std::vector<size_t> indices;

private:
    std::shared_ptr<const Doc> doc_;
};

namespace {

// ------------------------------------------------------------ the worker --

std::shared_ptr<WebViewer::Doc> read_doc(cm::WebDocEntry e, const std::function<bool()>& cancelled) {
    auto doc = std::make_shared<WebViewer::Doc>();
    doc->kind = e.kind;
    doc->base = e.base;
    doc->bytes = e.bytes;
    const uint8_t* d = e.bytes ? e.bytes->data() : nullptr;
    const size_t n = e.bytes ? e.bytes->size() : 0;
    switch (e.kind) {
        case cm::WebDoc::Icu:
            doc->icu = web::read_icu_common(d, n);
            if (doc->icu.ok) doc->chips = cm::icu_chips(doc->icu);
            else doc->error = doc->icu.error;
            break;
        case cm::WebDoc::Pak:
            doc->pak = web::read_pak(d, n);
            if (doc->pak.ok) {
                web::classify_pak(doc->pak, d, n, web::kMaxUnpacked, size_t(512) << 20, cancelled);
                if (!cancelled()) doc->chips = cm::pak_chips(doc->pak);
            } else doc->error = doc->pak.error;
            break;
        case cm::WebDoc::V8:
            doc->v8 = web::read_v8_snapshot(d, n);
            if (!doc->v8.ok) doc->error = doc->v8.error;
            break;
        case cm::WebDoc::Swf:
            doc->swf = web::read_swf(d, n);
            if (doc->swf.ok) {
                doc->swf_outline = cm::swf_outline(doc->swf);
                doc->swf_note = cm::swf_playback_note(doc->swf);
                doc->swf_facts = cm::swf_facts(doc->swf);
            } else doc->error = doc->swf.error;
            break;
        default: doc->error = "not a web browser file"; break;
    }
    return doc;
}

Item hex_item(Item it, const uint8_t* d, size_t n, const std::string& lead = {}) {
    it.view = 2;
    it.text = lead + cm::web_hex_dump(d, n);
    it.lang = cm::TextLang::Plain;
    return it;
}

Item icu_item(const WebViewer::Doc& doc, size_t index, bool hex) {
    Item it;
    const web::IcuEntry& e = doc.icu.entries[index];
    const uint8_t* d = doc.bytes->data() + e.offset;
    const size_t n = e.size;
    it.title = e.name;
    const std::string kind = web::icu_item_kind(e.name);
    const web::IcuHeader h = web::read_icu_header(d, n);
    it.facts = (kind.empty() ? std::string("data item") : kind) + kSep + cm::web_size_label(n);
    if (h.ok) {
        std::string fmt = h.data_format;
        for (char& c : fmt)
            if (c < 32 || c > 126) c = '.';
        it.facts += kSep + std::string("\"") + fmt + "\" " + web::icu_version_label(h.format_version);
    }
    if (hex) return hex_item(it, d, n);
    if (kind == "resource bundle") {
        web::IcuText t = web::icu_bundle_text(doc.icu, doc.bytes->data(), doc.bytes->size(), index);
        if (t.ok) {
            it.view = 2;
            it.facts += kSep + plural(t.nodes, "resource", "resources") + (t.uses_pool ? kSep + std::string("strings from pool.res") : "");
            it.text = std::move(t.text);
            if (t.truncated) it.text += "\n… cut short: the bundle is larger than this view shows\n";
            return it;
        }
        return hex_item(it, d, n, "This bundle did not decode: " + t.error + "\n\n");
    }
    // Rules, dictionaries, converters: binary tables ICU builds; their header, then hex.
    std::string lead;
    if (h.ok)
        lead = "ICU data item \"" + h.data_format + "\", format " + web::icu_version_label(h.format_version) + ", data " +
               web::icu_version_label(h.data_version) + ". Castlemist does not decode " + (kind.empty() ? "this kind" : kind) +
               "; its bytes follow.\n\n";
    return hex_item(it, d, n, lead);
}

Item pak_item(const WebViewer::Doc& doc, size_t index, bool hex) {
    Item it;
    const web::PakEntry& e = doc.pak.entries[index];
    it.title = "Resource " + std::to_string(e.id);
    const cm::WebRow row = cm::pak_row(doc.pak, index);
    it.facts = row.kind + kSep + row.size + (row.note.empty() ? "" : kSep + row.note);
    web::Unpacked u = web::pak_resource(doc.pak, doc.bytes->data(), doc.bytes->size(), index);
    if (!u.ok) {
        const web::PakEntry& t = e.alias_of >= 0 ? doc.pak.entries[static_cast<size_t>(e.alias_of)] : e;
        if (hex && uint64_t(t.offset) + t.stored <= doc.bytes->size())
            return hex_item(it, doc.bytes->data() + t.offset, t.stored, "Stored bytes (" + u.why + "):\n\n");
        it.view = 0;
        it.message = "This resource is not shown: " + u.why + ". Hex shows its stored bytes.";
        return it;
    }
    const uint8_t* d = u.bytes.data();
    const size_t n = u.bytes.size();
    if (hex) return hex_item(it, d, n);
    if (web::pak_kind_is_image(e.kind)) {
        std::string why;
        if (cm::web_decode_image(d, n, it.pixels, why)) {
            it.view = 1;
            return it;
        }
        return hex_item(it, d, n, "The image did not decode: " + why + "\n\n");
    }
    if (web::pak_kind_is_text(e.kind)) {
        it.view = 2;
        if (doc.pak.encoding == 2) {
            const bool be = n >= 2 && d[0] == 0xFE && d[1] == 0xFF;
            it.utf16.reserve(n / 2);
            for (size_t i = 0; i + 1 < n; i += 2) {
                const uint16_t code = be ? uint16_t(d[i] << 8 | d[i + 1])
                                         : uint16_t(d[i] | d[i + 1] << 8);
                it.utf16.push_back(static_cast<wchar_t>(code));
            }
        } else {
            it.as_bytes = true;
            it.bytes = std::move(u.bytes);
        }
        it.lang = cm::pak_text_lang(e.kind);
        return it;
    }
    if (e.kind == web::PakKind::Font) {
        std::string family, why;
        if (cm::font_sample_sheet(d, n, 1100, it.pixels, family, why)) {
            it.view = 1;
            it.facts += kSep + family;
            return it;
        }
        return hex_item(it, d, n, "The font did not load: " + why + "\n\n");
    }
    return hex_item(it, d, n, e.note.empty() ? std::string() : e.note + ".\n\n");
}

std::string icu_summary(const web::IcuData& icu) {
    return "ICU's Unicode tables for the in-game browser (Chromium Embedded Framework): each locale's names, number and "
           "date formats, collation and line-break rules, and character set converters." +
           std::string(kSep) + "format " + web::icu_version_label(icu.header.format_version) + kSep + "data " +
           web::icu_version_label(icu.header.data_version) + kSep + plural(icu.entries.size(), "item", "items");
}

std::string pak_summary(const web::PakFile& p) {
    size_t gz = 0, br = 0;
    for (const web::PakEntry& e : p.entries) {
        if (e.alias_of >= 0) continue;
        gz += e.packing == web::Packing::Gzip;
        br += e.packing == web::Packing::Brotli;
    }
    std::string s = "The browser's own pages, scripts, style sheets, images and strings, each under a number." + std::string(kSep) +
                    "version " + std::to_string(p.version) + kSep + web::pak_encoding_label(p.encoding) + " text" + kSep +
                    plural(p.resources, "resource", "resources");
    if (p.aliases) s += " + " + plural(p.aliases, "alias", "aliases");
    if (gz || br) {
        s += kSep;
        if (gz) s += cm::web_count_label(gz) + " gzip";
        if (gz && br) s += ", ";
        if (br) s += cm::web_count_label(br) + " brotli";
        s += "-packed";
    }
    return s;
}

} // namespace

// ------------------------------------------------------------- the viewer --

WebViewer::WebViewer(App& app) : app_(app), row_items_(std::make_shared<RowModel>()) {
    if (app_.pane_viewers) {
        image_slot_ = app_.pane_viewers->images().add();
        text_slot_ = app_.pane_viewers->texts().add();
    }
    worker_ = std::thread([this] { run(); });
    wire();
}

WebViewer::~WebViewer() { shutdown(); }

void WebViewer::shutdown() {
    alive_.reset();
    ++want_doc_;
    ++want_rows_;
    ++want_item_;
    rest_.stop();
    {
        std::lock_guard<std::mutex> lock(m_);
        quit_ = true;
        jobs_.clear();
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void WebViewer::wire() {
    const auto& v = app_.ui->global<WebView>();
    v.set_chips(chips_);
    v.set_rows(row_items_);
    v.set_facts(facts_);
    v.set_sections(sections_);
    v.set_image_slot(std::max(0, image_slot_));
    v.set_text_slot(std::max(0, text_slot_));
    v.on_chip_selected([this](int chip) { select_chip(chip); });
    v.on_chips_width([this](float width) {
        if (width == strip_w_) return;
        strip_w_ = width;
        layout_chips();
    });
    v.on_filter_edited([this](slint::SharedString t) { set_filter(str(t)); });
    v.on_row_clicked([this](int row) {
        rest_.stop();
        pick_row(row);
    });
    // By the keys: the entry shows once the selection rests, as the file list's does.
    v.on_row_moved([this](int row) {
        pending_row_ = row;
        rest_.start(slint::TimerMode::SingleShot, milliseconds(70), [this] {
            const int r = pending_row_;
            pending_row_ = -1;
            if (r >= 0) pick_row(r);
        });
    });
    v.on_hex_toggled([this] { toggle_hex(); });
}

void WebViewer::post(std::function<void()> work, std::function<void()> failed) {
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

void WebViewer::run() {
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
        std::lock_guard<std::mutex> lock(m_);
        --in_hand_;
    }
}

bool WebViewer::settled() const {
    std::lock_guard<std::mutex> lock(m_);
    return !loading_ && !item_busy_ && !rows_busy_ && in_hand_ == 0 && jobs_.empty();
}

cm::WebDoc WebViewer::kind() const { return doc_ ? doc_->kind : cm::WebDoc::None; }
size_t WebViewer::row_count() const { return row_items_->row_count(); }
std::string WebViewer::error() const { return str(app_.ui->global<WebView>().get_error()); }

void WebViewer::entry_opened() {
    if (doc_ || loading_ || !error().empty()) close();
}

void WebViewer::clear_item() {
    want_item_.store(++item_gen_);
    item_busy_ = false;
    const auto& v = app_.ui->global<WebView>();
    v.set_view(-1);
    v.set_item_title("");
    v.set_item_facts("");
    v.set_item_message("");
    v.set_item_loading(false);
    if (app_.pane_viewers) {
        if (image_used_) app_.pane_viewers->images().clear(image_slot_);
        if (text_used_) app_.pane_viewers->texts().clear(text_slot_);
    }
    image_used_ = text_used_ = false;
}

void WebViewer::close() {
    want_doc_.store(++doc_gen_);
    ++want_rows_;
    rows_busy_ = false;
    doc_.reset();
    row_items_->reset(nullptr);
    chips_->clear();
    facts_->clear();
    sections_->clear();
    loading_ = false;
    row_ = -1;
    rest_.stop();
    const auto& v = app_.ui->global<WebView>();
    v.set_loading(false);
    v.set_title("");
    v.set_error("");
    v.set_kind(0);
    clear_item();
}

void WebViewer::entry_applied(uint32_t) {
    cm::WebDocEntry e = cm::web_doc_entry();
    if (e.kind == cm::WebDoc::None) {
        if (doc_ || loading_) close();
        return;
    }
    close();
    loading_ = true;
    const uint64_t gen = doc_gen_;
    const auto& v = app_.ui->global<WebView>();
    v.set_kind(static_cast<int>(e.kind));
    v.set_loading(true);
    v.set_error("");
    v.set_title(ss(e.kind == cm::WebDoc::Icu ? "ICU data" : e.kind == cm::WebDoc::Pak ? "Chromium resource pack"
                   : e.kind == cm::WebDoc::V8 ? "V8 startup snapshot" : "Flash movie"));
    const std::weak_ptr<bool> alive = alive_;
    post([this, alive, gen, e = std::move(e)]() mutable {
        auto cancelled = [this, gen] { return gen != want_doc_.load(); };
        if (cancelled()) return;
        auto doc = read_doc(std::move(e), cancelled);
        if (cancelled()) return;
        slint::invoke_from_event_loop([this, alive, gen, doc = std::move(doc)]() mutable {
            if (!alive.expired()) land_doc(gen, std::move(doc));
        });
    }, [this, gen] {
        if (gen != doc_gen_) return;
        loading_ = false;
        const auto& v = app_.ui->global<WebView>();
        v.set_error("The reader stopped while opening this file.");
        v.set_loading(false);
    });
}

void WebViewer::land_doc(uint64_t gen, std::shared_ptr<Doc> doc) {
    if (gen != doc_gen_) return;
    doc_ = std::move(doc);
    loading_ = false;
    chip_ = 0;
    filter_.clear();
    hex_ = false;
    const auto& v = app_.ui->global<WebView>();
    v.set_loading(false);
    v.set_error(ss(doc_->error));
    v.set_chip(0);
    v.set_filter("");
    v.set_hex(false);
    v.set_current_row(-1);
    v.set_row_scroll_y(0);
    v.set_tag("");
    v.set_summary("");
    v.set_detail("");
    if (!doc_->error.empty()) return;

    switch (doc_->kind) {
        case cm::WebDoc::Icu: {
            v.set_tag(ss(doc_->icu.package));
            v.set_summary(ss(icu_summary(doc_->icu)));
            v.set_detail(ss(doc_->icu.header.copyright));
            v.set_filter_hint("Filter entries");
            v.set_col_name("Entry");
            v.set_wide_names(true);
            break;
        }
        case cm::WebDoc::Pak: {
            v.set_tag(ss("v" + std::to_string(doc_->pak.version)));
            v.set_summary(ss(pak_summary(doc_->pak)));
            bool brotli = false;
            for (const web::PakEntry& e : doc_->pak.entries) brotli |= e.packing == web::Packing::Brotli;
            v.set_detail(ss(brotli ? "Brotli: " + web::brotli_status() : std::string()));
            v.set_filter_hint("Resource id");
            v.set_col_name("Resource");
            v.set_wide_names(false);
            break;
        }
        case cm::WebDoc::V8: {
            const web::V8Snapshot& s = doc_->v8;
            v.set_tag(ss(s.version));
            for (const cm::WebFact& f : cm::v8_facts(s, doc_->bytes->size())) {
                WebFactItem it{};
                it.label = ss(f.label);
                it.value = ss(f.value);
                it.mono = f.mono;
                it.unproven = f.unproven;
                it.tip = ss(f.tip);
                facts_->push_back(it);
            }
            v.set_explain(ss(
                "V8, the JavaScript engine of the game's embedded Chromium, saves its ready-made start state here: "
                "compiled built-in functions and the objects every page begins with, written out as raw engine memory. "
                "Loading it makes a new page start faster. Only this exact V8 build can read it, and there is no text, "
                "image or script inside to show. Castlemist recomputes the checksum and finds V8's serialized-data magic "
                "at the start of every section listed below, so this layout was checked against the file rather than "
                "assumed. The section names are the ones V8 uses."));
            char magic[16];
            std::snprintf(magic, sizeof magic, "0x%08X", s.magic);
            v.set_sections_title(ss(s.sections.empty() ? std::string()
                                                       : "Sections (each starts with the magic " + std::string(magic) + ")"));
            const double total = double(std::max<size_t>(1, doc_->bytes->size()));
            for (const web::V8Section& sec : s.sections) {
                WebSectionItem it{};
                it.name = ss(sec.name);
                it.offset = ss("@ " + std::to_string(sec.offset));
                it.size = ss(cm::web_size_label(sec.size));
                it.share = static_cast<float>(sec.size / total);
                sections_->push_back(it);
            }
            return;
        }
        case cm::WebDoc::Swf: {
            const web::SwfMovie& m = doc_->swf;
            v.set_tag(ss("SWF " + std::to_string(m.version)));
            for (const cm::WebFact& f : doc_->swf_facts) {
                WebFactItem it{};
                it.label = ss(f.label);
                it.value = ss(f.value);
                it.mono = f.mono;
                it.unproven = f.unproven;
                it.tip = ss(f.tip);
                facts_->push_back(it);
            }
            v.set_explain(ss(doc_->swf_note));
            const int w = (m.xmax - m.xmin) / 20, h = (m.ymax - m.ymin) / 20;
            v.set_stage_known(w > 0 && h > 0);
            v.set_stage_aspect(h > 0 ? float(w) / float(h) : 1.3333f);
            const uint32_t bg = m.has_background ? m.background : 0xFFFFFF;
            const uint8_t r = uint8_t(bg >> 16), g = uint8_t(bg >> 8), b = uint8_t(bg);
            v.set_stage_color(slint::Color::from_rgb_uint8(r, g, b));
            const bool light = (r * 299 + g * 587 + b * 114) / 1000 > 140;
            v.set_stage_ink(light ? slint::Color::from_argb_uint8(160, 0, 0, 0) : slint::Color::from_argb_uint8(190, 255, 255, 255));
            char c[16];
            std::snprintf(c, sizeof c, "#%06X", bg);
            v.set_stage_label(ss(std::to_string(w) + " × " + std::to_string(h) + "  ·  " + c +
                                 (m.first_frame_placements == 0 ? "\nframe 1 places nothing" : "")));
            if (app_.pane_viewers && text_slot_ >= 0) {
                cm::TextOptions o;
                o.detect = false;
                app_.pane_viewers->texts().set_text(text_slot_, std::move(doc_->swf_outline), o);
                text_used_ = true;
            }
            return;
        }
        default: return;
    }
    // The list documents.
    chips_->clear();
    for (const cm::WebChip& c : doc_->chips) {
        WebChipItem it{};
        it.label = ss(c.label);
        it.count = ss(c.key < 0 ? std::string() : cm::web_count_label(c.count));
        chips_->push_back(it);
    }
    layout_chips();
    rebuild_rows(true);
}

void WebViewer::rebuild_rows(bool pick_first) {
    if (!doc_) return;
    const int key = doc_->chips[static_cast<size_t>(chip_)].key;
    rest_.stop();
    row_ = -1;
    clear_item();
    row_items_->reset(nullptr);
    const auto& v = app_.ui->global<WebView>();
    v.set_current_row(-1);
    v.set_row_scroll_y(0);
    v.set_count_label("Filtering...");
    rows_busy_ = true;
    const uint64_t gen = ++want_rows_;
    const std::weak_ptr<bool> alive = alive_;
    std::shared_ptr<const Doc> doc = doc_;
    post([this, alive, gen, doc, key, filter = filter_, pick_first] {
        if (gen != want_rows_.load()) return;
        const bool icu = doc->kind == cm::WebDoc::Icu;
        auto rows = icu ? cm::icu_filter(doc->icu, key, filter) : cm::pak_filter(doc->pak, key, filter);
        if (gen != want_rows_.load()) return;
        const size_t all = icu ? doc->icu.entries.size() : doc->pak.entries.size();
        const char* what = icu ? "entries" : "resources";
        const std::string count = cm::web_count_label(rows.size()) +
            (rows.size() == all ? "" : " of " + cm::web_count_label(all)) + " " + what;
        slint::invoke_from_event_loop([this, alive, gen, doc, rows = std::move(rows), count, pick_first]() mutable {
            if (alive.expired() || gen != want_rows_.load()) return;
            rows_busy_ = false;
            row_items_->reset(doc, std::move(rows));
            app_.ui->global<WebView>().set_count_label(ss(count));
            if (pick_first && row_count()) show_row(0);
        });
    }, [this, gen] {
        if (gen != want_rows_.load()) return;
        rows_busy_ = false;
        app_.ui->global<WebView>().set_count_label("The filter could not be applied.");
    });
}

void WebViewer::select_chip(int chip) {
    if (!doc_ || chip < 0 || static_cast<size_t>(chip) >= doc_->chips.size()) return;
    chip_ = chip;
    app_.ui->global<WebView>().set_chip(chip);
    rebuild_rows();
}

void WebViewer::set_filter(const std::string& text) {
    if (!doc_ || doc_->chips.empty() || filter_ == text) return;
    filter_ = text;
    rebuild_rows();
}

void WebViewer::toggle_hex() {
    hex_ = !hex_;
    app_.ui->global<WebView>().set_hex(hex_);
    show_item();
}

int WebViewer::row_of_id(uint32_t id) const {
    if (!doc_ || doc_->kind != cm::WebDoc::Pak) return -1;
    for (size_t r = 0; r < row_count(); ++r)
        if (doc_->pak.entries[row_items_->indices[r]].id == id) return static_cast<int>(r);
    return -1;
}

int WebViewer::row_of_name(const std::string& name) const {
    if (!doc_ || doc_->kind != cm::WebDoc::Icu) return -1;
    for (size_t r = 0; r < row_count(); ++r)
        if (doc_->icu.entries[row_items_->indices[r]].name == name) return static_cast<int>(r);
    return -1;
}

int WebViewer::find_row(const std::function<bool(const cm::WebRow&)>& pred) const {
    if (!doc_) return -1;
    for (size_t r = 0; r < row_count(); ++r) {
        const cm::WebRow row = doc_->kind == cm::WebDoc::Icu ? cm::icu_row(doc_->icu, row_items_->indices[r]) : cm::pak_row(doc_->pak, row_items_->indices[r]);
        if (pred(row)) return static_cast<int>(r);
    }
    return -1;
}

void WebViewer::pick_row(int row) {
    if (!doc_ || row < 0 || static_cast<size_t>(row) >= row_count()) return;
    row_ = row;
    app_.ui->global<WebView>().set_current_row(row);
    show_item();
}

void WebViewer::show_row(int row) {
    if (!doc_ || row < 0 || static_cast<size_t>(row) >= row_count()) return;
    // A few rows above it stay in view (26 px rows: web.slint's EntryList).
    app_.ui->global<WebView>().set_row_scroll_y(-26.0f * static_cast<float>(std::max(0, row - 3)));
    pick_row(row);
}

void WebViewer::layout_chips() {
    std::vector<float> widths;
    widths.reserve(chips_->row_count());
    for (size_t i = 0; i < chips_->row_count(); ++i) {
        const WebChipItem c = *chips_->row_data(i);
        widths.push_back(cm::web_chip_width(str(c.label), str(c.count)));
    }
    float height = 34.0f;
    const auto at = cm::web_chip_layout(widths, strip_w_ > 0 ? strip_w_ : 600.0f, height);
    for (size_t i = 0; i < at.size(); ++i) {
        WebChipItem c = *chips_->row_data(i);
        if (c.x == at[i].first && c.y == at[i].second) continue;
        c.x = at[i].first;
        c.y = at[i].second;
        chips_->set_row_data(i, c);
    }
    app_.ui->global<WebView>().set_chips_height(std::max(34.0f, height));
}

void WebViewer::show_item() {
    if (!doc_ || row_ < 0 || static_cast<size_t>(row_) >= row_count()) return;
    const size_t index = row_items_->indices[static_cast<size_t>(row_)];
    clear_item();
    const uint64_t gen = item_gen_;
    item_busy_ = true;
    const auto& v = app_.ui->global<WebView>();
    v.set_item_loading(true);
    const std::weak_ptr<bool> alive = alive_;
    std::shared_ptr<const Doc> doc = doc_;
    const bool hex = hex_;
    post([this, alive, gen, doc, index, hex] {
        // Only the newest pick counts: an older one still queued is not worked.
        if (gen != want_item_.load()) return;
        auto item = std::make_shared<Item>(doc->kind == cm::WebDoc::Icu ? icu_item(*doc, index, hex) : pak_item(*doc, index, hex));
        slint::invoke_from_event_loop([this, alive, gen, item] {
            if (alive.expired() || gen != item_gen_) return;
            const auto& v = app_.ui->global<WebView>();
            v.set_item_title(ss(item->title));
            v.set_item_facts(ss(item->facts));
            v.set_item_message(ss(item->message));
            v.set_item_can_hex(item->can_hex);
            if (app_.pane_viewers && item->view == 1) {
                app_.pane_viewers->images().set_pixels(image_slot_, std::move(item->pixels));
                image_used_ = true;
            }
            if (app_.pane_viewers && item->view == 2) {
                cm::TextOptions o;
                o.detect = false;
                o.lang = item->lang;
                if (item->as_bytes) app_.pane_viewers->texts().set_bytes(text_slot_, std::move(item->bytes), o);
                else if (!item->utf16.empty())
                    app_.pane_viewers->texts().set_text(text_slot_, std::move(item->utf16), o);
                else app_.pane_viewers->texts().set_text(text_slot_, std::move(item->text), o);
                text_used_ = true;
            }
            v.set_view(app_.pane_viewers ? item->view : 0);
            v.set_item_loading(false);
            item_busy_ = false;
        });
    }, [this, gen, doc, index] {
        if (gen != item_gen_) return;
        const auto& v = app_.ui->global<WebView>();
        v.set_item_title(ss(doc->kind == cm::WebDoc::Icu ? doc->icu.entries[index].name
                                                       : "Resource " + std::to_string(doc->pak.entries[index].id)));
        v.set_item_message("The reader stopped while opening this resource.");
        v.set_view(0);
        v.set_item_loading(false);
        item_busy_ = false;
    });
}

} // namespace castlemist::shell
