/// @file
/// @brief Tools > Builds (castlemist/ui/shell_builds.h): what a pasted link shows, a wrong one, the
///        clicks that make a build, undo, and what is asked of the app. The app is a made-up one.

#include "test_framework.h"

#include "castlemist/ui/shell_builds.h"
#include "castlemist/ui/shell_windows.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using Tool = BuildTool;
using Place = Tool::Place;
using Thing = Tool::Thing;

constexpr uint8_t kRanger = 4, kRevenant = 9;

bool pump_until(const std::function<bool()>& done, int budget_ms = 10000) {
    const auto start = std::chrono::steady_clock::now();
    while (!done()) {
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(budget_ms)) return false;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
    return true;
}

std::shared_ptr<const Tool::Data> made_up() {
    auto d = std::make_shared<Tool::Data>();
    build::Book& b = d->book;
    uint32_t trait = 100;
    static constexpr std::tuple<int, int, bool> kSpecs[] = {{8, 4, false}, {30, 4, false}, {5, 4, true}, {3, 9, false}, {52, 9, true}};
    for (const auto& [id, profession, elite] : kSpecs) {
        build::Spec s;
        s.id = static_cast<uint8_t>(id), s.profession = static_cast<uint8_t>(profession), s.elite = elite, s.background = 9000u + id;
        for (uint32_t& t : s.minors) t = trait++;
        for (uint32_t& t : s.majors) t = trait++;
        b.specs.push_back(s);
        d->names.specs[s.id] = {"Line " + std::to_string(id), "About it.", 8000u + s.id, false};
    }
    for (uint32_t t = 100; t < trait; ++t) {
        d->names.traits[t] = {"Trait " + std::to_string(t), {}, t, false};
        b.trait_at[t] = {{1, t}, 0, 0, 0};
    }
    using build::Use;
    b.skills = {{100, kRanger, 0, 0, Use::Heal, false, true, 1000},    {101, kRanger, 0, 0, Use::Utility, false, true, 1001},
                {102, kRanger, 0, 0, Use::Utility, false, false, 1002}, {103, kRanger, 0, 5, Use::Utility, false, true, 1003},
                {104, kRanger, 0, 0, Use::Elite, false, true, 1004}};
    uint16_t palette = 200;
    for (const Use use : {Use::Heal, Use::Utility, Use::Utility, Use::Utility, Use::Elite}) {
        for (uint8_t l = 1; l <= chat::kLegends; ++l)
            b.skills.push_back({palette, kRevenant, l, uint8_t(l == 1 ? 52 : 0), use, false, true, palette * 10u + l});
        ++palette;
    }
    for (const build::Skill& s : b.skills) {
        d->names.skills[s.skill] = {"Skill no. " + std::to_string(s.skill), {}, s.skill, s.skill == 1001};
        b.skill_at[s.skill] = {{1, s.skill}, 0, 0, 0};
    }
    b.pets = {{1, 0, 0, 0, true, false}, {2, 0, 0, 0, true, true}};
    d->names.pets = {{1, {"Bear", "It bites.", 71, false}}, {2, {"Crab", {}, 72, false}}};
    build::Weapon axe{5, 4, {}};
    axe.skills.push_back({.profession = kRanger, .slot = 1, .skill = 1000});
    axe.skills.push_back({.profession = kRanger, .slot = 3, .skill = 1002});
    b.weapons = {axe};
    return d;
}

/// The program around the tool. Its workers are not waited for when a tool goes: a picture may still be drawn then,
/// so they hold what they write to.
struct FakeApp {
    struct Things {
        bool open = true, broken = false, web = true;
        uint64_t archive = 1;
        std::mutex lock;
        std::map<uint32_t, int> drawn;
        int side = 0;   // of the last picture
        int asked = 0;
        std::vector<uint32_t> watched;
    };
    std::shared_ptr<Things> all = std::make_shared<Things>();
    bool &open = all->open, &broken = all->broken, &web = all->web;
    uint64_t& archive = all->archive;
    std::mutex& lock = all->lock;
    std::map<uint32_t, int>& drawn = all->drawn;
    int& side = all->side;
    int& asked = all->asked;
    std::vector<uint32_t>& watched = all->watched;

    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [s = all] { return std::string(s->open ? "Z:\\no such\\Gw2.dat" : ""); };
        h.archive = [s = all] { return s->archive; };
        h.read = [s = all](Gw2Dat*) -> std::shared_ptr<const Tool::Data> {
            if (s->broken) throw std::runtime_error("bad bytes");
            return made_up();
        };
        h.picture = [s = all](Gw2Dat*, uint32_t file, int side) {
            const std::lock_guard hold(s->lock);
            ++s->drawn[file];
            s->side = side;
            return Tool::Picture{1, 1, {1, 2, 3, 255}};
        };
        h.web_text = [s = all](bool, uint32_t) {
            const std::lock_guard hold(s->lock);
            ++s->asked;
            return s->web ? Tool::WebAnswer{"From the web.", {}} : Tool::WebAnswer{{}, "It did not answer."};
        };
        h.watch = [s = all](uint32_t skill) { s->watched.push_back(skill); };
        return h;
    }
};

