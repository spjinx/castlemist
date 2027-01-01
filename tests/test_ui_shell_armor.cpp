/// @file
/// @brief The Armor sets window's tool class (castlemist/ui/shell_armor.h) on made-up sets:
///        the list, its search and filters, the preview it asks for and the stale one it drops,
///        the dyes and pieces that reach the manifest, the exports, and no content map.
///
/// No Slint, no archive: the composing and the writing are the tests' own.

#include "test_framework.h"

#include "castlemist/ui/shell_armor.h"
#include "castlemist/ui/shell_tools.h"
#include "detail/app_state.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace ar = castlemist::armor;
namespace ch = castlemist::character;
namespace cp = castlemist::composite;
namespace shell = castlemist::ui::shell;
using Tool = shell::ArmorTool;

namespace {

/// Runs the thread's messages until @p done or @p budget_ms: a worker's result and a timer
/// arrive as messages.
template <typename F>
bool pump_until(F done, int budget_ms = 10000) {
    const DWORD start = GetTickCount();
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (done()) return true;
        if (GetTickCount() - start > static_cast<DWORD>(budget_ms)) return false;
        Sleep(2);
    }
}

ar::Piece piece(uint32_t id, const std::string& name, uint64_t token, uint8_t races = 0) {
    ar::Piece p;
    p.skin_id = id;
    p.name = name;
    p.token = token;
    p.races = races;
    return p;
}

ar::ArmorSet make_set(const std::string& key, const std::string& name, uint8_t weight, uint32_t first, int land) {
    ar::ArmorSet s;
    s.key = key;
    s.code = key.substr(0, key.find('.'));
    s.display_name = name;
    s.weight = weight;
    for (int i = 0; i < land; ++i) {
        const uint8_t slot = ar::kLandSlots[static_cast<size_t>(i)];
        const uint32_t id = first + static_cast<uint32_t>(i);
        s.slots.push_back({slot, piece(id, name.empty() ? "" : name + " " + ar::slot_name(slot), 0x1000 + id), {}});
    }
    return s;
}

/// Draconic heavy (full; a second helm "Horned Crown"; an aquatic helm), Draconic light (full),
/// Banded medium (3 pieces), a full light set with only a code, and the cultural set "Adept" /
/// "Sheepskin" (full, asura and norn).
std::shared_ptr<const ar::Catalogue> small_catalogue() {
    auto c = std::make_shared<ar::Catalogue>();
    ar::ArmorSet d = make_set("drac.h", "Draconic", ar::Heavy, 100, 6);
    d.slots[0].alternates.push_back(piece(150, "Horned Crown", 0x1000 + 150));
    d.slots.push_back({ar::HelmAquatic, piece(160, "Draconic Breather", 0x1000 + 160), {}});
    c->sets.push_back(d);
    ar::ArmorSet dl = make_set("dracl.l", "Draconic", ar::Light, 200, 6);
    dl.slots[3].alternates.push_back(piece(250, "Human Gloves", 0x1000 + 250, castlemist::cmap::kRaceHuman));
    c->sets.push_back(dl);
    c->sets.push_back(make_set("band.m", "Banded", ar::Medium, 300, 3));
    c->sets.push_back(make_set("zzcode.l", "", ar::Light, 400, 6));
    ar::ArmorSet cult;
    cult.key = "cult.l";
    cult.code = "cult";
    cult.display_name = "Adept";
    cult.weight = ar::Light;
    ar::Variant adept{"Adept", {}, castlemist::cmap::kRaceAsura}, sheep{"Sheepskin", {}, castlemist::cmap::kRaceNorn};
    for (uint32_t i = 0; i < 6; ++i) {
        cult.slots.push_back({ar::kLandSlots[i], piece(500 + i, "Adept piece", 0x1000 + 500 + i, castlemist::cmap::kRaceAsura),
                              {piece(520 + i, "Sheepskin piece", 0x1000 + 500 + i, castlemist::cmap::kRaceNorn)}});
        adept.skins.push_back(500 + i);
        sheep.skins.push_back(520 + i);
    }
    cult.variants = {adept, sheep};
    c->sets.push_back(cult);
    return c;
}

