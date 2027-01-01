/// @file
/// @brief Tests for the shell's audio viewers below the Slint surface
///        (castlemist/ui/shell_audio.h): the labels, the bank index's tabs, filter
///        and presence dots, a bank's sound table, the sound script's tabs and rows,
///        and the session over a fake archive and a player that plays nothing,
///        made of the hand-built files in audio_view_fixture.h.
///
/// No Slint and no window here: the bridge into the classic pane needs the running
/// app and is covered by the shell tour instead.

#include "test_framework.h"

#include "audio_view_fixture.h"
#include "echo_fixture.h"
#include "sound_fields_fixture.h"

#include "castlemist/core/write_atomic.h"
#include "castlemist/media/audio_tune.h"
#include "castlemist/ui/shell_audio.h"
#include "castlemist/ui/shell_viewers.h"

#include <nlohmann/json.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <thread>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

using namespace audio_fixture;
namespace shell = castlemist::ui::shell;

namespace {

const std::string kDash = "\xE2\x80\x93";
const std::string kArrow = "\xE2\x86\x92";

ex::BankIndexView sample_index() {
    const std::vector<uint8_t> f = sample_bank_index();
    return ex::read_bank_index(f.data(), f.size());
}

ex::BankView sample_bank_view() {
    const std::vector<uint8_t> f = sample_bank();
    return ex::read_bank(f.data(), f.size());
}

ex::SoundScriptView sample_script_view(bool withSettings = false) {
    return ex::read_sound_script(sample_script(withSettings), scriptTemplate());
}

const shell::ScriptRow* find_row(const std::vector<shell::ScriptRow>& rows, shell::ScriptRowKind kind, const std::string& name) {
    for (const shell::ScriptRow& r : rows)
        if (r.kind == kind && r.name == name) return &r;
    return nullptr;
}

} // namespace

// ----------------------------------------------------------------- labels --

CM_TEST(shell_audio, labels_read_as_people_write_them) {
    CHECK_EQ(shell::audio_size_label(164), std::string("164 B"));
    CHECK_EQ(shell::audio_size_label(54272), std::string("53.0 KiB"));
    CHECK_EQ(shell::audio_size_label(3250586), std::string("3.10 MiB"));
    CHECK_EQ(shell::audio_length_label(6.34f), std::string("6.34 s"));
    CHECK_EQ(shell::audio_length_label(0.0f), std::string());
    CHECK_EQ(shell::audio_time_label(1.45, 66.0), std::string("0:01.4 / 1:06.0"));
    CHECK_EQ(shell::audio_count_label(38130), std::string("38,130"));
    CHECK_EQ(shell::audio_count_label(7), std::string("7"));
    CHECK_EQ(shell::audio_count_label(1234567), std::string("1,234,567"));
    CHECK_EQ(shell::audio_extension("MP3"), std::string(".mp3"));
    CHECK_EQ(shell::audio_extension("Ogg Vorbis"), std::string(".ogg"));
    CHECK_EQ(shell::audio_extension(""), std::string(".bin"));
}

// ------------------------------------------------------------ bank index --

CM_TEST(shell_audio, the_index_has_a_tab_per_language_with_banks) {
    const ex::BankIndexView v = sample_index();
    const std::vector<shell::BankLanguageTab> tabs = shell::bank_language_tabs(v);
    CHECK_EQ(tabs.size(), size_t(2));
    if (tabs.size() != 2) return;
    CHECK_EQ(tabs[0].label, std::string("English"));
    CHECK_EQ(tabs[0].language, 0);
    CHECK_EQ(tabs[0].banks, 3u);
    CHECK_EQ(tabs[1].label, std::string("French"));
    CHECK_EQ(tabs[1].language, 2);
    CHECK_EQ(tabs[1].banks, 2u);
}

CM_TEST(shell_audio, the_bank_filter_takes_a_number_or_a_file_id) {
    const ex::BankIndexView v = sample_index();
    CHECK_EQ(shell::bank_index_filter(v, "").size(), size_t(4));
    CHECK(shell::bank_index_filter(v, "#2") == std::vector<uint32_t>{2});
    CHECK(shell::bank_index_filter(v, " # 3 ") == std::vector<uint32_t>{3});
    CHECK(shell::bank_index_filter(v, "#9").empty());
    CHECK(shell::bank_index_filter(v, "1") == std::vector<uint32_t>{1});
    // A file id finds the bank a language names it for.
    CHECK(shell::bank_index_filter(v, "6101") == std::vector<uint32_t>{1});
    CHECK(shell::bank_index_filter(v, "7102") == std::vector<uint32_t>{2});
    CHECK(shell::bank_index_filter(v, "voice").empty());
    CHECK_EQ(shell::bank_index_count_label(4, 4), std::string("4 banks"));
    CHECK_EQ(shell::bank_index_count_label(1, 38130), std::string("1 of 38,130 banks"));
    CHECK_EQ(shell::bank_index_count_label(1, 1), std::string("1 bank"));
}

CM_TEST(shell_audio, presence_dots_say_named_and_there) {
    const ex::BankIndexView v = sample_index();
    const auto tabs = shell::bank_language_tabs(v);
    // Before the archive answered, a named file is not known to be there or not.
    CHECK(shell::bank_presence_dots(v, tabs, nullptr, 0) == std::vector<int>({3, 3}));
    CHECK(shell::bank_presence_dots(v, tabs, nullptr, 2) == std::vector<int>({0, 3}));
    shell::BankPresence presence(8);
    presence[0] = {1, 0, 0, 1};
    presence[2] = {1, 0, 0};
    CHECK(shell::bank_presence_dots(v, tabs, &presence, 0) == std::vector<int>({2, 2}));
    CHECK(shell::bank_presence_dots(v, tabs, &presence, 1) == std::vector<int>({1, 0}));
    CHECK(shell::bank_presence_dots(v, tabs, &presence, 2) == std::vector<int>({0, 1}));
}

CM_TEST(shell_audio, the_bank_table_lists_each_sound_and_can_hide_the_encrypted) {
    const ex::BankView bank = sample_bank_view();
    const std::vector<shell::BankLine> lines = {{120, 5000, "Hold the line!"}, {123, 5001, ""}};
    const auto rows = shell::bank_sound_rows(bank, lines, false);
    CHECK_EQ(rows.size(), size_t(4));
    if (rows.size() != 4) return;
    CHECK_EQ(rows[0].voice, std::string("120"));
    CHECK_EQ(rows[0].format, std::string("MP3"));
    CHECK_EQ(rows[0].length, std::string("2.00 s"));
    CHECK_EQ(rows[0].note, std::string("Hold the line!"));
    CHECK(rows[0].playable);
    CHECK(rows[0].exportable);
    CHECK_EQ(rows[1].format, std::string("encrypted"));
    CHECK_FALSE(rows[1].playable);
    CHECK_FALSE(rows[1].exportable);
    CHECK_EQ(rows[1].size, shell::audio_size_label(2000));
    CHECK_EQ(rows[2].note, std::string("text id 5001"));   // a textId whose string did not resolve
    CHECK_EQ(rows[3].format, std::string("unreadable"));
    CHECK(rows[3].note.rfind("unreadable", 0) == 0);

    const auto shown = shell::bank_sound_rows(bank, lines, true);
    CHECK_EQ(shown.size(), size_t(3));
    if (shown.size() == 3) CHECK_EQ(shown[1].sound, 2);   // rows keep their index into the bank
    CHECK_EQ(shell::bank_playable_label(bank), std::string("2 of 4 sounds playable, 1 likely encrypted"));
}

// ---------------------------------------------------------- sound script --

CM_TEST(shell_audio, the_script_has_tabs_with_counts) {
    const ex::SoundScriptView v = sample_script_view();
    const auto tabs = shell::script_tabs(v);
    CHECK_EQ(tabs.size(), size_t(5));
    if (tabs.size() == 5) {
        CHECK_EQ(tabs[0].label, std::string("Sounds"));
        CHECK_EQ(tabs[0].count, size_t(3));
        CHECK_EQ(tabs[1].count, size_t(2));
        CHECK_EQ(tabs[2].count, size_t(2));
        CHECK_EQ(tabs[3].label, std::string("Script references"));
        CHECK_EQ(tabs[3].count, size_t(1));
        CHECK_EQ(tabs[4].count, size_t(2));
    }
    CHECK_EQ(shell::script_summary(v), std::string("3 sounds, 3 files, 2 triggers, 2 handlers"));
    // The global audio settings add their playlists.
    const auto more = shell::script_tabs(sample_script_view(true));
    CHECK_EQ(more.size(), size_t(6));
    if (more.size() == 6) {
        CHECK(more[5].tab == shell::ScriptTab::Playlists);
        CHECK_EQ(more[5].count, size_t(1));
    }
}

