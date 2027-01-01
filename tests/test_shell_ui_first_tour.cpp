/// @file
/// @brief The short tour for new users: when it is offered, its order, its places, and its
///        card and offer (src/shell/ui/first_tour.slint) drawn headless.

#include "test_framework.h"

#include "castlemist/ui/shell_first_tour.h"
#include "first_tour_card.h"
#include "shell_ui/headless.h"

#include <chrono>
#include <cstring>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>

using namespace castlemist::test::headless;
namespace shell = castlemist::ui::shell;

#define CHECK_MSG(cond, msg)                                                                 \
    do {                                                                                     \
        if (!(cond)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg));         \
    } while (0)

namespace {

/// A program whose settings and clock are here.
struct Fixture {
    uint64_t now = 50000;
    bool before = false, allowed = true;
    int saved = 0;
    shell::FirstTourHost host() {
        return {[this] { return now; }, [this] { return before; }, [this] { return allowed; }, [this] { ++saved; before = true; }};
    }
    /// The window's own steps, three a second, for @p seconds.
    void run(shell::FirstTour& t, double seconds, shell::TourScene scene = {}) {
        for (int i = 0; i < static_cast<int>(seconds * 1000 / 300); ++i) now += 300, t.tick(scene);
    }
};

constexpr shell::TourScene kBusy{.busy = true}, kAsking{.asking = true};
const shell::TourStep& step(const char* part) {
    for (const auto& s : shell::first_tour_steps())
        if (std::strcmp(s.part, part) == 0) return s;
    throw std::runtime_error(part);
}

} // namespace

// -------------------------------------------------------------- the steps --

CM_TEST(shell_first_tour, at_most_seven_short_steps) {
    const auto steps = shell::first_tour_steps();
    CHECK(steps.size() >= 3 && steps.size() <= 7);
    std::set<std::string> parts;
    for (const auto& s : steps) {
        CHECK_MSG(parts.insert(s.part).second, std::string("twice: ") + s.part);
        CHECK(std::strlen(s.title) > 0 && std::strlen(s.title) <= 24);
        for (const char* words : {s.text, s.empty}) {
            if (!words) continue;
            const std::string t = words;
            CHECK_MSG(!t.empty() && t.size() <= 140, t);
            CHECK_EQ(t.back(), '.');
            int sentences = 0;
            for (size_t i = 0; i < t.size(); ++i) sentences += t[i] == '.' && (i + 1 == t.size() || (t[i + 1] == ' '));
            CHECK_MSG(sentences <= 2, t);
        }
        // A part that can be empty says so in words of its own.
        CHECK_EQ(s.needs == shell::TourNeeds::Nothing, s.empty == nullptr);
    }
    CHECK_EQ(std::string(steps.front().part), std::string("file"));
    CHECK_EQ(std::string(steps.back().part), std::string("help"));
}

CM_TEST(shell_first_tour, an_empty_part_says_what_will_be_there) {
    const shell::TourFacts none, open{.archive = true}, raw{.archive = true, .entry = true},
        model{.archive = true, .entry = true, .can_export = true};
    const auto full = [](const char* part, const shell::TourFacts& f) { return shell::tour_text(step(part), f) == step(part).text; };
    for (const char* part : {"file", "tree", "search"}) {
        CHECK(!full(part, none));
        CHECK(full(part, open));
    }
    CHECK(!full("view", open));
    CHECK(full("view", raw));
    CHECK(!full("export", raw));
    CHECK(full("export", model));
    for (const char* part : {"tools", "help"}) CHECK(full(part, none) && full(part, model));
}

// -------------------------------------------------------------- the offer --

CM_TEST(shell_first_tour, offered_once_at_a_quiet_first_start) {
    Fixture f;
    {
        shell::FirstTour t(f.host());
        f.run(t, 1.5);
        CHECK(!t.state().offer);
        f.run(t, 1);
        CHECK(t.state().offer && !t.state().running);
        CHECK_EQ(f.saved, 1);
        f.run(t, 600);
        CHECK(t.state().offer);
        CHECK_EQ(f.saved, 1);
    }
    // Not answered, and the program was closed: the next start is no first start.
    shell::FirstTour again(f.host());
    f.run(again, 60);
    CHECK(!again.state().offer);
}

CM_TEST(shell_first_tour, never_offered_to_someone_who_was_here_or_in_a_test) {
    Fixture f;
    f.before = true;
    shell::FirstTour known(f.host());
    f.run(known, 60);
    CHECK(!known.state().offer);
    f.before = false;
    f.allowed = false;
    shell::FirstTour test(f.host());
    f.allowed = true;
    f.run(test, 60);
    CHECK(!test.state().offer);
    CHECK_EQ(f.saved, 0);
    // The Help menu shows it all the same, and saves nothing.
    test.start();
    CHECK(test.state().running);
    CHECK_EQ(f.saved, 0);

    CHECK(shell::tour_may_offer({}, false));
    CHECK(!shell::tour_may_offer({"C:/Games/Gw2.dat"}, false));
    CHECK(!shell::tour_may_offer({"--classic"}, false));
    CHECK(!shell::tour_may_offer({}, true));
}

