/// @file
/// @brief The window of Tools > Skill preview (tool_windows.h): ui/skill_preview.slint over the model of
///        castlemist/ui/shell_skills.h.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_swap.h"
#include "shell_content_tree.h"
#include "shell_ticker.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"
#include "wiki_hook.h"

#include "skill_preview.h"  // generated from ui/skill_preview.slint, in namespace cmskills

#include "skill_bar_view.h"

#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_character.h"
#include "castlemist/ui/shell_skills.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace kui = cmskills;
namespace fx = castlemist::skillfx;
using std::chrono::milliseconds;
using Tool = cm::SkillTool;

constexpr float kMostWidth = 1920.0f;   // physical px drawn; a wider pane scales it up
constexpr float kTurn = 0.0075f;        // radians a pixel of drag
constexpr std::array<float, 6> kSpeeds = {0.1f, 0.25f, 0.5f, 1.0f, 1.5f, 2.0f};
constexpr std::array<const char*, 6> kSpeedNames = {"0.1x", "0.25x", "0.5x", "1x", "1.5x", "2x"};

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(int w, int h, const std::vector<uint8_t>& px) {
    const size_t bytes = w > 0 && h > 0 ? static_cast<size_t>(w) * static_cast<size_t>(h) * 4 : 0;
    if (!bytes || px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    std::memcpy(buf.begin(), px.data(), bytes);
    return slint::Image(buf);
}

std::shared_ptr<slint::Model<slint::SharedString>> strings(const std::vector<std::string>& all) {
    auto out = std::make_shared<slint::VectorModel<slint::SharedString>>();
    for (const std::string& s : all) out->push_back(ss(s));
    return out;
}

// The list's rows, made when Slint asks for them: it asks only for those on show.
class SkillRows : public slint::Model<kui::SkRow> {
public:
    std::function<size_t()> count;
    std::function<kui::SkRow(size_t)> make;
    size_t row_count() const override { return count ? count() : 0; }
    std::optional<kui::SkRow> row_data(size_t i) const override {
        if (!make || i >= row_count()) return std::nullopt;
        return make(i);
    }
    void reset() { this->notify_reset(); }
    void changed(size_t i) {
        if (i < row_count()) this->notify_row_changed(i);
    }
};

// Who is open in the other windows: Character Creation first, then the Character Ripper.
std::vector<Tool::Who> open_characters() {
    std::vector<Tool::Who> out;
    if (const auto* t = char_tool(); t && t->editor().race() >= 0) {
        Tool::Who w;
        t->editor().composed(w.caster.manifest, w.caster.look);
        w.label = w.caster.manifest.name + " (Character Creation)";
        out.push_back(std::move(w));
    }
    if (const auto* t = ripper_tool(); t && t->has_character()) {
        Tool::Who w;
        w.caster.manifest = t->dressed_manifest();
        w.caster.look = t->assembly_options(false);
        w.label = w.caster.manifest.name + " (Character Ripper)";
        out.push_back(std::move(w));
    }
    return out;
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height
bool g_mute = false;           // the tour makes no sound

struct SkillWin {
    App& app;
    slint::ComponentHandle<kui::SkillPreviewWindow> ui = kui::SkillPreviewWindow::create();
    WikiHook<kui::Wiki> wiki;
    StarJoin<kui::Star> star;
    SkillBarView bar;
    std::shared_ptr<SkillRows> rows = std::make_shared<SkillRows>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer, rest_timer;
    ShellTicker ticker{[this] { tick(); }};
    std::chrono::steady_clock::time_point last;
    cm::Palette palette{};
    HWND top = nullptr;
    float width = 0, height = 0;   ///< of the picture, as Slint has it
    castlemist::ui::char_editor::RecentCache<slint::Image, uint64_t> images{768};   ///< by skill, or by Tool::picture_key(); and by size
    std::vector<std::string> filters;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit SkillWin(App& a) : app(a) {}
    ~SkillWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<kui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    kui::SkRow make(size_t i) {
        const Tool::Row t = tool->row(i);
        kui::SkRow r{};
        r.name = ss(t.name);
        r.about = ss(t.about);
        const int side = drawn_side(ui, ui->global<kui::Drawn>().get_row());
        const uint64_t key = castlemist::ui::sized_key(t.skill, side);
        if (const slint::Image* there = images.find(key)) {
            r.icon = *there;
            r.has_icon = true;
        } else if (const Tool::Icon* icon = tool->icon(i, side); icon && !icon->rgba.empty()) {
            r.icon = to_image(icon->width, icon->height, icon->rgba);
            r.has_icon = true;
            images.put(key, r.icon);
        }
        return r;
    }

    const slint::Image* picture(uint32_t type, uint32_t id, float points) {
        const int side = drawn_side(ui, points);
        const uint64_t key = castlemist::ui::sized_key(Tool::picture_key(type, id), side);
        if (const slint::Image* there = images.find(key)) return there;
        const Tool::Icon* icon = tool ? tool->picture_of(type, id, side) : nullptr;
        if (!icon || icon->rgba.empty()) return nullptr;
        images.put(key, to_image(icon->width, icon->height, icon->rgba));
        return images.find(key);
    }

    void wake() {
        if (!tool || !top || ticker.running()) return;
        last = std::chrono::steady_clock::now();
        ticker.run(top);
    }

    void tick() {
        const auto now = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        if (!tool) return ticker.stop();
        // Nobody says that a minimized window is back: it goes on asking (frame_pacer.h).
        if (top && IsIconic(top)) return;
        if (!tool->tick(dt)) ticker.stop();
    }

    void show_time() {
        const cm::SkillClock& c = tool->clock();
        const double at = std::min(c.at, c.total);
        ui->set_at(c.total > 0 ? static_cast<float>(at / c.total) : 0.0f);
        ui->set_time_text(ss(cm::skill_seconds(at) + " / " + cm::skill_seconds(c.total)));
        ui->set_playing(c.playing);
        ui->set_looping(c.loop);
        for (size_t i = 0; i < kSpeeds.size(); ++i)
            if (kSpeeds[i] == c.speed) ui->set_speed(static_cast<int>(i));
        const auto show = tool->show();
        ui->set_hit(show ? show->cast_at(at) : -1);
    }

    void show_detail() {
        const Tool::Info& d = tool->detail();
        ui->set_picked(d.any);
        ui->set_name(ss(d.name));
        ui->set_about(ss(d.about));
        ui->set_notes(strings(d.notes));
        ui->set_chain(strings(d.chain));
        ui->set_is_creature(tool->is_creature());
        wiki.pick(d.wiki);
        star.refresh();
        auto parts = std::make_shared<slint::VectorModel<kui::SkPart>>();
        for (const Tool::Part& p : d.parts) {
            kui::SkPart r{};
            r.time = ss(p.time);
            r.what = ss(p.what);
            r.can_open = p.model != 0;
            r.shown = p.shown;
            parts->push_back(r);
        }
        ui->set_parts(parts);
        auto marks = std::make_shared<slint::VectorModel<kui::SkMark>>();
        if (const auto show = tool->show(); show && (tool->fighting() || tool->playing_five())) {   // a line where each skill starts
            for (const auto& c : show->casts) {
                kui::SkMark r{};
                r.at = static_cast<float>(c.begin / show->total);
                r.kind = static_cast<int>(fx::MarkKind::CastEnd);
                marks->push_back(r);
            }
        } else if (show && show->total > 0)
            for (const fx::SkillMark& m : show->marks) {
                kui::SkMark r{};
                r.at = static_cast<float>(m.at / show->total);
                r.kind = static_cast<int>(m.kind);
                marks->push_back(r);
            }
        ui->set_marks(marks);
        ui->set_can_chain(tool->has_chain());
        show_people();
    }

    void show_people() {
        ui->set_people(strings(tool->is_creature() ? std::vector<std::string>{tool->detail().who} : tool->who_names()));
        ui->set_person(tool->who());
        ui->set_whole_chain(tool->whole_chain());
        ui->set_foe(tool->foe());
        ui->set_two_sides(tool->has_two_sides());
        ui->set_rings(tool->rings());
        ui->set_has_rings(tool->has_rings());
        ui->set_shake(tool->shake());
        ui->set_has_shake(tool->has_shake());
        ui->set_critical(tool->critical());
        ui->set_has_critical(tool->has_critical());
        ui->set_sound(tool->sound());
        ui->set_volume(static_cast<float>(tool->volume()) / 100.0f);
    }

    void show_page() {
        const cm::CreaturePage& p = tool->page();
        const bool same = ui->get_has_page() && str(ui->get_page_name()) == p.name;
        ui->set_has_page(static_cast<bool>(p));
        ui->set_page_name(ss(p.name));
        if (!same || ui->get_page_rows()->row_count() != p.skills.size() || p.rank != ui->get_page_rank()) {
            auto rows = std::make_shared<slint::VectorModel<kui::CrRow>>();
            for (const cm::CreaturePageRow& s : p.skills) {
                kui::CrRow r{};
                r.name = ss(s.name);
                r.about = ss(s.about);
                r.playable = s.playable;
                rows->push_back(r);
            }
            ui->set_page_rows(rows);
        }
        ui->set_page_note(ss(!p ? "" : p.skills.empty() ? (tool->reading() ? "Reading its skills..." : "The files name no skill for it.")
                             : p.order_known ? "The strongest first. Click one to see it." : "From its weapon. The order is not known. Click one to see it."));
        ui->set_page_ranks(strings(p.ranks));
        ui->set_page_rank(p.rank);
        ui->set_page_stages(strings(p.stages));
        ui->set_page_stage(tool->fight_stage());
        ui->set_page_fights(p.fights);
        ui->set_page_hides(p.hides);
        ui->set_page_appears(p.appears);
        ui->set_page_acts(strings(p.acts));
        ui->set_ring_words(ss(p.ring_words));
        ui->set_home_rings(tool->home_rings());
    }

    void show_now() {
        const uint32_t s = tool->picked_skill();
        ui->set_fighting(tool->fighting());
        ui->set_page_own(s == cm::kHideShow ? 1 : s == cm::kAppearShow ? 2 : 0);
        ui->set_has_link(s && !cm::is_own_show(s));
        ui->set_page_row(tool->page_row());
        ui->set_fight_now(ss(tool->fight_now()));
    }

    void show_filters() {
        const auto& chosen = tool->query().filters;
        if (!chosen.empty() && ui->get_chosen()->row_count() == 0) ui->set_filtering(true);
        std::vector<std::string> shown;
        for (const auto& name : chosen) shown.push_back(skills::shown_tag(name));
        ui->set_chosen(strings(shown));
        std::vector<std::string> choices;
        filters.clear();
        for (const auto& [name, count] : tool->counts()) {
            if (static_cast<int>(count.first) != ui->get_category() || std::ranges::find(chosen, name) != chosen.end()) continue;
            choices.push_back(skills::shown_tag(name) + "   (" + cm::format_count(count.second) + ")");
            filters.push_back(name);
        }
        ui->set_choices(strings(choices));
    }

    void show_compare() {
        const auto* a = tool->facts(tool->picked_skill());
        ui->set_can_compare(a != nullptr);
        ui->set_comparing(tool->comparing());
        if (!tool->comparing() || !a) return;
        const auto* b = tool->facts(tool->second());
        ui->set_has_second(b != nullptr);
        ui->set_first_name(ss(tool->title(tool->picked_skill())));
        ui->set_second_name(ss(!tool->second() ? "Pick another skill on the left" : !b ? "No facts for this skill" : tool->title(tool->second())));
        auto rows = std::make_shared<slint::VectorModel<kui::SkPair>>();
        const skills::Skill empty;
        for (const auto& line : skills::compare(*a, b ? *b : empty)) {
            kui::SkPair r{};
            r.a = ss(line.left);
            r.b = ss(line.right);
            r.higher = line.higher;
            rows->push_back(r);
        }
        ui->set_pairs(rows);
    }

    void changed(unsigned c) {
        if (c & Tool::Top) {
            ui->invoke_to_top();
            ui->set_search_text(ss(tool->query().typed));
            ui->set_who(tool->query().who);
            ui->set_weapon(tool->query().weapon);
        }
        if (c & (Tool::Rows | Tool::Detail)) show_compare();
        if (c & Tool::Rows) {
            ui->set_scanning(tool->scanning());
            ui->set_has_facts(!tool->counts().empty() || !tool->query().filters.empty());
            show_filters();
            rows->reset();
            ui->set_current(tool->picked_row());
            ui->set_count_text(ss(count_text()));
        }
        if ((c & Tool::Reveal) && tool->picked_row() >= 0) ui->invoke_reveal(tool->picked_row());
        if (c & Tool::Detail) show_detail();
        if (c & Tool::Bar) bar.show(*tool);
        else if (tool->bar_open() && (c & (Tool::Clock | Tool::Rows | Tool::Detail))) bar.playing(*tool);
        if (c & (Tool::Page | Tool::Rows)) show_page();
        if (c & (Tool::Page | Tool::Rows | Tool::Detail | Tool::Clock)) show_now();
        if (c & Tool::Options) show_people();
        if (c & (Tool::Stage | Tool::Status)) {
            const cm::SkillStageState& s = tool->stage();
            ui->set_ready(s.ready && s.error.empty());
            ui->set_error(ss(s.error));
            ui->set_look(static_cast<int>(s.look));
            ui->set_status(ss(tool->all_count() || !tool->reading() ? tool->status() : std::string()));
            ui->set_busy(tool->reading() || s.loading);
            ui->set_empty_text(ss(tool->empty_text()));
            if (!s.ready && !s.loading) ui->set_has_picture(false);
        }
        if (c & (Tool::Clock | Tool::Stage)) {
            show_time();
            wake();
        }
    }

    std::string count_text() const {
        const size_t all = tool->all_count(), n = tool->row_count();
        if (!all) return {};
        return cm::format_count(n) + (n == 1 ? " skill" : " skills") + (n < all ? " of " + cm::format_count(all) : "");
    }

    void search() {
        cm::SkillQuery q = tool->query();
        q.typed = str(ui->get_search_text());
        q.who = ui->get_who();
        q.weapon = q.who == cm::SkillQuery::Creatures ? 0 : ui->get_weapon();
        tool->search(std::move(q));
    }

    void wire() {
        wiki.join(ui->global<kui::Wiki>());
        star.join(ui->global<kui::Star>(), [this] { return tool ? tool->picked_thing() : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        bar.join(ui->global<kui::GameBar>(), ui->global<kui::FaceSides>(), [this](uint32_t type, uint32_t id, float points) { return picture(type, id, points); },
                 [this](std::function<void(Tool&)> fn) { act(std::move(fn)); });
        rows->count = [this] { return tool ? tool->row_count() : size_t(0); };
        rows->make = [this](size_t i) { return make(i); };
        ui->set_rows(rows);
        std::vector<std::string> who{"All skills"};
        for (int p = 1; p <= 9; ++p) who.push_back(cm::skill_profession(p));
        who.push_back("Creatures");
        ui->set_who_items(strings(who));
        std::vector<std::string> weapons{"Any weapon", "Not on a weapon"};
        for (const cm::SkillWeapon& w : cm::skill_weapons()) weapons.push_back(w.name);
        ui->set_weapon_items(strings(weapons));
        ui->set_speed_items(strings({kSpeedNames.begin(), kSpeedNames.end()}));
        ui->on_search_edited([this](slint::SharedString) {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(150), [this] {
                if (tool) search();
            });
        });
        ui->on_stop_scan([this] { act([](Tool& t) { t.stop_scan(); }); });
        ui->on_toggle_compare([this] { act([](Tool& t) { t.compare(!t.comparing()); }); });
        ui->on_group_changed([this] { act([this](Tool&) { show_filters(); }); });
        ui->on_add_filter([this](int i) {
            if (i < 0 || static_cast<size_t>(i) >= filters.size()) return;
            act([name = filters[static_cast<size_t>(i)]](Tool& t) {
                auto q = t.query();
                q.filters.push_back(name);
                t.search(std::move(q));
            });
        });
        ui->on_drop_filter([this](int i) {
            act([i](Tool& t) {
                auto q = t.query();
                if (i < 0 || static_cast<size_t>(i) >= q.filters.size()) return;
                q.filters.erase(q.filters.begin() + i);
                t.search(std::move(q));
            });
        });
        ui->on_filters_changed([this] { act([this](Tool&) { search(); }); });
        ui->on_row_picked([this](int row) {
            ui->set_current(row);
            // Not every row a held arrow key passes.
            rest_timer.start(slint::TimerMode::SingleShot, milliseconds(120), [this, row] {
                if (tool) tool->pick(row);
            });
        });
        ui->on_resized([this](float w, float h) {
            width = w;
            height = h;
            act([this](Tool&) { size(); });
        });
        ui->on_turned([this](float dx, float dy) { act([dx, dy](Tool& t) { t.turn(dx * kTurn, dy * kTurn); }); });
        ui->on_zoomed([this](float dy) { act([dy](Tool& t) { t.zoom(dy > 0 ? 0.88f : 1.136f); }); });
        ui->on_camera_reset([this] { act([](Tool& t) { t.reset_camera(); }); });
        ui->on_play_pressed([this] { act([](Tool& t) { t.play(!t.clock().playing); }); });
        ui->on_start_pressed([this] { act([](Tool& t) { t.to_start(); }); });
        ui->on_sought([this](float at) { act([at](Tool& t) { t.seek(static_cast<double>(at) * t.clock().total); }); });
        ui->on_loop_toggled([this] { act([](Tool& t) { t.set_loop(!t.clock().loop); }); });
        ui->on_speed_picked([this](int i) {
            act([i](Tool& t) {
                if (i >= 0 && static_cast<size_t>(i) < kSpeeds.size()) t.set_speed(kSpeeds[static_cast<size_t>(i)]);
            });
        });
        ui->on_look_picked([this](int look) { act([look](Tool& t) { t.set_look(static_cast<castlemist::render::WorldShading>(std::clamp(look, 0, 3))); }); });
        ui->on_sound_toggled([this] { act([](Tool& t) { t.set_sound(!t.sound()); }); });
        ui->on_volume_changed([this](float v) { act([v](Tool& t) { t.set_volume(static_cast<int>(v * 100.0f + 0.5f)); }); });
        ui->on_person_picked([this](int who) { act([who](Tool& t) { t.set_who(who); }); });
        ui->on_chain_toggled([this] { act([](Tool& t) { t.set_whole_chain(!t.whole_chain()); }); });
        ui->on_foe_picked([this](bool foe) { act([foe](Tool& t) { t.set_foe(foe); }); });
        ui->on_rings_toggled([this] { act([](Tool& t) { t.set_rings(!t.rings()); }); });
        ui->on_critical_toggled([this] { act([](Tool& t) { t.set_critical(!t.critical()); }); });
        ui->on_shake_toggled([this] { act([](Tool& t) { t.set_shake(!t.shake()); }); });
        ui->on_page_back([this] { act([](Tool& t) { t.close_creature(); }); });
        ui->on_page_asked([this] { act([](Tool& t) { t.open_creature(t.picked_creature(), t.picked_skill()); }); });
        ui->on_page_picked([this](int row) { act([row](Tool& t) { t.play_page_row(row); }); });
        ui->on_page_rank_picked([this](int rank) { act([rank](Tool& t) { t.set_fight_rank(rank); }); });
        ui->on_page_stage_picked([this](int stage) { act([stage](Tool& t) { t.set_fight_stage(stage); }); });
        ui->on_fight_pressed([this] { act([](Tool& t) { t.watch_fight(!(t.fighting() && t.clock().playing)); }); });
        ui->on_fight_next([this] { act([](Tool& t) { t.next_skill(); }); });
        ui->on_page_own_picked([this](int which) { act([which](Tool& t) { t.pick_skill(which == 1 ? cm::kHideShow : cm::kAppearShow, t.page().creature); }); });
        ui->on_home_rings_toggled([this] { act([](Tool& t) { t.set_home_rings(!t.home_rings()); }); });
        ui->on_show_link([this] { act([](Tool& t) { show_skill_link(t.picked_skill()); }); });
        ui->on_part_picked([this](int i) {
            act([i](Tool& t) {
                if (i >= 0 && static_cast<size_t>(i) < t.detail().parts.size()) t.seek(t.detail().parts[static_cast<size_t>(i)].at);
            });
        });
        ui->on_part_opened([this](int i) { act([i](Tool& t) { t.open_part(static_cast<size_t>(i)); }); });
        ui->on_show_object([this] { act([](Tool& t) { t.open_skill_object(); }); });
        ui->global<kui::Theme>().on_rescaled([this] { act([this](Tool&) { rows->reset(), bar.again(*tool); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_skill_preview_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_skill_preview_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void size() {
        const float scale = std::max(0.25f, ui->window().scale_factor());
        const float k = std::min(1.0f, kMostWidth / std::max(1.0f, width * scale));
        if (tool) tool->resize(static_cast<int>(width * scale * k), static_cast<int>(height * scale * k));
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        host.post = [weak = std::weak_ptr<bool>(alive)](std::function<void()> f) {
            slint::invoke_from_event_loop([weak, f = std::move(f)] {
                if (weak.lock()) f();
            });
        };
        host.characters = open_characters;
        host.open_object = [this](uint32_t pack, uint32_t offset) {
            if (app.content_tree) app.content_tree->show_object({pack, offset});
        };
        if (g_mute) host.sounds.play = [](castlemist::snd::Pcm&&) {};
        tool = std::make_unique<Tool>(std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_row = [this](size_t row) { rows->changed(row); };
        tool->on_picture = [this](cm::StagePicture p) {
            ui->set_picture(to_image(p.width, p.height, p.rgba));
            ui->set_has_picture(true);
        };
        colours();
        (void)ui->window().set_rendering_notifier([](slint::RenderingState state, slint::GraphicsAPI) { swap_without_waiting(state); });
        ui->show();
        tool->start();
        changed(~0u);
        // The native window exists once the event loop has made it.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            open_timer.stop();
            top = h;
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (app.top && app.top != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(app.top));
            dress_tool_window(top, app.top);
            if (g_place) place_skill_preview_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
            size();
        });
        // View > Theme changes the palette under the open window; who is open elsewhere changes too.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
            if (GetForegroundWindow() == top && tool->who_changed()) tool->refresh_who();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &search_timer, &rest_timer}) t->stop();
        ticker.stop();
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<SkillWin> g_skills;

} // namespace

void install_skill_preview_window(App& app) { g_app_shell = &app; }

void open_skill_preview_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_skills) {
        g_skills = std::make_unique<SkillWin>(*g_app_shell);
        if (g_place) place_skill_preview_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_skills->open();
    } else if (g_skills->top) {
        raise_tool_window(g_skills->top);
    }
}

void play_creature_skill(uint32_t creature, uint32_t skill) {
    open_skill_preview_window();
    if (g_skills && g_skills->tool) g_skills->tool->open_creature(creature, skill);
}

void close_skill_preview_window() {
    if (!g_skills) return;
    g_skills->close();
    g_skills.reset();
    // The program may end now: no thread of the picture outlives it.
    if (g_app_shell && g_app_shell->quitting)
        for (int i = 0; i < 2000 && !cm::SkillStage::idle(); ++i) Sleep(10);
}

HWND skill_preview_top() { return g_skills ? g_skills->top : nullptr; }
cm::SkillTool* skill_preview_tool() { return g_skills ? g_skills->tool.get() : nullptr; }
void mute_skill_preview() { g_mute = true; }
void choose_in_skill_bar(int what) {
    if (g_skills && g_skills->tool) g_skills->bar.open(*g_skills->tool, what);
}

void place_skill_preview_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_skills) return;
    g_skills->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_skills->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

} // namespace castlemist::shell
