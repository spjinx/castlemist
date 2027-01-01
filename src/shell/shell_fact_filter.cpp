/// @file
/// @brief The "Filters" panel over the file list (shell_fact_filter.h).

#include "shell_fact_filter.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/theme.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::shell {
namespace {

namespace db = castlemist::db;
using std::chrono::milliseconds;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }

/// Makes @p model hold @p rows and touches only what differs: a field in use keeps its caret.
template <class T>
void hold(slint::VectorModel<T>& model, const std::vector<T>& rows) {
    while (model.row_count() > rows.size()) model.erase(model.row_count() - 1);
    for (size_t i = 0; i < rows.size(); ++i) {
        if (i >= model.row_count()) model.push_back(rows[i]);
        else if (*model.row_data(i) != rows[i]) model.set_row_data(i, rows[i]);
    }
}

std::shared_ptr<slint::Model<slint::SharedString>> names(const std::vector<std::string>& v) {
    std::vector<slint::SharedString> out;
    for (const std::string& s : v) out.push_back(ss(s));
    return std::make_shared<slint::VectorModel<slint::SharedString>>(std::move(out));
}

} // namespace

struct FactFilterPanel::Impl {
    App& app;
    cm::FactPanel panel;
    std::shared_ptr<cm::FactSource> source = std::make_shared<cm::FactSource>();
    std::shared_ptr<slint::VectorModel<FactRow>> rows = std::make_shared<slint::VectorModel<FactRow>>();
    std::shared_ptr<slint::VectorModel<FactChip>> chips = std::make_shared<slint::VectorModel<FactChip>>();
    std::vector<int> chip_row;          // the row of each chip
    std::vector<std::string> formats;
    cm::FactQuery asked;                // what the list last asked for
    cm::FactQuery answered;             // what the list on show answers
    std::shared_ptr<const db::FactTable> table;
    int fresh = 0;                      // moves when a field has to take its text again
    const cm::Catalog* place = nullptr;
    int place_node = -1;
    slint::Timer typing;

    // The tour's.
    std::ofstream log;
    std::filesystem::path dir;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;

    const FactFilters& view() const { return app.ui->global<FactFilters>(); }

    explicit Impl(App& a) : app(a) {
        const auto& v = view();
        v.set_rows(rows);
        v.set_chips(chips);
        v.on_toggle([this] { toggle(); });
        v.on_add([this] { panel.add(), changed(); });
        v.on_remove([this](int i) {
            const auto& g = view();
            if (!g.get_open()) i = i >= 0 && i < static_cast<int>(chip_row.size()) ? chip_row[static_cast<size_t>(i)] : -1;
            if (i < 0) return;
            panel.remove(static_cast<size_t>(i));
            changed();
        });
        v.on_clear([this] { panel.clear(), changed(); });
        v.on_pick_fact([this](int i, int k) {
            if (i < 0 || k < 0 || k >= static_cast<int>(panel.offered().size())) return;
            panel.set_fact(static_cast<size_t>(i), panel.offered()[static_cast<size_t>(k)]);
            changed();
        });
        v.on_pick_op([this](int i, int k) {
            if (i < 0) return;
            panel.set_op(static_cast<size_t>(i), k == 1 ? db::FactOp::AtMost : db::FactOp::AtLeast);
            changed();
        });
        v.on_pick_choice([this](int i, int k) {
            if (i < 0 || i >= static_cast<int>(panel.rows().size()) || k < 0) return;
            if (db::fact_def(panel.rows()[static_cast<size_t>(i)].fact).kind == db::FactKind::YesNo)
                panel.set_yes(static_cast<size_t>(i), k == 0);
            else if (k < static_cast<int>(formats.size()))
                panel.set_text(static_cast<size_t>(i), formats[static_cast<size_t>(k)]);
            changed();
        });
        v.on_edit_number([this](int i, slint::SharedString t) {
            if (i < 0) return;
            panel.set_text(static_cast<size_t>(i), std::string(std::string_view(t)));
            show();   // the field has its text already
            typing.start(slint::TimerMode::SingleShot, milliseconds(200), [this] { ask_list(); });
        });
        v.on_pick_sort([this](int k) {
            const std::vector<db::Fact> s = panel.sorts();
            panel.sort = k > 0 && k <= static_cast<int>(s.size()) ? std::optional(s[static_cast<size_t>(k) - 1]) : std::nullopt;
            panel.most_first = true;
            changed();
        });
        v.on_flip_sort([this] { panel.most_first = !panel.most_first, changed(); });
        v.on_update_index([this] { app.run_command("file.update-index"); });
    }

    bool lacking = false;               // the index on hand does not know the facts asked for
    std::string lacking_note;
    uint64_t lacking_in = 0;            // that index

    /// The note of a list the index has no answer for.
    void offer_update() {
        const auto& v = view();
        const bool running = app.index_build.running;
        // The new index is open already: the list is asked for again, and answers.
        if (!running && cm::readable_index() != lacking_in) return;
        v.set_note(running ? slint::SharedString("The index is being updated. These filters work when it is done.")
                           : ss(lacking_note));
        v.set_can_update(!running);
    }

