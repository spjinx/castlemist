/// @file
/// @brief Tools > Dialogs (castlemist/ui/shell_talks.h): the groups, the list, the search and what is
///        asked of the app, over a made-up archive.

#include "talk_fixture.h"
#include "test_framework.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/ui/shell_talks.h"

#include <windows.h>

#include <chrono>
#include <functional>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using Tool = TalkTool;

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

struct Source : ContentTreeSource {
    test::TalkContent content;
    explicit Source(bool words) {
        if (words) texts = test::TalkContent::texts();
    }
    std::vector<uint8_t> read_pack(uint32_t file_id) override { return content.read(file_id); }
    size_t packs() const override { return 2; }
};

struct FakeApp {
    bool open = true, words = true;
    uint64_t archive = 1;
    std::vector<uint32_t> objects, spoken;

    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [] { return std::string(); };
        h.archive = [this] { return archive; };
        h.source = [this]() -> std::unique_ptr<ContentTreeSource> { return open ? std::make_unique<Source>(words) : nullptr; };
        h.open_object = [this](const cschema::ContentObjectId& id) { objects.push_back(id.offset); };
        h.open_spoken = [this](uint32_t text) { spoken.push_back(text); };
        return h;
    }
};

std::string rows(const Tool& t) {
    std::string out;
    for (size_t i = 0; i < t.row_count(); ++i) out += std::to_string(t.row(i).id) + " ";
    return out;
}
std::string side(const Tool& t) {
    std::string out;
    for (const TalkGroup& g : t.groups()) out += (g.current ? "*" : "") + g.label + (g.head ? ":" : " " + std::to_string(g.count)) + "|";
    return out;
}

struct Opened {
    FakeApp app;
    Tool tool;
    explicit Opened(bool words = true) : app{.words = words}, tool(app.host()) {
        tool.start();
        CHECK(pump_until([&] { return !tool.busy(); }));
    }
};

} // namespace

CM_TEST(shell_talks, shows_the_ones_to_read_first) {
    Opened o;
    CHECK(o.tool.readable_only());
    CHECK_EQ(rows(o.tool), std::string("7 "));
    CHECK_EQ(o.tool.status(), std::string("1 of 3 dialogs \xC2\xB7 12 of 17 lines can be read, the rest are locked"));
    const Tool::Row r = o.tool.row(0);
    CHECK_EQ(r.title, std::string("Hello, \xE2\x80\xA6! Look at that."));
    CHECK_EQ(r.about, std::string("Taimi, Rox and your character \xC2\xB7 Jade > City \xC2\xB7 3 lines, some locked"));
    CHECK_FALSE(r.locked);
    CHECK_EQ(side(o.tool), std::string("Kind:|*All kinds 1|Story 1|Place:|*All places 1|Jade 1|"));

    o.tool.only_readable(false);
    CHECK(rows(o.tool).starts_with("7 "));
    CHECK_EQ(o.tool.row_count(), size_t{3});
    CHECK_EQ(side(o.tool), std::string("Kind:|*All kinds 3|Story 1|Battle 1|Other 1|Place:|*All places 3|Jade 1|Name not known 2|"));
    CHECK(o.tool.row(1).locked);
    CHECK(o.tool.row(99).title.empty());
}

CM_TEST(shell_talks, a_kind_and_a_place_work_together) {
    Opened o;
    o.tool.only_readable(false);
    const auto pick = [&](const std::string& label) {
        for (size_t i = 0; i < o.tool.groups().size(); ++i)
            if (o.tool.groups()[i].label == label) return o.tool.pick_group(static_cast<int>(i));
        CHECK(false);
    };
    pick("Battle");
    CHECK_EQ(rows(o.tool), std::string("3 "));
    CHECK_EQ(side(o.tool), std::string("Kind:|All kinds 3|Story 1|*Battle 1|Other 1|Place:|*All places 1|Name not known 1|"));
    pick("Name not known");
    pick("Other");
    CHECK_EQ(rows(o.tool), std::string("9 "));
    pick("All places");
    pick("All kinds");
    CHECK_EQ(o.tool.row_count(), size_t{3});
    o.tool.pick_group(0);   // a caption
    CHECK_EQ(o.tool.row_count(), size_t{3});
}

