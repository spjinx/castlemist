/// @file
/// @brief The cinematic viewer below the Slint surface (castlemist/ui/shell_cinematic.h):
///        labels, rows, the ruler, the painted strips, the session and the registry.

#include "test_framework.h"

#include "cinematic_view_fixture.h"

#include "castlemist/ui/shell_cinematic.h"
#include "castlemist/ui/shell_commands.h"
#include "castlemist/ui/shell_viewers.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace shell = castlemist::ui::shell;
namespace ex = castlemist::extract;
using castlemist::test::cine::scene;
using castlemist::test::cine::tok;

namespace {

ex::CinematicView the_scene(int version = 36) { return ex::read_cinematic(scene(version, true)); }

} // namespace

CM_TEST(shell_cinematic, labels_read_as_people_write_them) {
    CHECK_EQ(shell::cine_seconds_label(58.69f), std::string("58.7 s"));
    CHECK_EQ(shell::cine_seconds_label(62.5f), std::string("1:02.5"));
    const auto v = the_scene();
    CHECK_EQ(shell::cine_sequence_label(v, 0), std::string("intro (12.5 s)"));
    CHECK_EQ(shell::cine_sequence_label(v, 1), std::string("outro (3.0 s) \xC2\xB7 start"));
    CHECK_EQ(shell::cine_sequence_summary(v, 0), std::string("12.50 s \xC2\xB7 2 track groups \xC2\xB7 scene version 36"));
    CHECK_EQ(shell::cine_name(tok("texta")), std::string("texta"));
    CHECK_EQ(shell::cine_name(0), std::string());
    ex::CinematicGroupView g;
    g.type = 17;
    CHECK_EQ(shell::cine_kind_label(g), std::string("unknown (17)"));
}

CM_TEST(shell_cinematic, the_ruler_steps_by_one_two_or_five) {
    const auto ticks = shell::cine_ruler(0.0f, 60.0f, 1200.0f);  // 20 px a second
    CHECK(!ticks.empty());
    std::vector<std::string> labels;
    for (const auto& t : ticks)
        if (!t.label.empty()) labels.push_back(t.label);
    // 56 px apart at least: 5 s steps (100 px).
    CHECK(labels.size() >= 2);
    if (labels.size() >= 2) {
        CHECK_EQ(labels[0], std::string("0s"));
        CHECK_EQ(labels[1], std::string("5s"));
    }
    for (const auto& t : ticks) CHECK(t.x >= -1e-4f && t.x <= 1.0001f);
    // Zoomed in: sub-second labels.
    const auto fine = shell::cine_ruler(1.0f, 2.0f, 800.0f);
    bool tenth = false;
    for (const auto& t : fine) tenth = tenth || t.label == "1.1s" || t.label == "1.2s";
    CHECK(tenth);
    CHECK(shell::cine_ruler(1.0f, 1.0f, 800.0f).empty());
}

CM_TEST(shell_cinematic, the_span_covers_the_length_and_every_key) {
    const auto v = the_scene();
    const auto span = shell::cine_sequence_span(v, 0);
    CHECK_NEAR(span.from, 0.0, 1e-6);
    CHECK_NEAR(span.to, 12.5, 1e-6);
}

CM_TEST(shell_cinematic, group_rows_name_kind_and_counts_and_filter) {
    const auto v = the_scene();
    auto rows = shell::cine_group_rows(v, 0, "");
    CHECK_EQ(rows.size(), size_t{3});  // two groups and the scene-level one
    if (rows.size() != 3) return;
    CHECK_EQ(rows[0].kind, std::string("text"));
    CHECK_EQ(rows[0].name, std::string("texta"));
    CHECK_EQ(rows[0].tracks, size_t{1});
    CHECK_EQ(rows[0].curves, size_t{2});
    CHECK_EQ(rows[0].flags, size_t{3});
    CHECK_EQ(rows[0].triggers, size_t{1});
    CHECK_EQ(rows[1].kind, std::string("model"));
    CHECK_EQ(rows[2].group, -1);
    CHECK_EQ(rows[2].kind, std::string("camera"));
    CHECK(shell::cine_group(v, 0, -1) == &*v.trackGroup);
    CHECK(shell::cine_group(v, 0, 5) == nullptr);
    rows = shell::cine_group_rows(v, 0, "MODEL");
    CHECK_EQ(rows.size(), size_t{1});
    rows = shell::cine_group_rows(v, 0, "texta");
    CHECK_EQ(rows.size(), size_t{1});
}