/// Every race has every piece, but a charr has no Draconic heavy helm. The Draconic coat has a
/// mask for dye channels 1 and 3, the other pieces for channel 1.
std::shared_ptr<const cp::Composite> small_composite(const ar::Catalogue& cat) {
    auto comp = std::make_shared<cp::Composite>();
    for (const std::string& race : Tool::races())
        for (const char* gender : {"Male", "Female"}) {
            cp::CompositeRace r;
            r.name = race + gender;
            r.body_bone_scales.resize(3);
            for (const ar::ArmorSet& s : cat.sets)
                for (const ar::SetSlot& sl : s.slots) {
                    r.file_data[sl.primary.token].mask_dye[0] = 1;
                    for (const ar::Piece& p : sl.alternates) r.file_data[p.token].mask_dye[0] = 1;
                }
            r.file_data[0x1000 + 102].mask_dye[2] = 1;
            if (race == "Charr") r.file_data.erase(0x1000 + 100), r.file_data.erase(0x1000 + 150);
            comp->races.push_back(std::move(r));
        }
    return comp;
}

std::vector<uint32_t> skins(const Tool::Work& w) {
    std::vector<uint32_t> v;
    for (const ch::ManifestPiece& p : w.assembly.manifest.pieces) v.push_back(p.skin_id);
    std::sort(v.begin(), v.end());
    return v;
}

/// The tool over a host of its own, and what it asked that host for.
struct Fixture {
    struct Log {
        std::mutex lock;
        std::vector<Tool::Work> composed;
        std::vector<std::pair<Tool::Export, std::string>> written;
        std::vector<uint32_t> written_skins;
        std::shared_future<void> gate;   ///< the first compose waits for it
        std::atomic<bool> fail{false};
        std::map<std::string, std::string> hidden;   ///< set before a compose starts
        size_t count() {
            std::lock_guard<std::mutex> l(lock);
            return composed.size();
        }
        Tool::Work last() {
            std::lock_guard<std::mutex> l(lock);
            return composed.back();
        }
    };
    std::shared_ptr<Log> log = std::make_shared<Log>();
    Tool::Map map = Tool::Map::Ready;
    std::string dat = "made-up.dat";
    int ensured = 0;
    unsigned changes = 0;
    std::shared_ptr<const ar::Catalogue> cat = small_catalogue();
    std::shared_ptr<const cp::Composite> comp = small_composite(*cat);
    std::unique_ptr<Tool> tool;

    explicit Fixture(bool with_sets = true) {
        Tool::Host h;
        h.needs_view = false;
        h.dat_path = [this] { return dat; };
        h.map_ready = [this] { return map == Tool::Map::Ready; };
        h.ensure_map = [this](HWND) {
            ++ensured;
            return map;
        };
        h.compose = [log = log](const Tool::Work& w) {
            size_t n = 0;
            {
                std::lock_guard<std::mutex> l(log->lock);
                log->composed.push_back(w);
                n = log->composed.size();
            }
            if (n == 1 && log->gate.valid()) log->gate.wait();
            if (log->fail) return Tool::Composed{nullptr, "made-up trouble", {}};
            return Tool::Composed{std::make_shared<ModelPreview>(), "", log->hidden};
        };
        h.write = [log = log](const Tool::Work& w, Tool::Export kind, const std::string& target) {
            std::lock_guard<std::mutex> l(log->lock);
            log->written.push_back({kind, target});
            log->written_skins = skins(w);
            return log->fail ? Tool::Written{false, "the disk is full"} : Tool::Written{true, "Saved " + target + "."};
        };
        tool = std::make_unique<Tool>(nullptr, h);
        tool->on_change = [this](unsigned c) { changes |= c; };
        if (with_sets) tool->set_catalogue(cat, comp);
    }
    /// Picks a set and waits for its preview.
    bool show(const std::string& name, int weight = -1) {
        const unsigned before = tool->previews_done();
        tool->select_set(tool->find_row(name, weight), true);
        return pump_until([&] { return tool->previews_done() > before && !tool->preview_busy(); });
    }
    bool settled(unsigned before) {
        return pump_until([&] { return tool->previews_done() > before && !tool->preview_busy(); });
    }
};

