/// @file
/// @brief Tools > Mounts and more (castlemist/ui/shell_mounts.h): the kinds, the search, the moves,
///        the dyes, the rider and what is asked of the app, over a made-up archive.

#include "more_skins_fixture.h"
#include "test_framework.h"

#include "detail/mount_view.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/rider_scene.h"
#include "castlemist/ui/shell_content_tree.h"
#include "castlemist/ui/shell_mounts.h"
#include "castlemist/ui/shell_riders.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using Tool = MountTool;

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
    test::MoreContent content;
    std::vector<uint8_t> read_pack(uint32_t file_id) override { return content.read(file_id); }
    size_t packs() const override { return 1; }
};

/// The made-up app: what it is asked for, and what it answers.
struct FakeApp {
    std::vector<int> sides;   // of the pictures
    bool open = true, map = true, character = false;
    uint64_t archive = 1;
    std::mutex lock;
    std::vector<uint32_t> models, opened;
    std::vector<Tool::DyeChoices> dyed;
    std::vector<Tool::RiderAsk> riders;
    std::vector<Tool::SaveAsk> saves;
    std::vector<std::string> made;
    std::vector<Tool::Kept> kept;
    int held = 0;
    std::map<std::pair<uint32_t, uint32_t>, std::string> names{{{302, 1}, "Fire Raptor"}, {{38, 2}, "Shiny Bot"}, {{35, 90}, "Cow Finisher"}, {{23, 7}, "Fire Wings"}};

    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [] { return std::string(); };
        h.archive = [this] { return archive; };
        h.source = [this]() -> std::unique_ptr<ContentTreeSource> { return open ? std::make_unique<Source>() : nullptr; };
        h.prepare = [](HWND) {};
        h.map_ready = [this] { return map; };
        h.names_epoch = [] { return uint64_t{1}; };
        h.known_name = [this](uint32_t type, uint32_t id) {
            const auto it = names.find({type, id});
            return it == names.end() ? std::string() : it->second;
        };
        h.picture = [this](Gw2Dat*, uint32_t, int side, bool) {
            const std::lock_guard hold(lock);
            sides.push_back(side);
            return Tool::Picture{1, 1, {1, 2, 3, 255}};
        };
        h.model = [this](Gw2Dat*, uint32_t file) -> Tool::ModelAnswer {
            const std::lock_guard hold(lock);
            models.push_back(file);
            if (file == 300) return {nullptr, "It is only sparks."};   // the mail carrier's first
            if (file == 500) throw std::runtime_error("cut off");
            auto m = std::make_shared<ModelPreview>();
            for (const char* name : {"ummidle", "ummwalk   f"}) {
                granny::Anim a;
                a.name = name, a.duration = 1;
                m->animClips.push_back(a);
            }
            return {m, {}};
        };
        h.dye = [this](const ModelPreview& model, const Tool::DyeChoices& dyes) {
            const std::lock_guard hold(lock);
            dyed.push_back(dyes);
            return std::make_shared<ModelPreview>(model);
        };
        h.channels = [](const ModelPreview&) { return std::array<bool, 4>{true, true, false, false}; };
        h.text = [](Gw2Dat*, uint32_t text) { return "About " + std::to_string(text); };
        h.hold_map = [this] {
            const std::lock_guard hold(lock);
            ++held;
            return std::shared_ptr<void>(nullptr, [this](void*) {
                const std::lock_guard freed(lock);
                --held;
            });
        };
        h.palette = [] { return std::vector<Tool::DyeCell>{{1, 0x808080, "Dye Remover"}, {7, 0xFF0000, "Red"}, {9, 0x0000FF, "Sky Blue"}}; };
        h.swatch = [](uint32_t color, uint32_t material) { return std::optional<uint32_t>(color * 256 + material); };
        h.dye_name = [](uint32_t color) { return color == 7 ? std::string("Red") : color == 9 ? std::string("Sky Blue") : std::string(); };
        h.rider = [this](Gw2Dat*, const Tool::RiderAsk& ask) -> Tool::RiderAnswer {
            const std::lock_guard hold(lock);
            riders.push_back(ask);
            if (ask.who == 3) return {nullptr, "Nobody sits here."};
            return {std::make_shared<extract::RiderScene>(), {}};
        };
        h.my_character = [this] { return character ? std::optional(ripper::RiderWish{}) : std::nullopt; };
        h.save = [this](const Tool::SaveAsk& ask, core::JobProgress&) {
            const std::lock_guard hold(lock);
            saves.push_back(ask);
            if (ask.fbx) throw std::runtime_error("the disk is full");
            return "Saved " + ask.path;
        };
        h.keep = [this](const Tool::Kept& k) { kept.push_back(k); };
        h.open_file = [this](uint32_t file) { opened.push_back(file); };
        h.open_made = [this](std::shared_ptr<ModelPreview>, const std::string& title, const std::string&) { made.push_back(title); };
        return h;
    }
};

