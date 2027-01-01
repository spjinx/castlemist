/// @file
/// @brief The Inspect panel's "Similar models" (shell_similar.h).

#include "shell_similar.h"

#include "drawn_side.h"

#include "shell_app.h"
#include "shell_model_facts.h"
#include "shown_text.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_similar.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::shell {
namespace {

constexpr size_t kFirst = 6;       // the panel stays short
constexpr size_t kMore = 30;       // each click on "Show more"
constexpr int kPicture = 120;      // drawn at half that size, times the scale of the screen
constexpr size_t kKept = 512;      // pictures, 58 KB each; more than a list can hold
constexpr int kNameTicks = 300;    // names that were still being read come within this

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

} // namespace

struct SimilarPanel::Impl {
    explicit Impl(App& a) : app(a) {}
    App& app;
    cm::SimilarSearch search;
    std::unique_ptr<cm::MapPropPictures> maker;
    struct Picture {
        slint::Image image;
        bool ok = false;
    };
    cm::MapPropCache<Picture> pictures{kKept};
    castlemist::extract::SimilarAnswer answer;
    uint32_t base = 0;             ///< the model asked about
    /// The catalogue and archive it was asked with. Not a plain pointer: the next catalogue
    /// may be made at the same address.
    std::weak_ptr<const cm::Catalog> cat;
    uint64_t archive = 0;
    bool waiting = false;
    size_t shown = 0;
    int ticks = 0;
    cm::SimilarJump jump;          ///< scroll to the section when that model's rows are there
    int rows_ticks = 0;            ///< since the rows were put in
    std::shared_ptr<slint::VectorModel<SimilarItem>> rows = std::make_shared<slint::VectorModel<SimilarItem>>();

    bool same_source() const { return archive == app.archive_seen && cat.lock() == app.cat; }

    void push() {
        std::vector<SimilarItem> items;
        std::vector<cm::MapPropWant> wanted;
        for (size_t i = 0; i < shown; ++i) {
            const castlemist::extract::SimilarModel& m = answer.models[i];
            SimilarItem it{};
            it.base = static_cast<int>(m.base_id);
            const cm::RowName n = cm::row_name(m.base_id, true);
            const std::string name = cm::viewer_name(n);
            it.name = ss(name.empty() ? "Unnamed" : (n.guess ? "~ " : "") + name);   // as the file list marks a guess
            it.id = ss(std::to_string(m.base_id));
            it.kind = ss(castlemist::extract::similar_text(m));
            if (const Picture* p = pictures.find(m.base_id)) {
                it.has_picture = p->ok;
                if (p->ok) it.picture = p->image;
            } else if (m.file_id) {
                wanted.push_back({m.file_id, m.file_id, nullptr});   // told apart by file: no map here
            }
            items.push_back(std::move(it));
        }
        if (items.size() == rows->row_count()) {
            for (size_t i = 0; i < items.size(); ++i)
                if (!(items[i] == *rows->row_data(i))) rows->set_row_data(i, items[i]);
        } else {
            rows->set_vector(std::move(items));
        }
        if (!wanted.empty()) {
            if (!maker) maker = cm::similar_pictures(kPicture);
            if (maker) maker->want(wanted);
        }
        const auto& v = app.ui->global<SimilarView>();
        const size_t left = answer.models.size() - shown;
        v.set_more(ss(left ? "Show more (" + cm::format_count(left) + " left)" : std::string()));
    }

    void ask(uint32_t b) {
        if (!same_source()) {   // another archive or index: base ids mean other models
            maker.reset();
            pictures.clear();
        }
        base = b;
        cat = app.cat;
        archive = app.archive_seen;
        answer = {};
        shown = 0;
        rows->clear();
        search.ask(b);
        waiting = b != 0;
        const auto& v = app.ui->global<SimilarView>();
        v.set_title(ss(b ? "Looking for similar models\u2026" : std::string()));
        v.set_can_update(false);
        v.set_more({});
    }