std::vector<std::string> names(const Tool& t) {
    std::vector<std::string> v;
    for (size_t i = 0; i < t.set_count(); ++i) v.push_back(t.set_row(i).name);
    return v;
}

using Names = std::vector<std::string>;

} // namespace

CM_TEST(shell_armor, the_list_searches_and_filters) {
    Fixture f;
    Tool& t = *f.tool;
    // Full sets first; game names from A to Z, the code-only set last; both names of a shared set.
    CHECK(names(t) == (Names{"Adept", "Draconic", "Draconic", "Sheepskin", "zzcode"}));
    CHECK_EQ(t.count_text(), std::string("5 of 6 sets"));
    CHECK_EQ(t.set_row(1).weight, std::string("Light"));
    CHECK_EQ(t.set_row(2).weight, std::string("Heavy"));
    CHECK_EQ(t.set_row(2).pieces, 6);   // the aquatic helm does not count
    CHECK(t.set_row(4).code_name && !t.set_row(0).code_name);

    t.set_full_only(false);
    CHECK_EQ(t.set_count(), size_t{6});
    CHECK_EQ(t.set_row(static_cast<size_t>(t.find_row("banded"))).pieces, 3);
    t.set_weight(ar::Medium);
    CHECK(names(t) == Names{"Banded"});
    t.set_full_only(true);
    CHECK_EQ(t.set_count(), size_t{0});
    CHECK(t.empty_text().find("Full sets only") != std::string::npos);
    t.set_weight(-1);

    t.set_filter("DRACO");
    CHECK(names(t) == (Names{"Draconic", "Draconic"}));
    t.set_filter("draco heavy");   // every word, the weight too
    CHECK(names(t) == Names{"Draconic"});
    t.set_filter("horned cr");     // a piece's name
    CHECK(names(t) == Names{"Draconic"});
    t.set_filter("sheep");
    CHECK(names(t) == Names{"Sheepskin"});
    t.set_filter("no such set");
    CHECK_EQ(t.set_count(), size_t{0});
    t.set_filter("");
    CHECK_EQ(t.set_count(), size_t{5});
}

CM_TEST(shell_armor, the_set_on_show_stays_while_the_list_changes) {
    Fixture f;
    Tool& t = *f.tool;
    CHECK(f.show("Draconic", ar::Heavy));
    CHECK_EQ(t.row(), 2);
    t.set_filter("heavy");
    CHECK_EQ(t.row(), 0);
    t.set_filter("sheep");
    CHECK_EQ(t.row(), -1);
    CHECK_EQ(t.title(), std::string("Draconic (Heavy)"));
    t.set_filter("");
    CHECK_EQ(t.row(), 2);
    CHECK_EQ(f.log->count(), size_t{1});   // the list alone composes nothing
}