bool ready(const Tool& t) { return !t.busy() && t.all(); }

std::string rows(const Tool& t) {
    std::string out;
    for (size_t i = 0; i < t.row_count(); ++i) out += t.row(i).name + ", ";
    return out;
}

/// The window with the one of @p kind on show.
bool show(Tool& t, MountKind kind) {
    if (!pump_until([&] { return ready(t); })) return false;
    t.pick_side(static_cast<int>(kind));
    t.pick(0);
    return pump_until([&] { return ready(t); }) && t.picked().any;
}

std::string text_of(const std::vector<MountMove>& moves) {
    std::string out;
    for (const MountMove& m : moves) {
        out += (m.group.empty() ? "" : m.group + "/") + m.label + ":";
        for (const int c : m.clips) out += " " + std::to_string(c);
        out += m.all_over ? " over; " : "; ";
    }
    return out;
}

} // namespace

// ------------------------------------------------------------------- moves --

CM_TEST(shell_mounts, a_chair_and_another_seat_are_one_kind) {
    MountContent content;
    uint32_t id = 0;
    for (const auto mount : {collect::Mount::Skiff, collect::Mount::Chair, collect::Mount::Other}) {
        collect::Collectible c;
        c.kind = collect::Kind::Mount, c.group = static_cast<uint32_t>(mount), c.id = ++id;
        content.mounts.list.push_back(c);
    }
    const auto all = make_mount_list(content, {});
    CHECK_EQ(all->list.size(), 3u);
    CHECK(all->list[0].kind == MountKind::Skiff);
    CHECK(all->list[1].kind == MountKind::Other && all->list[2].kind == MountKind::Other);
}

CM_TEST(shell_mounts, a_mount_stands_walks_and_jumps) {
    // As a model has them: padded with spaces, and with poses of one frame.
    const std::vector<MoveClip> clips = {{"zeropose", 0.03f}, {"ummwalk    f", 1.3f}, {"ummIdle", 16}, {"ummjump", 0.4f}, {"ummfall04", 1.4f}, {"ummland   s", 3},
                                         {"walkpose", 0.03f}, {"umaleap", 1.8f}, {"scared08", 1}};
    CHECK_EQ(text_of(mount_moves(MountKind::Raptor, clips)), "Stand: 2; Walk: 1; Jump: 3 4 5 over; Leap: 7; Other/scared08: 8; ");
    const std::vector<MountMove> moves = mount_moves(MountKind::Raptor, clips);
    CHECK_EQ(moves[1].clip, "ummwalk f");
    CHECK_EQ(moves[2].clip, "ummjump, ummfall04, ummland s");
}

CM_TEST(shell_mounts, a_door_opens_stays_open_and_closes) {
    const std::vector<MoveClip> old = {{"zeropose", 0.03f}, {"open04", 0.8f}, {"open12", 0.1f}, {"open08", 12}, {"Close", 3.3f}};
    CHECK_EQ(text_of(mount_moves(MountKind::Door, old)), "Open: 1 3; Close: 2 4; Closed: 4; ");
    const std::vector<MoveClip> other = {{"close04", 1.4f}, {"close08", 1.4f}, {"open04", 6}, {"open08", 1.5f}};
    CHECK_EQ(text_of(mount_moves(MountKind::Door, other)), "Open: 2 3; Close: 0 1; Closed: 1; ");
    CHECK_EQ(text_of(mount_moves(MountKind::Door, {{"zeropose", 24}})), "Move: 0; ");
}