CM_TEST(shell_audio, every_sound_is_named_with_category_files_and_how_it_plays) {
    const ex::SoundScriptView v = sample_script_view();
    shell::ScriptRowOptions o;
    auto rows = shell::script_rows(v, o);
    CHECK_EQ(rows.size(), size_t(3));
    if (rows.size() != 3) return;
    CHECK_EQ(rows[0].name, std::string("death"));
    CHECK_EQ(rows[0].chip, std::string("voicegut"));
    CHECK_EQ(rows[0].a, std::string("2 files"));
    CHECK_EQ(rows[0].b, shell::script_sound_words(v.sounds[0]));
    CHECK(rows[0].c.empty());
    CHECK(rows[0].playable);
    CHECK(rows[0].expandable);
    CHECK_FALSE(rows[0].expanded);
    CHECK_EQ(rows[2].name, std::string("ambient"));
    CHECK_EQ(rows[2].a, std::string("0 files"));
    CHECK_FALSE(rows[2].playable);
    CHECK_EQ(shell::script_param_label("volume", v.sounds[2].volume), "volume envelope 0.25 " + kDash + " 0.75");

    // Open: its files, with what is known of each, then its stored fields.
    std::map<uint32_t, shell::ScriptFileFacts> facts;
    facts[101].known = true;
    facts[101].present = true;
    facts[101].info.found = true;
    facts[101].info.playable = true;
    facts[101].info.codec = "MP3";
    facts[101].info.length = 1.5f;
    facts[101].info.channels = 1;
    facts[101].info.size = 2048;
    facts[102].known = true;
    o.facts = [&facts](uint32_t id) -> const shell::ScriptFileFacts* {
        auto it = facts.find(id);
        return it == facts.end() ? nullptr : &it->second;
    };
    o.file_name = [](uint32_t id) { return id == 101 ? std::string("death_01") : std::string(); };
    o.expanded.insert(shell::script_row_key(shell::ScriptRowKind::Sound, 0));
    rows = shell::script_rows(v, o);
    CHECK_EQ(rows.size(), size_t(8));   // death, its volume, pitch, 2 files and fields, fidget, ambient
    if (rows.size() != 8) return;
    CHECK(rows[0].expanded);
    CHECK(rows[1].kind == shell::ScriptRowKind::Field);
    CHECK_EQ(rows[1].name, std::string("volume"));
    CHECK_EQ(rows[1].a, "0.35 " + kDash + " 1");
    CHECK_EQ(rows[1].item, 0);
    CHECK_EQ(rows[2].name, std::string("pitch"));
    CHECK_EQ(rows[2].a, std::string("1"));
    rows.erase(rows.begin() + 1, rows.begin() + 3);
    CHECK(rows[1].kind == shell::ScriptRowKind::File);
    CHECK_EQ(rows[1].name, std::string("file 101  death_01"));
    CHECK_EQ(rows[1].a, std::string("MP3  1.50 s  mono"));
    CHECK_EQ(rows[1].c, std::string("2.0 KiB"));
    CHECK(rows[1].playable);
    CHECK(rows[1].exportable);
    CHECK_EQ(rows[1].fileId, 101u);
    CHECK_EQ(rows[2].a, std::string("not in this archive"));
    CHECK_FALSE(rows[2].playable);
    CHECK(rows[3].kind == shell::ScriptRowKind::Fields);
    CHECK_FALSE(rows[3].expanded);

    o.expanded.insert(shell::script_row_key(shell::ScriptRowKind::Fields, 0));
    rows = shell::script_rows(v, o);
    CHECK(rows.size() > size_t(8));
    CHECK(find_row(rows, shell::ScriptRowKind::Field, "name") != nullptr);

    // The filter takes a name or a category.
    shell::ScriptRowOptions f;
    f.filter = "GUT";
    CHECK_EQ(shell::script_rows(v, f).size(), size_t(2));
    f.filter = "amb";
    CHECK_EQ(shell::script_rows(v, f).size(), size_t(1));
    CHECK(shell::script_sound_files(v, 0) == std::vector<uint32_t>({101, 102}));
    CHECK(shell::script_sound_files(v, 2).empty());
    CHECK(shell::script_sound_files(v, 7).empty());
}

CM_TEST(shell_audio, triggers_and_handlers_show_what_they_start) {
    const ex::SoundScriptView v = sample_script_view();
    shell::ScriptRowOptions o;
    o.tab = shell::ScriptTab::Triggers;
    o.expanded.insert(shell::script_row_key(shell::ScriptRowKind::Trigger, 0));
    auto rows = shell::script_rows(v, o);
    CHECK_EQ(rows.size(), size_t(4));   // idle, its 2 markers, run
    if (rows.size() == 4) {
        CHECK_EQ(rows[0].name, std::string("idle"));
        CHECK_EQ(rows[0].a, std::string("2 markers"));
        CHECK_EQ(rows[0].b, std::string("hdeath, fidget"));
        CHECK_EQ(rows[1].name, std::string("hdeath"));
        CHECK_EQ(rows[1].a, std::string("at 0.5 s"));
        CHECK_EQ(rows[1].b, kArrow + " handler hdeath  " + kArrow + " sound death");
        CHECK_FALSE(rows[1].unproven);
        CHECK_EQ(rows[1].sound, 0);
        CHECK(rows[1].playable);
        CHECK_EQ(rows[2].b, kArrow + " sound fidget");
        CHECK_EQ(rows[2].c, std::string("type 2  end stop"));
        CHECK_FALSE(rows[2].unproven);
        CHECK_EQ(rows[3].name, std::string("run"));
        CHECK_FALSE(rows[3].expandable);
    }

    o.tab = shell::ScriptTab::Handlers;
    o.expanded = {shell::script_row_key(shell::ScriptRowKind::Handler, 0)};
    rows = shell::script_rows(v, o);
    CHECK_EQ(rows.size(), size_t(3));   // hdeath, what could be read of its cut code, hnone
    if (rows.size() == 3) {
        CHECK_EQ(rows[0].a, std::string("18 bytes of code"));
        CHECK_EQ(rows[0].b, kArrow + " sound death");
        CHECK_EQ(rows[0].c, std::string("flags 0x1"));
        CHECK_FALSE(rows[0].unproven);
        CHECK(rows[1].kind == shell::ScriptRowKind::Code);
        CHECK_EQ(rows[1].depth, 1);
        CHECK(rows[1].name.rfind("(The rest could not be read", 0) == 0);
        CHECK_EQ(rows[2].name, std::string("hnone"));
        CHECK_FALSE(rows[2].unproven);
        CHECK_FALSE(rows[2].playable);
    }
}

CM_TEST(shell_audio, references_properties_and_playlists_have_rows) {
    const ex::SoundScriptView v = sample_script_view(true);
    shell::ScriptRowOptions o;
    o.tab = shell::ScriptTab::References;
    auto rows = shell::script_rows(v, o);
    CHECK_EQ(rows.size(), size_t(1));
    if (!rows.empty()) {
        CHECK_EQ(rows[0].name, std::string("subcombat"));
        CHECK_EQ(rows[0].a, std::string("file 9235"));
        CHECK(rows[0].link);
        CHECK_EQ(rows[0].fileId, 9235u);
    }

    o.tab = shell::ScriptTab::Properties;
    rows = shell::script_rows(v, o);
    const shell::ScriptRow* size = find_row(rows, shell::ScriptRowKind::Property, "sizelg");
    const shell::ScriptRow* armor = find_row(rows, shell::ScriptRowKind::Property, "armortype");
    CHECK(size != nullptr);
    CHECK(armor != nullptr);
    if (size) {
        CHECK_EQ(size->a, kDash);
        CHECK_EQ(size->b, std::string("1.25"));
    }
    if (armor) CHECK_EQ(armor->a, std::string("flesh"));
    CHECK(find_row(rows, shell::ScriptRowKind::Heading, "Script fields") != nullptr);
    CHECK(find_row(rows, shell::ScriptRowKind::Heading, "Audio settings") != nullptr);
    o.filter = "flesh";
    rows = shell::script_rows(v, o);
    CHECK(!rows.empty() && rows[0].name == "armortype");

    o.tab = shell::ScriptTab::Playlists;
    o.filter.clear();
    o.expanded = {shell::script_row_key(shell::ScriptRowKind::Playlist, 0)};
    rows = shell::script_rows(v, o);
    CHECK_EQ(rows.size(), size_t(3));
    if (rows.size() == 3) {
        CHECK_EQ(rows[0].name, std::string("battle"));
        CHECK_EQ(rows[0].chip, std::string("music"));
        CHECK_EQ(rows[0].a, std::string("2 files"));
        CHECK_EQ(rows[2].fileId, 202u);
    }

    // A script that did not read has no rows.
    CHECK(shell::script_rows(ex::SoundScriptView{}, shell::ScriptRowOptions{}).empty());
}

// --------------------------------------------------------------- session --

namespace {

/// The archive: files by id, and the voice lines it knows.
struct FakeArchive {
    std::map<uint32_t, std::vector<uint8_t>> files;
    std::vector<shell::BankLine> lines;
    int reads = 0;
    std::atomic<bool> throws{false};   // every read throws, as a broken archive might
    std::vector<uint32_t> unreadable;   // indexed (present), but reading them throws