CM_TEST(shell_cinematic, a_group_strip_draws_each_kind_of_key_where_it_falls) {
    const auto v = the_scene();
    const ex::CinematicGroupView& g = v.sequence[0].trackGroup[0];
    shell::CinePalette pal;
    // 0..10 s over 101 px: 10 px a second, x = t * 10 + 0.5.
    const auto s = shell::cine_paint_group(g, 0.0f, 10.0f, 12.5f, 101, 24, pal);
    CHECK_EQ(s.width, 101);
    CHECK_EQ(s.height, 24);
    CHECK_EQ(s.rgba.size(), size_t{101 * 24 * 4});
    auto colour = [&](int x, int y) { return s.at(x, y) & 0x00FFFFFFu; };
    // A curve key at 2 s: its dot's centre.
    CHECK_EQ(colour(20, 12), pal.curve & 0x00FFFFFFu);
    // A flag key at 5 s: a bar above the middle, where no dot is.
    CHECK_EQ(colour(50, 6), pal.flag & 0x00FFFFFFu);
    // The trigger at 1.5 s: a diamond over everything.
    CHECK_EQ(colour(15, 12), pal.trigger & 0x00FFFFFFu);
    // Nothing but the shaded span at 8 s, away from the baseline.
    CHECK((s.at(80, 2) >> 24) > 0);
    CHECK((s.at(80, 2) >> 24) < 0x40);
    // An empty window paints nothing and does not crash.
    CHECK(shell::cine_paint_group(g, 1.0f, 1.0f, 12.5f, 50, 10, pal).rgba.empty() ||
          shell::cine_paint_group(g, 1.0f, 1.0f, 12.5f, 50, 10, pal).at(0, 0) == 0);
}

CM_TEST(shell_cinematic, a_track_plot_joins_its_curve_keys) {
    const auto v = the_scene();
    const ex::CinematicTrackView& t = v.sequence[0].trackGroup[0].track[0];
    shell::CinePalette pal;
    const auto s = shell::cine_paint_track(t, 0.0f, 4.0f, 200, 60, pal);
    CHECK_EQ(s.width, 200);
    // Some curve colour in every column between the two keys (0 s and 2 s).
    int columns = 0;
    for (int x = 2; x < 98; ++x) {
        bool any = false;
        for (int y = 0; y < 60; ++y) any = any || (s.at(x, y) & 0x00FFFFFFu) == (pal.curve & 0x00FFFFFFu);
        columns += any ? 1 : 0;
    }
    CHECK(columns > 80);
    const auto rows = shell::cine_track_rows(v.sequence[0].trackGroup[0], v.version, false);
    CHECK_EQ(rows.size(), size_t{1});
    if (!rows.empty()) {
        CHECK_EQ(rows[0].type, std::string("type 7"));
        CHECK_EQ(rows[0].range, std::string("value 1 \xE2\x80\x93 3"));
        CHECK_EQ(rows[0].triggers.size(), size_t{1});
        if (!rows[0].triggers.empty()) CHECK_EQ(rows[0].triggers[0], std::string("1.50 s  hello \xC2\xB7 normal"));
    }
    CHECK(shell::cine_group_detail(v.sequence[0].trackGroup[0]).find("flags 0x1") != std::string::npos);
}

CM_TEST(shell_cinematic, track_plot_takes_tangents_over_the_whole_stretch) {
    ex::CinematicTrackView t;
    t.curveKey = {{0, 0, 0, 0.5f}, {4, 1, 0, 0}};
    shell::CinePalette pal;
    const auto plot = shell::cine_paint_track(t, 0, 4, 101, 54, pal);
    // Column 50 samples 2 s. With plot rows 44..4, the midpoint value 0.5625
    // lands near row 22. Tangents per second would put 0.75 at row 14.
    CHECK_EQ(plot.at(50, 22) & 0x00FFFFFFu, pal.curve & 0x00FFFFFFu);
    CHECK_EQ(plot.at(50, 14), 0u);
}