struct Open {
    FakeApp app;
    Tool tool{app.host()};
    Open() {
        tool.start();
        CHECK(pump_until([&] { return tool.ready(); }));
    }
    void click(const Place& place) {
        for (const Tool::Group& g : tool.groups())
            for (const Tool::Cell& c : g.cells)
                if (c.place == place) return tool.click(c);
        CHECK(!"no such place");
    }
    bool has_choice(const std::string& name) {
        return std::ranges::any_of(tool.choices(), [&](const Tool::Choice& c) { return c.name == name; });
    }
};
} // namespace

CM_TEST(shell_builds, starts_with_an_example_and_never_empty) {
    Open o;
    CHECK(o.tool.build().has_value() && o.tool.wrong().empty() && o.tool.empty_text().empty());
    CHECK(!o.tool.link().empty() && !o.tool.title().empty());
    CHECK(!o.tool.changing());
    for (int i = 0; i < 4; ++i) {   // each example is a build
        o.tool.example();
        CHECK(o.tool.wrong().empty());
    }
    const std::string before = o.tool.link();
    o.tool.type("hello");
    CHECK(!o.tool.wrong().empty());
    CHECK_EQ(o.tool.link(), before);   // the build stays on show
    o.tool.paste("");
    CHECK(!o.tool.wrong().empty());
    o.tool.type("");
    CHECK(o.tool.wrong().empty());
}

CM_TEST(shell_builds, without_an_archive_or_with_a_broken_one_it_says_so) {
    FakeApp app;
    app.open = false;
    Tool t(app.host());
    t.start();
    t.paste("[&DQQIOSAmNy15AHkApQGlAawBrAG1ALUA7QDtAC89FSsAAAAAAAAAAAAAAAACIwAyAAA=]");
    CHECK_EQ(t.empty_text(), castlemist::ui::shell::needs_dat());
    CHECK(t.wrong().empty() && t.groups().empty() && t.choices().empty());
    app.open = true, app.broken = true, ++app.archive;
    CHECK(pump_until([&] { return !t.busy() && t.empty_text().find("could not be read") != std::string::npos; }));
    app.broken = false, ++app.archive;
    CHECK(pump_until([&] { return t.ready(); }));
    CHECK(t.empty_text().empty() && t.build()->profession == kRanger);
}

CM_TEST(shell_builds, a_ranger_made_by_clicking) {
    Open o;
    Tool& t = o.tool;
    std::string field;
    t.on_change = [&](unsigned c) {
        if (c & Tool::Field) field = t.link();
    };
    t.start_new(kRanger);
    CHECK(t.changing() && t.build()->specs[0].id == 0);
    CHECK_EQ(t.choices_title(), std::string("Specialization 1"));
    CHECK_EQ(t.choices().size(), size_t(2));   // no elite one in the first line
    t.choose(8);
    CHECK_EQ(int(t.build()->specs[0].id), 8);
    t.click_trait(0, 4, false);
    CHECK_EQ(int(t.build()->specs[0].picks[1]), 2);
    CHECK(t.lines()[0].majors[4].on && t.lines()[0].majors[4].picked && !t.lines()[0].majors[3].on);
    CHECK(t.detail().kind == "Trait" && !t.detail().can_watch && t.detail_object().has_value());
    t.click_trait(0, 1, true);   // one that comes by itself changes nothing
    CHECK_EQ(int(t.build()->specs[0].picks[0]), 0);
    o.click({Place::Kind::Skill, 1, false});
    CHECK(o.has_choice("Skill no. 1001") && o.has_choice("Skill no. 1002") && !o.has_choice("Skill no. 1003") && !o.has_choice("Nothing"));
    t.choose(102);
    CHECK(o.has_choice("Nothing"));
    o.click({Place::Kind::Skill, 1, true});
    CHECK(!o.has_choice("Skill no. 1002"));   // not under water
    o.click({Place::Kind::Companion, 0, false});
    t.choose(1);
    CHECK_EQ(t.detail().title, std::string("Bear"));
    CHECK(!t.detail_object().has_value() && t.detail().text == "It bites.");
    t.pick_weapons();
    t.choose(5);
    CHECK_EQ(t.groups().back().title, std::string("Axe"));
    CHECK_EQ(t.groups().back().cols, size_t(2));
    CHECK_EQ(field, t.link());
    CHECK(build::read_pasted(t.link()).build == t.build());
    CHECK(t.doubt().empty());
    const std::string whole = t.link();
    t.remove_weapon(0);
    CHECK(t.build()->weapons.empty());
    t.undo();
    CHECK_EQ(t.link(), whole);
    t.choose(9999);   // nothing of the sort is offered
    CHECK_EQ(t.link(), whole);
}