    void toggle() {
        const auto& v = view();
        v.set_open(!v.get_open());
        if (v.get_open() && panel.rows().empty()) panel.add();
        ++fresh;
        show();
        if (v.get_open() && !table && app.cat) app.request_list();   // for the formats
    }

    void changed() {
        ++fresh;
        show();
        ask_list();
    }

    void ask_list() {
        typing.stop();
        if (app.cat && panel.query() != asked) app.request_list();
    }

    void set_place() {
        if (place == app.cat.get() && place_node == app.node) return;
        place = app.cat.get();
        place_node = app.node;
        panel.set_place(place, place_node);
        ++fresh;
    }

    void show() {
        set_place();
        const auto& v = view();
        const std::vector<db::Fact>& offered = panel.offered();
        std::vector<std::string> facts, sorts{"The usual order"};
        for (const db::Fact f : offered) facts.push_back(db::fact_def(f).label);
        int sort_at = 0;
        for (const db::Fact f : panel.sorts()) {
            sorts.push_back(db::fact_def(f).label);
            if (panel.sort == f) sort_at = static_cast<int>(sorts.size()) - 1;
        }
        std::vector<FactRow> lines;
        std::vector<FactChip> marks;
        chip_row.clear();
        for (size_t i = 0; i < panel.rows().size(); ++i) {
            const cm::FactPanel::Row& r = panel.rows()[i];
            const db::FactDef& d = db::fact_def(r.fact);
            FactRow line{};
            line.kind = static_cast<int>(d.kind);
            line.off = !panel.fits(r.fact);
            line.fact = static_cast<int>(std::find(offered.begin(), offered.end(), r.fact) - offered.begin());
            line.label = d.label;
            line.op = r.op == db::FactOp::AtMost;
            // Its own text goes back into a field only with `fresh`.
            line.text = ss(r.text);
            line.fresh = fresh;
            line.hint = ss("such as " + db::fact_number_text(d.start));
            line.unit = d.unit;
            line.choice = d.kind == db::FactKind::YesNo ? !r.yes : static_cast<int>(std::find(formats.begin(), formats.end(), r.text) - formats.begin());
            line.bad = r.bad();
            lines.push_back(line);
            if (const auto f = r.filter()) {
                FactChip mark{};
                mark.text = ss(db::fact_filter_text(*f));
                mark.off = line.off;
                marks.push_back(mark);
                chip_row.push_back(static_cast<int>(i));
            }
        }
        const cm::FactQuery q = panel.query();
        v.set_facts(names(facts));
        v.set_formats(names(formats));
        v.set_sorts(names(sorts));
        v.set_sort(sort_at);
        v.set_most_first(panel.most_first);
        v.set_count(static_cast<int>(q.filters.size()));
        hold(*rows, lines);
        hold(*chips, marks);
        app.ui->set_sort_column(q.sort ? static_cast<int>(cm::SortColumn::Size) : static_cast<int>(app.sort_col));
        app.ui->set_sort_ascending(q.sort ? !q.most_first : app.sort_asc);
        if (!q.any()) {
            lacking = false;
            v.set_matches("");
            v.set_note("");
            v.set_can_update(false);
            v.set_column("");
        }
    }

    // ---- the tour ----

