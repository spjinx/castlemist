/// @file
/// @brief The Inspect panel's Parts list (shell_model_parts.h).

#include "shell_model_parts.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_catalog.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace castlemist::shell {
namespace {

constexpr size_t kFirstParts = 12;   // the panel stays short

slint::SharedString ss(const std::string& s) { return slint::SharedString(std::string_view(s)); }

} // namespace

ModelPartsPanel::ModelPartsPanel(App& app) : app_(app) {
    const auto& v = app_.ui->global<ModelPartsView>();
    v.set_parts(rows_);
    v.on_toggled([this](int row) {
        if (row < 0 || static_cast<size_t>(row) >= rows_->row_count()) return;
        const ModelPartItem it = *rows_->row_data(static_cast<size_t>(row));
        cm::show_model_part(it.index, !it.shown);
        refresh();
    });
    v.on_hide_all([this] {
        cm::hide_model_parts();
        refresh();
    });
    v.on_reset([this] {
        cm::reset_model_parts();
        refresh();
    });
    v.on_show_more([this] {
        all_ = true;
        push();
    });
}

void ModelPartsPanel::refresh() {
    std::vector<cm::ModelPart> now = cm::model_parts();
    if (now == parts_) return;
    // Another model (or level of detail): the long list closes again.
    if (now.size() != parts_.size() ||
        !std::equal(now.begin(), now.end(), parts_.begin(),
                    [](const cm::ModelPart& a, const cm::ModelPart& b) { return a.index == b.index && a.name == b.name; }))
        all_ = false;
    parts_ = std::move(now);
    push();
}

void ModelPartsPanel::push() {
    const auto& v = app_.ui->global<ModelPartsView>();
    const size_t listed = all_ || parts_.size() <= kFirstParts + 1 ? parts_.size() : kFirstParts;
    std::vector<ModelPartItem> items;
    for (size_t i = 0; i < listed; ++i) {
        ModelPartItem it{};
        it.index = parts_[i].index;
        it.name = ss(to_utf8(parts_[i].name));
        it.mesh = ss(to_utf8(parts_[i].mesh));
        it.vertices = ss(cm::format_count(static_cast<size_t>(parts_[i].vertices)) + (parts_[i].vertices == 1 ? " vert" : " verts"));
        it.shown = parts_[i].shown;
        it.picked = parts_[i].picked;
        items.push_back(std::move(it));
    }
    if (items.size() == rows_->row_count()) {
        for (size_t i = 0; i < items.size(); ++i)
            if (!(items[i] == *rows_->row_data(i))) rows_->set_row_data(i, items[i]);
    } else {
        rows_->set_vector(std::move(items));
    }
    const size_t shown = static_cast<size_t>(std::count_if(parts_.begin(), parts_.end(), [](const auto& p) { return p.shown; }));
    v.set_title(ss(parts_.empty() ? std::string()
                                  : "Parts: " + cm::format_count(shown) + " of " + cm::format_count(parts_.size()) + " shown"));
    v.set_more(ss(listed < parts_.size() ? "Show all " + cm::format_count(parts_.size()) + " parts" : std::string()));
    v.set_any_shown(shown > 0);
    v.set_any_picked(std::any_of(parts_.begin(), parts_.end(), [](const auto& p) { return p.picked; }));
}

} // namespace castlemist::shell
