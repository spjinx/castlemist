/// @file
/// @brief The skill bar of the Skill preview's window: fills the global GameBar of ui/game_bar.slint from the SkillTool
///        and brings its clicks back. Only for skill_preview_window.cpp, after the generated skill_preview.h.
#pragma once

#include <algorithm>
#include <cctype>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "shown_text.h"

#include "castlemist/ui/shell_skills.h"

namespace castlemist::shell {

class SkillBarView {
public:
    using Tool = castlemist::ui::shell::SkillTool;
    using Row = castlemist::ui::shell::BarRow;
    SkillBarView() = default;
    ~SkillBarView() { rows_->owner = nullptr; }
    SkillBarView(const SkillBarView&) = delete;
    SkillBarView& operator=(const SkillBarView&) = delete;

    /// The picture of a skill (64), a skin (66) or a file (Tool::kFilePicture, kBackPicture) when it is there, at the size it is drawn;
    /// it is asked for when not.
    using Picture = std::function<const slint::Image*(uint32_t type, uint32_t id, float points)>;
    using Act = std::function<void(std::function<void(Tool&)>)>;   ///< runs it on the tool on the next turn

    static constexpr int kMainSkin = 20, kOffSkin = 21, kPet = 22, kTraits = 23, kLine = 30;   ///< in GameBar.choosing; kLine and the two after it: what goes into a trait line

    void join(const cmskills::GameBar& g, const cmskills::FaceSides& faces, Picture picture, Act act) {
        bar_ = &g;
        faces_ = &faces;
        picture_ = std::move(picture);
        act_ = std::move(act);
        rows_->owner = this;
        g.set_rows(rows_);
        g.set_buttons(buttons_);
        std::vector<std::string> professions;
        for (int p = 1; p <= 9; ++p) professions.push_back(castlemist::ui::shell::skill_profession(p));
        g.set_professions(strings(professions));
        g.on_asked([this] { act_([](Tool& t) { t.open_bar(); }); });
        g.on_back([this] { act_([](Tool& t) { t.close_bar(); }); });
        g.on_profession_picked([this](int i) { change([i](auto& s, const auto&) { s.profession = static_cast<uint8_t>(i + 1), s.form = 0; }); });
        g.on_spec_picked([this](int i) { change([i](auto& s, const auto& p) { s.spec = static_cast<uint8_t>(id(p.specs, i)), s.form = 0; }); });
        g.on_water_toggled([this] { change([](auto& s, const auto&) { s.in_water = !s.in_water, s.form = 0; }); });
        g.on_main_picked([this](int i) { change([i](auto& s, const auto& p) { s.main = static_cast<uint8_t>(id(p.main, i)); }); });
        g.on_off_picked([this](int i) { change([i](auto& s, const auto& p) { s.off = static_cast<uint8_t>(id(p.off, i)); }); });
        g.on_state_picked([this](int i) {
            change([i](auto& s, const auto& p) {
                const auto now = static_cast<uint8_t>(id(p.states, i));
                if (now == s.second && p.second_title == "Other legend") s.second = s.state;   // the two change places
                s.state = now;
            });
        });
        g.on_second_picked([this](int i) { change([i](auto& s, const auto& p) { s.second = static_cast<uint8_t>(id(p.seconds, i)); }); });
        g.on_form_picked([this](int i) { change([i](auto& s, const auto& p) { s.form = id(p.forms, i); }); });
        g.on_tick_toggled([this](int i) {
            change([i](auto& s, const auto& p) {
                if (i < 0 || static_cast<size_t>(i) >= p.boons.size()) return;
                const uint32_t boon = p.boons[static_cast<size_t>(i)].id;
                if (!std::erase(s.buffs, boon)) s.buffs.push_back(boon);
            });
        });
        g.on_pressed([this](int place) { act_([place](Tool& t) { t.press_bar(place); }); });
        g.on_play_five([this] { act_([](Tool& t) { t.play_five(); }); });
        g.on_trait_clicked([this](int line, int at) {
            act_([line, at](Tool& t) { t.click_bar_trait(static_cast<size_t>(line), static_cast<size_t>(at)); });
        });
        g.on_choose([this](int what) { act_([this, what](Tool& t) { open(t, what == bar_->get_choosing() ? -1 : what); }); });
        g.on_searched([this](slint::SharedString s) {
            const std::string typed{std::string_view(s)};
            act_([this, typed](Tool& t) { typed_ = typed, fill(t); });
        });
        g.on_row_picked([this](int row) { act_([this, row](Tool& t) { take(t, row); }); });
    }