    struct Source final : shell::AudioSource {
        explicit Source(FakeArchive& a) : a(a) {}
        std::vector<uint8_t> read_file(uint32_t id) override {
            if (a.throws.load()) throw std::runtime_error("disk on fire");
            if (std::find(a.unreadable.begin(), a.unreadable.end(), id) != a.unreadable.end())
                throw std::runtime_error("bad sector");
            ++a.reads;
            auto it = a.files.find(id);
            return it == a.files.end() ? std::vector<uint8_t>() : it->second;
        }
        std::vector<uint8_t> files_present(const std::vector<uint32_t>& ids) override {
            if (a.throws.load()) throw std::runtime_error("disk on fire");
            std::vector<uint8_t> out;
            for (uint32_t id : ids)
                out.push_back(a.files.count(id) ||
                                      std::find(a.unreadable.begin(), a.unreadable.end(), id) != a.unreadable.end()
                                  ? 1
                                  : 0);
            return out;
        }
        std::vector<shell::BankLine> bank_lines(const std::vector<uint8_t>&) override { return a.lines; }
        FakeArchive& a;
    };
};

/// A player that plays nothing and says what it was asked.
struct FakePlayer {
    int starts = 0, stops = 0;
    std::vector<double> seeks;
    bool on = false;
    double at = 0.5, length = 0.0;
    std::vector<int16_t> last;
};

struct Harness {
    FakeArchive archive;
    FakePlayer player;
    bool withTemplate = true;
    std::shared_ptr<const nlohmann::json> customTpl;   // set: the template "loaded now"
    std::atomic<bool> tplThrows{false}, decodeThrows{false};
    // holdDecode: a decode signals it started, then waits for releaseDecode().
    std::mutex dm;
    std::condition_variable dcv;
    bool holdDecode = false, decodeStarted = false, decodeReleased = false;
    std::atomic<size_t> lastMaxSamples{0};   // what the last decode was allowed to keep
    /// False when no decode started within 10 s (the test then fails, never hangs).
    bool waitDecodeStarted() {
        std::unique_lock<std::mutex> lock(dm);
        return dcv.wait_for(lock, std::chrono::seconds(10), [this] { return decodeStarted; });
    }
    void releaseDecode() {
        {
            std::lock_guard<std::mutex> lock(dm);
            decodeReleased = true;
        }
        dcv.notify_all();
    }
    std::mutex m;
    std::vector<std::function<void()>> posted;
    int changes = 0;
    std::unique_ptr<shell::AudioSession> session;

    /// @p datPath set: the production archive adapter (audio_dat_source) over it, in
    /// place of the fake.
    explicit Harness(std::string datPath = {}) {
        shell::AudioSession::Env env;
        if (datPath.empty())
            env.open = [this]() -> std::unique_ptr<shell::AudioSource> { return std::make_unique<FakeArchive::Source>(archive); };
        else
            env.open = [datPath] { return shell::audio_dat_source(datPath); };
        env.post = [this](std::function<void()> f) {
            std::lock_guard<std::mutex> lock(m);
            posted.push_back(std::move(f));
        };
        env.tpl = [this]() -> std::shared_ptr<const nlohmann::json> {
            if (tplThrows.load()) throw std::runtime_error("template on fire");
            if (customTpl) return customTpl;
            return withTemplate ? std::make_shared<const nlohmann::json>(scriptTemplate()) : nullptr;
        };
        env.changed = [this] { ++changes; };
        // One mono sample of 7 per byte at 100 Hz: enough to see what reached the player.
        env.decode = [this](const uint8_t* d, size_t n, castlemist::snd::Pcm& out, size_t maxSamples) {
            lastMaxSamples = maxSamples;
            if (decodeThrows.load()) throw std::runtime_error("decoder on fire");
            {
                // Bounded: a test that never lets go still ends (failing), never hangs.
                std::unique_lock<std::mutex> lock(dm);
                if (holdDecode) {
                    decodeStarted = true;
                    dcv.notify_all();
                    dcv.wait_for(lock, std::chrono::seconds(10), [this] { return decodeReleased; });
                }
            }
            if (!d || n < 4) return false;
            out.samples.assign(n, 7);
            out.channels = 1;
            out.sampleRate = 100;
            return true;
        };
        env.player.start = [this](castlemist::snd::Pcm&& pcm) {
            ++player.starts;
            player.last = std::move(pcm.samples);
            player.length = static_cast<double>(player.last.size()) / 100.0;
            player.on = true;
            return true;
        };
        env.player.stop = [this] {
            ++player.stops;
            player.on = false;
        };
        env.player.seek = [this](double s) {
            player.seeks.push_back(s);
            player.on = true;
            return true;
        };
        env.player.playing = [this] { return player.on; };
        env.player.position = [this] { return player.on ? player.at : 0.0; };
        env.player.duration = [this] { return player.length; };
        session = std::make_unique<shell::AudioSession>(std::move(env));
    }
    /// A failed CHECK leaves the test early: a decode it held is let go here, before
    /// the session's destructor joins the worker inside it.
    ~Harness() {
        releaseDecode();
        session.reset();
    }
    Harness(const Harness&) = delete;
    Harness& operator=(const Harness&) = delete;
    void settle() {
        session->drain();
        std::vector<std::function<void()>> run;
        {
            std::lock_guard<std::mutex> lock(m);
            run.swap(posted);
        }
        for (auto& f : run) f();
    }
    const shell::AudioState& s() const { return session->state(); }
};

std::shared_ptr<const std::vector<uint8_t>> shared(std::vector<uint8_t> b) {
    return std::make_shared<const std::vector<uint8_t>>(std::move(b));
}

} // namespace

CM_TEST(shell_audio, standalone_bank_sort_keeps_play_and_export_bound_to_the_voice) {
    Harness h;
    h.session->open_bank(789, shared(sample_bank()));
    h.settle();
    CHECK_EQ(h.s().kind, 3);
    CHECK_FALSE(h.s().bank_loading);
    CHECK(h.s().bank_view && h.s().bank_view->ok);
    if (!h.s().bank_view) return;
    const auto& bank = *h.s().bank_view;
    const auto rows = shell::bank_sound_rows(bank, {}, true, shell::BankColumn::Length);
    CHECK_EQ(rows.size(), size_t(3));
    if (rows.size() != 3) return;
    CHECK_EQ(rows[0].voice, std::string("123"));
    CHECK_EQ(rows[0].length, std::string("1.25 s"));
    CHECK_EQ(rows[1].length, std::string("2.00 s"));
    CHECK_EQ(rows[2].length, std::string("unknown"));
    CHECK_EQ(rows[0].format, std::string("MP3"));
    CHECK_EQ(rows[0].sound, 2);
    const auto sizes = shell::bank_sound_rows(bank, {}, false, shell::BankColumn::Size, true);
    CHECK_EQ(sizes.front().voice, std::string("123"));
    CHECK_EQ(sizes.front().size, shell::audio_size_label(mp3(5).size()));
    h.session->play_bank_sound(rows[0].sound, "voice 123");
    h.settle();
    CHECK(h.s().playback.ready);
    CHECK_EQ(h.s().playback.bytes, uint64_t(mp3(5).size()));
    const auto out = std::filesystem::temp_directory_path() / "cm_test_standalone_voice.mp3";
    h.session->export_bank_sound(rows[0].sound, out.wstring());
    h.settle();
    CHECK_FALSE(h.s().notice_is_error);
    CHECK_EQ(std::filesystem::file_size(out), uintmax_t(mp3(5).size()));
    std::filesystem::remove(out);
}

CM_TEST(shell_audio, the_session_reads_an_index_and_the_bank_picked) {
    Harness h;
    h.archive.files[6100] = sample_bank();
    h.archive.files[6103] = sample_bank();
    h.archive.files[7100] = sample_bank();
    h.archive.lines = {{120, 5000, "Hold the line!"}};

    h.session->open_index(520920, shared(sample_bank_index()));
    CHECK_EQ(h.s().kind, 1);
    CHECK(h.s().loading);
    h.settle();
    CHECK_FALSE(h.s().loading);
    CHECK(h.s().error.empty());
    CHECK(h.s().index && h.s().index->ok);
    CHECK(h.s().presence != nullptr);
    CHECK(h.s().presence_error.empty());
    CHECK(shell::bank_presence_note(h.s()).empty());
    CHECK(shell::bank_presence_legend(h.s()).find("in this archive") != std::string::npos);
    if (h.s().presence && h.s().presence->size() == 8) {
        CHECK((*h.s().presence)[0] == std::vector<uint8_t>({1, 0, 0, 1}));
        CHECK((*h.s().presence)[2] == std::vector<uint8_t>({1, 0, 0}));
    }

    h.session->select_bank(0, 0);
    CHECK(h.s().bank_loading);
    CHECK_EQ(h.s().bank_file, 6100u);
    h.settle();
    CHECK_FALSE(h.s().bank_loading);
    CHECK(h.s().bank_view && h.s().bank_view->sounds.size() == 4);
    CHECK_EQ(h.s().bank_lines.size(), size_t(1));

    // A file the index names that the archive does not have; a language with none.
    h.session->select_bank(1, 0);
    h.settle();
    CHECK(h.s().bank_error.find("not in this archive") != std::string::npos);
    CHECK(!h.s().bank_view);
    h.session->select_bank(2, 0);
    CHECK(h.s().bank_error.find("names no English bank file for bank 2") != std::string::npos);
    CHECK_FALSE(h.s().bank_loading);

    // Play: read and decoded on the worker, started on the UI thread.
    h.session->select_bank(0, 2);
    h.settle();
    h.session->play_bank_sound(0, "voice 120");
    CHECK(h.s().playback.loading);
    h.settle();
    CHECK(h.s().playback.ready);
    CHECK(h.s().playback.error.empty());
    CHECK_EQ(h.s().playback.codec, std::string("MP3"));
    CHECK_EQ(h.s().playback.bytes, uint64_t(mp3(3).size()));
    CHECK_EQ(h.player.starts, 1);
    CHECK(!h.player.last.empty() && h.player.last[0] == 7);
    CHECK(h.session->playing());

    // Muted: the transport runs, the samples are silence.
    h.session->set_muted(true);
    h.session->play_bank_sound(2, "voice 123");
    h.settle();
    CHECK_EQ(h.player.starts, 2);
    CHECK(!h.player.last.empty() &&
          std::all_of(h.player.last.begin(), h.player.last.end(), [](int16_t v) { return v == 0; }));

    // An encrypted slot does not play, and says why; the voice that was playing stops
    // at the request, so nothing is left running that Stop could not reach.
    CHECK(h.player.on);
    h.session->play_bank_sound(1, "voice 121");
    CHECK_FALSE(h.player.on);
    CHECK_FALSE(h.session->playing());
    h.settle();
    CHECK_FALSE(h.s().playback.ready);
    CHECK_FALSE(h.s().playback.error.empty());
    CHECK_EQ(h.player.starts, 2);
    CHECK_FALSE(h.player.on);

    // Export writes the slot's own audio file.
    const std::filesystem::path out = std::filesystem::temp_directory_path() / "cm_test_shell_audio_export.mp3";
    std::error_code ec;
    std::filesystem::remove(out, ec);
    h.session->export_bank_sound(0, out.wstring());
    h.settle();
    CHECK_FALSE(h.s().notice_is_error);
    CHECK(h.s().notice.rfind("Exported", 0) == 0);
    CHECK(std::filesystem::exists(out));
    if (std::filesystem::exists(out)) CHECK_EQ(std::filesystem::file_size(out), uintmax_t(mp3(3).size()));
    std::filesystem::remove(out, ec);

    h.session->close();
    CHECK_EQ(h.s().kind, 0);
    CHECK(h.player.stops >= 1);
}

