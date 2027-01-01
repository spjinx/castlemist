/// @file
/// @brief The Inspect panel's model facts (shell_model_facts.h).

#include "shell_model_facts.h"

#include "shell_anim.h"
#include "shell_app.h"
#include "shown_text.h"

#include "castlemist/ui/shell_anim.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace castlemist::shell {
namespace {

constexpr size_t kFirstShares = 8;   // the panel stays short
constexpr size_t kMoreShares = 50;   // each click on "Show more"

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

} // namespace

ModelFactsPanel::ModelFactsPanel(App& app) : app_(app) {
    const auto& v = app_.ui->global<ModelFactsView>();
    v.set_shares(rows_);
    v.on_helpers_toggled([this] {
        cm::show_skeleton_helpers(!seen_.helpers_shown);
        refresh();
    });
    v.on_more_shares([this] {
        share_shown_ = std::min(share_.bases.size(), share_shown_ + kMoreShares);
        push_share();
    });
    v.on_share_opened([this](int row) {
        if (row < 0 || static_cast<size_t>(row) >= rows_->row_count()) return;
        const uint32_t base = static_cast<uint32_t>(rows_->row_data(static_cast<size_t>(row))->base);
        // From the event loop: opening an entry rebuilds the list this click came from.
        slint::invoke_from_event_loop([app = &app_, base] {
            if (!app->quitting) app->open_base(base);
        });
    });
}

void ModelFactsPanel::refresh() {
    const cm::ModelFacts f = cm::model_facts();
    const auto& v = app_.ui->global<ModelFactsView>();
    if (!filled_ || !(f == seen_)) {
        filled_ = true;
        seen_ = f;
        const bool counted = f.model && !f.game_view;
        const bool drawn = counted && f.triangles > 0;  // a rig alone has nothing to count
        v.set_vertices(ss(drawn ? cm::format_count(static_cast<size_t>(f.vertices)) : std::string()));
        v.set_triangles(ss(drawn ? cm::format_count(static_cast<size_t>(f.triangles)) : std::string()));
        v.set_uv_sets(ss(drawn ? std::to_string(f.uv_sets) : std::string()));
        v.set_distance(ss(counted ? cm::distance_label(f.distance) : std::string()));
        v.set_has_rig(f.bones + f.attach + f.helpers > 0);
        v.set_bones(ss(cm::node_count_label(f.bones, "bone", "bones")));
        v.set_attach(ss(cm::node_count_label(f.attach, "attach point", "attach points")));
        v.set_helpers(ss(cm::node_count_label(f.helpers, "helper node", "helper nodes")));
        v.set_has_helpers(f.helpers > 0);
        v.set_helpers_shown(f.helpers_shown);
    }
    if (!f.model) return;
    if (share_base_ != shown_base() || share_rig_ != f.rig_file || share_cat_ != app_.cat.get()) {
        rebuild_share();
    } else if (++name_ticks_ % 10 == 0 && name_ticks_ < 300) {
        push_share();  // names that were still being read
    }
}

uint32_t ModelFactsPanel::shown_base() const {
    // An animation plays on a model that may be another file.
    if (app_.view_kind != 1 && app_.anim)
        if (const cm::AnimState* s = app_.anim->state(); s && s->host && s->host_file)
            if (const uint32_t host = cm::base_of_file_id(s->host_file)) return host;
    return app_.applied_base;
}

void ModelFactsPanel::rebuild_share() {
    share_base_ = shown_base();
    share_rig_ = seen_.rig_file;
    share_cat_ = app_.cat.get();
    share_ = app_.cat && share_base_ ? cm::rig_share(*app_.cat, share_base_, share_rig_) : cm::RigShare();
    share_shown_ = std::min(share_.bases.size(), kFirstShares);
    name_ticks_ = 0;
    push_share();
}

void ModelFactsPanel::push_share() {
    const auto& v = app_.ui->global<ModelFactsView>();
    std::vector<ModelShareItem> items;
    const auto add = [&](uint32_t base, bool holder) {
        ModelShareItem it{};
        it.base = static_cast<int>(base);
        const cm::RowName n = cm::row_name(base, true);
        const std::string name = cm::viewer_name(n);  // not a folder's
        it.name = ss(name.empty() ? "Unnamed" : (n.guess ? "~ " : "") + name);  // as the file list marks a guess
        it.id = ss(std::to_string(base));
        it.holder = holder;
        const auto row = app_.cat->row_of_base.find(base);
        it.kind = ss(row == app_.cat->row_of_base.end() ? std::string() : cm::kind_label(app_.cat->kind_of_row(row->second)));
        items.push_back(std::move(it));
    };
    if (app_.cat && share_.rig_base) add(share_.rig_base, true);
    for (size_t i = 0; app_.cat && i < share_shown_; ++i) add(share_.bases[i], false);
    if (items.size() == rows_->row_count()) {
        for (size_t i = 0; i < items.size(); ++i)
            if (!(items[i] == *rows_->row_data(i))) rows_->set_row_data(i, items[i]);
    } else {
        rows_->set_vector(std::move(items));
    }
    std::string title;
    if (!share_.known) title = "The index does not know which models share this skeleton. Rebuild it to see them.";
    else if (share_.bases.empty()) title = "No other file uses this skeleton.";
    else title = "Shares its skeleton with " + cm::format_count(share_.bases.size()) + (share_.bases.size() == 1 ? " other file" : " other files");
    v.set_share_title(ss(title));
    const size_t left = share_.bases.size() - share_shown_;
    v.set_share_more(ss(left ? "Show more (" + cm::format_count(left) + " left)" : std::string()));
}

} // namespace castlemist::shell