CM_TEST(shell_mounts, a_glider_opens_and_glides) {
    CHECK_EQ(text_of(mount_moves(MountKind::Glider, {{"zeropose", 0.03f}, {"glider04", 0.7f}, {"glider08", 1.3f}, {"StowedA", 2}})),
             "Glide: 2; Open: 1 2; On the back: 3; ");
    CHECK_EQ(text_of(mount_moves(MountKind::Glider, {{"glider08", 1.3f}, {"glider12", 0.5f}, {"StowedA", 2}})), "Glide: 0; Close: 1 2; On the back: 2; ");
    CHECK_EQ(text_of(mount_moves(MountKind::Glider, {{"zeropose", 1.3f}})), "Move: 0; ");
    CHECK(mount_moves(MountKind::Glider, {{"zeropose", 0.03f}}).empty());
    CHECK(mount_moves(MountKind::Glider, {}).empty());
}

CM_TEST(shell_mounts, the_clip_the_game_plays_comes_first) {
    const std::vector<MoveClip> clips = {{"GetMail", 6, 5}, {"spin", 2, 6}, {"still", 0.03f, 7}};
    CHECK_EQ(text_of(mount_moves(MountKind::MailCarrier, clips, 6)), "As in the game: 1; Get mail: 0; ");
    CHECK_EQ(text_of(mount_moves(MountKind::MailCarrier, clips, 5)), "Get mail: 0; Other/spin: 1; ");   // it has a word already
    CHECK_EQ(text_of(mount_moves(MountKind::MailCarrier, clips, 7)), "Get mail: 0; Other/spin: 1; ");   // a still
}

CM_TEST(shell_mounts, every_clip_that_moves_is_listed_once) {
    std::vector<MoveClip> clips;
    for (const char* name : {"ummidle", "ummwalk f", "ummwalk b", "ummfidgeta", "ummturn l", "ummengage", "ummmount", "roost", "umtidlerunf", "ummland bs", "ummability04", "ummability08", "ummleansptl", "ummleansptr"})
        clips.push_back({name, 1, model::tokenizeBoneName(name)});
    std::vector<int> seen(clips.size());
    std::set<std::string> labels;
    for (const MountMove& m : mount_moves(MountKind::Warclaw, clips)) {
        CHECK(!m.label.empty());
        CHECK(labels.insert(m.group + "/" + m.label).second);
        for (const int c : m.clips) ++seen[static_cast<size_t>(c)];
    }
    CHECK(std::ranges::all_of(seen, [](int n) { return n == 1; }));
}

// What a move does over and over is heard over and over; what leads to it once.
CM_TEST(shell_mounts, a_move_sounds_as_often_as_it_plays) {
    const std::vector<MoveClip> clips = {{"glider04", 0.5f, 11}, {"glider08", 2, 12}, {"still", 0.03f, 13}};
    MountMove move;
    move.clips = {0, 1};
    const MountHearing open = mount_hearing(move, clips, 77, 5);
    CHECK((open.what.clips == std::vector<BodyClip>{{0, 11, 0.5, 77}, {0.5, 12, 2, 77}, {2.5, 12, 2, 77}, {4.5, 12, 2, 77}}));
    CHECK_EQ(open.what.total, 6.5);
    CHECK_EQ(open.again, 0.5);
    CHECK((open.what.cues == std::vector<SkillCue>{{0, 77, 0, true}}));   // what the script starts by itself, once
    move.all_over = true;
    const MountHearing over = mount_hearing(move, clips, 77, 5);
    CHECK((over.what.clips == std::vector<BodyClip>{{0, 11, 0.5, 77}, {0.5, 12, 2, 77}, {2.5, 11, 0.5, 77}, {3, 12, 2, 77}}));
    CHECK_EQ(over.again, 0.0);
    move.all_over = false, move.clips = {0, 2};   // a door that opens and stays open
    CHECK_EQ(mount_hearing(move, clips, 77, 5).what.clips.size(), size_t(2));
    CHECK_EQ(mount_hearing(move, clips, 77, 5).what.total, 5.0);
    move.clips = {2};
    CHECK(mount_hearing(move, clips, 77, 5).what.clips.empty());
    CHECK(mount_hearing(move, clips, 0, 5).what.cues.empty());
    CHECK(mount_hearing({}, clips, 77, 5).what.clips.empty());   // a chair that hums
    CHECK_EQ(mount_hearing({}, clips, 77, 5).what.cues.size(), size_t(1));
}