CM_TEST(shell_audio, the_session_reads_a_script_and_the_files_it_names) {
    Harness h;
    h.archive.files[101] = asnd(mp3(3), 2.0f);
    h.archive.files[103] = asnd(cipher(2000, 5), 1.0f);

    h.session->open_script(13359, shared(sample_script()));
    CHECK_EQ(h.s().kind, 2);
    h.settle();
    CHECK(h.s().script && h.s().script->ok);
    CHECK(h.s().error.empty());

    h.session->describe_files({101, 102, 103, 101});
    // Asked for at once, so a redraw does not ask again; known when the worker answers.
    CHECK_EQ(h.s().facts.size(), size_t(3));
    CHECK_FALSE(h.s().facts.at(101).known);
    h.settle();
    CHECK(h.s().facts.at(101).known);
    CHECK(h.s().facts.at(101).present);
    CHECK(h.s().facts.at(101).info.playable);
    CHECK_EQ(h.s().facts.at(101).extension, std::string(".mp3"));
    CHECK(h.s().facts.at(102).known);
    CHECK_FALSE(h.s().facts.at(102).present);
    CHECK(h.s().facts.at(103).present);
    CHECK_FALSE(h.s().facts.at(103).info.found);
    const int reads = h.archive.reads;
    h.session->describe_files({101, 102});
    h.settle();
    CHECK_EQ(h.archive.reads, reads);

    h.session->play_file(101, "death");
    h.settle();
    CHECK(h.s().playback.ready);
    CHECK_EQ(h.s().playback.fileId, 101u);
    CHECK(h.session->playing());
    h.session->play_file(102, "death");
    CHECK_FALSE(h.session->playing());   // stopped at the request, before it failed
    h.settle();
    CHECK(h.s().playback.error.find("not in this archive") != std::string::npos);
    CHECK_FALSE(h.player.on);
    CHECK_FALSE(h.s().playback.ready);
}

CM_TEST(shell_audio, the_transport_pauses_and_goes_on_from_the_same_place) {
    Harness h;
    h.archive.files[101] = asnd(mp3(3), 2.0f);
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    CHECK_FALSE(h.session->playing());
    h.session->toggle_pause();   // nothing of this session's in the player: nothing happens
    CHECK_EQ(h.player.stops, 0);

    h.session->play_file(101, "death");
    h.settle();
    CHECK(h.session->playing());
    h.session->toggle_pause();
    CHECK(h.session->paused());
    CHECK_FALSE(h.session->playing());
    CHECK(h.session->position() > 0.49 && h.session->position() < 0.51);
    h.session->toggle_pause();
    CHECK_FALSE(h.session->paused());
    CHECK(!h.player.seeks.empty() && h.player.seeks.back() > 0.49 && h.player.seeks.back() < 0.51);
    h.session->seek(0.25);
    CHECK(h.player.seeks.back() > 0.24 && h.player.seeks.back() < 0.26);
    h.session->stop();
    CHECK_FALSE(h.session->playing());
}

// ------------------------------------------------------------ volume, pitch --

CM_TEST(shell_audio, the_sliders_map_gain_and_rate_both_ways) {
    // Volume: a linear gain, 0.01 a step, 0 .. 4: as far as playback goes, no further.
    CHECK_EQ(shell::kTuneVolumeTop, castlemist::snd::kMaxGain);
    CHECK_EQ(shell::tune_volume_position(3.0f), 300);
    CHECK_EQ(shell::tune_volume_at(300), 3.0f);
    CHECK_EQ(shell::tune_volume_position(1.0f), 100);
    CHECK_EQ(shell::tune_volume_position(0.35f), 35);
    CHECK_EQ(shell::tune_volume_position(0.0f), 0);
    CHECK_EQ(shell::tune_volume_position(-1.0f), 0);
    CHECK_EQ(shell::tune_volume_position(5.0f), shell::kTuneVolumeMax);
    CHECK_EQ(shell::tune_volume_at(35), 0.35f);
    CHECK_EQ(shell::tune_volume_at(-4), 0.0f);
    CHECK_EQ(shell::tune_volume_at(999), 4.0f);
    for (int p = 0; p <= shell::kTuneVolumeMax; ++p) CHECK_EQ(shell::tune_volume_position(shell::tune_volume_at(p)), p);
    // Pitch: a rate on a log scale, an octave 100 positions, x1 in the middle.
    CHECK_EQ(shell::tune_pitch_position(1.0f), 200);
    CHECK_EQ(shell::tune_pitch_position(2.0f), 300);
    CHECK_EQ(shell::tune_pitch_position(0.5f), 100);
    CHECK_EQ(shell::tune_pitch_position(0.25f), 0);
    CHECK_EQ(shell::tune_pitch_position(4.0f), shell::kTunePitchMax);
    CHECK_EQ(shell::tune_pitch_position(100.0f), shell::kTunePitchMax);
    CHECK_EQ(shell::tune_pitch_position(0.0f), 200);   // not a rate: x1
    CHECK_EQ(shell::tune_pitch_at(200), 1.0f);
    CHECK_EQ(shell::tune_pitch_at(300), 2.0f);
    CHECK_EQ(shell::tune_pitch_at(-50), 0.25f);
    for (int p = 0; p <= shell::kTunePitchMax; ++p) CHECK_EQ(shell::tune_pitch_position(shell::tune_pitch_at(p)), p);
    CHECK_EQ(shell::tune_volume_label(0.8f), std::string("0.80"));
    CHECK_EQ(shell::tune_pitch_label(1.1f), std::string("x1.10"));
    CHECK(std::string(shell::kTuneUnitsNote).find("UNPROVEN") == std::string::npos);
}

CM_TEST(shell_audio, the_sliders_start_at_what_the_script_sets) {
    ex::ScriptParam fixed;
    fixed.type = 0;
    fixed.lo = fixed.hi = 0.8f;
    shell::TuneStart t = shell::tune_start(fixed, false);
    CHECK_EQ(t.value, 0.8f);
    CHECK_EQ(t.note, std::string("script 0.8"));

    // A random range starts in its middle, and says so.
    ex::ScriptParam random;
    random.type = 1;
    random.lo = 0.6f;
    random.hi = 1.0f;
    t = shell::tune_start(random, false);
    CHECK(std::fabs(t.value - 0.8f) < 1e-6f);
    CHECK(t.note.find("random") != std::string::npos);
    CHECK(t.note.find("0.80, the middle") != std::string::npos);
    random.lo = 0.9f;
    random.hi = 1.1f;
    t = shell::tune_start(random, true);
    CHECK(std::fabs(t.value - 1.0f) < 1e-6f);
    CHECK(t.note.find("x1.00, the middle") != std::string::npos);

    // An envelope: the middle of what it outputs; its input is not decoded.
    ex::ScriptParam env;
    env.type = 2;
    env.lo = 0.25f;
    env.hi = 0.75f;
    env.points = 3;
    t = shell::tune_start(env, false);
    CHECK(std::fabs(t.value - 0.5f) < 1e-6f);
    CHECK(t.note.find("envelope") != std::string::npos);
    CHECK(t.note.find("not decoded") != std::string::npos);

    // A pitch that is not a rate starts at x1; out of the sliders' reach, at their end.
    ex::ScriptParam zero;
    t = shell::tune_start(zero, true);
    CHECK_EQ(t.value, 1.0f);
    CHECK(t.note.find("not a rate") != std::string::npos);
    // A fixed gain of 3 starts at 3 and plays at 3; 10 (the census has such) is shown
    // as the script says and starts at 4, the most playback gives, said in the note.
    ex::ScriptParam loud;
    loud.lo = loud.hi = 3.0f;
    t = shell::tune_start(loud, false);
    CHECK_EQ(t.value, 3.0f);
    CHECK_EQ(t.note, std::string("script 3"));
    loud.lo = loud.hi = 10.0f;
    t = shell::tune_start(loud, false);
    CHECK_EQ(t.value, 4.0f);
    CHECK(t.note.rfind("script 10", 0) == 0);
    CHECK(t.note.find("capped: plays at 4.00") != std::string::npos);
    ex::ScriptParam fast;
    fast.lo = fast.hi = 8.0f;
    CHECK_EQ(shell::tune_start(fast, true).value, 4.0f);

    // A sound's both sliders; the gain a file plays with takes its own volume and the script's.
    ex::SoundScriptView script;
    script.ok = true;
    script.volume = 0.5f;
    ex::ScriptSound snd;
    snd.volume = random;   // 0.9 .. 1.1, random
    snd.pitch = fixed;     // 0.8
    ex::ScriptFile f1, f2;
    f1.fileId = 11;
    f1.volume = 1.0f;
    f2.fileId = 12;
    f2.volume = 0.5f;
    snd.files = {f1, f2};
    script.sounds.push_back(snd);
    const shell::AudioTuning start = shell::sound_tuning(script, 0);
    CHECK(std::fabs(start.volume - 1.0f) < 1e-6f);
    CHECK_EQ(start.pitch, 0.8f);
    CHECK_EQ(shell::sound_tuning(script, 5).volume, 1.0f);
    CHECK_EQ(shell::sound_tuning(script, -1).pitch, 1.0f);
    CHECK(std::fabs(shell::tune_file_gain(script, 0, 11, 1.0f) - 0.5f) < 1e-6f);
    CHECK(std::fabs(shell::tune_file_gain(script, 0, 12, 1.0f) - 0.25f) < 1e-6f);
    CHECK(std::fabs(shell::tune_file_gain(script, 0, 99, 0.8f) - 0.4f) < 1e-6f);  // not its file: the script's alone
}