CM_TEST(shell_armor, picking_a_set_asks_for_its_preview) {
    Fixture f;
    Tool& t = *f.tool;
    CHECK_EQ(t.export_blocker(), std::string("Pick a set first."));
    CHECK(f.show("Draconic", ar::Heavy));
    const Tool::Work w = f.log->last();
    CHECK_EQ(w.dat_path, std::string("made-up.dat"));
    CHECK_EQ(w.request.race, std::string("Human"));
    CHECK_EQ(w.request.gender, std::string("Male"));
    CHECK(!w.request.dyes);
    CHECK(skins(w) == (std::vector<uint32_t>{100, 101, 102, 103, 104, 105}));
    CHECK(w.assembly.options.keep_covered_body);
    CHECK(t.preview_note().find("Draconic (Heavy) on Human Male") != std::string::npos);
    CHECK(t.preview_note().find("6 pieces") != std::string::npos);
    CHECK((f.changes & Tool::Preview) != 0);
    CHECK_EQ(t.export_blocker(), std::string());

    // Another body: the race, the sex and the body type reach the request.
    unsigned before = t.previews_done();
    t.set_race(3);
    t.set_female(true);
    CHECK_EQ(t.body_types().size(), size_t{4});
    t.set_body_type(2);
    CHECK(f.settled(before));
    CHECK_EQ(f.log->last().request.race, std::string("Norn"));
    CHECK_EQ(f.log->last().request.gender, std::string("Female"));
    CHECK_EQ(f.log->last().request.physique, 1);
    CHECK_EQ(t.file_name(), std::wstring(L"Draconic (Heavy) Norn Female"));

    // A composer that fails says so.
    f.log->fail = true;
    before = t.previews_done();
    t.set_race(2);
    CHECK(f.settled(before));
    CHECK_EQ(t.preview_note(), std::string("No preview: made-up trouble"));
}

CM_TEST(shell_armor, a_newer_choice_drops_the_running_preview) {
    Fixture f;
    Tool& t = *f.tool;
    std::promise<void> release;
    f.log->gate = release.get_future().share();
    t.select_set(t.find_row("Draconic", ar::Heavy), true);
    CHECK(pump_until([&] { return f.log->count() == 1; }));   // composing, and held there
    t.select_set(t.find_row("Draconic", ar::Light), true);    // queued, then replaced
    t.select_set(t.find_row("Sheepskin"), true);
    CHECK(t.preview_busy());
    CHECK_EQ(t.previews_done(), 0u);
    release.set_value();
    CHECK(f.settled(0));
    CHECK_EQ(t.previews_done(), 1u);          // the first one's result was dropped
    CHECK_EQ(f.log->count(), size_t{2});      // the middle one never ran
    CHECK(t.preview_note().find("Sheepskin") != std::string::npos);
}

CM_TEST(shell_armor, the_keyboard_rests_before_a_preview_loads) {
    Fixture f;
    Tool& t = *f.tool;
    for (int row = 0; row < 4; ++row) t.select_set(row, false);
    CHECK_EQ(f.log->count(), size_t{0});
    CHECK(f.settled(0));
    CHECK_EQ(f.log->count(), size_t{1});   // the last one only
    CHECK_EQ(t.title(), std::string("Sheepskin (Light)"));
}

CM_TEST(shell_armor, dyes_reach_the_request_and_stay_from_set_to_set) {
    Fixture f;
    Tool& t = *f.tool;
    CHECK(f.show("Draconic", ar::Heavy));
    CHECK(!t.dyed());
    CHECK(t.dyes()[0].used && !t.dyes()[1].used && t.dyes()[2].used && !t.dyes()[3].used);
    unsigned before = t.previews_done();
    t.set_dye(2, 673);
    CHECK(f.settled(before));
    CHECK(t.dyed() && t.dyes()[2].set && !t.dyes()[0].set);
    CHECK_EQ(t.dyes()[0].name, std::string("Own color"));
    Tool::Work w = f.log->last();
    CHECK(w.request.dyes.has_value());
    if (w.request.dyes) {
        CHECK_EQ((*w.request.dyes)[2].color_id, 673u);
        CHECK_EQ((*w.request.dyes)[2].material, ar::kDyeMaterialAuto);   // never asked of the user
        CHECK_EQ((*w.request.dyes)[0].color_id, ar::kDyeOwn);
    }
    CHECK(f.show("Sheepskin"));
    CHECK(f.log->last().request.dyes.has_value());
    before = t.previews_done();
    t.clear_dyes();
    CHECK(f.settled(before));
    CHECK(!f.log->last().request.dyes);

    t.open_channel(1);
    CHECK_EQ(t.dye_channel(), 1);
    t.open_channel(1);   // a second click closes the palette
    CHECK_EQ(t.dye_channel(), -1);
    // A coat that is off takes its channel with it.
    CHECK(f.show("Draconic", ar::Heavy));
    before = t.previews_done();
    t.set_piece_on(2, false);
    CHECK(f.settled(before));
    CHECK(!t.dyes()[2].used);
}