// -------------------------------------------------------------- the camera --

CM_TEST(shell_mounts, the_camera_has_all_of_it_and_no_more) {
    // A long thing, far from the middle of its model, seen from its side and from its end.
    std::vector<ViewPoint> points;
    for (const float x : {90.0f, 110.0f})
        for (const float y : {-60.0f, 60.0f})
            for (const float z : {-10.0f, 10.0f}) points.push_back({x, y, z});
    constexpr ViewTurn kAsIs{1, 0, 0, 0, 1, 0, 0, 0, 1};
    constexpr float kSlope = 0.5f;
    for (const float aspect : {0.5f, 1.0f, 2.0f}) {
        const ViewFit fit = fit_points(points, kAsIs, kSlope, aspect);
        CHECK(std::fabs(fit.middle[0] - 100) < 0.01f && std::fabs(fit.middle[1]) < 0.01f);
        CHECK(points_in_view(points, kAsIs, fit, kSlope, aspect));
        ViewFit nearer = fit;
        nearer.distance *= 0.8f;
        CHECK(!points_in_view(points, kAsIs, nearer, kSlope, aspect));
    }
    const ViewTurn quarter{0, 1, 0, -1, 0, 0, 0, 0, 1};   // its length lies across the picture now
    CHECK(fit_points(points, quarter, kSlope, 2).distance < fit_points(points, kAsIs, kSlope, 2).distance);
    const ViewFit none = fit_points({}, kAsIs, kSlope, 1);
    CHECK(none.radius > 0 && none.distance > 0);
}

CM_TEST(shell_mounts, the_moments_of_a_move_are_looked_at) {
    ModelPreview m;
    ModelJoint j;
    j.name = "bird";
    j.parent = -1;
    m.joints.push_back(j);
    ModelMeshCPU mesh;
    mesh.hasSkin = true;
    for (const float at : {-5.0f, 5.0f}) {
        GVertex v{};
        v.px = v.py = v.pz = at;
        v.bwt[0] = 1;
        mesh.vertices.push_back(v);
    }
    m.meshes.push_back(mesh);
    CHECK_EQ(move_points(m, {}, nullptr).size(), size_t(2));   // at rest
    granny::Anim fly;
    fly.name = "fly", fly.duration = 1;
    m.animClips.push_back(fly);
    const std::vector<int> clips{0};
    CHECK_EQ(move_points(m, clips, nullptr).size(), size_t(16));   // eight moments of a clip that holds still
}

// -------------------------------------------------------------------- list --

CM_TEST(shell_mounts, counts_every_kind_and_picks_the_first) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    std::string side;
    for (const Tool::SideRow& s : t.side())
        if (s.count) side += s.label + " " + std::to_string(s.count) + (s.current ? "*, " : ", ");
    CHECK_EQ(side, "Everything 9, Mounts 1*, Raptor 1, Gliders 1, Jade bots 1, Mail carriers 1, Magic doors 1, Fishing rods 1, Gathering tools 2, Finishers 1, ");
    CHECK_EQ(t.picked().title, "Fire Raptor");
    CHECK_EQ(t.picked().line, "Raptor skin 1");
    CHECK_EQ(t.status(), "1 skin, all with a model");
    t.pick_side(kEveryMountKind);
    // A name of its own, its item's, or its number.
    CHECK_EQ(rows(t), "Fire Raptor, Fire Wings, Shiny Bot, Number 3, Number 4, Number 500, Number 501, Number 503, Cow Finisher, ");
}

CM_TEST(shell_mounts, a_picture_is_read_as_large_as_it_is_drawn) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    for (const int side : {88, 132}) {   // the window went to a screen of another scale
        CHECK(!t.picture(0, side));
        CHECK(pump_until([&] { return !t.pictures_waiting(); }));
        CHECK(t.picture(0, side) != nullptr);
        CHECK_EQ(app.sides.back(), side);
    }
    CHECK_EQ(app.sides.size(), size_t(2));
}