CM_TEST(shell_audio, a_script_sound_plays_at_its_volume_and_pitch) {
    Harness h;
    h.archive.files[101] = asnd(mp3(3), 2.0f);
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    h.session->play_file(101, "death");
    h.settle();
    const size_t plain = h.player.last.size();
    CHECK(plain > 4);
    CHECK_EQ(h.lastMaxSamples.load(), castlemist::snd::kMaxDecodedSamples);
    CHECK(std::all_of(h.player.last.begin(), h.player.last.end(), [](int16_t v) { return v == 7; }));

    // Half as loud, twice the rate: half as long, every sample 7 * 0.5 rounded.
    h.session->play_file(101, "death", shell::AudioTuning{0.5f, 2.0f});
    h.settle();
    CHECK(h.s().playback.ready);
    CHECK_EQ(h.player.last.size(), castlemist::snd::pitched_frames(plain, 2.0));
    CHECK(std::all_of(h.player.last.begin(), h.player.last.end(), [](int16_t v) { return v == 4; }));
    CHECK_EQ(h.s().playback.tuning.volume, 0.5f);
    CHECK_EQ(h.s().playback.tuning.pitch, 2.0f);
    CHECK_EQ(h.lastMaxSamples.load(), castlemist::snd::kMaxDecodedSamples);

    // Half the rate: twice as long, so the decode keeps half the ceiling; it starts
    // where it was asked to.
    h.session->play_file(101, "death", shell::AudioTuning{1.0f, 0.5f}, 0.3);
    h.settle();
    CHECK_EQ(h.player.last.size(), plain * 2);
    CHECK_EQ(h.lastMaxSamples.load(), castlemist::snd::kMaxDecodedSamples / 2);
    CHECK(!h.player.seeks.empty() && h.player.seeks.back() == 0.3);
}

// The shape of a script sound (2026-12-22): the start offset comes off the file before
// first pass only (a loop then plays whole passes), then the fades over the whole.
CM_TEST(shell_audio, a_script_sound_plays_with_its_start_loop_and_fades) {
    Harness h;
    h.archive.files[101] = asnd(mp3(3), 2.0f);
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    h.session->play_file(101, "death");
    h.settle();
    const size_t plain = h.player.last.size();   // one sample a frame at 100 Hz
    CHECK(plain > 400);

    shell::AudioTuning t;
    t.start = 1.0f;     // 100 frames
    t.plays = 3;
    t.fadeIn = 0.5f;    // 50 frames
    t.fadeOut = 1.0f;   // 100 frames
    h.session->play_file(101, "death", t);
    h.settle();
    CHECK(h.s().playback.ready);
    const std::vector<int16_t>& out = h.player.last;
    CHECK_EQ(out.size(), plain * 3 - 100);
    if (out.size() != plain * 3 - 100) return;
    CHECK_EQ(out.front(), int16_t(0));
    CHECK(out[25] > 0 && out[25] < 7);
    CHECK_EQ(out[50], int16_t(7));
    CHECK_EQ(out[out.size() / 2], int16_t(7));      // the seams between the repeats are not faded
    CHECK_EQ(out[plain - 100], int16_t(7));
    CHECK_EQ(out.back(), int16_t(0));
    CHECK(out[out.size() - 50] > 0 && out[out.size() - 50] < 7);
    CHECK_EQ(h.s().playback.tuning.plays, 3);
    CHECK_EQ(h.s().playback.plays, 3);
    CHECK(std::fabs(h.s().playback.seconds - static_cast<double>(out.size()) / 100.0) < 1e-9);

    // Twice the rate: the second of start offset is a second of the file, so it is
    // taken off before the clip is halved.
    shell::AudioTuning fast;
    fast.pitch = 2.0f;
    fast.start = 1.0f;
    h.session->play_file(101, "death", fast);
    h.settle();
    CHECK_EQ(h.player.last.size(), castlemist::snd::pitched_frames(plain - 100, 2.0));
    // An offset past the end wraps to a place in one pass, whatever the loop.
    fast.plays = 2;
    fast.start = static_cast<float>(plain) / 100.0f + 1.0f;
    h.session->play_file(101, "death", fast);
    h.settle();
    CHECK_EQ(h.player.last.size(), castlemist::snd::pitched_frames(plain, 2.0) * 2 - 50);

    // A plays count out of range is held to the preview's limit, and never below one.
    shell::AudioTuning wild;
    wild.plays = 1000000;
    h.session->play_file(101, "death", wild);
    h.settle();
    // ... and no pass is added once the preview is a minute long.
    const size_t fill = (static_cast<size_t>(shell::kPreviewLoopSeconds * 100.0) + plain - 1) / plain;
    const size_t passes = std::min(static_cast<size_t>(shell::kPreviewLoopsMax), fill);
    CHECK_EQ(h.player.last.size(), plain * passes);
    CHECK_EQ(h.s().playback.plays, static_cast<int>(passes));
    CHECK_EQ(h.s().playback.tuning.plays, 1000000);   // the wish stays, so a retune compares right
    wild.plays = -4;
    h.session->play_file(101, "death", wild);
    h.settle();
    CHECK_EQ(h.player.last.size(), plain);
}

namespace {

/// A script with sounds @p names (file firstFile + index each) and references @p refs.
std::vector<uint8_t> named_script(const std::vector<const char*>& names, uint32_t firstFile,
                                  const std::vector<std::pair<const char*, uint32_t>>& refs) {
    sound_fixture::Script s(33, static_cast<uint32_t>(names.size()));
    for (uint32_t i = 0; i < names.size(); ++i) {
        s.token(i, "name", names[i]);
        s.files(i, {firstFile + i});
    }
    if (!refs.empty()) s.refs(refs);
    return s.finish();
}

} // namespace

// "Also uses the shared script": read behind the script itself, and only what read.
CM_TEST(shell_audio, a_script_sound_plays_with_the_games_echo) {
    Harness h;
    h.customTpl = std::make_shared<const nlohmann::json>(echo_fixture::echoTemplate());
    h.archive.files[101] = asnd(mp3(3), 2.0f);
    h.archive.files[ex::kAudioSettingsFile] = echo_fixture::settings_script();
    h.session->open_script(1, shared(echo_fixture::settings_script("citya")));
    h.settle();
    CHECK(h.s().echo != nullptr);
    if (!h.s().echo) return;
    CHECK_EQ(h.s().echo->rooms.size(), size_t(2));
    // The settings are read once: the next script has them at once.
    const int reads = h.archive.reads;
    h.session->open_script(2, shared(echo_fixture::settings_script()));
    CHECK(h.s().echo == nullptr);
    h.settle();
    CHECK(h.s().echo != nullptr);
    CHECK_EQ(h.archive.reads, reads);

    h.session->play_file(101, "death");
    h.settle();
    const std::vector<int16_t> dry = h.player.last;
    shell::AudioTuning t;
    t.echo = h.s().echo->rooms[0].numbers;
    h.session->play_file(101, "death", t);   // an echo with nothing sent to it: the same samples
    h.settle();
    CHECK(h.player.last == dry);
    t.echoSend = 0.5f;
    h.session->retune(t);                    // not playing any more: nothing happens
    h.settle();
    h.session->play_file(101, "death", t);
    h.settle();
    CHECK(h.s().playback.ready);
    CHECK_EQ(h.s().playback.channels, 2u);
    CHECK(h.player.last.size() > dry.size() * 2);
    CHECK(h.s().playback.tuning == t);
}

