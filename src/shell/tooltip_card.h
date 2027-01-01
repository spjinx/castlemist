/// @file
/// @brief Puts the "Tooltip" card (castlemist/ui/shell_tooltip.h) on a Slint window that has the
///        TipView global of ui/tooltip_card.slint: the main window, and All chat links.
///
/// The two windows are generated apart, so their TipView and TipLine are different types: @p View
/// and @p Line name them. Pages that share a window take turns; the last one to show() has the
/// card, and hide() of another one does nothing. UI thread throughout.
#pragma once

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/picture_side.h"
#include "castlemist/ui/shell_tooltip.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::shell {

template <class View, class Line>
class TooltipPane {
public:
    using Card = castlemist::ui::shell::TooltipCard;
    using Row = castlemist::ui::shell::TooltipRow;

    /// @p view gives the window's global, @p scale its scale, @p top the window that owns the clipboard for a moment.
    TooltipPane(std::function<const View&()> view, std::function<float()> scale, std::function<HWND()> top)
        : view_(std::move(view)), scale_(std::move(scale)), top_(std::move(top)) {
        card_.on_change = [this] { push(); };
        const View& v = view_();
        const auto& c = castlemist::ui::shell::tooltip_choice();
        v.set_power(number(c.numbers.power));
        v.set_healing(number(c.numbers.healing));
        v.set_condition(number(c.numbers.condition));
        v.on_folded([this] {
            auto n = castlemist::ui::shell::tooltip_choice();
            n.open = !n.open;
            choose(n);
        });
        v.on_mode_picked([this](int mode) {
            auto n = castlemist::ui::shell::tooltip_choice();
            n.mode = mode == 1 ? tooltip::Mode::PvP : mode == 2 ? tooltip::Mode::WvW : tooltip::Mode::PvE;
            choose(n);
        });
        v.on_numbers_edited([this] {
            typing_.start(slint::TimerMode::SingleShot, std::chrono::milliseconds(250), [this] { take_numbers(); });
        });
        v.on_copy([this] {
            if (card_.state() != Card::State::Ready || !copy_text(top_(), to_wide(card_.text()))) return;
            view_().set_copied(true);
            copied_.start(slint::TimerMode::SingleShot, std::chrono::milliseconds(1500), [this] { view_().set_copied(false); });
        });
        push();
    }
    ~TooltipPane() { shutdown(); }

    void show(const void* owner, uint32_t type, const cschema::ContentObjectId& object) {
        if (!tooltip::Tooltips::has_tooltip(type)) return hide(owner, true);
        owner_ = owner;
        holds_ = true;
        rest_.stop();
        rescaled();
        card_.show(type, object);
    }
    /// The window went to a screen of another scale: the pictures are read again.
    void rescaled() { card_.set_icon_side(side(view_().get_icon_side())); }
    /// @p take: also when another page has the card (this one is on show now, without a tooltip).
    void hide(const void* owner, bool take = false) {
        if (owner != owner_ && !take) return;
        owner_ = owner;
        card_.show(0, {});
        // What was read stays for a while: the next object is likely one with a tooltip too.
        if (holds_)
            rest_.start(slint::TimerMode::SingleShot, std::chrono::seconds(60), [this] { let_go(); });
    }
    void let_go() {
        rest_.stop();
        holds_ = false;
        images_.clear();
        card_.clear();
    }
    void shutdown() {
        for (slint::Timer* t : {&typing_, &copied_, &rest_}) t->stop();
        card_.on_change = nullptr;
    }
    const Card& card() const { return card_; }

private:
    static slint::SharedString number(float v) { return slint::SharedString(std::to_string(static_cast<int>(v))); }
    static slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