CM_TEST(shell_mounts, searches_by_name_kind_number_and_link) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick_side(kEveryMountKind);
    for (const auto& [typed, want] : std::map<std::string, std::string>{{"fire", "Fire Raptor, Fire Wings, "}, {"AXE", "Number 501, "}, {"501", "Number 501, "}, {"jade", "Shiny Bot, "}, {"zzz", ""}}) {
        t.search(typed);
        CHECK_EQ(rows(t), want);
    }
    CHECK_EQ(t.empty_text(), "Nothing matches.");
    t.search("");
    CHECK_EQ(t.row_count(), size_t(9));
}

CM_TEST(shell_mounts, stars_have_a_kind_and_open_again) {
    FakeApp app;
    Tool t(app.host());
    t.show("magic-door", 4);
    t.start();
    CHECK(pump_until([&] { return ready(t) && t.picked().any; }));
    CHECK_EQ(t.picked().line, "Magic door 4");
    CHECK_EQ(t.picked_thing()->kind, "magic-door");
    CHECK_EQ(t.picked_thing()->id, int64_t{4});
    t.show("jade-bot", 77);
    CHECK_EQ(t.status(), "Number 77 is not in your game files any more.");
    CHECK(mount_kind_of_favorite("glider") == MountKind::Glider);
    CHECK(!mount_kind_of_favorite("mini"));
}

CM_TEST(shell_mounts, without_an_archive_it_says_so) {
    FakeApp app;
    app.open = false;
    Tool t(app.host());
    t.start();
    CHECK(!t.busy());
    CHECK(t.status().starts_with("Open Gw2.dat first"));
}

// ------------------------------------------------------------- the picked --

CM_TEST(shell_mounts, a_model_of_sparks_makes_way_for_the_next_one) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(show(t, MountKind::MailCarrier));
    CHECK_EQ(t.picked().models, size_t(2));
    CHECK_EQ(t.picked().model_at, size_t(1));
    CHECK(t.model() != nullptr);
    t.step_model(1);   // the user wants to see the first
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(t.picked().model_at, size_t(0));
    CHECK(t.model() == nullptr);
    CHECK_EQ(t.view_text(), "It is only sparks.");
    CHECK(show(t, MountKind::Finisher));
    CHECK_EQ(t.view_text(), "The model did not load: cut off");
}

CM_TEST(shell_mounts, dyes_are_the_game_s_own_until_others_are_picked) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(show(t, MountKind::Door));   // dyes 7 on leather and, in a slot the model has no place for, 8
    CHECK(t.can_dye());
    CHECK(!t.dyed());
    CHECK_EQ(t.dyes()[0].name, "Red");
    CHECK_EQ(t.dyes()[0].rgb, 7u * 256 + 1);
    CHECK(!t.dyes()[1].there);
    CHECK(t.dyes()[2].there && !t.dyes()[2].shows);
    t.open_dye_slot(2);
    CHECK_EQ(t.dye_slot(), -1);
    t.open_dye_slot(0);
    CHECK_EQ(t.dye_slot(), 0);
    CHECK_EQ(t.palette_current(), 1);
    t.set_dye_filter("SKY");
    CHECK_EQ(t.palette().size(), size_t(1));
    t.pick_dye(0);
    CHECK(pump_until([&] { return ready(t); }));
    CHECK(t.dyed());
    CHECK(t.dyes()[0].set);
    CHECK_EQ(t.dyes()[0].name, "Sky Blue");
    CHECK_EQ(app.dyed.back()[0]->color_id, 9u);
    CHECK_EQ(app.dyed.back()[0]->material, 1);   // the slot's material stays
    CHECK(!app.dyed.back()[1]);
    t.open_model();                              // with its new colors
    CHECK_EQ(app.made.size(), size_t(1));
    t.own_dyes();
    CHECK(pump_until([&] { return ready(t); }));
    CHECK(!t.dyed());
    CHECK_EQ(app.dyed.back()[0]->color_id, 7u);
    t.open_model();
    CHECK(app.opened == std::vector<uint32_t>{400});
    const std::lock_guard hold(app.lock);
    CHECK_EQ(app.held, 0);
}