CM_TEST(shell_cinematic, dialogue_rows_take_the_inline_text_else_the_voice_line) {
    const auto v = the_scene();
    const auto lines = ex::cinematic_dialogue(v);
    auto rows = shell::cine_line_rows(v, lines, 0, nullptr);
    CHECK_EQ(rows.size(), size_t{1});
    if (rows.empty()) return;
    CHECK_EQ(rows[0].time, std::string("1.50 s"));
    CHECK_EQ(rows[0].text, std::string("Hello there"));
    CHECK(rows[0].text_known);
    CHECK_EQ(rows[0].style, std::string("normal"));
    CHECK_EQ(rows[0].voice, std::string("voice 4567"));
    CHECK(rows[0].playable);
    CHECK_EQ(rows[0].shown, std::string("shown 2.00 \xE2\x80\x93 5.00 s"));
    // Without the inline text the voice's line stands in.
    auto bare = lines;
    bare[0].inlineText.clear();
    rows = shell::cine_line_rows(v, bare, 0, [](uint32_t voice) { return voice == 4567 ? std::string("From the packs") : std::string(); });
    CHECK_EQ(rows[0].text, std::string("From the packs"));
    CHECK(rows[0].text_known);
    rows = shell::cine_line_rows(v, bare, 0, [](uint32_t) { return std::string("(looking up)"); });
    CHECK_FALSE(rows[0].text_known);
    // Another sequence has none.
    CHECK(shell::cine_line_rows(v, lines, 1, nullptr).empty());
    CHECK_EQ(shell::cine_dialogue_summary(v, 1, 1), std::string("1 line \xC2\xB7 2 text resources \xC2\xB7 1 no trigger loads"));
}

CM_TEST(shell_cinematic, dialogue_rows_name_the_speaker_the_text_gives) {
    const auto v = the_scene();
    auto lines = ex::cinematic_dialogue(v);
    CHECK_EQ(lines.size(), size_t{1});
    if (lines.empty()) return;
    // The fixture's line names nobody.
    auto rows = shell::cine_line_rows(v, lines, 0, nullptr);
    CHECK_EQ(rows.at(0).speaker, std::string());
    CHECK_EQ(rows.at(0).text, std::string("Hello there"));
    // The scene's own text names the speaker: the name leaves the line.
    lines[0].inlineText = L"Zojja: Stop right there!";
    rows = shell::cine_line_rows(v, lines, 0, nullptr);
    CHECK_EQ(rows.at(0).speaker, std::string("Zojja"));
    CHECK_EQ(rows.at(0).text, std::string("Stop right there!"));
    CHECK(rows.at(0).text_known);
    // A sentence with a colon stays whole.
    lines[0].inlineText = L"But let's be honest: you knew.";
    rows = shell::cine_line_rows(v, lines, 0, nullptr);
    CHECK_EQ(rows.at(0).speaker, std::string());
    CHECK_EQ(rows.at(0).text, std::string("But let's be honest: you knew."));
    // The scene's text names nobody, the voice record's text does: its name, the scene's line.
    lines[0].inlineText = L"Stop right there!";
    const auto record = [](uint32_t voice) { return voice == 4567 ? std::string("Zojja: Stop right there!") : std::string(); };
    rows = shell::cine_line_rows(v, lines, 0, record);
    CHECK_EQ(rows.at(0).speaker, std::string("Zojja"));
    CHECK_EQ(rows.at(0).text, std::string("Stop right there!"));
    // No text in the scene: the voice record gives both.
    lines[0].inlineText.clear();
    rows = shell::cine_line_rows(v, lines, 0, record);
    CHECK_EQ(rows.at(0).speaker, std::string("Zojja"));
    CHECK_EQ(rows.at(0).text, std::string("Stop right there!"));
    CHECK(rows.at(0).text_known);
    // A note in place of the voice's text is never read as a name.
    rows = shell::cine_line_rows(v, lines, 0, [](uint32_t) { return std::string("(Looking: up)"); });
    CHECK_EQ(rows.at(0).speaker, std::string());
    CHECK_FALSE(rows.at(0).text_known);
    // A line with no voice asks nothing of the voice records.
    lines[0].voiceId = 0;
    lines[0].inlineText = L"Stop right there!";
    rows = shell::cine_line_rows(v, lines, 0, [](uint32_t) { return std::string("Zojja: Stop"); });
    CHECK_EQ(rows.at(0).speaker, std::string());
    CHECK_EQ(shell::cine_dialogue_summary(v, 3, 0, 2),
             std::string("3 lines \xC2\xB7 2 name their speaker \xC2\xB7 2 text resources"));
    CHECK_EQ(shell::cine_dialogue_summary(v, 1, 0, 1), std::string("1 line \xC2\xB7 1 names its speaker \xC2\xB7 2 text resources"));
}

