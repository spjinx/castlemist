/// @file
/// @brief The Inspect panel's "On these maps" (shell_model_maps.h).

#include "shell_model_maps.h"

#include "shell_app.h"
#include "shell_model_facts.h"
#include "shown_text.h"
#include "tool_windows.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_prop_finder.h"

#include <algorithm>
#include <string>
#include <vector>

namespace castlemist::shell {
namespace {

constexpr size_t kFirst = 6;       // the panel stays short
constexpr int kUsesTicks = 10;     // between two looks for names on their way
constexpr int kUsesTries = 12;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

} // namespace

struct ModelMapsPanel::Impl {
    explicit Impl(App& a) : app(a) {}
    App& app;
    cm::ModelMapsSearch search;
    cm::ModelMaps answer;
    uint32_t base = 0;             ///< the model asked about
    uint64_t archive = 0, index = 0, names = 0;
    bool waiting = false, all = false;
    int uses_ticks = 0, uses_tries = 0;   ///< what else uses a model without a map is still being read
    std::shared_ptr<slint::VectorModel<ModelMapItem>> rows = std::make_shared<slint::VectorModel<ModelMapItem>>();

    const ModelMapsView& view() const { return app.ui->global<ModelMapsView>(); }

    void ask(uint32_t b) {
        base = b;
        archive = app.archive_seen;
        index = cm::readable_index();
        answer = {};
        all = false;
        uses_tries = 0;
        waiting = b != 0;
        search.ask(b);
        rows->clear();
        view().set_count({});
        view().set_more({});
        view().set_text({});
        if (b) cm::want_map_names();
    }

    void push() {
        names = cm::map_names_serial();
        const auto& v = view();
        const size_t n = answer.maps.size(), shown = all ? n : std::min(n, kFirst);
        std::vector<ModelMapItem> items;
        for (size_t i = 0; i < shown; ++i) {
            const cm::PropMapTitle t = cm::prop_map_title(cm::map_names(), cm::named_map_file(cm::map_names(), cm::file_ids_of_base(answer.maps[i].map_base_id)));
            ModelMapItem it{};
            it.name = ss(t.name + (t.also.empty() ? "" : ". " + t.also));
            it.guess = t.codename;
            it.count = ss(cm::format_count(answer.maps[i].placements));
            items.push_back(std::move(it));
        }
        rows->set_vector(std::move(items));
        v.set_more(ss(shown < n ? "Show all " + cm::format_count(n) : std::string()));
        v.set_count(ss(answer.state == cm::ModelMaps::State::Ready ? cm::format_count(n) : std::string()));
        std::string text;
        if (answer.state == cm::ModelMaps::State::NoIndex) text = "This needs an index of Gw2.dat.";
        else if (answer.state == cm::ModelMaps::State::OldIndex) text = "The index is too old for this. Update it.";
        else if (!n) text = no_map();
        v.set_text(ss(text));
    }

    std::string no_map() {
        bool more = false;
        const std::vector<std::string> uses = cm::model_uses(base, more, 4);
        uses_ticks = more && uses_tries++ < kUsesTries ? kUsesTicks : 0;
        std::string s = cm::on_no_map_text();
        if (!uses.empty()) s += "\nIt is used by:";
        for (const std::string& u : uses) s += "\n" + u;
        return s;
    }
};

ModelMapsPanel::ModelMapsPanel(App& app) : i_(std::make_unique<Impl>(app)) {
    const auto& v = i_->view();
    v.set_rows(i_->rows);
    v.on_more_rows([i = i_.get()] {
        i->all = true;
        i->push();
    });
    // Not inside the click: they open a window.
    v.on_opened([i = i_.get()](int row) {
        if (row < 0 || static_cast<size_t>(row) >= i->answer.maps.size()) return;
        const std::vector<uint32_t> files = cm::file_ids_of_base(i->answer.maps[static_cast<size_t>(row)].map_base_id);
        slint::invoke_from_event_loop([base = i->base, map = files.empty() ? 0 : files.front()] { open_prop_finder_window(base, map); });
    });
    v.on_find([i = i_.get()] { slint::invoke_from_event_loop([base = i->base] { open_prop_finder_window(base); }); });
}

ModelMapsPanel::~ModelMapsPanel() = default;

void ModelMapsPanel::refresh() {
    Impl& i = *i_;
    const uint32_t base = i.app.model_facts->shown_base();
    if (base != i.base || i.archive != i.app.archive_seen || i.index != cm::readable_index()) i.ask(base);
    if (std::optional<cm::ModelMaps> f = i.search.take(); f && f->base == i.base) {
        i.waiting = false;
        i.answer = std::move(*f);
        return i.push();
    }
    if (i.waiting || !i.base) return;
    if (i.names != cm::map_names_serial() || (i.uses_ticks > 0 && --i.uses_ticks == 0)) i.push();
}

} // namespace castlemist::shell