CM_TEST(shell_armor, pieces_can_be_off_and_swapped) {
    Fixture f;
    Tool& t = *f.tool;
    CHECK(f.show("Draconic", ar::Heavy));
    CHECK_EQ(t.pieces()[0].slot, std::string("Helm"));
    CHECK_EQ(t.pieces()[0].name, std::string("Draconic Helm"));
    CHECK(t.pieces()[0].on);
    CHECK_EQ(t.pieces()[0].options, 2);
    unsigned before = t.previews_done();
    t.set_piece_on(0, false);
    CHECK(f.settled(before));
    CHECK_EQ(t.pieces()[0].note, std::string("Off"));
    CHECK(skins(f.log->last()) == (std::vector<uint32_t>{101, 102, 103, 104, 105}));
    CHECK(t.preview_note().find("5 pieces") != std::string::npos);

    before = t.previews_done();
    t.set_piece_on(0, true);
    t.choose_piece(0, 1);
    CHECK(f.settled(before));
    CHECK_EQ(t.piece_option(0), 1);
    CHECK_EQ(t.pieces()[0].name, std::string("Horned Crown"));
    CHECK(skins(f.log->last()) == (std::vector<uint32_t>{101, 102, 103, 104, 105, 150}));

    // The aquatic helm is for the pieces export: off at first, and no new preview.
    CHECK(t.pieces()[Tool::kAquaticRow].fits && !t.pieces()[Tool::kAquaticRow].on);
    before = t.previews_done();
    t.set_piece_on(Tool::kAquaticRow, true);
    CHECK(!t.preview_busy());
    CHECK_EQ(t.previews_done(), before);
    CHECK(t.work() && t.work()->assembly.options.aquatic);

    // Another set starts with everything on again.
    CHECK(f.show("Draconic", ar::Light));
    CHECK(t.pieces()[0].on);
    CHECK_EQ(t.pieces()[Tool::kAquaticRow].note, std::string("Not in this set"));

    // Everything off: nothing to export.
    for (int i = 0; i < 6; ++i) t.set_piece_on(i, false);
    CHECK_EQ(t.export_blocker(), std::string("Every piece is off. Turn one on first."));
}

CM_TEST(shell_armor, a_piece_a_body_cannot_wear_says_so) {
    Fixture f;
    Tool& t = *f.tool;
    t.set_race(1);
    CHECK(f.show("Draconic", ar::Heavy));
    CHECK(!t.pieces()[0].fits && !t.pieces()[0].on);
    CHECK_EQ(t.pieces()[0].note, std::string("Not made for Charr Male"));
    CHECK_EQ(f.log->last().assembly.manifest.pieces.size(), size_t{5});
    CHECK(t.preview_note().find("1 not made for this body") != std::string::npos);

    // A set with nothing for the race moves to one it was made for, and says so; the next set
    // goes back to the race that was picked.
    CHECK(f.show("Sheepskin"));
    CHECK_EQ(Tool::races()[static_cast<size_t>(t.race())], std::string("Norn"));
    CHECK(t.status().find("not made for Charr") != std::string::npos);
    CHECK_EQ(f.log->last().request.variant, std::string("Sheepskin"));
    CHECK(skins(f.log->last()) == (std::vector<uint32_t>{520, 521, 522, 523, 524, 525}));
    CHECK(f.show("Draconic", ar::Light));
    CHECK_EQ(t.race(), 1);
}