CM_TEST(shell_talks, finds_words_speakers_numbers_and_links) {
    Opened o;
    o.tool.only_readable(false);
    const auto found = [&](const std::string& typed) {
        o.tool.search(typed);
        return rows(o.tool);
    };
    CHECK_EQ(found("HELLO look"), std::string("7 "));
    CHECK_EQ(found("rox"), std::string("7 "));
    CHECK_EQ(found("jade city"), std::string("7 "));
    CHECK_EQ(found("9"), std::string("9 "));
    CHECK_EQ(found("13"), std::string("3 "));   // the number of a locked text
    CHECK_EQ(found(chat::encode_id(0x03, 14)), std::string("3 "));
    CHECK_EQ(found(chat::encode_id(0x03, 12)), std::string("7 3 "));
    CHECK_EQ(found(chat::encode_id(0x02, 14)), std::string());
    CHECK_EQ(o.tool.empty_text(), std::string("This link is not of a text."));
    CHECK_FALSE(o.tool.picked().any);
    CHECK_EQ(found("zzz"), std::string());
    CHECK_EQ(o.tool.empty_text(), std::string("Nothing matches."));
    o.tool.search("");
    CHECK_EQ(o.tool.row_count(), size_t{3});
}

CM_TEST(shell_talks, shows_the_one_picked) {
    Opened o;
    const Tool::Picked& p = o.tool.picked();
    CHECK(p.any);
    CHECK_EQ(p.title, std::string("Taimi, Rox and your character"));
    CHECK_EQ(p.line, std::string("Dialog 7 \xC2\xB7 Story \xC2\xB7 Jade > City \xC2\xB7 can play again after 5 minutes to 6 minutes"));
    CHECK(p.note.starts_with("Some lines are locked"));
    CHECK_EQ(p.says.size(), size_t{4});
    CHECK(o.tool.text().starts_with("Taimi: Hello"));
    o.tool.hear(2);   // a locked line may still have a sound
    o.tool.hear(99);
    CHECK(o.app.spoken == (std::vector<uint32_t>{12}));
    o.tool.open_object();
    CHECK(o.app.objects == (std::vector<uint32_t>{0}));

    o.tool.only_readable(false);
    CHECK_EQ(o.tool.picked().id, 7u);   // stays
    o.tool.search("9");
    CHECK_EQ(o.tool.picked().note, std::string("This dialog has no lines in the game files."));
    CHECK_EQ(o.tool.row(0).title, std::string("No lines"));
}

CM_TEST(shell_talks, where_nothing_can_be_read_all_are_there) {
    Opened o(false);
    CHECK_FALSE(o.tool.readable_only());
    CHECK_EQ(o.tool.row_count(), size_t{3});
    CHECK(o.tool.status().find("none of 17 lines can be read, they are locked") != std::string::npos);
    o.tool.only_readable(true);
    CHECK_EQ(o.tool.row_count(), size_t{0});
    CHECK(o.tool.empty_text().starts_with("Nothing to read here."));
}

CM_TEST(shell_talks, needs_an_archive_and_follows_the_open_one) {
    FakeApp app{.open = false};
    Tool tool(app.host());
    tool.start();
    CHECK_FALSE(tool.busy());
    CHECK(tool.status().starts_with("Open Gw2.dat first"));
    app.open = true, app.archive = 2;
    CHECK(pump_until([&] { return tool.row_count() > 0; }));
    CHECK_EQ(rows(tool), std::string("7 "));
}

CM_TEST(shell_talks, a_star_brings_its_dialog_back) {
    Opened o;
    const auto first = o.tool.picked_thing();
    CHECK(first && first->kind == "dialog" && first->id == 7 && first->name.starts_with("Hello"));
    o.tool.show_favorite("dialog", 3);   // one that is all locked
    CHECK_EQ(o.tool.picked_thing()->id, int64_t{3});
    CHECK_EQ(o.tool.picked_thing()->name, o.tool.row(static_cast<size_t>(o.tool.picked_row())).nameless ? std::string() : o.tool.picked().title);
    CHECK_FALSE(o.tool.readable_only());
    o.tool.search("no such words");
    CHECK(!o.tool.picked_thing());
    o.tool.show_favorite("dialog", 7);
    CHECK_EQ(o.tool.picked_thing()->id, int64_t{7});
    o.tool.show_favorite("dialog", 1234);
    CHECK_EQ(o.tool.status(), std::string("Dialog 1234 is not in your game files any more."));
}