    /// After a Bar change of the tool.
    void show(const Tool& t) {
        const cmskills::GameBar& g = *bar_;
        const castlemist::ui::shell::BarPage& p = t.bar();
        g.set_open(t.bar_open());
        g.set_ready(t.bar_ready());
        g.set_five(t.playing_five());
        if (!t.bar_ready()) {
            g.set_choosing(-1);
            return;
        }
        g.set_profession(p.setup.profession - 1);
        g.set_water(p.setup.in_water);
        const auto box = [](const castlemist::ui::shell::BarBox& b) {
            std::vector<std::string> names;
            for (const auto& r : b.rows) names.push_back(r.name);
            return strings(names);
        };
        g.set_specs(box(p.specs)), g.set_spec(p.specs.current);
        g.set_mains(box(p.main)), g.set_main(p.main.current);
        g.set_offs(box(p.off)), g.set_off(p.off.current);
        g.set_state_title(ss(p.state_title)), g.set_states(box(p.states)), g.set_state(p.states.current);
        g.set_second_title(ss(p.second_title)), g.set_seconds(box(p.seconds)), g.set_second(p.seconds.current);
        g.set_forms(box(p.forms)), g.set_form(p.forms.current);
        g.set_pet(ss(p.pets.current >= 0 ? p.pets.rows[static_cast<size_t>(p.pets.current)].name : ""));
        g.set_main_skin(ss(t.bar_skin_name(false)));
        g.set_off_skin(ss(p.off.rows.empty() ? "" : t.bar_skin_name(true)));
        g.set_traits(ss(t.bar_traits()));
        show_lines(t);
        auto ticks = std::make_shared<slint::VectorModel<cmskills::GbTick>>();
        for (const auto& b : p.boons) {
            cmskills::GbTick r{};
            r.name = ss(b.name);
            r.on = b.on;
            ticks->push_back(r);
        }
        g.set_ticks(ticks);
        for (size_t i = 0; i < p.buttons.size(); ++i) {
            const auto& b = p.buttons[i];
            cmskills::GbButton r{};
            r.key = ss(castlemist::ui::shell::bar_key(static_cast<int>(i)));
            r.name = ss(b.name);
            r.word = ss(castlemist::ui::shell::longest_word(b.name));
            r.has_skill = b.skill != 0;
            r.live = b.playable || b.changes || b.on;
            r.on = b.on;
            if (const slint::Image* there = b.skill ? picture_(castlemist::ui::shell::kSkillType, b.skill, i < 10 ? g.get_slot_side() : g.get_key_side()) : nullptr) r.icon = *there, r.has_icon = true;
            if (i < buttons_->row_count()) buttons_->set_row_data(i, r);
            else buttons_->push_back(r);
        }
        if (setup_ != p.setup) {   // what fits is another list now
            setup_ = p.setup;
            const int what = g.get_choosing();
            if (what == kOffSkin && p.off.rows.empty()) open(t, -1);
            else if (what >= 0) fill(t);
        }
        rows_->pictures_came();
        playing(t);
    }
    /// The window went to a screen of another scale: the pictures are asked for again.
    void again(const Tool& t) {
        rows_->set(std::move(rows_->all));
        show(t);
    }
    void playing(const Tool& t) { bar_->set_playing(t.bar_place()); }

    /// Opens the list of what can go into a place, kMainSkin, kOffSkin, kPet, or the traits; -1 closes it.
    void open(const Tool& t, int what) {
        typed_.clear();
        bar_->set_typed({});
        bar_->set_choosing(what);
        show_lines(t);
        fill(t);
    }

private:
    static slint::SharedString ss(std::string_view s) { return shown_text(s); }
    static std::shared_ptr<slint::Model<slint::SharedString>> strings(const std::vector<std::string>& all) {
        auto out = std::make_shared<slint::VectorModel<slint::SharedString>>();
        for (const std::string& s : all) out->push_back(ss(s));
        return out;
    }
    static uint32_t id(const castlemist::ui::shell::BarBox& b, int row) {
        return row >= 0 && static_cast<size_t>(row) < b.rows.size() ? b.rows[static_cast<size_t>(row)].id : 0;
    }

    // Made when Slint asks: only the rows on show read their pictures.
    struct Rows : slint::Model<cmskills::GbRow> {
        SkillBarView* owner = nullptr;
        std::vector<Row> all;
        mutable std::set<size_t> waiting;
        size_t row_count() const override { return all.size(); }
        std::optional<cmskills::GbRow> row_data(size_t i) const override {
            if (i >= all.size()) return std::nullopt;
            cmskills::GbRow r{};
            r.name = ss(all[i].name);
            r.about = ss(all[i].about);
            if (const slint::Image* there = owner && all[i].icon ? owner->picture_(all[i].icon_type, all[i].icon, owner->bar_->get_choice_side()) : nullptr) r.icon = *there, r.has_icon = true;
            else waiting.insert(i);
            return r;
        }
        void set(std::vector<Row> rows) {
            all = std::move(rows);
            waiting.clear();
            this->notify_reset();
        }
        void pictures_came() {
            const std::set<size_t> now = std::exchange(waiting, {});
            for (const size_t i : now)
                if (i < all.size()) this->notify_row_changed(i);
        }
    };

