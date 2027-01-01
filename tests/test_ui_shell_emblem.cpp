/// @file
/// @brief Tools > Guild emblem (ui/shell_emblem.h): the tool over made-up pictures and a made-up
///        web API. Nothing goes online.

#include "test_framework.h"

#include "castlemist/ui/shell_emblem.h"
#include "detail/app_state.h"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>

using namespace castlemist::ui::shell;
namespace rp = castlemist::ripper;
namespace ch = castlemist::character;
namespace cmap = castlemist::cmap;

namespace {

/// Answers by what the address ends with; anything else fails.
struct FakeApi final : ch::HttpClient {
    std::vector<std::pair<std::string, ch::HttpResponse>> answers;
    std::vector<std::string>* asked = nullptr;
    ch::HttpResponse get(const std::string& url, const ch::Headers& headers) override {
        if (asked) asked->push_back(url);
        CHECK(headers.empty());
        for (const auto& [end, r] : answers)
            if (url.ends_with(end)) return r;
        return {0, "", "no answer"};
    }
};

const std::string kId = "01234567-89AB-CDEF-0123-456789ABCDEF";
const std::string kGuild = R"({"emblem":{"background":{"id":2,"colors":[20]},"foreground":{"id":12,"colors":[30,10]},"flags":["FlipForegroundVertical"]}})";

cmap::Palette palette(std::initializer_list<uint32_t> ids) {
    cmap::Palette p;
    p.base = {128, 26, 26};
    for (const uint32_t id : ids) p.colors.push_back({id, {{static_cast<float>(id), 1, 0, 1, 1}}});
    return p;
}

struct World {
    cmap::Palette all = palette({10, 20, 30, 40}), game = palette({30, 10, 20, 999});
    std::string wait;        // why the dyes are not there yet
    std::string dat = "made-up.dat";
    uint64_t generation = 1;
    std::vector<std::string> asked;
    HWND notify = nullptr;
    unsigned seen = 0;

    EmblemTool::Host host() {
        EmblemTool::Host h;
        h.dat_path = [this] { return dat; };
        h.generation = [this] { return generation; };
        h.ensure_dyes = [this](HWND n) { notify = n; return wait; };
        h.palette = [this](uint32_t id) -> const cmap::Palette* { return id == 0 ? &all : id == rp::kEmblemPalette ? &game : nullptr; };
        h.lists = [](Gw2Dat*) {
            rp::EmblemLists l;
            for (const uint32_t id : {1u, 2u, 10u}) l.backgrounds.push_back({id, {id}});
            for (uint32_t id = 1; id <= 60; ++id) l.foregrounds.push_back({id, {id, id, id}});
            return l;
        };
        h.layers = [](Gw2Dat*, const rp::EmblemImage* bg, const rp::EmblemImage* fg, int size, rp::EmblemLayers& out) {
            const size_t bytes = static_cast<size_t>(size) * static_cast<size_t>(size) * 4;
            out.size = size;
            if (bg) out.background.assign(bytes, 100);
            if (fg) out.picture.assign(bytes, 0), out.masks.assign(2, std::vector<uint8_t>(bytes, 0));
            return !fg || fg->id != 13;   // one that does not read
        };
        h.http = [this] {
            auto api = std::make_unique<FakeApi>();
            api->asked = &asked;
            api->answers = {{"search?name=Made%20Up%20%26%20Co", {200, "[\"" + kId + "\"]", ""}}, {kId, {200, kGuild, ""}}, {"search?name=Nobody", {200, "[]", ""}}};
            return api;
        };
        h.seed = 7;
        return h;
    }
};

/// Runs the messages of this thread until @p done; false when it takes too long.
bool until(const std::function<bool()>& done) {
    const auto start = std::chrono::steady_clock::now();
    while (!done()) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        if (std::chrono::steady_clock::now() - start > std::chrono::seconds(20)) return false;
        Sleep(1);
    }
    return true;
}

bool all_small_pictures(const EmblemTool& t) {
    for (uint32_t id = 1; id <= 60; ++id)
        if (id != 13 && !t.thumb(true, id).valid()) return false;
    return t.thumb(false, 1).valid() && t.thumb(false, 10).valid();
}

} // namespace

CM_TEST(shell_emblem, a_number_finds_what_starts_with_it) {
    CHECK(emblem_id_matches(131, ""));
    CHECK(emblem_id_matches(131, "13"));
    CHECK(emblem_id_matches(131, " #131 "));
    CHECK_FALSE(emblem_id_matches(131, "31"));
    CHECK_FALSE(emblem_id_matches(131, "1310"));
    CHECK_FALSE(emblem_id_matches(131, "bear"));
}