CM_TEST(shell_first_tour, the_offer_waits_while_the_window_reads_or_asks) {
    Fixture f;
    shell::FirstTour t(f.host());
    f.run(t, 30, kBusy);
    CHECK(!t.state().offer);
    f.run(t, 30, kAsking);
    CHECK(!t.state().offer);
    CHECK_EQ(f.saved, 0);
    f.run(t, 1);
    f.run(t, 0.3, kBusy);
    f.run(t, 1.5);
    CHECK(!t.state().offer);   // the quiet starts again
    f.run(t, 1);
    CHECK(t.state().offer);
    f.run(t, 0.6, kBusy);      // a click's short wait
    CHECK(t.state().offer);
    f.run(t, 0.3);
    f.run(t, 2, kBusy);        // real work
    CHECK(!t.state().offer);
    f.run(t, 3);
    CHECK(t.state().offer);
    f.run(t, 0.3, kAsking);    // a question: at once
    CHECK(!t.state().offer);
    f.run(t, 3);
    CHECK(t.state().offer);
    CHECK_EQ(f.saved, 1);
}

CM_TEST(shell_first_tour, an_answer_ends_the_offer) {
    for (const bool yes : {false, true}) {
        Fixture f;
        shell::FirstTour t(f.host());
        t.accept(), t.decline();   // no offer yet: nothing to answer
        CHECK(t.state() == shell::FirstTour::State{});
        f.run(t, 3);
        yes ? t.accept() : t.decline();
        CHECK_EQ(t.state().running, yes);
        CHECK(!t.state().offer);
        t.end();
        f.run(t, 600);
        CHECK(t.state() == shell::FirstTour::State{});
        CHECK_EQ(f.saved, 1);
    }
    // Started from the menu before the offer came: it comes no more, at this start and the next.
    Fixture f;
    shell::FirstTour t(f.host());
    t.start();
    CHECK_EQ(f.saved, 1);
    t.end();
    f.run(t, 60);
    CHECK(!t.state().offer);
}

// --------------------------------------------------------------- the order --

CM_TEST(shell_first_tour, goes_on_back_and_ends) {
    Fixture f;
    shell::FirstTour t(f.host());
    const size_t n = shell::first_tour_steps().size();
    t.next(), t.back(), t.end();   // it does not run
    CHECK(t.state() == shell::FirstTour::State{});
    t.start();
    for (size_t i = 0; i < n; ++i) {
        CHECK(t.state().running);
        CHECK_EQ(t.state().step, i);
        t.next();
    }
    CHECK(!t.state().running);
    t.start();
    t.back();
    CHECK(t.state().running);
    CHECK_EQ(t.state().step, 0u);
    t.key(shell::TourKey::Next), t.key(shell::TourKey::Next), t.key(shell::TourKey::Back);
    CHECK_EQ(t.state().step, 1u);
    t.start();   // from the menu again
    CHECK_EQ(t.state().step, 0u);
    t.next();
    t.key(shell::TourKey::End);
    CHECK(!t.state().running);
    // A tick does not touch a tour that runs.
    t.start();
    f.run(t, 60, kAsking);
    CHECK(t.state().running);
}

// --------------------------------------------------------------- the place --

CM_TEST(shell_first_tour, the_card_goes_beside_the_part) {
    const float w = 1000, h = 560, cw = 370, ch = 150;
    const auto apart = [&](const shell::TourSpot& s) {
        const auto& f = s.frame;
        return s.x >= f.x + f.w || s.x + cw <= f.x || s.y >= f.y + f.h || s.y + ch <= f.y;
    };
    const auto within = [&](const shell::TourSpot& s) {
        return s.x >= 0 && s.y >= 0 && s.x + cw <= w && s.y + ch <= h && s.frame.x >= 0 && s.frame.y >= 0 &&
               s.frame.x + s.frame.w <= w && s.frame.y + s.frame.h <= h;
    };
    const auto place = [&](shell::TourBox b) {
        const auto s = shell::tour_place(b, w, h, cw, ch);
        CHECK(s.framed);
        CHECK(within(s));
        CHECK(apart(s));
        CHECK(!s.covers);
        return s;
    };
    CHECK(place({110, 10, 40, 28}).y > 38);                 // a menu: below it
    CHECK(place({0, 48, 170, 484}).x > 170);                // the tree: right of it
    CHECK(place({464, 48, 536, 484}).x + cw < 464);         // the preview of the smallest window: left of it
    CHECK(place({10, 500, 980, 28}).y + ch < 500);          // a line at the bottom: above it
}