CM_TEST(shell_audio, an_archive_without_echoes_leaves_them_out) {
    Harness h;
    h.archive.unreadable = {ex::kAudioSettingsFile};
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    CHECK(h.s().script != nullptr);
    CHECK(h.s().echo == nullptr);
    CHECK(h.s().error.empty());
}

CM_TEST(shell_audio, the_session_reads_the_shared_scripts_a_script_uses) {
    Harness h;
    h.customTpl = std::make_shared<const nlohmann::json>(sound_fixture::soundTemplate(33));
    const std::vector<uint8_t> own = named_script({"bark", "growl"}, 100, {{"subskill", 700}, {"rootanims", 701}, {"root", 702}, {"catroot", 703}, {"rootanim", 704}, {"deerroot", 705}});
    h.archive.files[700] = named_script({"slash"}, 200, {});
    h.archive.files[701] = named_script({"bark", "step", "jump"}, 300, {});
    h.archive.files[702] = {1, 2, 3, 4};         // no script
    h.archive.files[704] = own;                  // the script itself
    h.archive.unreadable = {705};                // 703 is missing, 705 throws
    const uint64_t before = h.s().shared_serial;
    h.session->open_script(1, shared(own));
    h.settle();
    CHECK(h.s().script && h.s().script->ok);
    CHECK(h.s().error.empty());
    CHECK(h.s().shared_serial > before);
    CHECK_EQ(h.s().shared.size(), size_t(1));
    if (h.s().shared.size() != 1) return;
    const shell::SharedScript& sh = h.s().shared[0];
    CHECK_EQ(sh.name, std::string("rootanims"));
    CHECK_EQ(sh.fileId, 701u);
    CHECK_EQ(shell::shared_script_label(sh), std::string("Also uses the shared script rootanims  \xC2\xB7  3 sounds"));

    // One number names a sound of either script.
    const ex::SoundScriptView* mine = h.s().script.get();
    shell::ScriptSoundAt at = shell::script_sound_at(mine, h.s().shared, 1);
    CHECK(at && at.script == mine && at.index == 1 && at.shared == nullptr);
    at = shell::script_sound_at(mine, h.s().shared, shell::shared_sound_id(0, 2));
    CHECK(at && at.script == sh.view.get() && at.shared == &sh);
    if (at) CHECK_EQ(at.sound().label, std::string("jump"));
    for (int bad : {-1, 2, shell::shared_sound_id(0, 3), shell::shared_sound_id(1, 0)})
        CHECK_FALSE(static_cast<bool>(shell::script_sound_at(mine, h.s().shared, bad)));

    // Its sounds are a group of their own after the script's, with a row that opens the file.
    shell::ScriptRowOptions o;
    o.shared = h.s().shared;
    auto rows = shell::script_rows(*mine, o);
    CHECK_EQ(rows.size(), size_t(3));
    if (rows.size() != 3) return;
    CHECK(rows[2].kind == shell::ScriptRowKind::SharedScript);
    CHECK_EQ(rows[2].name, std::string("rootanims"));
    CHECK_EQ(rows[2].a, std::string("3 sounds"));
    CHECK_EQ(rows[2].fileId, 701u);
    CHECK(rows[2].link);
    CHECK(rows[2].expandable);
    const uint64_t group = rows[2].key;
    const int step = shell::shared_sound_id(0, 1);
    o.expanded = {group, shell::script_row_key(shell::ScriptRowKind::Sound, step)};
    rows = shell::script_rows(*mine, o);
    CHECK_EQ(rows.size(), size_t(10));   // 2 own, the group, bark, step, its volume, pitch, file, fields, jump
    if (rows.size() != 10) return;
    CHECK_EQ(rows[4].name, std::string("step"));
    CHECK_EQ(rows[4].depth, 1);
    CHECK_EQ(rows[4].sound, step);
    CHECK_EQ(rows[7].fileId, 301u);
    CHECK_EQ(rows[7].item, step);
    CHECK_EQ(rows[7].depth, 2);
    // A sound both have says which one likely plays.
    CHECK(rows[3].tip.find("plays instead.") != std::string::npos);
    CHECK(rows[4].tip.find("likely plays instead") == std::string::npos);
    CHECK(rows[0].key != rows[3].key);
    // The filter looks in the group too, and hides it when nothing matches.
    o.filter = "jum";
    rows = shell::script_rows(*mine, o);
    CHECK_EQ(rows.size(), size_t(2));
    o.filter = "growl";
    CHECK_EQ(shell::script_rows(*mine, o).size(), size_t(1));
    // Another tab, or a chosen ground, lists the script's own things only.
    o.filter.clear();
    o.ground = "snd";
    CHECK(shell::script_rows(*mine, o).empty());

    // Another entry: the shared scripts of the old one are gone.
    const uint64_t seen = h.s().shared_serial;
    h.session->open_script(2, shared(named_script({"bark"}, 100, {{"subskill", 700}})));
    CHECK(h.s().shared.empty());
    CHECK(h.s().shared_serial > seen);
    h.settle();
    CHECK(h.s().shared.empty());   // nothing linked, nothing shown
}

// An archive that does not answer leaves the script on show, with no error and no claim.
CM_TEST(shell_audio, a_shared_script_that_fails_to_read_shows_nothing) {
    Harness h;
    h.customTpl = std::make_shared<const nlohmann::json>(sound_fixture::soundTemplate(33));
    h.archive.throws = true;
    h.session->open_script(1, shared(named_script({"bark"}, 100, {{"rootanims", 701}})));
    h.settle();
    CHECK(h.s().script && h.s().script->ok);
    CHECK(h.s().error.empty());
    CHECK(h.s().shared.empty());
}

CM_TEST(shell_audio, a_file_row_resumes_only_the_clip_of_its_own_sound) {
    // Two sounds share file 101: the clip on show plays it for sound 0.
    shell::AudioPlayback b;
    b.ready = true;
    b.fileId = 101;
    const uint64_t a = shell::script_file_owner(false, 0), other = shell::script_file_owner(false, 1);
    const uint64_t list = shell::script_file_owner(true, 0);
    CHECK(a != other);
    CHECK(a != list);   // playlist 0 is not sound 0
    CHECK(shell::script_file_on_show(b, a, a, 101));
    CHECK_FALSE(shell::script_file_on_show(b, a, other, 101));   // sound 1's row starts its own
    CHECK_FALSE(shell::script_file_on_show(b, a, list, 101));
    CHECK_FALSE(shell::script_file_on_show(b, a, a, 102));
    CHECK_FALSE(shell::script_file_on_show(b, 0, 0, 101));
    b.ready = false;
    CHECK_FALSE(shell::script_file_on_show(b, a, a, 101));
    b.loading = true;
    CHECK(shell::script_file_on_show(b, a, a, 101));
}

CM_TEST(shell_audio, new_values_replace_a_request_still_decoding) {
    Harness h;
    h.archive.files[101] = asnd(mp3(3), 2.0f);
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    h.holdDecode = true;
    h.session->play_file(101, "death");
    CHECK(h.waitDecodeStarted());
    CHECK(h.s().playback.loading);
    h.session->retune(shell::AudioTuning{0.5f, 1.0f});
    CHECK(h.s().playback.loading);
    CHECK_EQ(h.s().playback.label, std::string("death"));
    CHECK_EQ(h.s().playback.tuning.volume, 0.5f);
    h.releaseDecode();
    h.settle();
    // The old request never reached the player; the new one did, at half the gain.
    CHECK_EQ(h.player.starts, 1);
    CHECK(h.s().playback.ready);
    CHECK(!h.player.last.empty() && std::all_of(h.player.last.begin(), h.player.last.end(), [](int16_t v) { return v == 4; }));
}

CM_TEST(shell_audio, play_after_the_end_uses_the_values_as_they_are_now) {
    Harness h;
    h.archive.files[101] = asnd(mp3(3), 2.0f);
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    h.session->play_file(101, "death");
    h.settle();
    CHECK_EQ(h.player.starts, 1);
    h.player.on = false;   // it ran to its end
    // The same values: the loaded clip plays again from the start.
    const shell::AudioTuning same{};
    h.session->toggle_pause(&same);
    CHECK_EQ(h.player.starts, 1);
    CHECK(!h.player.seeks.empty() && h.player.seeks.back() == 0.0);
    h.player.on = false;
    // New values: decoded again with them, never the old samples.
    const shell::AudioTuning quieter{0.5f, 1.0f};
    h.session->toggle_pause(&quieter);
    CHECK(h.s().playback.loading);
    h.settle();
    CHECK_EQ(h.player.starts, 2);
    CHECK_EQ(h.s().playback.tuning.volume, 0.5f);
    CHECK_EQ(h.s().playback.label, std::string("death"));
    CHECK(!h.player.last.empty() && std::all_of(h.player.last.begin(), h.player.last.end(), [](int16_t v) { return v == 4; }));
}

