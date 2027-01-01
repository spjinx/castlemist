/// @file
/// @brief Fills the round pad (ui/move_pad.slint) from a ripper::MovePad and hears what is done with it. For the
///        "Move" panel (shell_move.h) and Character Creation (tool_windows.cpp).

#pragma once

#include <slint.h>

#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "castlemist/ripper/move_pad.h"
#include "castlemist/ui/shell_move.h"

namespace castlemist::shell {

/// The lines that stay are changed in place: a list keeps its height when it can.
template <class T>
void fill_rows(slint::VectorModel<T>& model, std::vector<T> rows) {
    if (rows.size() != model.row_count()) return model.set_vector(std::move(rows));
    for (size_t i = 0; i < rows.size(); ++i)
        if (!(rows[i] == *model.row_data(i))) model.set_row_data(i, rows[i]);
}

/// @p Global, @p Dot and @p Ring are the MovePadView, MovePadDot and MovePadRing of the window's own Slint module.
template <class Global, class Dot, class Ring>
class MovePadFeed {
public:
    using Pad = castlemist::ripper::MovePad;

    /// @p view: the window's global. @p pad: the one on show, null for none. @p ask: the ring goes there, metres a second.
    void start(std::function<const Global&()> view, std::function<const Pad*()> pad, std::function<void(float, float)> ask) {
        view_ = std::move(view);
        const Global& p = view_();
        p.set_dots(dots_);
        p.on_moved([pad, ask](float x, float y) {
            if (const Pad* now = pad()) ask(x * now->reach(), y * now->reach());
        });
        p.on_nudged([pad, ask](int right, int ahead) {
            constexpr float kNudge = 0.25f;   // metres a second: one arrow key
            if (const Pad* now = pad()) ask(now->asked_right() + static_cast<float>(right) * kNudge, now->asked_ahead() + static_cast<float>(ahead) * kNudge);
        });
        p.on_middle([ask] { ask(0.0f, 0.0f); });
    }

    /// A pad comes on show, or goes (null).
    void open(const Pad* pad) {
        const Global& p = view_();
        p.set_shown(pad != nullptr);
        if (!pad) return;
        std::vector<Ring> rings;
        for (const castlemist::ripper::MoveRing& r : castlemist::ripper::ground_rings(pad->tree())) {
            Ring ring{};
            ring.r = r.speed / pad->reach();
            ring.left = !rings.empty() && !rings.back().left && ring.r - rings.back().r < 0.15f;
            char b[64];
            std::snprintf(b, sizeof b, "%s %.1f", r.name.c_str(), r.speed);
            ring.text = text(b);
            rings.push_back(ring);
        }
        p.set_rings(std::make_shared<slint::VectorModel<Ring>>(std::move(rings)));
        show_ring(*pad);
    }

    void show_ring(const Pad& pad) {
        const Global& p = view_();
        p.set_x(pad.asked_right() / pad.reach());
        p.set_y(pad.asked_ahead() / pad.reach());
        p.set_speed(text(castlemist::ui::shell::pad_speed_label(pad.asked_right(), pad.asked_ahead())));
    }

    /// What plays now.
    void show_dots(const Pad& pad) {
        const std::vector<castlemist::ripper::MovePlace>& places = pad.tree().places;
        std::vector<Dot> dots;
        for (size_t i = 0; i < places.size(); ++i) {
            Dot d{};
            d.x = places[i].right / pad.reach();
            d.y = places[i].ahead / pad.reach();
            d.share = share(pad, i);
            if (d.share > 0.0f) d.text = percent(d.share);
            dots.push_back(d);
        }
        fill_rows(*dots_, std::move(dots));
    }

    /// How much of a place plays, 0 for next to nothing.
    static float share(const Pad& pad, size_t place) { return pad.shares()[place] < 0.005f ? 0.0f : pad.shares()[place]; }
    static slint::SharedString percent(float share) { return text(std::to_string(std::lround(share * 100.0f)) + " %"); }

private:
    static slint::SharedString text(const std::string& s) { return slint::SharedString(std::string_view(s)); }

    std::function<const Global&()> view_;
    std::shared_ptr<slint::VectorModel<Dot>> dots_ = std::make_shared<slint::VectorModel<Dot>>();
};

}  // namespace castlemist::shell