CM_TEST(shell_armor, a_swapped_piece_goes_when_the_body_cannot_wear_it) {
    Fixture f;
    Tool& t = *f.tool;
    CHECK(f.show("Draconic", ar::Light));
    unsigned before = t.previews_done();
    t.choose_piece(3, 1);
    CHECK(f.settled(before));
    CHECK_EQ(t.pieces()[3].name, std::string("Human Gloves"));
    before = t.previews_done();
    t.set_female(true);   // still a human
    CHECK(f.settled(before));
    CHECK_EQ(t.piece_option(3), 1);
    before = t.previews_done();
    t.set_race(1);
    CHECK(f.settled(before));
    CHECK(t.pieces()[3].fits);
    CHECK_EQ(t.piece_option(3), 0);
}

CM_TEST(shell_armor, only_the_pieces_export_takes_a_lone_aquatic_helm) {
    Fixture f;
    Tool& t = *f.tool;
    CHECK(f.show("Draconic", ar::Heavy));
    t.set_piece_on(Tool::kAquaticRow, true);
    for (int i = 0; i < 6; ++i) t.set_piece_on(i, false);
    CHECK_EQ(t.export_blocker(Tool::Export::Pieces), std::string());
    CHECK(!t.export_blocker(Tool::Export::Character).empty());
    CHECK(!t.export_blocker(Tool::Export::VRChat).empty());
}

CM_TEST(shell_armor, another_archive_or_a_gone_set_drops_the_old_one) {
    Fixture f;
    Tool& t = *f.tool;
    CHECK(f.show("Draconic", ar::Heavy));
    CHECK(t.work().has_value());
    f.dat = "another.dat";
    CHECK(!t.work());
    CHECK(!t.export_blocker().empty());
    f.dat = "made-up.dat";

    // The list is read again and the set is not in it: its running preview does not land.
    t.set_female(true);
    CHECK(t.preview_busy());
    const unsigned before = t.previews_done();
    auto less = std::make_shared<ar::Catalogue>();
    less->sets.push_back(make_set("band.m", "Banded", ar::Medium, 300, 3));
    t.set_catalogue(less, f.comp);
    CHECK(!t.preview_busy());
    pump_until([] { return false; }, 200);
    CHECK_EQ(t.previews_done(), before);
    CHECK_EQ(t.preview_note(), std::string());
}

CM_TEST(shell_armor, a_piece_another_one_covers_says_so) {
    Fixture f;
    f.log->hidden = {{"Shoulders", "Under the Coat"}};
    CHECK(f.show("Draconic", ar::Heavy));
    CHECK(f.tool->pieces()[1].on);
    CHECK_EQ(f.tool->pieces()[1].note, std::string("Under the Coat"));
    f.log->hidden.clear();
    CHECK(f.show("Draconic", ar::Light));
    CHECK_EQ(f.tool->pieces()[1].note, std::string());
}