    void choose(const castlemist::ui::shell::TooltipChoice& n) {
        // From the event loop: folding takes away what was clicked.
        const std::weak_ptr<bool> alive = alive_;
        slint::invoke_from_event_loop([alive, n] {
            if (!alive.expired()) castlemist::ui::shell::set_tooltip_choice(n);
        });
    }
    void take_numbers() {
        namespace cs = castlemist::ui::shell;
        auto n = cs::tooltip_choice();
        const tooltip::Numbers usual;
        const View& v = view_();
        const auto of = [](const slint::SharedString& s, float start) { return cs::tooltip_number(std::string(std::string_view(s)), start); };
        n.numbers.power = of(v.get_power(), usual.power);
        n.numbers.healing = of(v.get_healing(), usual.healing);
        n.numbers.condition = of(v.get_condition(), usual.condition);
        cs::set_tooltip_choice(n);
    }
    int side(float points) const { return castlemist::ui::picture_side(points, scale_()); }
    /// @p points: how large the card draws it.
    slint::Image image(uint32_t file, float points, bool& has) {
        const Card::Icon* icon = file ? card_.icon(file) : nullptr;
        has = icon != nullptr;
        if (!icon) return {};
        const int most = side(points);
        const uint64_t key = castlemist::ui::sized_key(file, most);
        const auto it = images_.find(key);
        if (it != images_.end()) return it->second;
        const size_t w = static_cast<size_t>(std::max(0, icon->width)), h = static_cast<size_t>(std::max(0, icon->height));
        has = w && h && icon->rgba.size() >= w * h * 4;
        if (!has) return {};
        const auto fits = castlemist::ui::fit_picture(icon->width, icon->height, icon->rgba, most, most);
        slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(fits.w), static_cast<uint32_t>(fits.h));
        std::memcpy(buf.begin(), fits.px.data(), fits.px.size());
        return images_[key] = slint::Image(buf);
    }
    std::shared_ptr<slint::VectorModel<Line>> model(const std::vector<Row>& rows) {
        auto out = std::make_shared<slint::VectorModel<Line>>();
        for (const Row& r : rows) {
            Line l{};
            l.title = r.title;
            l.text = ss(r.text);
            l.note = ss(r.note);
            l.stacks = ss(r.stacks);
            l.icon = image(r.icon, view_().get_line_side(), l.has_icon);
            l.pve = ss(r.pve);
            out->push_back(l);
        }
        return out;
    }
    void push() {
        namespace cs = castlemist::ui::shell;
        const View& v = view_();
        const auto& choice = cs::tooltip_choice();
        v.set_mode(choice.mode == tooltip::Mode::PvP ? 1 : choice.mode == tooltip::Mode::WvW ? 2 : 0);
        if (card_.state() == Card::State::Ready) {
            if (images_.size() > 400) images_.clear();
            const tooltip::Tooltip& t = card_.tip();
            bool has = false;
            v.set_icon(image(t.icon, v.get_icon_side(), has));
            v.set_has_icon(has);
            v.set_title(ss(t.title()));
            v.set_buff(t.buff);
            v.set_about(ss(cs::tooltip_about(t)));
            v.set_text(ss(t.text_locked ? "Text " + std::to_string(t.text_number) + " is locked" : t.text));
            v.set_text_dim(t.text_locked);
            v.set_corner(model(cs::tooltip_corner(t)));
            const std::vector<Row> rows = cs::tooltip_rows(t);
            v.set_pictures(std::any_of(rows.begin(), rows.end(), [](const Row& r) { return r.icon != 0; }));
            v.set_lines(model(rows));
            v.set_numbers(t.your_numbers);
            std::string below = t.mode_note;
            for (const auto* list : {&t.needs, &t.notes})
                for (const std::string& s : *list) below += (below.empty() ? "" : "\n") + s;
            v.set_below(ss(below));
            v.set_copied(false);
        }
        v.set_state(static_cast<int>(card_.state()));
    }

    std::function<const View&()> view_;
    std::function<float()> scale_;
    std::function<HWND()> top_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::map<uint64_t, slint::Image> images_;   ///< by file and size
    slint::Timer typing_, copied_, rest_;
    const void* owner_ = nullptr;
    bool holds_ = false;
    Card card_;
};

/// The main window's: Game content and the object tree take turns.
class MainTooltip final : public TooltipPane<TipView, TipLine> {
public:
    using TooltipPane::TooltipPane;
};

} // namespace castlemist::shell