CM_TEST(shell_emblem, a_picture_for_the_clipboard) {
    const std::vector<uint8_t> d = dib_v5({1, 2, 3, 4, 5, 6, 7, 8}, 1, 2);
    CHECK_EQ(d.size(), sizeof(BITMAPV5HEADER) + 8);
    BITMAPV5HEADER h{};
    std::memcpy(&h, d.data(), sizeof h);
    CHECK_EQ(h.bV5Height, 2L);
    CHECK((std::vector<uint8_t>(d.end() - 8, d.end()) == std::vector<uint8_t>{7, 6, 5, 8, 3, 2, 1, 4}));   // the last row first, BGRA
    CHECK(dib_v5({1, 2, 3}, 1, 1).empty());
    CHECK(dib_v5({}, 0, 0).empty());
}

CM_TEST(shell_emblem, asking_for_a_guild) {
    const auto ask = [](int search, std::string found, int guild, std::string answer) {
        FakeApi api;
        api.answers = {{"search?name=Made%20Up", {search, std::move(found), ""}}, {"/v2/guild/" + kId, {guild, std::move(answer), ""}}};
        return ask_guild(api, "Made Up");
    };
    const std::string found = "[\"" + kId + "\"]";
    const GuildAnswer good = ask(200, found, 200, kGuild);
    CHECK((good.emblem == rp::Emblem{2, 12, {20, 30, 10}, rp::kFlipForegroundY}));
    CHECK(good.problem.empty());
    for (const GuildAnswer& bad : {ask(200, "[]", 200, kGuild), ask(0, "", 200, kGuild), ask(503, "", 200, kGuild), ask(429, "", 200, kGuild),
                                   ask(200, found, 404, ""), ask(200, found, 200, "{}")}) {
        CHECK_FALSE(bad.emblem.has_value());
        CHECK_FALSE(bad.problem.empty());
        CHECK(bad.problem.find("Made Up") == std::string::npos);
    }
}

CM_TEST(shell_emblem, the_lists_the_colors_and_back) {
    World w;
    EmblemTool t(nullptr, w.host());
    t.on_change = [&w](unsigned c) { w.seen |= c; };
    t.start();
    CHECK(until([&] { return t.picture().valid() && all_small_pictures(t); }));
    CHECK_EQ(t.status(), std::string());
    CHECK_FALSE(t.thumb(true, 13).valid());
    CHECK(w.asked.empty());   // nothing went online

    // The lists: "none" comes first, and only without a search.
    CHECK((t.shown(false) == std::vector<uint32_t>{0, 1, 2, 10}));
    CHECK_EQ(t.shown(true).size(), 60u);
    t.set_search(false, "1");
    CHECK((t.shown(false) == std::vector<uint32_t>{1, 10}));
    t.set_search(true, "6");
    CHECK((t.shown(true) == std::vector<uint32_t>{6, 60}));

    // The game's dyes in its order, then every dye, then by name.
    CHECK_EQ(t.dyes().size(), 3u);
    CHECK_EQ(t.dyes()[0].id, 30u);
    t.set_every_dye(true);
    CHECK_EQ(t.dyes().size(), 4u);
    t.set_dye_search("no such dye");
    CHECK(t.dyes().empty());
    CHECK_EQ(t.dye_current(), -1);
    t.set_dye_search("");

    const rp::Emblem first = t.emblem();
    CHECK(first.background != 0 && first.foreground != 0 && first.flips == 0);
    CHECK_FALSE(t.can_go_back());
    t.random();
    t.random();
    CHECK(t.can_go_back());
    t.back();
    t.back();
    CHECK(t.emblem() == first);
    CHECK_FALSE(t.can_go_back());

    t.pick(false, 0);
    CHECK_EQ(t.emblem().background, 0u);
    t.pick(true, 0);        // an emblem without a picture is none
    t.pick(true, 999);
    CHECK_EQ(t.emblem().foreground, first.foreground);
    t.set_channel(2);
    for (int i = 0; i < 4; ++i)
        if (t.dyes()[static_cast<size_t>(i)].id == 40) t.pick_dye(i);
    CHECK_EQ(t.emblem().colors[2], 40u);
    CHECK_EQ(t.color(2).id, 40u);
    CHECK_EQ(t.dyes()[static_cast<size_t>(t.dye_current())].id, 40u);
    t.pick_dye(77);
    t.flip(rp::kFlipBackgroundX);
    t.flip(rp::kFlipForegroundY);
    t.flip(rp::kFlipBackgroundX);
    CHECK_EQ(int{t.emblem().flips}, int{rp::kFlipForegroundY});
}