CM_TEST(shell_armor, exports_take_the_choices_on_show) {
    Fixture f;
    Tool& t = *f.tool;
    t.export_set(Tool::Export::Character, L"C:\\out\\a.glb");
    CHECK_EQ(t.status(), std::string("Pick a set first."));
    CHECK(!t.busy());
    CHECK(f.show("Draconic", ar::Heavy));
    t.set_piece_on(5, false);
    t.export_set(Tool::Export::Character, L"C:\\out\\a.glb");
    CHECK(t.busy());
    CHECK(!t.export_blocker().empty());   // one at a time
    CHECK(pump_until([&] { return !t.busy(); }));
    CHECK_EQ(t.status(), std::string("Saved C:\\out\\a.glb."));
    CHECK(f.log->written_skins == (std::vector<uint32_t>{100, 101, 102, 103, 104}));

    // The other two make a folder of the set's own.
    CHECK(t.export_target(Tool::Export::Character, L"C:\\out\\a.glb") == L"C:\\out\\a.glb");
    CHECK(t.export_target(Tool::Export::VRChat, L"C:\\out") == L"C:\\out\\Draconic (Heavy) Human Male (VRChat)");
    t.export_set(Tool::Export::Pieces, L"C:\\out");
    CHECK(pump_until([&] { return !t.busy(); }));
    t.export_set(Tool::Export::VRChat, L"C:\\out");
    CHECK(pump_until([&] { return !t.busy(); }));
    CHECK_EQ(f.log->written.size(), size_t{3});
    if (f.log->written.size() == 3) {
        CHECK(f.log->written[1].first == Tool::Export::Pieces);
        CHECK_EQ(f.log->written[1].second, std::string("C:\\out\\Draconic (Heavy) Human Male"));
        CHECK_EQ(f.log->written[2].second, std::string("C:\\out\\Draconic (Heavy) Human Male (VRChat)"));
    }
    f.log->fail = true;
    t.export_set(Tool::Export::Character, L"C:\\out\\a.glb");
    CHECK(pump_until([&] { return !t.busy(); }));
    CHECK_EQ(t.status(), std::string("Could not save the set: the disk is full"));
}

CM_TEST(shell_armor, without_a_content_map_it_says_what_to_do) {
    Fixture f(false);
    Tool& t = *f.tool;
    f.dat.clear();
    t.start();
    CHECK_EQ(f.ensured, 0);
    CHECK(t.status().find("Open Gw2.dat first") != std::string::npos);
    CHECK_EQ(t.empty_text(), t.status());
    f.dat = "made-up.dat";
    f.map = Tool::Map::Building;
    t.start();
    CHECK_EQ(f.ensured, 1);   // asks for the build
    CHECK(t.status().find("is being built") != std::string::npos);
    CHECK(!t.loaded() && !t.busy());
    CHECK_EQ(t.count_text(), std::string());
    f.map = Tool::Map::NeedIndex;
    t.start();
    CHECK(t.status().find("index") != std::string::npos);
    f.map = Tool::Map::InUse;
    t.start();
    CHECK(t.status().find("in use") != std::string::npos);

    // The map goes away (a rebuild) under a list that is there: no preview, no export, no crash.
    f.map = Tool::Map::Ready;
    t.set_catalogue(f.cat, f.comp);
    CHECK(f.show("Draconic", ar::Heavy));
    const size_t composed = f.log->count();
    f.map = Tool::Map::Building;
    t.set_female(true);
    CHECK(!t.preview_busy());
    CHECK_EQ(f.log->count(), composed);
    CHECK(!t.work());
    CHECK(t.export_blocker().find("is being built") != std::string::npos);
}

CM_TEST(shell_armor, the_menu_command_opens_the_shells_window) {
    HWND got = nullptr;
    shell::ToolOpeners o;
    o.armor = [&](HWND owner) { got = owner; };
    shell::set_tool_openers(o);
    castlemist::ui::open_armor_sets(GetDesktopWindow());
    shell::set_tool_openers({});
    CHECK(got == GetDesktopWindow());
}