// The Movie choice outlives the run through its store; no test touches the real one.
CM_TEST(shell_cinematic, the_movie_choice_is_saved_and_read_back) {
    struct Saved {
        bool value = false;
        int reads = 0, writes = 0;
    };
    auto saved = std::make_shared<Saved>();
    shell::CineMovieStore store;
    store.read = [saved] {
        ++saved->reads;
        return saved->value;
    };
    store.write = [saved](bool movie) {
        ++saved->writes;
        saved->value = movie;
    };
    const shell::CineMovieStore before = shell::set_cinematic_movie_store(store);

    // Nothing saved: the timeline. The store is read once, not on every question.
    CHECK_FALSE(shell::cinematic_movie());
    CHECK_FALSE(shell::cinematic_movie());
    CHECK_EQ(saved->reads, 1);
    // The user picks the movie: saved once; asking again for the same writes nothing.
    shell::set_cinematic_movie(true);
    shell::set_cinematic_movie(true);
    CHECK(shell::cinematic_movie());
    CHECK(saved->value);
    CHECK_EQ(saved->writes, 1);
    // The next run: the choice comes back from the store.
    shell::set_cinematic_movie_store(store);
    CHECK(shell::cinematic_movie());
    CHECK_EQ(saved->reads, 2);
    // Back to the timeline: saved too.
    shell::set_cinematic_movie(false);
    CHECK_FALSE(saved->value);
    CHECK_EQ(saved->writes, 2);
    shell::set_cinematic_movie_store(store);
    CHECK_FALSE(shell::cinematic_movie());

    // An empty store (the tours): kept in memory, the saved value untouched.
    saved->value = true;
    shell::set_cinematic_movie_store({});
    CHECK_FALSE(shell::cinematic_movie());
    shell::set_cinematic_movie(true);
    CHECK(shell::cinematic_movie());
    shell::set_cinematic_movie(false);
    CHECK(saved->value);
    CHECK_EQ(saved->writes, 2);

    // The application's own store reads nothing while no application runs (as here).
    CHECK_FALSE(shell::cinematic_movie_registry_store().read());

    shell::set_cinematic_movie_store(before);
}

CM_TEST(shell_cinematic, the_look_is_remembered_on_its_own) {
    using castlemist::render::WorldShading;
    auto saved = std::make_shared<int>(-1);
    auto writes = std::make_shared<int>(0);
    shell::CineLookStore store;
    store.read = [saved] { return *saved; };
    store.write = [saved, writes](int look) { *saved = look, ++*writes; };
    const shell::CineLookStore before = shell::set_cinematic_look_store(store);
    CHECK(shell::cinematic_look() == WorldShading::Materials);   // nothing saved
    shell::set_cinematic_look(WorldShading::InGame);
    shell::set_cinematic_look(WorldShading::InGame);
    CHECK_EQ(*writes, 1);
    shell::set_cinematic_look_store(store);                      // the next run
    CHECK(shell::cinematic_look() == WorldShading::InGame);
    for (const int bad : {-7, 4, 1000}) {
        *saved = bad;
        shell::set_cinematic_look_store(store);
        CHECK(shell::cinematic_look() == WorldShading::Materials);
    }
    *saved = 3;
    shell::set_cinematic_look_store({});                         // the tours: in memory only
    CHECK(shell::cinematic_look() == WorldShading::Materials);
    shell::set_cinematic_look(WorldShading::Geometry);
    CHECK(shell::cinematic_look() == WorldShading::Geometry);
    CHECK_EQ(*saved, 3);
    CHECK_EQ(shell::cinematic_look_registry_store().read(), -1);  // no application runs
    shell::set_cinematic_look_store(before);
}