CM_TEST(shell_audio, retuning_keeps_the_clip_name_and_place) {
    Harness h;
    h.archive.files[101] = asnd(mp3(3), 2.0f);
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    h.session->play_file(101, "death  (1 of 2)");
    h.settle();
    CHECK(h.session->playing());
    // Playing at 0.5 s of the plain clip; twice the rate starts 0.25 s into the new one.
    h.session->retune(shell::AudioTuning{1.0f, 2.0f});
    CHECK_EQ(h.s().playback.label, std::string("death  (1 of 2)"));
    h.settle();
    CHECK(h.s().playback.ready);
    CHECK_EQ(h.s().playback.label, std::string("death  (1 of 2)"));
    CHECK_EQ(h.s().playback.tuning.pitch, 2.0f);
    CHECK(!h.player.seeks.empty() && h.player.seeks.back() > 0.24 && h.player.seeks.back() < 0.26);
    // Passing the playback's own label in is safe too.
    h.session->play_file(101, h.s().playback.label, shell::AudioTuning{0.5f, 1.0f});
    CHECK_EQ(h.s().playback.label, std::string("death  (1 of 2)"));
    // The same values again: nothing restarts.
    h.settle();
    const int starts = h.player.starts;
    h.session->retune(shell::AudioTuning{0.5f, 1.0f});
    CHECK_FALSE(h.s().playback.loading);
    CHECK_EQ(h.player.starts, starts);
}

CM_TEST(shell_audio, a_newer_entry_drops_what_the_worker_owed_the_old_one) {
    Harness h;
    h.session->open_script(1, shared(sample_script()));
    h.session->open_index(2, shared(sample_bank_index()));
    h.settle();
    CHECK_EQ(h.s().kind, 1);
    CHECK_EQ(h.s().base, 2u);
    CHECK(!h.s().script);
    CHECK(h.s().index != nullptr);

    // A play request overtaken by a newer one never starts.
    h.archive.files[6100] = sample_bank();
    h.session->select_bank(0, 0);
    h.settle();
    h.session->play_bank_sound(0, "a");
    h.session->play_bank_sound(2, "b");
    h.settle();
    CHECK_EQ(h.player.starts, 1);
    CHECK_EQ(h.s().playback.label, std::string("b"));
}

// Another archive (or entry) closes the session: the script's clip stops, and one
// still decoding never starts.
CM_TEST(shell_audio, closing_stops_the_clip_and_drops_one_decoding) {
    Harness h;
    h.archive.files[101] = asnd(mp3(3), 2.0f);
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    h.session->play_file(101, "death");
    h.settle();
    CHECK(h.session->playing());
    const int stops = h.player.stops;
    h.session->close();
    CHECK_FALSE(h.session->playing());
    CHECK(h.player.stops > stops);
    CHECK_EQ(h.s().kind, 0);

    h.session->open_script(1, shared(sample_script()));
    h.settle();
    const int starts = h.player.starts;
    h.session->play_file(101, "death");
    h.session->close();
    h.settle();
    CHECK_EQ(h.player.starts, starts);   // dropped, not started after its viewer went
    CHECK_FALSE(h.session->playing());
    CHECK_FALSE(h.s().playback.ready);
}

CM_TEST(shell_audio, a_script_without_a_template_or_bytes_says_why) {
    Harness h;
    h.withTemplate = false;
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    CHECK(h.s().error.find("No struct template") != std::string::npos);

    Harness g;
    g.session->open_script(1, shared(std::vector<uint8_t>(16, 0)));
    g.settle();
    CHECK(g.s().error.find("did not read") != std::string::npos);
    g.session->open_index(2, shared(std::vector<uint8_t>(16, 0)));
    g.settle();
    CHECK(g.s().error.find("did not read") != std::string::npos);
    CHECK(g.s().presence == nullptr);
}

CM_TEST(shell_audio, a_voice_asked_on_one_bank_does_not_start_on_another) {
    Harness h;
    h.archive.files[6100] = sample_bank();
    h.archive.files[7100] = sample_bank();
    h.session->open_index(1, shared(sample_bank_index()));
    h.settle();
    h.session->select_bank(0, 0);
    h.settle();
    // The language changes while the voice is being decoded: the decode has started
    // (the worker is inside it) when the switch comes.
    {
        std::lock_guard<std::mutex> lock(h.dm);
        h.holdDecode = true;
    }
    h.session->play_bank_sound(0, "voice 120");
    CHECK(h.s().playback.loading);
    // A CHECK below that fails leaves through ~Harness, which lets the decode go first.
    CHECK(h.waitDecodeStarted());
    h.session->select_bank(0, 2);
    CHECK_FALSE(h.s().playback.loading);
    h.releaseDecode();
    h.settle();
    CHECK_EQ(h.player.starts, 0);
    CHECK_FALSE(h.s().playback.ready);
    CHECK_FALSE(h.s().playback.loading);
    CHECK_EQ(h.s().bank_file, 7100u);
    CHECK(h.s().bank_view != nullptr);
}

CM_TEST(shell_audio, a_job_that_throws_says_so_and_stops_loading) {
    {
        Harness h;
        h.archive.throws = true;
        h.session->open_index(1, shared(sample_bank_index()));
        h.settle();
        CHECK_FALSE(h.s().loading);
        CHECK(h.s().index && h.s().index->ok);   // read before the archive was asked
        CHECK(h.s().error.empty());
        CHECK(h.s().presence == nullptr);
        h.session->select_bank(0, 0);
        h.settle();
        CHECK_FALSE(h.s().bank_loading);
        CHECK(h.s().bank_error.find("disk on fire") != std::string::npos);
    }
    {
        Harness h;
        h.archive.files[101] = asnd(mp3(3), 2.0f);
        h.session->open_script(1, shared(sample_script()));
        h.settle();
        h.archive.throws = true;
        h.session->play_file(101, "death");
        h.session->describe_files({101});
        h.settle();
        CHECK_FALSE(h.s().playback.loading);
        CHECK(h.s().playback.error.find("disk on fire") != std::string::npos);
        CHECK(h.s().facts.count(101) && h.s().facts.at(101).known);
        CHECK(h.s().facts.at(101).error.find("disk on fire") != std::string::npos);
        // What the user sees: a failed lookup, not "not in this archive", and Play on.
        {
            shell::ScriptRowOptions o;
            o.facts = [&h](uint32_t id) -> const shell::ScriptFileFacts* {
                auto it = h.s().facts.find(id);
                return it == h.s().facts.end() ? nullptr : &it->second;
            };
            o.expanded.insert(shell::script_row_key(shell::ScriptRowKind::Sound, 0));
            const auto rows = shell::script_rows(*h.s().script, o);
            const shell::ScriptRow* file = nullptr;
            for (const shell::ScriptRow& r : rows)
                if (r.kind == shell::ScriptRowKind::File && r.fileId == 101) file = &r;
            CHECK(file != nullptr);
            if (file) {
                CHECK_EQ(file->a, std::string("lookup failed: disk on fire"));
                CHECK(file->playable);
                CHECK(file->tip.find("disk on fire") != std::string::npos);
            }
        }
        // Asked again, once the archive answers.
        h.archive.throws = false;
        h.session->describe_files({101});
        h.settle();
        CHECK(h.s().facts.at(101).error.empty());
        CHECK(h.s().facts.at(101).present);
        CHECK(h.s().facts.at(101).info.playable);
        h.decodeThrows = true;
        h.session->play_file(101, "death");
        h.settle();
        CHECK_FALSE(h.s().playback.loading);
        CHECK(h.s().playback.error.find("decoder on fire") != std::string::npos);
        CHECK_EQ(h.player.starts, 0);
        h.tplThrows = true;
        h.session->open_script(2, shared(sample_script()));
        h.settle();
        CHECK_FALSE(h.s().loading);
        CHECK(h.s().error.find("template on fire") != std::string::npos);
    }
}

// An indexed file whose read fails is a failed lookup, not "not in this archive", and
// only that file: the others answer.
CM_TEST(shell_audio, an_indexed_file_that_does_not_read_is_a_failed_lookup) {
    Harness h;
    h.archive.files[101] = asnd(mp3(3), 2.0f);
    h.archive.unreadable = {102};
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    h.session->describe_files({101, 102, 103});
    h.settle();
    CHECK(h.s().facts.at(101).present && h.s().facts.at(101).error.empty());
    CHECK(h.s().facts.at(102).known);
    CHECK_FALSE(h.s().facts.at(102).present);
    CHECK(h.s().facts.at(102).error.find("bad sector") != std::string::npos);
    CHECK(h.s().facts.at(103).known && !h.s().facts.at(103).present && h.s().facts.at(103).error.empty());
    // Asked again: still failing, still not called absent.
    h.session->describe_files({102});
    h.settle();
    CHECK(h.s().facts.at(102).error.find("bad sector") != std::string::npos);
}