CM_TEST(shell_builds, a_revenant_has_its_legends_and_both_bars) {
    Open o;
    Tool& t = o.tool;
    t.start_new(kRevenant);
    const auto groups = t.groups();
    CHECK(groups.size() >= 6 && groups[0].title == "Legends" && groups[0].cells.size() == 2);
    CHECK(groups[2].title != groups[4].title);
    CHECK_EQ(groups[2].cells.size(), size_t(5));
    o.click({Place::Kind::Skill, 1, false});
    CHECK_EQ(t.choices().size(), size_t(3));
    const uint16_t was = t.build()->skills[2];
    t.choose(t.build()->skills[4]);
    CHECK(t.build()->skills[4] == was);
    o.click({Place::Kind::Skill, 0, false});
    CHECK(t.choices().empty());   // the legend brings it
    CHECK(t.choices_title().ends_with(": comes with the legend"));
}

CM_TEST(shell_builds, a_click_only_shows_until_change_is_on) {
    Open o;
    Tool& t = o.tool;
    t.start_new(kRanger);
    t.choose(8);
    const std::string link = t.link();
    t.change(false);
    t.click_trait(0, 0, false);
    CHECK_EQ(t.link(), link);
    CHECK_EQ(t.detail().kind, std::string("Trait"));
    CHECK(t.choices().empty() && t.choices_title().empty());
    t.remove_weapon(0);
    CHECK_EQ(t.link(), link);
}

CM_TEST(shell_builds, the_frame_is_around_the_place_that_is_filled) {
    Open o;
    Tool& t = o.tool;
    const auto framed = [&] {
        std::vector<Place> out;
        for (const Tool::Group& g : t.groups())
            for (const Tool::Cell& c : g.cells)
                if (c.picked) out.push_back(c.place);
        return out;
    };
    const Place land{Place::Kind::Skill, 1, false}, water{Place::Kind::Skill, 1, true};
    t.start_new(kRanger);
    for (const Place& p : {land, water}) {
        o.click(p);
        CHECK(framed() == std::vector<Place>{p});   // empty yet
        t.choose(101);
        CHECK(framed() == std::vector<Place>{p});
    }
    t.change(false);
    CHECK(framed() == (std::vector<Place>{land, water}));   // the same skill, so the details are of both
}

CM_TEST(shell_builds, a_locked_description_comes_from_the_web_once) {
    Open o;
    Tool& t = o.tool;
    t.start_new(kRanger);
    o.click({Place::Kind::Skill, 1, false});
    o.app.web = false;
    t.choose(101);
    CHECK(pump_until([&] { return t.detail().web == "It did not answer."; }));
    CHECK(t.status().find("web") == std::string::npos);
    o.app.web = true;
    o.click({Place::Kind::Skill, 1, false});   // picked again: asked again
    CHECK(pump_until([&] { return t.detail().web == "From the web."; }));
    CHECK(t.status().find("web API") != std::string::npos);
    o.click({Place::Kind::Skill, 1, false});
    CHECK_EQ(t.detail().web, std::string("From the web."));
    CHECK_EQ(o.app.asked, 2);
    t.watch();
    CHECK(o.app.watched == std::vector<uint32_t>{1001});
}

CM_TEST(shell_builds, a_picture_is_drawn_once) {
    Open o;
    Tool& t = o.tool;
    std::map<uint32_t, int> got;
    t.on_picture = [&](uint32_t file, int, const Tool::Picture& p) { got[file] += p.w; };
    for (uint32_t f = 1; f <= 40; ++f) t.want(f, 48), t.want(f, 48);
    t.want(0, 48);
    CHECK(pump_until([&] { return !t.pictures_waiting(); }));
    CHECK_EQ(got.size(), size_t(40));
    for (const auto& [file, times] : o.app.drawn) CHECK_EQ(times, 1);
    // As large as it is drawn: in a trait line it is another picture.
    t.want(1, 30);
    CHECK(pump_until([&] { return !t.pictures_waiting(); }));
    CHECK_EQ(o.app.drawn[1], 2);
    CHECK_EQ(o.app.side, 30);
}