CM_TEST(shell_cinematic, resource_rows_say_what_names_each_file) {
    const auto v = the_scene(34);
    const auto res = ex::cinematic_resources(v);
    auto rows = shell::cine_resource_rows(v, res, nullptr, nullptr);
    CHECK_EQ(rows.size(), size_t{3});
    if (rows.size() != 3) return;
    CHECK_EQ(rows[0].file, std::string("file 2222"));
    CHECK_EQ(rows[0].via, std::string("file name skybox"));
    CHECK_EQ(rows[0].kind, std::string("\xE2\x80\xA6"));  // not looked up yet
    CHECK_FALSE(rows[0].link);
    CHECK_EQ(rows[2].via, std::string("environment map of intro"));
    CHECK_EQ(rows[1].uses, std::string("named 2 times"));
    rows = shell::cine_resource_rows(v, res, [](uint32_t f) { return f == 2222 ? std::string("-") : std::string("model"); },
                                     [](uint32_t) { return std::string("a name"); });
    CHECK_EQ(rows[0].kind, std::string("not in this archive"));
    CHECK_FALSE(rows[0].link);
    CHECK_EQ(rows[1].kind, std::string("model"));
    CHECK(rows[1].link);
    CHECK_EQ(rows[1].name, std::string("a name"));
    const auto kinds = shell::cine_resource_kinds(rows);
    CHECK_EQ(kinds.size(), size_t{2});
    if (!kinds.empty()) {
        CHECK_EQ(kinds[0].first, std::string("model"));
        CHECK_EQ(kinds[0].second, size_t{2});
    }
}

// ----------------------------------------------------------------- session --

namespace {

struct FakeSource final : shell::CineSource {
    std::atomic<int>* lookups;
    bool throws = false;
    explicit FakeSource(std::atomic<int>* n) : lookups(n) {}
    ex::CinematicLookup lookup(const std::vector<uint32_t>& voices, const std::vector<uint32_t>& files) override {
        ++*lookups;
        if (throws) throw std::runtime_error("archive on fire");
        ex::CinematicLookup out;
        for (uint32_t v : voices) out.voices.push_back(ex::CinematicVoiceText{v, 99, L"Spoken"});
        for (uint32_t f : files) out.kinds.push_back(f == 2222 ? std::string() : std::string("model"));
        return out;
    }
    std::vector<uint8_t> voice_audio(uint32_t voiceId, std::string& codec, std::string& why) override {
        if (voiceId != 4567) {
            why = "no such voice";
            return {};
        }
        codec = "MP3";
        return std::vector<uint8_t>(40, 1);
    }
};

struct Harness {
    std::atomic<int> lookups{0};
    bool throws = false;
    int starts = 0, stops = 0;
    bool on = false;
    std::vector<int16_t> last;
    std::mutex m;
    std::vector<std::function<void()>> posted;
    std::unique_ptr<shell::CinematicSession> session;
    Harness() {
        shell::CinematicSession::Env env;
        env.open = [this]() -> std::unique_ptr<shell::CineSource> {
            auto s = std::make_unique<FakeSource>(&lookups);
            s->throws = throws;
            return s;
        };
        env.post = [this](std::function<void()> f) {
            std::lock_guard<std::mutex> lock(m);
            posted.push_back(std::move(f));
        };
        env.decode = [](const uint8_t* d, size_t n, castlemist::snd::Pcm& out) {
            if (!d || n < 4) return false;
            out.samples.assign(n, 7);
            out.channels = 1;
            out.sampleRate = 100;
            return true;
        };
        env.player.start = [this](castlemist::snd::Pcm&& pcm) {
            ++starts;
            last = std::move(pcm.samples);
            on = true;
            return true;
        };
        env.player.stop = [this] {
            ++stops;
            on = false;
        };
        env.player.playing = [this] { return on; };
        session = std::make_unique<shell::CinematicSession>(std::move(env));
    }
    void settle() {
        for (int round = 0; round < 4; ++round) {
            session->drain();
            std::vector<std::function<void()>> run;
            {
                std::lock_guard<std::mutex> lock(m);
                run.swap(posted);
            }
            for (auto& f : run) f();
        }
    }
    const shell::CinematicState& s() const { return session->state(); }
};

std::shared_ptr<const std::vector<uint8_t>> shared(std::vector<uint8_t> b) {
    return std::make_shared<const std::vector<uint8_t>>(std::move(b));
}

} // namespace