    void show_title() {
        using State = castlemist::extract::SimilarAnswer::State;
        const auto& v = app.ui->global<SimilarView>();
        const bool lacks = base && !waiting && (answer.state == State::OldIndex || answer.state == State::NoIndex);
        const bool running = app.index_build.running;
        v.set_can_update(lacks && !running);
        if (lacks && running) v.set_title("The index is being updated. Similar models come when it is done.");
        else if (base && !waiting) v.set_title(ss(cm::similar_title(answer)));
    }

    void take_pictures() {
        if (!maker) return;
        bool any = false;
        for (const cm::MapPropPicture& p : maker->take()) {
            for (size_t i = 0; i < shown; ++i) {
                if (answer.models[i].file_id != p.model) continue;
                Picture kept;
                const float side = app.ui->global<SimilarView>().get_picture_side();
                kept.ok = p.size > 0 && p.rgba.size() == static_cast<size_t>(p.size) * static_cast<size_t>(p.size) * 4;
                if (kept.ok) kept.image = fitted_image(app.ui, side, side, p.size, p.size, p.rgba);
                pictures.put(answer.models[i].base_id, std::move(kept));
                any = true;
            }
        }
        if (any) push();
    }
};

SimilarPanel::SimilarPanel(App& app) : i_(std::make_unique<Impl>(app)) {
    const auto& v = app.ui->global<SimilarView>();
    v.set_rows(i_->rows);
    v.on_update_index([&app] { slint::invoke_from_event_loop([&app] { app.run_command("file.update-index"); }); });
    v.on_more_rows([i = i_.get()] {
        i->shown = std::min(i->answer.models.size(), i->shown + kMore);
        i->push();
    });
    v.on_opened([this, i = i_.get()](int row) {
        if (row < 0 || static_cast<size_t>(row) >= i->rows->row_count()) return;
        const uint32_t base = static_cast<uint32_t>(i->rows->row_data(static_cast<size_t>(row))->base);
        // From the event loop: opening an entry rebuilds the list this click came from. The new
        // model's own list comes back into view, to go on from there.
        slint::invoke_from_event_loop([this, base] {
            if (!i_->app.quitting) show(base);
        });
    });
}

SimilarPanel::~SimilarPanel() = default;

void SimilarPanel::refresh() {
    Impl& i = *i_;
    const auto& v = i.app.ui->global<SimilarView>();
    if (!v.get_open()) {
        if (i.base) i.ask(0);   // opened again, it asks again: the index may be fine by then
        return;
    }
    const uint32_t base = i.app.model_facts->shown_base();
    if (base != i.base || !i.same_source()) i.ask(base);
    if (std::optional<cm::SimilarFound> f = i.search.take(); f && f->base_id == i.base) {
        i.waiting = false;
        i.answer = std::move(f->answer);
        i.shown = std::min(i.answer.models.size(), kFirst);
        i.ticks = i.rows_ticks = 0;
        i.show_title();
        i.push();
    } else {
        i.take_pictures();
        if (i.shown && ++i.ticks % 10 == 0 && i.ticks < kNameTicks) i.push();
    }
    // A tick after the rows: the panel has its new height by then.
    if (!i.waiting && ++i.rows_ticks >= 2 && i.jump.arrived(i.base)) v.set_jump(v.get_jump() + 1);
}

void SimilarPanel::rescaled() {
    i_->pictures.clear();
    if (i_->shown) i_->push();
}

void SimilarPanel::show(uint32_t base) {
    Impl& i = *i_;
    if (!cm::base_exists(base)) return;
    i.app.ui->set_inspector_open(true);
    i.app.ui->set_inspector_tab(0);
    i.app.ui->global<SimilarView>().set_open(true);
    i.rows_ticks = 0;
    // The entry selected, not the one that loaded last: that one may be about to go, and an
    // animation's host is on show without being the entry. A loose file selects nothing.
    if (i.jump.ask(base, cm::loose_file_path().empty() ? i.app.selected_base : 0)) i.app.open_base(base);
}

void SimilarPanel::index_build_changed() { i_->show_title(); }

void SimilarPanel::entry_opened(uint32_t base) { i_->jump.entry_opened(base); }

} // namespace castlemist::shell