CM_TEST(shell_armor, the_pieces_bring_their_icons) {
    Fixture f(false);
    std::mutex lock;
    std::vector<uint32_t> read;   // the skins whose files a worker read, in order
    int side = 0;                 // how large
    Tool::Host h;
    h.needs_view = false;
    h.dat_path = [&f] { return f.dat; };
    h.map_ready = [&f] { return f.map == Tool::Map::Ready; };
    h.ensure_map = [&f](HWND) { return f.map; };
    h.compose = [](const Tool::Work&) { return Tool::Composed{std::make_shared<ModelPreview>(), "", {}}; };
    h.icon_files = [](uint32_t skin) { return std::vector<uint32_t>{skin}; };
    h.read_icon = [&](Gw2Dat*, const std::vector<uint32_t>& files, int s) {
        std::lock_guard<std::mutex> l(lock);
        side = s;
        read.push_back(files.at(0));
        if (files[0] == 102) throw std::runtime_error("made-up trouble");
        return Tool::Icon{1, 1, std::vector<uint8_t>(4, static_cast<uint8_t>(files[0]))};
    };
    Tool t(nullptr, h);
    t.on_change = [&f](unsigned c) { f.changes |= c; };
    t.set_catalogue(f.cat, f.comp);
    CHECK(!t.piece_icon(0));   // no set yet
    CHECK(read.empty());

    const auto all_there = [&] {
        for (int i = 0; i < Tool::kSlots; ++i)
            if (t.pieces()[static_cast<size_t>(i)].skin && !t.piece_icon(i)) return false;
        return true;
    };
    f.changes = 0;
    t.select_set(t.find_row("Draconic", ar::Heavy), true);
    CHECK(pump_until(all_there));
    CHECK((f.changes & Tool::Icons) != 0);
    CHECK(read == (std::vector<uint32_t>{100, 101, 102, 103, 104, 105, 160}));   // each once, the aquatic helm too
    CHECK(t.piece_icon(0) && t.piece_icon(0)->rgba == std::vector<uint8_t>(4, 100));
    CHECK(t.piece_icon(2) && t.piece_icon(2)->width == 0);   // the one that did not read: there, without a picture

    // Another helm: only its icon is read.
    t.choose_piece(0, 1);
    CHECK(pump_until(all_there));
    CHECK_EQ(t.pieces()[0].skin, 150u);
    CHECK(read.size() == 8 && read.back() == 150);
    // A charr has neither helm: the row keeps the set's own piece and its icon.
    t.set_race(1);
    CHECK_EQ(t.pieces()[0].skin, 100u);
    CHECK(t.piece_icon(0) && !t.pieces()[0].fits);
    CHECK_EQ(read.size(), size_t{8});

    // Another archive: its own icons.
    f.dat = "other.dat";
    t.set_catalogue(f.cat, f.comp);
    CHECK(!t.piece_icon(0));
    CHECK(pump_until(all_there));
    CHECK(read.size() > 8);
    // On a screen of another scale all are read again, as large as they are drawn there.
    const size_t before = read.size();
    t.set_icon_side(51);
    CHECK(!t.piece_icon(0));
    CHECK(pump_until(all_there));
    CHECK(read.size() > before && side == 51);
    t.set_icon_side(51);
    CHECK(t.piece_icon(0) != nullptr);
}

CM_TEST(shell_armor, a_star_brings_its_set_back) {
    Fixture f(false);
    Tool& t = *f.tool;
    int shown = -1;
    t.on_shown = [&](int row) { shown = row; };
    CHECK(!t.picked_thing());
    std::set<int64_t> ids;
    {
        Fixture all;
        all.tool->set_full_only(false);
        for (size_t i = 0; i < all.tool->set_count(); ++i) {
            all.tool->select_set(static_cast<int>(i), true);
            const auto set = all.tool->picked_thing();
            CHECK(set && set->kind == "armor-set" && set->id > 0 && !set->name.empty());
            ids.insert(set->id);
        }
        CHECK_EQ(ids.size(), all.tool->set_count());   // each has a number of its own
        all.tool->select_set(all.tool->find_row("banded"), true);
        t.show_favorite("armor-set", all.tool->picked_thing()->id);   // asked for before the list is there
    }
    t.set_catalogue(f.cat, f.comp);
    CHECK(shown >= 0);
    CHECK_EQ(t.set_row(static_cast<size_t>(shown)).name, std::string("Banded"));   // the filters leave it out at first
    t.show_favorite("armor-set", 12345);
    CHECK_EQ(t.status(), std::string("Armor set: this one is not in your game files any more."));
}