CM_TEST(shell_cinematic, the_session_reads_the_scene_then_asks_the_archive) {
    Harness h;
    h.session->open(77, shared(scene(36, false)));
    CHECK(h.s().open);
    CHECK(h.s().loading);
    h.settle();
    CHECK_FALSE(h.s().loading);
    CHECK(h.s().error.empty());
    CHECK(h.s().view != nullptr);
    if (!h.s().view) return;
    CHECK(h.s().view->ok);
    CHECK_EQ(h.s().lines.size(), size_t{1});
    CHECK_EQ(h.s().unplaced.size(), size_t{1});
    CHECK_EQ(h.s().resources.size(), size_t{3});
    CHECK(h.s().lookup_done);
    CHECK_EQ(h.lookups.load(), 1);
    CHECK_EQ(h.s().kinds.size(), size_t{3});
    CHECK_EQ(h.s().voices.size(), size_t{1});
    if (!h.s().voices.empty()) CHECK_EQ(h.s().voices[0].voiceId, 4567u);
}

CM_TEST(shell_cinematic, a_scene_that_does_not_read_says_why) {
    Harness h;
    auto blob = scene(36, false);
    blob[20] = 12;  // CSCN v12
    h.session->open(5, shared(blob));
    h.settle();
    CHECK_FALSE(h.s().loading);
    CHECK(h.s().error.find("v12") != std::string::npos);
    CHECK_EQ(h.lookups.load(), 0);
}

CM_TEST(shell_cinematic, a_lookup_that_throws_keeps_the_scene) {
    Harness h;
    h.throws = true;
    h.session->open(5, shared(scene(33, false)));
    h.settle();
    CHECK(h.s().view && h.s().view->ok);
    CHECK(h.s().error.empty());
    CHECK(h.s().lookup_done);
    CHECK(h.s().lookup_error.find("archive on fire") != std::string::npos);
}

CM_TEST(shell_cinematic, a_voice_plays_muted_and_stops) {
    Harness h;
    h.session->open(5, shared(scene(36, false)));
    h.settle();
    h.session->set_muted(true);
    h.session->play_voice(4567, "voice 4567");
    CHECK(h.s().playback.loading);
    h.settle();
    CHECK(h.s().playback.ready);
    CHECK_EQ(h.s().playback.codec, std::string("MP3"));
    CHECK_EQ(h.starts, 1);
    bool silent = !h.last.empty();
    for (int16_t v : h.last) silent = silent && v == 0;
    CHECK(silent);
    CHECK(h.session->playing());
    h.session->stop();
    CHECK_FALSE(h.session->playing());
    CHECK_EQ(h.stops, 1);
    // A voice that is not there says why.
    h.session->play_voice(1, "voice 1");
    h.settle();
    CHECK_FALSE(h.s().playback.ready);
    CHECK_EQ(h.s().playback.error, std::string("no such voice"));
}

CM_TEST(shell_cinematic, a_newer_entry_drops_what_the_worker_owed_the_old_one) {
    Harness h;
    h.session->open(5, shared(scene(36, false)));
    h.session->open(6, shared(scene(33, true)));
    h.settle();
    CHECK_EQ(h.s().base, 6u);
    CHECK(h.s().view && h.s().view->version == 33);
    h.session->close();
    CHECK_FALSE(h.s().open);
    h.settle();
    CHECK(h.s().view == nullptr);
}

// Another archive (or entry) closes the session: the voice on show stops, and one
// still loading never starts.
CM_TEST(shell_cinematic, closing_stops_the_voice_and_drops_one_loading) {
    Harness h;
    h.session->open(5, shared(scene(36, false)));
    h.settle();
    h.session->play_voice(4567, "voice 4567");
    h.settle();
    CHECK(h.session->playing());
    h.session->close();
    CHECK_FALSE(h.session->playing());
    CHECK_EQ(h.stops, 1);

    h.session->open(5, shared(scene(36, false)));
    h.settle();
    h.session->play_voice(4567, "voice 4567");
    CHECK(h.s().playback.loading);
    h.session->close();
    h.settle();
    CHECK_EQ(h.starts, 1);   // the second voice never started
    CHECK_FALSE(h.session->playing());
    CHECK_FALSE(h.s().playback.loading);
    CHECK_FALSE(h.s().playback.ready);
}