    void start_tour(const char* folder) {
        dir = folder;
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "filters-tour.txt");
        const auto& v = view();
        const auto node = [this](std::string_view path) {
            for (int i = 0; app.cat && i < static_cast<int>(app.cat->nodes.size()); ++i)
                if (app.cat->path_of_node(i) == path) return app.select_node(i);
        };
        const auto number = [this, &v](int row, const char* text) {
            v.invoke_edit_number(row, text);
            ++fresh, show();
        };
        const auto pick = [this, &v](int row, db::Fact f) {
            const auto& o = panel.offered();
            v.invoke_pick_fact(row, static_cast<int>(std::find(o.begin(), o.end(), f) - o.begin()));
        };
        for (const bool light : {false, true}) {
            const std::string theme = light ? "light" : "dark";
            steps.push_back([light, node] {
                // Of this run only: nothing is saved.
                castlemist::ui::apply_theme(light ? castlemist::ui::ThemeMode::Light : castlemist::ui::ThemeMode::Dark);
                node("Models");
            });
            steps.push_back([this, &v] { v.invoke_clear(), app.query.clear(), v.set_open(false), v.invoke_toggle(); });
            steps.push_back([this, theme] { shoot("open-" + theme); });
            steps.push_back([number, pick, &v] { number(0, "50,000"), v.invoke_add(), pick(1, db::Fact::HasGlow); });
            steps.push_back([this, theme] { shoot("models-" + theme); });
            steps.push_back([this, &v] {
                const auto s = panel.sorts();
                v.invoke_pick_sort(static_cast<int>(std::find(s.begin(), s.end(), db::Fact::Triangles) - s.begin()) + 1);
            });
            steps.push_back([this, theme] { shoot("sorted-" + theme); });
            steps.push_back([&v] { v.invoke_toggle(); });
            steps.push_back([this, theme] { shoot("chips-" + theme); });
            steps.push_back([node, &v] { node("Textures"), v.invoke_toggle(); });
            steps.push_back([this, theme] { shoot("other-category-" + theme); });
            steps.push_back([number, pick, &v] { v.invoke_clear(), v.invoke_add(), pick(0, db::Fact::LongSide), number(0, "2048"); });
            steps.push_back([this, theme] { shoot("pictures-" + theme); });
            steps.push_back([number] { number(0, "many"); });
            steps.push_back([this, theme] { shoot("no-number-" + theme); });
            steps.push_back([this] { width(1000); });
            steps.push_back([this, theme] { shoot("narrow-" + theme); });
            steps.push_back([this, &v] { width(1456), v.invoke_clear(), v.invoke_toggle(); });
        }
        timer.start(slint::TimerMode::Repeated, milliseconds(1200), [this] {
            if (!app.cat || !app.cat->indexed || app.ui->get_status_busy()) return;
            if (at < steps.size()) return steps[at++]();
            timer.stop();
            log << "done\n";
            log.close();
            cm::request_close();
        });
    }
    void width(int w) {
        RECT r{};
        GetWindowRect(app.top, &r);
        SetWindowPos(app.top, nullptr, 0, 0, w, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    void shoot(const std::string& name) {
        // Drawn by Slint itself: the window may be at the edge of the screen, or under others.
        bool ok = false;
        if (const auto picture = app.ui->window().take_snapshot()) {
            std::vector<uint8_t> rgba;
            rgba.reserve(static_cast<size_t>(picture->width()) * picture->height() * 4);
            for (const slint::Rgba8Pixel& p : *picture) rgba.insert(rgba.end(), {p.r, p.g, p.b, uint8_t{255}});
            ok = save_png_rgba((dir / (name + ".png")).string(), static_cast<int>(picture->width()), static_cast<int>(picture->height()), rgba);
        }
        const auto& v = view();
        log << name << (ok ? " ok" : " FAILED") << " | " << std::string_view(v.get_matches()) << " | " << std::string_view(v.get_note()) << "\n";
        log.flush();
    }
};

FactFilterPanel::FactFilterPanel(App& app) : i_(std::make_unique<Impl>(app)) {
    i_->show();
    if (const char* tour = std::getenv("CASTLEMIST_SHELL_FILTERS_TOUR"); tour && *tour) i_->start_tour(tour);
}
FactFilterPanel::~FactFilterPanel() = default;

cm::FactQuery FactFilterPanel::ask() {
    i_->show();
    i_->asked = i_->panel.query();
    if (i_->asked.any() && !i_->table) i_->view().set_matches("Reading the index...");
    return i_->asked;
}

bool FactFilterPanel::wants_table() const { return i_->view().get_open() || i_->asked.any(); }

std::shared_ptr<cm::FactSource> FactFilterPanel::source() const { return i_->source; }

bool FactFilterPanel::heard(const cm::FactOutcome& o, size_t shown) {
    Impl& i = *i_;
    if (i.table != o.table && o.table) {
        i.formats.clear();
        for (const auto& [name, count] : o.table->formats()) i.formats.push_back(name);
        i.table = o.table;
        i.show();
    } else if (!o.table && wants_table()) {
        i.table = nullptr;
    }
    const auto& v = i.view();
    const bool lacking = i.lacking = i.asked.any() && (!o.table || o.stale || (i.asked.sort && !o.column));
    v.set_matches(i.asked.filters.empty() || lacking ? slint::SharedString() : ss(cm::matches_text(shown)));
    v.set_note(ss(cm::fact_note(o, i.asked)));
    v.set_can_update(false);
    if (lacking) {
        i.lacking_note = cm::fact_note(o, i.asked);
        i.lacking_in = cm::readable_index();
        i.offer_update();
    }
    if (lacking) i.app.ui->set_empty_text("");   // the note says why
    v.set_column(o.column ? slint::SharedString(db::fact_def(*o.column).label) : slint::SharedString());
    const bool other = i.asked != i.answered;
    i.answered = i.asked;
    return other;
}

void FactFilterPanel::index_build_changed() {
    if (i_->lacking) i_->offer_update();
}

bool FactFilterPanel::header_clicked(int column) {
    Impl& i = *i_;
    if (!i.panel.query().sort) return false;
    if (column == static_cast<int>(cm::SortColumn::Size)) {
        i.panel.most_first = !i.panel.most_first;
        i.changed();
        return true;
    }
    i.panel.sort.reset();
    if (column != static_cast<int>(i.app.sort_col)) return false;   // the list goes on with the other column
    i.changed();                                                    // back to the order it had
    return true;
}

} // namespace castlemist::shell
