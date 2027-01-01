/// @file
/// @brief The sounds of an emote's effects in Character Creation, on the real archive: three emotes that have some and one
///        that has none, played in the editor's own view and followed as the window does. Nothing is heard.
///
/// Built only with external/bgfx. Skips without GW2_TEST_DAT / GW2_TEST_TEMPLATE or a hardware D3D11 device.

#include "ripper_real_data.h"
#include "test_framework.h"
#include "worn_live_fixture.h"
#include "worn_live_shots.h"

#include "castlemist/extract/character_sound.h"
#include "castlemist/extract/worn_live.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/skill_sounds.h"
#include "detail/app_state.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace bv = castlemist::gw2bgfxview;
namespace ce = castlemist::ui::char_editor;
namespace ex = castlemist::extract;
namespace rp = castlemist::ripper;
namespace ui = castlemist::ui;
using namespace castlemist::test_worn;

CM_TEST(emote_sounds_window, three_emotes_are_heard_and_end) {
    // Only here: the tests that come after it in this process listen for a sound of their own.
    struct Silent {
        wchar_t was[16] = {};
        bool set = GetEnvironmentVariableW(L"CASTLEMIST_SILENT", was, 16) > 0;
        Silent() { SetEnvironmentVariableW(L"CASTLEMIST_SILENT", L"1"); }
        ~Silent() { SetEnvironmentVariableW(L"CASTLEMIST_SILENT", set ? was : nullptr); }
    } silent;
    static ui::AppState app;
    const std::string path = castlemist::test_ripper::real_dat();
    load_dat_file(app.data_gw2, path);
    if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    const ContentMap map(app.data_gw2);
    struct Bound {
        ui::AppState* before = ui::g_app;
        bool on = ui::shell::sound_switches().on;
        Bound() { ui::bind_app_state(&app), ui::shell::set_model_sounds(true); }
        ~Bound() { ui::shell::set_model_sounds(on), ui::bind_app_state(before); }
    } bound;
    Hidden h;
    CHECK(bv::initialize(h.wnd));
    bv::on_resize(kW, kH);
    {
        ce::Editor ed(app.data_gw2);
        ui::CharacterSounds sounds;
        const ui::SoundWearer who{.body = ex::character_body("human", "male")};
        CHECK(who.body != nullptr);
        rp::AssemblyOptions opt;
        opt.hide_covered_body = opt.keep_covered_body = opt.game_materials = opt.animations = true;
        opt.clip_prefixes = {"juggle", "bbqgrill", "firecast", "coffeedrink"};
        std::vector<std::string> notes;
        std::string err;
        if (!ed.load_manifest(somebody("Human", "Male", {}), opt, notes, err)) ::castlemist::test::fail(__FILE__, __LINE__, err);
        const auto clip_named = [&](const std::string& name) {
            for (int i = 0; i < ed.clip_count(); ++i)
                if (ed.clip_name(i).rfind(name, 0) == 0) return i;
            return -1;
        };
        const auto follow = [&](int clip, float time) {
            sounds.follow(who, {}, clip < 0 ? 0 : ed.clip_token(clip), time, clip < 0 ? 0 : ed.clip_duration(clip), clip >= 0, 1, 0, ed.worn_more());
        };
        for (const char* name : {"juggle", "bbqgrill", "firecast", "coffeedrink"}) {
            const int clip = clip_named(name);
            CHECK(clip >= 0);
            if (clip < 0) continue;
            follow(clip, 0);
            const ui::shell::SkillSounds* emote = sounds.emote();
            const bool none = std::string(name) == "coffeedrink";
            CHECK_EQ(emote == nullptr, none);   // it shows a cup, and that has no sound
            if (!emote) continue;
            for (int i = 0; i < 4000 && !emote->ready(); ++i) Sleep(5);
            CHECK(emote->ready());
            const float round = ed.clip_duration(clip);
            size_t twice = 0, first = 0, loops = 0, due = 0;
            const auto heard = emote->heard();
            for (size_t i = 0; i < heard.size(); ++i) {
                first += heard[i].at < round, loops += heard[i].loops > 0, due += heard[i].at <= 1.5 * round;
                for (size_t k = i + 1; k < heard.size() && heard[k].at - heard[i].at <= 0.1; ++k) twice += heard[k].script == heard[i].script && heard[k].sound == heard[i].sound;
            }
            // One round and a half, sixty times a second.
            for (int i = 1; static_cast<float>(i) / 60 <= 1.5f * round; ++i) follow(clip, std::fmod(static_cast<float>(i) / 60, round));
            const auto played = emote->played();
            std::printf("    %s: %.2f s, %zu sounds in the first round, %zu in all, %zu of them loops, %zu twice; %llu played in a round and a half; %s\n", name, round, first,
                        heard.size(), loops, twice, static_cast<unsigned long long>(played), sounds.note().c_str());
            CHECK(first >= 1);
            CHECK_EQ(twice, size_t(0));
            CHECK(played >= 1 && played <= due + 1);
            follow(-1, 0);   // the emote is over, and with it all it started
            CHECK(sounds.emote() == nullptr);
        }
        sounds.stop();
    }
    bv::shutdown();
}