CM_TEST(shell_cinematic, the_registry_gives_cinematics_the_timeline) {
    shell::EntryFacts f;
    f.loaded = true;
    f.kind = PreviewKind::Cinematic;
    f.cinematic_doc = 1;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), std::string("cinematic.timeline"));
    CHECK(shell::pick_viewer(f).host == shell::ViewerHost::SlintCard);
    f.cinematic_doc = 2;
    const shell::ViewerSpec& with_movie = shell::pick_viewer(f);
    CHECK_EQ(std::string(with_movie.id), std::string("cinematic.timeline.movie"));
    CHECK(std::find(with_movie.actions.begin(), with_movie.actions.end(), "view.cinematic-movie") != with_movie.actions.end());
    // The movie asked for: the classic player, with the way back.
    f.cinematic_doc = 0;
    const shell::ViewerSpec& movie = shell::pick_viewer(f);
    CHECK_EQ(std::string(movie.id), std::string("cinematic"));
    CHECK(std::find(movie.actions.begin(), movie.actions.end(), "view.cinematic-timeline") != movie.actions.end());
    CHECK(shell::find_command("view.cinematic-movie") != nullptr);
    CHECK(shell::find_command("view.cinematic-timeline") != nullptr);
}

CM_TEST(shell_cinematic, hiding_empty_tracks_keeps_original_index_and_all_event_fields) {
    auto g = the_scene().sequence[0].trackGroup[0];
    g.track.insert(g.track.begin(), ex::CinematicTrackView{});
    auto& t = g.track[1];
    t.type = 40;
    t.triggerKey.resize(8, t.triggerKey.front());
    t.triggerKey.back().token1 = UINT64_MAX;
    t.triggerKey.back().time = -0.125f;
    const auto rows = shell::cine_track_rows(g, 36, true);
    CHECK_EQ(rows.size(), 1u);
    CHECK_EQ(rows.at(0).track, 1);
    CHECK_EQ(rows.at(0).channel, std::string("load text (strong)"));
    CHECK_EQ(shell::cine_track_rows(g, 36, false).size(), 2u);
    g.prop.at(0).fileId = 123456;
    const auto data = shell::cine_record_rows(g);
    CHECK_EQ(data.size(), 15u);
    CHECK_EQ(data.at(0).fields, std::string("Value 5"));
    CHECK_EQ(data.at(1).fields, std::string("File 123456"));
    CHECK(data.at(2).title.find("Curve") != std::string::npos);
    CHECK(data.at(4).title.find("Flag") != std::string::npos);
    CHECK(data.back().title.find("-0.125 s") != std::string::npos);
    CHECK(data.back().title.find("Flags 1 2 3 4") != std::string::npos);
    CHECK(data.back().fields.find("18446744073709551615") != std::string::npos);
    CHECK(data.back().fields.find(std::to_string(tok("normal"))) != std::string::npos);
    CHECK_EQ(data.back().values, std::string("Values 1 2 3 4"));
}

CM_TEST(shell_cinematic, light_swatches_require_unambiguous_synchronized_keys) {
    ex::CinematicGroupView g;
    g.type = 6;
    g.kind = ex::CinematicGroupKind::DirectionalLight;
    for (int type : {9, 8, 7}) {
        auto& t = g.track.emplace_back();
        t.type = static_cast<uint8_t>(type);
        t.curveKey = {{-1, float(type), 0, 0}, {2, 255, 0, 0}};
    }
    auto check_channels = [&](const std::string& confidence) {
        const auto tracks = shell::cine_track_rows(g, 36, false);
        CHECK_EQ(tracks.size(), g.track.size());
        const char* const names[] = {"light red", "light green", "light blue"};  // tracks 9, 8, 7
        for (size_t i = 0; i < tracks.size(); ++i)
            CHECK_EQ(tracks[i].channel, names[i % 3] + (" (" + confidence + ")"));
    };
    check_channels("strong");
    const auto rows = shell::cine_light_swatches(g);
    CHECK_EQ(rows.size(), 2u);
    CHECK_EQ(rows.at(0).swatch, 0xff090807u);
    CHECK_EQ(rows.at(1).swatch, 0xffffffffu);
    CHECK_EQ(rows.at(0).fields, std::string("Red, green, blue  9  8  7"));
    g.kind = ex::CinematicGroupKind::Model;
    CHECK(shell::cine_light_swatches(g).empty());
    g.type = 0;
    g.kind = ex::CinematicGroupKind::AmbientLight;
    g.track[2].curveKey.back().time = 3;
    check_channels("tentative");
    CHECK(shell::cine_light_swatches(g).empty());
    g.track[2].curveKey.back().time = 2;
    g.track.push_back(g.track.front());
    check_channels("tentative");
    CHECK(shell::cine_light_swatches(g).empty());
    g.track.resize(2);
    CHECK(shell::cine_light_swatches(g).empty());
}