CM_TEST(shell_emblem, what_is_behind_it_and_the_file) {
    World w;
    EmblemTool t(nullptr, w.host());
    t.on_change = [&w](unsigned c) { w.seen |= c; };
    t.start();
    CHECK(until([&] { return t.picture().valid(); }));
    const auto corner = [&] { return int{(*t.picture().rgba)[3]}; };
    const auto next = [&](const std::function<void()>& act) {
        w.seen = 0;
        act();
        CHECK(until([&] { return (w.seen & EmblemTool::Picture) != 0; }));
    };
    CHECK_EQ(corner(), 200);                                  // twice the 100 stored
    next([&] { t.set_solid(false); });
    CHECK_EQ(corner(), 100);
    next([&] { t.set_under(EmblemUnder::White); });
    CHECK_EQ(corner(), 255);

    const std::filesystem::path file = std::filesystem::temp_directory_path() / "cm_test_emblem.png";
    std::filesystem::remove(file);
    const auto was = EmblemTool::ask;
    std::wstring offered;
    EmblemTool::ask = [&](HWND, const std::wstring& name) { offered = name; return std::optional<std::wstring>(file.wstring()); };
    t.save();
    CHECK(offered == L"guild-emblem-" + std::to_wstring(t.emblem().background) + L"-" + std::to_wstring(t.emblem().foreground) + L".png");
    char head[4]{};
    std::ifstream(file, std::ios::binary).read(head, 4);
    CHECK(std::memcmp(head, "\x89PNG", 4) == 0);
    EmblemTool::ask = [](HWND, const std::wstring&) { return std::optional<std::wstring>(L"Z:\\no such folder\\x.png"); };
    t.save();
    CHECK(t.status().starts_with("Not saved"));
    EmblemTool::ask = was;
    std::filesystem::remove(file);
}

CM_TEST(shell_emblem, a_guild_is_asked_for_only_on_request) {
    World w;
    EmblemTool t(nullptr, w.host());
    t.start();
    CHECK(until([&] { return t.picture().valid(); }));
    const rp::Emblem mine = t.emblem();
    t.look_up("   ");
    CHECK(w.asked.empty());
    t.look_up("  Made Up & Co ");
    CHECK(t.looking());
    t.look_up("Nobody");     // one at a time
    CHECK(until([&] { return !t.looking(); }));
    CHECK_EQ(w.asked.size(), 2u);
    CHECK((t.emblem() == rp::Emblem{2, 12, {20, 30, 10}, rp::kFlipForegroundY}));
    CHECK(t.status().find("Made Up") == std::string::npos);
    t.back();
    CHECK(t.emblem() == mine);
    t.look_up("Nobody");
    CHECK(until([&] { return !t.looking(); }));
    CHECK(t.emblem() == mine);
    CHECK(t.status().starts_with("No guild"));
    CHECK_EQ(w.asked.size(), 3u);
}

CM_TEST(shell_emblem, a_model_that_does_not_read) {
    World w;
    EmblemTool t(nullptr, w.host());
    t.show_on(1);
    CHECK_EQ(t.shown_on(), 0);   // nothing to show yet
    t.start();
    CHECK(until([&] { return t.picture().valid(); }));
    t.show_on(100);
    CHECK_EQ(t.shown_on(), 0);
    t.show_on(1);
    CHECK(until([&] { return t.status() == "This model could not be read."; }));
    CHECK_FALSE(t.model_ready());
    t.show_on(0);
    CHECK_EQ(t.status(), std::string());
}

CM_TEST(shell_emblem, waits_for_the_dyes_and_follows_the_archive) {
    World w;
    w.dat.clear();
    EmblemTool t(nullptr, w.host());
    t.start();
    CHECK(t.status().starts_with("Open Gw2.dat"));
    CHECK_FALSE(t.ready());
    w.dat = "made-up.dat";
    w.wait = "Reading the dyes...";
    w.generation = 2;
    t.tick();
    CHECK(until([&] { return t.status() == w.wait; }));
    CHECK_FALSE(t.ready());
    t.random();
    t.look_up("Nobody");
    CHECK(w.asked.empty());
    w.wait.clear();
    CHECK(w.notify != nullptr);
    SendMessageW(w.notify, castlemist::ui::WM_APP_CMAP_DONE, 0, 0);   // as the end of the build does
    CHECK(until([&] { return t.ready() && t.picture().valid(); }));

    // Another archive: the emblem on show is made again from it, also after one without any dyes.
    const rp::Emblem mine = t.emblem();
    CHECK(mine.any());
    w.wait = "The dyes need the index.";
    w.generation = 3;
    t.tick();
    CHECK(until([&] { return t.status() == w.wait; }));
    CHECK_FALSE(t.ready());
    w.wait.clear();
    w.generation = 4;
    t.tick();
    CHECK(until([&] { return t.ready() && t.picture().valid(); }));
    CHECK(t.emblem() == mine);
}

CM_TEST(shell_emblem, it_opens_with_the_emblem_a_character_wears) {
    World w;
    const rp::Emblem worn{2, 12, {20, 30, 10}, rp::kFlipForegroundY}, other{10, 7, {10, 10, 40}, 0};
    EmblemTool t(nullptr, w.host());
    t.start_with(worn);
    t.start();
    CHECK(until([&] { return t.ready(); }));
    CHECK(t.emblem() == worn);
    CHECK_FALSE(t.can_go_back());
    t.start_with(other);   // while it is open: one step back is what was there
    CHECK(t.emblem() == other);
    t.back();
    CHECK(t.emblem() == worn);
    t.start_with({});      // a character without one: it stays
    CHECK(t.emblem() == worn);
}