// The production adapter: an archive that does not open is an error everywhere, never
// a file that is simply not there.
CM_TEST(shell_audio, the_archive_adapter_reports_an_archive_that_does_not_open) {
    const std::string missing =
        (std::filesystem::temp_directory_path() / "cm_test_shell_audio_no_such_archive" / "Gw2.dat").string();
    {
        const std::unique_ptr<shell::AudioSource> src = shell::audio_dat_source(missing);
        bool threw = false;
        try {
            src->files_present({101});
        } catch (const std::exception& e) {
            threw = std::string(e.what()).find("did not open") != std::string::npos;
        }
        CHECK(threw);
        threw = false;
        try {
            src->read_file(101);
        } catch (const std::exception& e) {
            threw = std::string(e.what()).find("did not open") != std::string::npos;
        }
        CHECK(threw);
        CHECK(src->read_file(0).empty());   // no file asked: nothing to fail
    }
    Harness h(missing);
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    h.session->describe_files({101});
    h.session->play_file(101, "death");
    h.settle();
    CHECK(h.s().facts.at(101).known);
    CHECK(h.s().facts.at(101).error.find("did not open") != std::string::npos);
    CHECK(h.s().playback.error.find("did not open") != std::string::npos);
    CHECK(h.s().playback.error.find("not in this archive") == std::string::npos);
    // The bank index: read, and the presence lookup that failed says so.
    Harness hi(missing);
    hi.session->open_index(1, shared(sample_bank_index()));
    hi.settle();
    CHECK(hi.s().index && hi.s().index->ok);
    CHECK(hi.s().presence == nullptr);
    CHECK(hi.s().notice_is_error);
    CHECK(hi.s().notice.find("did not open") != std::string::npos);
    // The indicators: no bank drawn as in this archive, and the note and legend say
    // the lookup failed.
    CHECK(hi.s().presence_error.find("did not open") != std::string::npos);
    {
        const auto tabs = shell::bank_language_tabs(*hi.s().index);
        for (uint32_t bank : hi.s().index->used)
            for (int d : shell::bank_presence_dots(*hi.s().index, tabs, hi.s().presence.get(), bank))
                CHECK(d == 0 || d == 3);
        CHECK(shell::bank_presence_dots(*hi.s().index, tabs, hi.s().presence.get(), 0) == std::vector<int>({3, 3}));
    }
    CHECK(shell::bank_presence_note(hi.s()).rfind("archive not checked: ", 0) == 0);
    CHECK(shell::bank_presence_note(hi.s()).find("did not open") != std::string::npos);
    CHECK(shell::bank_presence_legend(hi.s()).find("lookup failed") != std::string::npos);
    CHECK(shell::bank_presence_legend(hi.s()).find("in this archive") == std::string::npos);
    hi.session->select_bank(0, 0);
    hi.settle();
    CHECK(hi.s().bank_error.find("did not open") != std::string::npos);
}

CM_TEST(shell_audio, a_script_reads_with_the_template_loaded_now) {
    Harness h;
    nlohmann::json older = scriptTemplate();
    older["chunks"]["AMSP"].erase("33");
    h.customTpl = std::make_shared<const nlohmann::json>(older);
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    CHECK(h.s().error.find("no layout for AMSP version 33") != std::string::npos);
    // File > Load Struct JSON: the next script reads with the new one.
    h.customTpl = std::make_shared<const nlohmann::json>(scriptTemplate());
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    CHECK(h.s().error.empty());
    CHECK(h.s().script && h.s().script->ok);
}

namespace {

std::string slurp(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void spill(const std::filesystem::path& p, const std::string& s) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << s;
}

} // namespace

CM_TEST(shell_audio, an_export_that_fails_keeps_the_file_that_was_there) {
    Harness h;
    h.archive.files[101] = asnd(mp3(3), 2.0f);
    h.session->open_script(1, shared(sample_script()));
    h.settle();
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "cm_test_shell_audio_export";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path out = dir / "death.mp3";

    // Over a file that is there: replaced, whole.
    spill(out, "original");
    h.session->export_file(101, out.wstring());
    h.settle();
    CHECK_FALSE(h.s().notice_is_error);
    CHECK_EQ(std::filesystem::file_size(out, ec), uintmax_t(mp3(3).size()));

    const auto entries_in = [&dir, &ec] {
        size_t n = 0;
        for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
            (void)e;
            ++n;
        }
        return n;
    };
    // A failure once the new bytes are all written (the flush, as a full disk would
    // fail it, or the rename over the destination): the export fails, what was there
    // stays as it was, and the staging file is gone. A writer that opens the
    // destination itself has truncated it by then.
    for (const castlemist::core::AtomicStep at : {castlemist::core::AtomicStep::Flush, castlemist::core::AtomicStep::Replace}) {
        spill(out, "original");
        std::atomic<int> writes{0};
        castlemist::core::set_write_atomic_fault_hook([at, &writes](castlemist::core::AtomicStep step, const std::string&) -> unsigned long {
            if (step == castlemist::core::AtomicStep::Write) ++writes;
            return step == at ? ERROR_WRITE_FAULT : 0;
        });
        h.session->export_file(101, out.wstring());
        h.settle();
        castlemist::core::set_write_atomic_fault_hook(nullptr);
        CHECK(writes.load() > 0);   // the bytes went out before the fault
        CHECK(h.s().notice_is_error);
        CHECK(h.s().notice.rfind("The export failed", 0) == 0);
        CHECK_EQ(slurp(out), std::string("original"));
        CHECK_EQ(entries_in(), size_t(1));
    }

    // The close failing after the rename: the new bytes are in place, and the notice
    // says they were written, not that the export failed.
    spill(out, "original");
    castlemist::core::set_write_atomic_fault_hook([](castlemist::core::AtomicStep step, const std::string&) -> unsigned long {
        return step == castlemist::core::AtomicStep::Close ? ERROR_WRITE_FAULT : 0;
    });
    h.session->export_file(101, out.wstring());
    h.settle();
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK(h.s().notice_is_error);
    CHECK(h.s().notice.rfind("Written to ", 0) == 0);
    CHECK(h.s().notice.find(", but closing failed: ") != std::string::npos);
    CHECK_EQ(slurp(out), std::string(reinterpret_cast<const char*>(mp3(3).data()), mp3(3).size()));
    CHECK_EQ(entries_in(), size_t(1));

    // The destination held open without delete sharing cannot be replaced: the
    // export fails, and what was there stays as it was.
    spill(out, "original");
    HANDLE hold = CreateFileW(out.wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(hold != INVALID_HANDLE_VALUE);
    h.session->export_file(101, out.wstring());
    h.settle();
    if (hold != INVALID_HANDLE_VALUE) CloseHandle(hold);
    CHECK(h.s().notice_is_error);
    CHECK(h.s().notice.rfind("The export failed", 0) == 0);
    CHECK_EQ(slurp(out), std::string("original"));
    // No half-written sibling is left behind.
    CHECK_EQ(entries_in(), size_t(1));
    std::filesystem::remove_all(dir, ec);
}

namespace {

/// An archive whose reads wait until they are let go: a job that is running.
struct HeldSource final : shell::AudioSource {
    std::function<void()> hold;
    std::vector<uint8_t> read_file(uint32_t) override {
        hold();
        return asnd(mp3(3), 1.0f);
    }
    std::vector<uint8_t> files_present(const std::vector<uint32_t>& ids) override { return std::vector<uint8_t>(ids.size(), 1); }
    std::vector<shell::BankLine> bank_lines(const std::vector<uint8_t>&) override { return {}; }
};

} // namespace

CM_TEST(shell_audio, a_session_dropped_with_work_queued_lets_go_of_everything) {
    // Everything the session holds keeps `token`: it goes back to one owner only when
    // the session's insides are gone.
    auto token = std::make_shared<int>(0);
    std::mutex m;
    std::condition_variable cv;
    bool entered = false, release = false;
    std::vector<std::function<void()>> posted;   // the worker's results, never run
    {
        shell::AudioSession::Env env;
        env.open = [&m, &cv, &entered, &release, token]() -> std::unique_ptr<shell::AudioSource> {
            auto s = std::make_unique<HeldSource>();
            s->hold = [&m, &cv, &entered, &release] {
                std::unique_lock<std::mutex> lock(m);
                entered = true;
                cv.notify_all();
                cv.wait(lock, [&release] { return release; });
            };
            return s;
        };
        env.post = [&posted, token](std::function<void()> f) { posted.push_back(std::move(f)); };
        env.changed = [token] {};
        env.tpl = [token] { return std::make_shared<const nlohmann::json>(scriptTemplate()); };
        env.decode = [token](const uint8_t*, size_t, castlemist::snd::Pcm& out, size_t) {
            out.samples.assign(10, 1);
            out.channels = 1;
            out.sampleRate = 100;
            return true;
        };
        auto session = std::make_unique<shell::AudioSession>(std::move(env));
        session->open_script(1, shared(sample_script()));
        session->play_file(101, "running");
        {
            std::unique_lock<std::mutex> lock(m);
            cv.wait(lock, [&entered] { return entered; });
        }
        session->play_file(102, "queued");
        std::thread letGo([&m, &cv, &release] {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            {
                std::lock_guard<std::mutex> lock(m);
                release = true;
            }
            cv.notify_all();
        });
        session.reset();
        letGo.join();
    }
    posted.clear();
    CHECK_EQ(token.use_count(), 1L);
}

// --------------------------------------------------------------- registry --

CM_TEST(shell_audio, the_registry_gives_the_audio_documents_their_viewers) {
    shell::EntryFacts f;
    f.loaded = true;
    f.kind = PreviewKind::Text;
    f.audio_doc = 1;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), std::string("audio.index"));
    CHECK(shell::pick_viewer(f).host == shell::ViewerHost::SlintCard);
    f.audio_doc = 2;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), std::string("audio.script"));
    // A script the classic preview loaded whole (no viewer, or no template) stays audio.
    f.kind = PreviewKind::Audio;
    f.audio_doc = 0;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), std::string("audio"));
    f.audio_doc = 3;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), std::string("audio.bank"));
    CHECK_EQ(shell::view_kind_of("audio.bank", f, false), 44);
    CHECK(shell::pick_viewer(f).host == shell::ViewerHost::SlintCard);
}