CM_TEST(shell_first_tour, a_hidden_part_gets_no_frame_and_the_card_the_middle) {
    const float w = 1000, h = 560, cw = 370, ch = 150;
    for (const shell::TourBox part : {shell::TourBox{}, shell::TourBox{100, 100, 0, 300}, shell::TourBox{100, 100, 300, 2},
                                      shell::TourBox{1200, 100, 80, 80}, shell::TourBox{100, -90, 80, 80}, shell::TourBox{100, 100, -50, 60}}) {
        const auto s = shell::tour_place(part, w, h, cw, ch);
        CHECK(!s.framed && !s.covers);
        CHECK_EQ(s.x, (w - cw) / 2);
        CHECK_EQ(s.y, (h - ch) / 2);
    }
    // No room beside it: over it, and said so, for the native view must give way then.
    const auto s = shell::tour_place({100, 60, 800, 440}, w, h, cw, ch);
    CHECK(s.framed && s.covers);
    // A window smaller than the card.
    const auto tiny = shell::tour_place({}, 200, 100, cw, ch);
    CHECK(tiny.x == 0 && tiny.y == 0);
}

// ------------------------------------------------------------- the picture --

namespace {

struct Clicks {
    int accept = 0, decline = 0, next = 0, back = 0, end = 0, below = 0;
    bool operator==(const Clicks&) const = default;
};

struct Bench {
    slint::ComponentHandle<cmfirsttour::FirstTourWindow> ui;
    Clicks n;
    Bench() : ui((use_platform(), cmfirsttour::FirstTourWindow::create())) {
        const auto& g = global();
        g.on_accept([this] { ++n.accept; });
        g.on_decline([this] { ++n.decline; });
        g.on_next([this] { ++n.next; });
        g.on_back([this] { ++n.back; });
        g.on_end([this] { ++n.end; });
        ui->on_below_clicked([this] { ++n.below; });
        g.on_place([](cmfirsttour::TourBox p, float w, float h, float cw, float ch) {
            const auto s = shell::tour_place({p.x, p.y, p.w, p.h}, w, h, cw, ch);
            cmfirsttour::TourSpot out{};
            out.framed = s.framed;
            out.frame.x = s.frame.x, out.frame.y = s.frame.y, out.frame.w = s.frame.w, out.frame.h = s.frame.h;
            out.x = s.x, out.y = s.y, out.covers = s.covers;
            return out;
        });
        ui->show();
    }
    const cmfirsttour::FirstTour& global() { return ui->global<cmfirsttour::FirstTour>(); }
    void step(size_t i, float x, float y, float w, float h) {
        const auto all = shell::first_tour_steps();
        const auto& g = global();
        g.set_title(all[i].title);
        g.set_text(all[i].text);
        g.set_count(slint::SharedString(std::to_string(i + 1) + " of " + std::to_string(all.size())));
        g.set_first(i == 0);
        g.set_last(i + 1 == all.size());
        cmfirsttour::TourBox b{};
        b.x = x, b.y = y, b.w = w, b.h = h;
        ui->set_part(b);
        g.set_running(true);
    }
    /// Once the fade is over.
    Drawing draw(const char* name, int w = 800, int h = 480, float scale = 1) {
        draw_window(ui->window(), w, h, scale, "first-tour-warm-up");
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        return draw_window(ui->window(), w, h, scale, name);
    }
    Clicks click(float x, float y) {
        n = {};
        const slint::LogicalPosition at({x, y});
        ui->window().dispatch_pointer_move_event(at);
        ui->window().dispatch_pointer_press_event(at, slint::PointerEventButton::Left);
        ui->window().dispatch_pointer_release_event(at, slint::PointerEventButton::Left);
        return n;
    }
    Clicks press(const slint::SharedString& key) {
        n = {};
        ui->window().dispatch_key_press_event(key);
        ui->window().dispatch_key_release_event(key);
        return n;
    }
    /// What the clicks along the line y = @p y asked for, in order from the left.
    std::string along(float y, float x0, float x1) {
        std::string out;
        for (float x = x0; x < x1; x += 4) {
            const Clicks c = click(x, y);
            const char k = c.accept ? 'A' : c.decline ? 'D' : c.next ? 'N' : c.back ? 'B' : c.end ? 'E' : c.below ? '-' : ' ';
            if (out.empty() || out.back() != k) out += k;
        }
        return out;
    }
    /// The buttons of a card in the middle of an 800 x 480 window, from the left.
    std::string buttons() {
        std::string row, out;
        for (float y = 340; y > 200 && row.find('N') == std::string::npos; y -= 6) row = along(y, 210, 590);
        for (const char c : row)
            if (c != ' ') out += c;
        return out;
    }
};

bool same(slint::Rgb8Pixel a, slint::Rgb8Pixel b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

} // namespace

CM_TEST(shell_ui_first_tour, the_offer_is_one_line_with_two_answers) {
    Bench b;
    const Drawing none = b.draw("first-tour-none");
    b.global().set_offer(true);
    const Changed line = difference(none, b.draw("first-tour-offer"));
    CHECK_EQ(line.y1, 479);
    CHECK_EQ(line.h(), 42);
    const std::string order = b.along(458, 2, 790);
    CHECK_MSG(order.find('A') < order.find('D') && order.find('D') != std::string::npos, order);
}

CM_TEST(shell_ui_first_tour, a_step_frames_its_part_and_darkens_the_rest) {
    Bench b;
    const Drawing plain = b.draw("first-tour-plain");
    b.step(1, 0, 48, 200, 400);
    const Drawing d = b.draw("first-tour-step");
    CHECK(same(d.at(100, 250), plain.at(100, 250)));    // the part keeps its light
    CHECK(d.at(780, 20).r < plain.at(780, 20).r);       // the rest is darker
    CHECK(d.at(100, 470).r < plain.at(100, 470).r);
    CHECK(!same(d.at(203, 250), plain.at(203, 250)));   // the frame
    CHECK(!b.ui->get_covers());
    // A hidden part: no light spot, and the card in the middle.
    b.step(1, 0, 0, 0, 0);
    const Drawing hidden = b.draw("first-tour-hidden");
    CHECK(same(hidden.at(100, 250), hidden.at(780, 20)));
    CHECK(!same(hidden.at(400, 240), hidden.at(780, 20)));
    // A new size while it runs.
    b.step(1, 0, 48, 200, 240);
    const Drawing small = b.draw("first-tour-resized", 620, 330);
    CHECK_EQ(small.w, 620);
    CHECK(same(small.at(100, 200), plain.at(100, 200)));
    b.global().set_running(false);
    CHECK(difference(plain, b.draw("first-tour-over")).w() <= 0);
}

CM_TEST(shell_ui_first_tour, buttons_and_keys_ask_for_their_own_step) {
    Bench b;
    b.step(1, 0, 0, 0, 0);
    b.draw("first-tour-buttons");
    CHECK_EQ(b.buttons(), std::string("EBN"));   // Skip, Back, Next, and nothing of the window below
    CHECK(b.click(20, 20) == Clicks{});      // beside the card: nothing at all
    namespace keys = slint::platform::key_codes;
    CHECK(b.press(keys::Return) == (Clicks{.next = 1}));
    CHECK(b.press(keys::RightArrow) == (Clicks{.next = 1}));
    CHECK(b.press(keys::LeftArrow) == (Clicks{.back = 1}));
    CHECK(b.press(keys::Escape) == (Clicks{.end = 1}));
    CHECK(b.press("x") == Clicks{});
    // The last step: no Skip.
    b.step(shell::first_tour_steps().size() - 1, 0, 0, 0, 0);
    b.draw("first-tour-last");
    CHECK_EQ(b.buttons(), std::string("BN"));
}

CM_TEST(shell_ui_first_tour, every_step_fits_in_both_themes_and_at_larger_scales) {
    Bench b;
    const auto& theme = b.ui->global<cmfirsttour::Theme>();
    for (const bool light : {false, true}) {
        if (light) {
            theme.set_dark(false);
            theme.set_bg(slint::Color::from_rgb_uint8(0xf5, 0xf6, 0xf8));
            theme.set_panel(slint::Color::from_rgb_uint8(0xff, 0xff, 0xff));
            theme.set_raised(slint::Color::from_rgb_uint8(0xff, 0xff, 0xff));
            theme.set_hairline(slint::Color::from_rgb_uint8(0xd8, 0xdc, 0xe4));
            theme.set_text(slint::Color::from_rgb_uint8(0x1c, 0x1f, 0x26));
            theme.set_muted(slint::Color::from_rgb_uint8(0x5a, 0x62, 0x75));
        }
        for (size_t i = 0; i < shell::first_tour_steps().size(); ++i)
            for (const float scale : {1.0f, 1.5f, 2.0f}) {
                b.step(i, 110, 10, 40, 28);
                const std::string name = "first-tour-" + std::to_string(i + 1) + (light ? "-light" : "-dark");
                const Drawing d = b.draw(name.c_str(), 620, 330, scale);
                // The card ends inside the window: its last rows are the darkened window again.
                CHECK(same(d.at(d.w / 3, d.h - 2), d.at(2, d.h - 2)));
                CHECK(!b.ui->get_covers());
            }
    }
}