CM_TEST(shell_mounts, only_what_the_user_picks_is_kept_for_the_map) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    CHECK(t.picked().any);
    CHECK(app.kept.empty());   // the first of the list is on show, nobody asked for it
    t.pick(t.picked_row());    // now somebody did
    CHECK_EQ(app.kept.size(), size_t(1));
    CHECK(show(t, MountKind::Door));
    CHECK(app.kept.back().kind == MountKind::Door);
    CHECK_EQ(app.kept.back().id, t.at(0)->id);
    CHECK_EQ(app.kept.back().file, t.at(0)->models.front());
    CHECK(app.kept.back().dyes[0] && app.kept.back().dyes[0]->color_id == 7);   // its own
    CHECK(!app.kept.back().dyes[1]);
    t.set_dye(0, 9);
    CHECK_EQ(app.kept.back().dyes[0]->color_id, 9u);
    CHECK(pump_until([&] { return ready(t); }));
    t.own_dyes();
    CHECK_EQ(app.kept.back().dyes[0]->color_id, 7u);
    CHECK(pump_until([&] { return ready(t); }));
    CHECK(show(t, MountKind::Glider));
    CHECK(app.kept.back().kind == MountKind::Glider);
    CHECK_EQ(app.kept.back().held.bone, t.all()->gliders.at(app.kept.back().file).bone);
}

CM_TEST(shell_mounts, own_colors_come_with_the_content_map) {
    FakeApp app;
    app.map = false;
    Tool t(app.host());
    t.start();
    CHECK(show(t, MountKind::Door));
    CHECK(app.dyed.empty());
    CHECK_EQ(t.view_note(), "Its own colors come when the content map is read.");
    CHECK(!t.can_save());
    app.map = true;
    CHECK(pump_until([&] { return ready(t) && t.view_note().empty(); }));
    CHECK_EQ(app.dyed.size(), size_t(1));
    CHECK(t.can_save());
}

CM_TEST(shell_mounts, a_kind_without_dyes_says_so) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(show(t, MountKind::Raptor));
    const size_t before = app.dyed.size();   // the raptor has some
    CHECK(show(t, MountKind::JadeBot));
    CHECK(!t.can_dye());
    CHECK_EQ(t.dye_note(), "The game gives this one no dyes.");
    CHECK_EQ(app.dyed.size(), before);
}

CM_TEST(shell_mounts, a_rider_goes_from_one_to_the_next) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(show(t, MountKind::Raptor));
    CHECK(t.can_ride());
    t.set_rider(5);
    CHECK(pump_until([&] { return ready(t); }));
    CHECK(t.rider_on());
    CHECK(!app.riders.back().glider);
    CHECK(show(t, MountKind::Glider));
    CHECK(t.rider_on());
    CHECK(app.riders.back().glider);
    CHECK_EQ(app.riders.back().held.bone, model::tokenizeBoneName("cholsterback"));
    CHECK(show(t, MountKind::Door));   // nobody rides a door
    CHECK(!t.can_ride() && !t.rider_on());
    CHECK_EQ(app.riders.size(), size_t(2));
    CHECK(show(t, MountKind::Raptor));
    CHECK(t.rider_on());
    t.set_rider(3);
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(t.rider_note(), "Nobody sits here.");
    t.set_rider(static_cast<int>(RiderWho::Mine));
    CHECK_EQ(t.rider_note(), "Open Character Creation first, then pick this again.");
    app.character = true;
    t.set_rider(static_cast<int>(RiderWho::Mine));
    CHECK(pump_until([&] { return ready(t); }));
    CHECK(t.rider_on());
    CHECK(app.riders.back().mine.has_value());
    t.set_rider(0);
    CHECK(!t.rider_on());
}

CM_TEST(shell_mounts, saves_and_says_how_it_went) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(show(t, MountKind::Raptor));
    t.save(false, "a.glb");
    CHECK(t.saving());
    CHECK(pump_until([&] { return !t.saving(); }));
    CHECK_EQ(t.status(), "Saved a.glb");
    CHECK_EQ(app.saves.back().file, 200u);
    CHECK_EQ(app.saves.back().name, "Fire Raptor");
    CHECK(app.saves.back().model == t.model());
    t.save(true, "folder");
    CHECK(pump_until([&] { return !t.saving(); }));
    CHECK_EQ(t.status(), "Not saved: the disk is full");
}

CM_TEST(shell_mounts, another_archive_is_read_anew) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(show(t, MountKind::Raptor));
    app.open = false, app.archive = 2;
    CHECK(pump_until([&] { return !t.all(); }));
    CHECK_EQ(t.row_count(), size_t(0));
    CHECK(!t.picked().any);
    CHECK(t.model() == nullptr);
}