    // Only while they are on show: their pictures are read then.
    void show_lines(const Tool& t) {
        if (bar_->get_choosing() < kTraits) return;
        const auto cell = [&](const castlemist::ui::shell::BuildTool::Cell& from, bool can, float points) {
            cmskills::BdCell c{};
            c.name = ss(from.name);
            c.empty = from.name.empty();
            c.can = can;
            c.on = from.on;
            if (const slint::Image* there = from.icon ? picture_(Tool::kFilePicture, from.icon, points) : nullptr) c.icon = *there;
            return c;
        };
        const auto cells = [&](const std::vector<castlemist::ui::shell::BuildTool::Cell>& all, bool can, float points) {
            auto out = std::make_shared<slint::VectorModel<cmskills::BdCell>>();
            for (const auto& c : all) out->push_back(cell(c, can, points));
            return out;
        };
        auto lines = std::make_shared<slint::VectorModel<cmskills::BdLine>>();
        for (const auto& from : t.bar_lines()) {
            cmskills::BdLine l{};
            l.spec = cell(from.spec, true, faces_->get_spec());
            l.elite = from.elite;
            if (const slint::Image* there = from.background ? picture_(Tool::kBackPicture, from.background, 0) : nullptr) l.background = *there;
            l.minors = cells(from.minors, false, faces_->get_minor());
            l.majors = cells(from.majors, true, faces_->get_major());
            lines->push_back(l);
        }
        bar_->set_lines(lines);
    }

    template <class Fn> void change(Fn fn) {
        act_([fn](Tool& t) {
            if (!t.bar_ready()) return;
            castlemist::skillfx::BarSetup s = t.bar().setup;
            fn(s, t.bar());
            t.set_bar_setup(std::move(s));
        });
    }

    void fill(const Tool& t) {
        const cmskills::GameBar& g = *bar_;
        const int what = g.get_choosing();
        std::vector<Row> all;
        if (what == kMainSkin || what == kOffSkin) {
            all = t.bar_skins(what == kOffSkin);
        } else if (what == kPet) {
            for (const auto& p : t.bar().pets.rows) all.push_back({p.id, p.name, "", 0, 0, p.on});
        } else if (what >= kLine) {
            all = t.bar_line_choices(static_cast<size_t>(what - kLine));
        } else if (what >= 0 && what != kTraits) {
            all = t.bar_choices(what);
        }
        g.set_choose_title(ss(what == kMainSkin && t.bar().off.rows.empty() ? "Skin of the weapon" : what == kMainSkin ? "Skin in the main hand" : what == kOffSkin ? "Skin in the off hand" : what == kPet ? "Pet" : what >= kLine ? "Trait line " + std::to_string(what - kLine + 1)
                              : what == castlemist::ui::shell::kBarPicks ? "Heal" : what == castlemist::ui::shell::kBarKeys - 1 ? "Elite" : "Utility"));
        if (!typed_.empty()) {
            const auto low = [](std::string s) {
                std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(c < 128 ? std::tolower(c) : c); });
                return s;
            };
            std::erase_if(all, [&, want = low(typed_)](const Row& r) { return low(r.name).find(want) == std::string::npos; });
        }
        const auto now = std::ranges::find(all, true, &Row::now);
        g.set_row(now == all.end() ? -1 : static_cast<int>(now - all.begin()));
        rows_->set(std::move(all));
    }

    void take(Tool& t, int row) {
        const int what = bar_->get_choosing();
        if (row < 0 || static_cast<size_t>(row) >= rows_->all.size()) return;
        const uint32_t picked = rows_->all[static_cast<size_t>(row)].id;
        if (what == kMainSkin || what == kOffSkin) {   // stays open: one after the other can be tried
            t.choose_skin(what == kOffSkin, picked);
            for (size_t i = 0; i < rows_->all.size(); ++i) rows_->all[i].now = i == static_cast<size_t>(row);
            return bar_->set_row(row);
        }
        open(t, what >= kLine ? kTraits : -1);
        if (what >= kLine) {
            t.choose_line(static_cast<size_t>(what - kLine), static_cast<uint8_t>(picked));
        } else if (what == kPet) {
            auto s = t.bar().setup;
            s.pet = picked;
            t.set_bar_setup(std::move(s));
        } else {
            t.choose_bar(what, picked);
        }
    }

    const cmskills::GameBar* bar_ = nullptr;   ///< the window's, which outlives this
    const cmskills::FaceSides* faces_ = nullptr;   ///< the same
    Picture picture_;
    Act act_;
    std::shared_ptr<Rows> rows_ = std::make_shared<Rows>();
    std::shared_ptr<slint::VectorModel<cmskills::GbButton>> buttons_ = std::make_shared<slint::VectorModel<cmskills::GbButton>>();
    castlemist::skillfx::BarSetup setup_{};
    std::string typed_;
};

} // namespace castlemist::shell
