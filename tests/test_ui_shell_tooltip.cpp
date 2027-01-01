/// @file
/// @brief Tests for the "Tooltip" card (castlemist/ui/shell_tooltip.h): what its rows say, and
///        when it reads. Made-up objects, no archive.

#include <windows.h>

#include "castlemist/ui/shell_tooltip.h"
#include "test_framework.h"

#include <atomic>
#include <cstring>

namespace tip = castlemist::tooltip;
namespace cntc = castlemist::cntc;
using namespace castlemist::ui::shell;

namespace {

bool pump_until(const std::function<bool()>& done, int budget_ms = 10000) {
    const ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(budget_ms);
    while (!done()) {
        if (GetTickCount64() > end) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(1);
    }
    return true;
}

/// Two skills with nothing but a number and a picture.
std::vector<std::shared_ptr<const cntc::Pack>> packs() {
    auto p = std::make_shared<cntc::Pack>();
    p->file_id = 7;
    p->content.resize(400);
    for (uint32_t i = 0; i < 2; ++i) {
        cntc::Object o;
        o.type = tip::kSkill;
        o.begin = 200 * i;
        o.end = o.begin + 200;
        o.data_id = 10 + i;
        o.files.emplace_back(80, i);
        p->file_refs.push_back(500 + i);
        p->objects.push_back(o);
    }
    return {p};
}

struct App {
    std::atomic<int> reads{0}, icons{0};
    uint64_t archive = 1;
    std::string path = "some.dat";
    std::atomic<int> side{0};   // of the icons
    TooltipCard::Host host() {
        TooltipCard::Host h;
        h.dat_path = [this] { return path; };
        h.archive = [this] { return archive; };
        h.read = [this](Gw2Dat*) {
            ++reads;
            TooltipCard::Host::Book b;
            b.tips = std::make_unique<tip::Tooltips>(packs(), 0, castlemist::cmap::TextSource{});
            return b;
        };
        h.icon = [this](Gw2Dat*, uint32_t file, int s) {
            ++icons;
            side = s;
            return file == 500 ? TooltipCard::Icon{1, 1, {1, 2, 3, 255}} : TooltipCard::Icon{};
        };
        return h;
    }
};
using State = TooltipCard::State;

} // namespace

CM_TEST(ui_shell_tooltip, rows_have_their_titles_marks_and_stacks) {
    tip::Tooltip t;
    tip::Line a, b, c;
    a.text = "Damage: 372", a.icon = 5;
    b.text = "Might(3s)", b.section = "Fire", b.stacks = 3, b.condition = "with Weaver", b.differs = true, b.pve = "5x Might(3s)";
    c.text = "Radius: 180", c.section = "Fire", c.differs = true;
    t.lines = {a, b, c};
    const auto rows = tooltip_rows(t);
    CHECK_EQ(rows.size(), size_t(4));
    CHECK(rows[0].text == "Damage: 372" && rows[0].icon == 5 && rows[0].stacks.empty() && rows[0].pve.empty() && !rows[0].title);
    CHECK(rows[1].title && rows[1].text == "Fire");
    CHECK(rows[2].stacks == "3" && rows[2].note == "with Weaver" && rows[2].pve == "In PvE: 5x Might(3s)");
    CHECK_EQ(rows[3].pve, std::string("Not in PvE"));
    t.corner.push_back({tip::Corner::What::Recharge, 15, "Recharge Time", "15 seconds", true, "12 seconds"});
    CHECK(tooltip_corner(t).at(0).text == "Recharge Time: 15 seconds" && tooltip_corner(t)[0].pve == "In PvE: 12 seconds");
}

CM_TEST(ui_shell_tooltip, a_typed_number) {
    CHECK_EQ(tooltip_number("2500", 1000), 2500.0f);
    CHECK_EQ(tooltip_number("2,500", 1000), 2500.0f);
    CHECK_EQ(tooltip_number("2.500", 1000), 2500.0f);
    CHECK_EQ(tooltip_number("0", 1000), 0.0f);
    CHECK_EQ(tooltip_number("", 1000), 1000.0f);
    CHECK_EQ(tooltip_number("-5", 1000), 1000.0f);
    CHECK_EQ(tooltip_number("99999999999", 1000), 100000.0f);
}

CM_TEST(ui_shell_tooltip, it_reads_once_and_shows_the_last_one_asked) {
    App app;
    TooltipCard card(app.host());
    CHECK(card.state() == State::None);
    card.show(66, {7, 0});
    CHECK(card.state() == State::None);
    card.show(tip::kSkill, {7, 0});
    CHECK(card.state() == State::Loading);
    card.show(tip::kSkill, {7, 200});
    CHECK(pump_until([&] { return card.state() == State::Ready; }));
    CHECK_EQ(card.tip().id, 11u);
    CHECK(card.icon(501) == nullptr);   // it has no pixels
    card.show(tip::kSkill, {7, 0});
    CHECK(card.state() == State::Ready);   // the old one stays for the moment it takes
    CHECK(pump_until([&] { return card.tip().id == 10; }));
    CHECK(card.icon(500) != nullptr && app.reads == 1);
    // On a screen of another scale they are read again, as large as they are drawn there.
    card.set_icon_side(60);
    CHECK(card.icon(500) == nullptr);
    CHECK(pump_until([&] { return card.icon(500) != nullptr; }));
    CHECK(app.side == 60 && app.reads == 1);
    card.show(tip::kSkill, {7, 40});
    CHECK(pump_until([&] { return card.state() == State::Error; }));
    ++app.archive;
    card.show(tip::kSkill, {7, 0});
    CHECK(card.state() == State::Loading);
    CHECK(pump_until([&] { return card.state() == State::Ready; }));
    CHECK_EQ(app.reads.load(), 2);
    card.clear();
    CHECK(card.state() == State::None);
    card.show(tip::kSkill, {7, 0});
    CHECK(pump_until([&] { return card.state() == State::Ready; }));
    CHECK_EQ(app.reads.load(), 3);
}

CM_TEST(ui_shell_tooltip, a_folded_card_reads_nothing_and_all_cards_share_the_choice) {
    App app;
    TooltipCard one(app.host()), two(app.host());
    TooltipChoice c = tooltip_choice();
    c.open = false;
    set_tooltip_choice(c);
    one.show(tip::kSkill, {7, 0});
    two.show(tip::kSkill, {7, 200});
    CHECK(one.state() == State::Folded && two.state() == State::Folded && app.reads == 0);
    c.open = true;
    c.mode = tip::Mode::WvW;
    set_tooltip_choice(c);
    CHECK(pump_until([&] { return one.state() == State::Ready && two.state() == State::Ready; }));
    CHECK_EQ(app.reads.load(), 2);
    set_tooltip_choice({});
    CHECK(pump_until([&] { return one.state() == State::Ready; }));
}

CM_TEST(ui_shell_tooltip, without_an_archive_it_says_so) {
    App app;
    app.path.clear();
    TooltipCard card(app.host());
    card.show(tip::kSkill, {7, 0});
    CHECK(card.state() == State::Error && app.reads == 0);
}
