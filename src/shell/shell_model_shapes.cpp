/// @file
/// @brief The Inspect panel's Blend shapes list (shell_model_shapes.h).

#include "shell_model_shapes.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/shell_catalog.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace castlemist::shell {
namespace {

constexpr size_t kFirstShapes = 12;   // the panel stays short; a face has some 30

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

} // namespace

ModelShapesPanel::ModelShapesPanel(App& app) : app_(app) {
    const auto& v = app_.ui->global<ModelShapesView>();
    v.set_shapes(rows_);
    v.on_moved([this](int row, int percent) {
        if (row < 0 || static_cast<size_t>(row) >= shapes_.size()) return;
        cm::set_blend_shape(shapes_[static_cast<size_t>(row)].name, static_cast<float>(percent) / 100.0f);
        refresh();
    });
    v.on_reset([this] {
        cm::reset_blend_shapes();
        refresh();
    });
    v.on_show_more([this] {
        all_ = true;
        push();
    });
}

void ModelShapesPanel::refresh() {
    std::vector<cm::BlendShape> now = cm::model_blend_shapes();
    const bool can_move = cm::blend_shapes_move();
    if (now == shapes_ && can_move == can_move_) return;
    // Another model: the long list closes again.
    if (now.size() != shapes_.size() ||
        !std::equal(now.begin(), now.end(), shapes_.begin(), [](const cm::BlendShape& a, const cm::BlendShape& b) {
            return a.name == b.name && a.vertices == b.vertices;
        }))
        all_ = false;
    shapes_ = std::move(now);
    can_move_ = can_move;
    push();
}

void ModelShapesPanel::push() {
    const auto& v = app_.ui->global<ModelShapesView>();
    const size_t listed = all_ || shapes_.size() <= kFirstShapes + 1 ? shapes_.size() : kFirstShapes;
    std::vector<ModelShapeItem> items;
    for (size_t i = 0; i < listed; ++i) {
        const cm::BlendShape& s = shapes_[i];
        ModelShapeItem it{};
        it.name = ss(s.name);
        const int percent = static_cast<int>(std::lround(s.weight * 100.0f));
        it.percent = std::clamp(percent, 0, 100);
        it.detail = ss(cm::blend_shape_reach(s) + (percent == it.percent ? "" : " \xC2\xB7 the clip sets " + std::to_string(percent) + "%"));
        items.push_back(std::move(it));
    }
    if (items.size() == rows_->row_count()) {
        for (size_t i = 0; i < items.size(); ++i)
            if (!(items[i] == *rows_->row_data(i))) rows_->set_row_data(i, items[i]);
    } else {
        rows_->set_vector(std::move(items));
    }
    v.set_title(ss(shapes_.empty() ? std::string()
                                   : cm::format_count(shapes_.size()) + (shapes_.size() == 1 ? " shape" : " shapes") +
                                         " in the file. " +
                                         (can_move_ ? "Clips can move them. One you set yourself stays put until you reset. Exports stay at 0."
                                                    : "Game 1:1 cannot move them: pick another display mode.")));
    v.set_more(ss(listed < shapes_.size() ? "Show all " + cm::format_count(shapes_.size()) + " shapes" : std::string()));
    v.set_can_move(can_move_);
    v.set_any_moved(std::any_of(shapes_.begin(), shapes_.end(), [](const auto& s) { return s.held; }));
}

} // namespace castlemist::shell
