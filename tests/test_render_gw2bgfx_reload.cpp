/// @file
/// @brief Game 1:1 (render/gw2bgfx_view.cpp) draws a model the same way whatever was loaded
///        before it in the process, against a real Gw2.dat.
///
/// The haunted door (fileId 499261, MFT 123744 when written) at its clip "Unlurk", 1.0 s,
/// came out white on one load and wood-brown with a pale frame on another: bgfx's default
/// view mode drew a view's draws in program-handle order, and the handle numbers a load gets
/// depend on what was created and freed before it. Here the door is shot, other models are
/// loaded and the door is shot again, in the same process: the frames must be byte-identical
/// (all four channels), and the first ones must show the door as a fresh device drew it --
/// a light panel in a dark frame, which the clip changes from rest -- so a blank frame, or
/// one that is wrong the same way every time, cannot pass.
///
/// Also here, on the same surface: a uniform override, once cleared, leaves no trace (the tavern's
/// `prjfall`, which its material supplies since the j/z fold; the zero fallback itself is covered
/// data-free in test_render_gw2bgfx_uniforms.cpp); and a load that
/// runs out of uniform handles (GW2_GAME11_UNIFORM_LIMIT) fails cleanly and leaves nothing
/// behind that changes the next load.
///
/// Built only with external/bgfx (tests/CMakeLists.txt); a build without it records the
/// omission instead. Skips without the archive (GW2_TEST_DAT) or the struct template
/// (GW2_TEST_TEMPLATE), and without a D3D11 device. Public API only: the frame is read
/// back through save_screenshot.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/fxsim/sim.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/photo.h"
#include "castlemist/render/plant_view.h"
#include "castlemist/render/portrait_view.h"

#include "dxbc_patch.h"

#include <d3d11.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace bv = castlemist::gw2bgfxview;

namespace {

constexpr uint32_t kDoorFileId = 499261;      // the haunted door: clips, a rig, 11 draws
constexpr uint32_t kWarclawFileId = 3376226;  // Aurene's Prismatic Warclaw
constexpr uint32_t kHallFileId = 1018796;     // the guild hall
constexpr uint32_t kTavernFileId = 2602147;   // the guild tavern: declares `prjfall`, its material sets it (as `prkfall`)
constexpr uint32_t kSwordFileId = 2393736;    // a sword, stored along Y
constexpr uint32_t kPineFileId = 73947;       // a pine: both its materials read ModelColor
constexpr int kW = 480, kH = 384;
constexpr size_t kBmpBytes = 54 + size_t(kW) * kH * 4;

Gw2Dat& dat_or_skip() {
    static Gw2Dat dat;
    static bool tried = false, ok = false;
    if (!tried && !::castlemist::test::gate_data_free()) {
        tried = true;
        const char* env = std::getenv("GW2_TEST_DAT");
        if (env && *env) {
            if (FILE* f = std::fopen(env, "rb")) {
                std::fclose(f);
                try {
                    load_dat_file(dat, env);
                    ok = !dat.mft_data_list.empty();
                } catch (const std::exception&) {
                    ok = false;
                }
            }
        }
    }
    if (!ok) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!::castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    return dat;
}

/// True when this machine has a hardware D3D11 device, which bgfx's Direct3D 11 backend needs.
bool have_device() {
    ID3D11Device* dev = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev,
                                 nullptr, nullptr)))
        return false;
    dev->Release();
    return true;
}

/// Sets environment variable @p name to @p value (nullptr: unset) for the scope, then puts
/// back what was there. The render DLL reads the same (UCRT) environment.
struct ScopedEnv {
    std::string name;
    std::optional<std::string> old;
    ScopedEnv(const char* n, const char* value) : name(n) {
        if (const char* o = std::getenv(n)) old = o;
        set(value);
    }
    void set(const char* value) { _putenv_s(name.c_str(), value ? value : ""); }
    ~ScopedEnv() { _putenv_s(name.c_str(), old ? old->c_str() : ""); }
};

/// The Game 1:1 surface on a hidden window, shut down at the end of the test. Time is pinned
/// (GW2_GAME11_TIME, read at initialize) so a material that animates by the wall clock draws
/// the same in every shot.
struct Surface {
    HWND wnd = nullptr;
    bool up = false;
    ~Surface() {
        if (up) bv::shutdown();
        if (wnd) DestroyWindow(wnd);
    }
    // @p time pins the clock the materials move by; nullptr lets it run.
    void start(const char* time = "12.5") {
        CHECK(bv::available());   // this file is only built with external/bgfx
        if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "cm_test_gw2bgfx_reload";
        RegisterClassA(&wc);   // fails harmlessly when already registered
        wnd = CreateWindowExA(0, wc.lpszClassName, "gw2bgfx reload test", WS_POPUP, 0, 0, kW, kH, nullptr, nullptr,
                              wc.hInstance, nullptr);
        CHECK(wnd != nullptr);
        {
            ScopedEnv pin("GW2_GAME11_TIME", time ? time : "");
            up = bv::initialize(wnd);
        }
        CHECK(up);
        bv::on_resize(kW, kH);
    }
};

/// A folder of this test's own for the screenshots: a new one, claimed with a create that
/// fails when the name exists, so nothing already there is read or removed. Removes the files
/// it handed out and then itself, and nothing else (a folder someone else put files in stays).
struct ShotDir {
    std::filesystem::path dir;
    std::vector<std::filesystem::path> files;
    int next = 0;
    ShotDir() {
        const std::filesystem::path tmp = std::filesystem::temp_directory_path();
        for (int attempt = 0; attempt < 100 && dir.empty(); ++attempt) {
            const std::filesystem::path p =
                tmp / ("cm_test_gw2bgfx_reload_" + std::to_string(GetCurrentProcessId()) + "_" +
                       std::to_string(GetTickCount64()) + "_" + std::to_string(attempt));
            if (CreateDirectoryW(p.c_str(), nullptr)) dir = p;
            else if (GetLastError() != ERROR_ALREADY_EXISTS) break;
        }
        CHECK(!dir.empty());
    }
    ~ShotDir() {
        std::error_code ec;
        for (const auto& f : files) std::filesystem::remove(f, ec);
        std::filesystem::remove(dir, ec);   // only if empty
    }
    std::filesystem::path claim() {
        files.push_back(dir / (std::to_string(next++) + ".bmp"));
        return files.back();
    }
};

ShotDir& shot_dir() {
    static ShotDir d;
    return d;
}

/// Loads MFT row @p row, failing the test when it does not load. The picture regions and sizes
/// below were measured from behind and upside down, without the home view's turn: it is put there.
void load(Gw2Dat& dat, uint32_t row) {
    std::string err;
    if (!bv::set_model(dat, row, err)) ::castlemist::test::fail(__FILE__, __LINE__, "set_model failed: " + err);
    bv::orbit(castlemist::render::kHomeTurn, 0.0f);
    bv::orbit(0.0f, 3.14159265f);
}

/// The surface's next frame with clip @p clip (by name; empty = none) at @p t, as the BMP's
/// bytes. A clip the model does not have fails the test rather than shooting the rest pose.
std::vector<uint8_t> shot(const char* clip, float t) {
    int ci = -1;
    if (clip && *clip) {
        for (int i = 0; i < bv::animation_count() && ci < 0; ++i)
            if (std::strcmp(clip, bv::animation_name(i)) == 0) ci = i;
        if (ci < 0) ::castlemist::test::fail(__FILE__, __LINE__, std::string("no clip named ") + clip);
    }
    bv::set_animation(ci);
    bv::set_anim_time(t);
    const std::filesystem::path path = shot_dir().claim();
    // True only once the file is written and closed (gw2bgfx_view.cpp Callback::screenShot).
    CHECK(bv::save_screenshot(path.string().c_str()));
    std::vector<uint8_t> bmp;
    if (FILE* fp = std::fopen(path.string().c_str(), "rb")) {
        uint8_t buf[4096];
        size_t got;
        while ((got = std::fread(buf, 1, sizeof buf, fp)) > 0) bmp.insert(bmp.end(), buf, buf + got);
        std::fclose(fp);
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    CHECK_EQ(bmp.size(), kBmpBytes);
    bv::set_animation(-1);
    return bmp;
}

/// How many pixels of two same-sized 32-bit BMPs differ in any of their four bytes (B, G, R,
/// A); headers equal by construction.
size_t differing_pixels(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    if (a.size() != b.size()) return SIZE_MAX;
    size_t n = 0;
    for (size_t i = 54; i + 4 <= a.size(); i += 4)
        if (std::memcmp(&a[i], &b[i], 4) != 0) ++n;
    return n;
}

/// How many pixels are not the view's clear colour (0x20242b; BMP rows hold B, G, R, A).
size_t foreground_pixels(const std::vector<uint8_t>& bmp) {
    size_t n = 0;
    for (size_t i = 54; i + 4 <= bmp.size(); i += 4)
        if (bmp[i] != 0x2b || bmp[i + 1] != 0x24 || bmp[i + 2] != 0x20) ++n;
    return n;
}

/// The mean of (R + G + B) / 3 over the pixels x0..x1, y0..y1 (inclusive; rows top-down).
double mean_luma(const std::vector<uint8_t>& bmp, int x0, int y0, int x1, int y1) {
    double sum = 0;
    int n = 0;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const size_t i = 54 + (size_t(y) * kW + x) * 4;
            sum += (bmp[i] + bmp[i + 1] + bmp[i + 2]) / 3.0;
            ++n;
        }
    return n ? sum / n : 0;
}

/// How many pixels of a BMP with @p bytes bytes a pixel are white or nearly so.
size_t white_pixels(const std::vector<uint8_t>& bmp, size_t bytes) {
    size_t n = 0;
    for (size_t i = 54; i + bytes <= bmp.size(); i += bytes)
        if (bmp[i] >= 250 && bmp[i + 1] >= 250 && bmp[i + 2] >= 250) ++n;
    return n;
}

/// For the scope, a light that shines on the front of a model load() turned upside down: the
/// brightness of the door below was measured in it. The view's own is above, so behind the door's
/// shine then. (These are the game's numbers before the view turned them to its axes.)
struct LightFromBelow {
    LightFromBelow() {
        bv::set_uniform_overrides({{"shRed", {0.19360f, 0.08209f, 0.13942f, 0.66239f}},
                                   {"shGreen", {0.22712f, 0.09183f, 0.18630f, 0.65143f}},
                                   {"shBlue", {0.29937f, 0.11538f, 0.25859f, 0.69094f}},
                                   {"shSun", {-0.46890f, -0.60577f, -0.64279f, 0.0f}},
                                   {"shSunData", {-0.46890f, -0.60577f, -0.64279f, -1.0f}},
                                   {"BacklightDirection", {0.66341f, 0.38302f, -0.64279f, 0.0f}}});
    }
    ~LightFromBelow() { bv::set_uniform_overrides({}); }
};

}  // namespace

// The door at "Unlurk" 1.0 s and at rest, shot first, then again after the warclaw, after the
// hall, and straight after itself: every frame matches the first, in all four bytes. The first
// frames show the door, the clip changes it, and at the clip the panel is light in a dark frame.
CM_TEST(gw2bgfx_reload, door_draws_the_same_after_any_earlier_load) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t door = FIXTURE_ROW(dat, kDoorFileId, "MODL");
    const uint32_t warclaw = FIXTURE_ROW(dat, kWarclawFileId, "MODL");
    const uint32_t hall = FIXTURE_ROW(dat, kHallFileId, "MODL");
    Surface s;
    s.start();
    const LightFromBelow light;

    // Every part drawn, whatever the clip hides: it is the overlap of the door and its fade that
    // shows the draw order.
    const auto load_door = [&] {
        load(dat, door);
        for (uint32_t slot = 0; slot < 11; ++slot) bv::set_part_shown(slot, true);
    };
    load_door();
    const std::vector<uint8_t> clipFirst = shot("Unlurk", 1.0f);
    const std::vector<uint8_t> restFirst = shot("", 0.0f);
    // Both show the door, and the clip moves it.
    CHECK(foreground_pixels(clipFirst) > size_t(5000));
    CHECK(foreground_pixels(restFirst) > size_t(5000));
    CHECK(differing_pixels(clipFirst, restFirst) > size_t(2000));
    // At the clip, the door as a fresh device drew it (and the Shader view agrees): a light
    // panel (luma about 160 when written) in a dark frame (about 10). The order that drew it
    // wood-brown with a pale frame fails this. Regions at 480x384, rows top-down.
    CHECK(mean_luma(clipFirst, 229, 160, 253, 200) > 120.0);   // the panel
    CHECK(mean_luma(clipFirst, 259, 160, 264, 190) < 50.0);    // the frame's right side

    for (const uint32_t before : {warclaw, hall, door}) {
        load(dat, before);
        (void)shot("", 0.0f);   // draw it: its uniforms and state go through bgfx
        load_door();
        CHECK_EQ(differing_pixels(shot("Unlurk", 1.0f), clipFirst), size_t(0));
        CHECK_EQ(differing_pixels(shot("", 0.0f), restFirst), size_t(0));
    }
}

// "Unlurk" shows and hides the door's parts: only the vines and the glow at 0.5 s, the door's
// fade from 0.67 s, the door itself from 1.53 s when the fade goes. The picture follows from the
// playhead alone, so scrubbing back gives the first one again, and a part the user picked keeps
// to that.
CM_TEST(gw2bgfx_reload, clip_shows_and_hides_the_doors_parts) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t door = FIXTURE_ROW(dat, kDoorFileId, "MODL");
    Surface s;
    s.start();
    const LightFromBelow light;
    load(dat, door);
    const auto panel = [](const std::vector<uint8_t>& bmp) { return mean_luma(bmp, 229, 160, 253, 200); };
    const std::vector<uint8_t> early = shot("Unlurk", 0.5f), late = shot("Unlurk", 1.6f), rest = shot("", 0.0f);
    std::printf("  door panel luma: %.1f at 0.5 s, %.1f at 1.6 s\n", panel(early), panel(late));
    CHECK(panel(early) < 45.0);    // the background, a little of the glow
    CHECK(panel(late) > 90.0);     // the door
    CHECK(foreground_pixels(rest) > size_t(5000));   // its zeropose hides everything: not believed
    CHECK_EQ(differing_pixels(shot("Unlurk", 0.5f), early), size_t(0));
    for (uint32_t slot = 0; slot < 11; ++slot) bv::set_part_shown(slot, false);
    CHECK_EQ(foreground_pixels(shot("Unlurk", 1.6f)), size_t(0));
    bv::reset_parts();
    CHECK_EQ(differing_pixels(shot("Unlurk", 1.6f), late), size_t(0));
}

// Game 1:1 has a speed of its own, applied once to its clock.
CM_TEST(gw2bgfx_reload, playback_speed_is_applied_once) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t door = FIXTURE_ROW(dat, kDoorFileId, "MODL");
    Surface s;
    s.start();
    load(dat, door);
    int clip = -1;
    for (int i = 0; i < bv::animation_count(); ++i)
        if (std::string(bv::animation_name(i)) == "Unlurk") clip = i;
    CHECK(clip >= 0);
    const auto run = [&](float speed) {
        bv::set_animation(clip);
        bv::set_playback_speed(speed);
        bv::set_playing(true);
        const ULONGLONG t0 = GetTickCount64();
        while (GetTickCount64() - t0 < 600) {
            bv::render();
            Sleep(5);
        }
        bv::render();
        const float wall = static_cast<float>(GetTickCount64() - t0) * 0.001f;
        bv::set_playing(false);
        return bv::anim_time() / wall;
    };
    const float slow = run(0.5f), fast = run(2.0f);
    bv::set_playback_speed(1.0f);
    CHECK_NEAR(slow, 0.5f, 0.06f);
    CHECK_NEAR(fast, 2.0f, 0.2f);
}

// The flame sword's sparks and smoke draw over it, the same ones every time while the clock is
// pinned; hidden, or with none set, the picture is the still one. Every emitter of the watchtower
// sits on a bone its rest pose hides, so there nothing spawns.
CM_TEST(gw2bgfx_reload, effects_play_and_hidden_emitters_stay_hidden) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t sword = FIXTURE_ROW(dat, 2212721, "MODL"), tower = FIXTURE_ROW(dat, 84108, "MODL");
    Surface s;
    s.start();
    const auto play = [&](uint32_t row) {
        load(dat, row);
        const ExtractedEntry e = extract_entry(dat, row);
        CHECK(e.model != nullptr);
        CHECK(!bv::moves_by_itself());
        const std::vector<uint8_t> still = shot("", 0.0f);
        CHECK(bv::set_effects(*e.model));
        for (int i = 0; i < 90; ++i) bv::render();
        return still;
    };
    const std::vector<uint8_t> still = play(sword), lit = shot("", 0.0f);
    std::printf("  sword: %zu sprites, %zu pixels\n", bv::effect_sprites(), differing_pixels(lit, still));
    CHECK(bv::moves_by_itself());
    CHECK(bv::effect_sprites() > size_t(5));
    CHECK(differing_pixels(lit, still) > size_t(500));
    bv::set_show_effects(false);
    CHECK(!bv::moves_by_itself());
    CHECK_EQ(differing_pixels(shot("", 0.0f), still), size_t(0));
    bv::set_show_effects(true);
    play(sword);
    CHECK_EQ(differing_pixels(shot("", 0.0f), lit), size_t(0));

    const std::vector<uint8_t> towerStill = play(tower);
    CHECK_EQ(bv::effect_sprites(), size_t(0));
    CHECK(!bv::moves_by_itself());
    CHECK_EQ(differing_pixels(shot("", 0.0f), towerStill), size_t(0));
}

// The animation viewer shows an animation file's clip on a model of its own (set_model_clips):
// Game 1:1 plays it as it plays the same clip among the model's own, and "no clip" is the rest pose.
CM_TEST(gw2bgfx_reload, clips_handed_over_play_like_the_models_own) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t door = FIXTURE_ROW(dat, kDoorFileId, "MODL");
    Surface s;
    s.start();

    load(dat, door);
    const int own = bv::animation_count();
    CHECK(own > 1);
    const std::vector<uint8_t> rest = shot("", 0.0f), clip = shot("Unlurk", 1.0f);
    CHECK(differing_pixels(clip, rest) > size_t(2000));

    const auto entry = extract_entry(dat, door);
    CHECK(entry.model != nullptr);
    ModelPreview carrier;   // what the viewer's session hands over: one clip, no model
    for (size_t i = 0; i < entry.model->animClips.size(); ++i)
        if (entry.model->animClips[i].name == "Unlurk") {
            carrier.animClips.push_back(entry.model->animClips[i]);
            carrier.animClipUvs.push_back(entry.model->animClipUvs[i]);
            carrier.animClipConsts.push_back(entry.model->animClipConsts[i]);
            carrier.animClipVis.push_back(entry.model->animClipVis.at(i));   // which parts it shows
        }
    CHECK_EQ(carrier.animClips.size(), size_t(1));
    bv::set_model_clips(ModelPreview{});
    CHECK_EQ(bv::animation_count(), 0);
    CHECK_EQ(differing_pixels(shot("", 0.0f), rest), size_t(0));
    bv::set_model_clips(carrier);
    CHECK_EQ(bv::animation_count(), 1);
    CHECK_EQ(differing_pixels(shot("Unlurk", 1.0f), clip), size_t(0));
}

// A sword is stored along Y, which this view looks along: it opened end-on, 200-odd pixels that
// read as an empty view. It opens turned to its broad side, and "Reset" goes back to that.
CM_TEST(gw2bgfx_reload, long_model_does_not_open_end_on) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t sword = FIXTURE_ROW(dat, kSwordFileId, "MODL");
    Surface s;
    s.start();
    load(dat, sword);
    bv::reset_view();   // as it opens
    const std::vector<uint8_t> first = shot("", 0.0f);
    CHECK(foreground_pixels(first) > size_t(1500));
    bv::orbit(1.0f, 0.3f);
    CHECK(differing_pixels(shot("", 0.0f), first) > size_t(500));
    bv::reset_view();
    CHECK_EQ(differing_pixels(shot("", 0.0f), first), size_t(0));
}

// The two edits of the Shader view on the game's own shaders, not a stand-in: D3D takes them.
CM_TEST(gw2bgfx_reload, real_shaders_take_the_debug_edits) {
    namespace patch = castlemist::render::dxbc_patch;
    Gw2Dat& dat = dat_or_skip();
    ID3D11Device* dev = nullptr;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev,
                                      nullptr, nullptr)));
    const auto takes = [&](const std::vector<uint8_t>& b) {
        ID3D11PixelShader* ps = nullptr;
        const bool ok = !b.empty() && SUCCEEDED(dev->CreatePixelShader(b.data(), b.size(), nullptr, &ps));
        if (ps) ps->Release();
        return ok;
    };
    int normals = 0, cutoffs = 0;
    for (const uint32_t file : {kPineFileId, kTavernFileId, kSwordFileId}) {
        const ExtractedEntry entry = extract_entry(dat, FIXTURE_ROW(dat, file, "MODL"));
        CHECK(entry.model != nullptr);
        for (const auto& m : entry.model->gameMaterials)
            for (const auto& s : m.samplers) {
                if (s.role == "normal") normals += takes(patch::with_sample_output(m.psDXBC, s.slot));
                for (int ch = 0; ch < 4; ++ch) cutoffs += takes(patch::with_cutoff(m.psDXBC, {0, s.slot, ch}));
            }
    }
    dev->Release();
    CHECK(normals > 0);
    CHECK(cutoffs > 0);
}

// Effects follow their bone. The warclaw's idle clip holds its tail and legs well away from
// the bind pose. With the clip on, an emitter on such a bone spawns where the clip has the bone:
// the same place in both 3D views, and the Direct3D view's newest sprite of that emitter is
// centred there, not on the bind pose. With the clip off the emitters are back on the bind pose.
CM_TEST(gw2bgfx_reload, effects_follow_their_bone_in_both_views) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t row = FIXTURE_ROW(dat, kWarclawFileId, "MODL");
    const ExtractedEntry e = extract_entry(dat, row);
    CHECK(e.model != nullptr);
    if (!e.model) return;
    const castlemist::fxsim::SimInput bind = castlemist::fxsim::make_input(*e.model, castlemist::fxsim::Bones::AtRest);
    const auto dist = [](const float a[3], const castlemist::fx::Vec3& b) {
        return std::sqrt((a[0] - b.x) * (a[0] - b.x) + (a[1] - b.y) * (a[1] - b.y) + (a[2] - b.z) * (a[2] - b.z));
    };

    // Game 1:1
    Surface s;
    s.start();
    load(dat, row);
    CHECK(bv::set_effects(*e.model));
    int idle = -1;
    for (int i = 0; i < bv::animation_count() && idle < 0; ++i)
        if (std::strncmp(bv::animation_name(i), "ummidle", 7) == 0) idle = i;
    CHECK(idle >= 0);
    for (int i = 0; i < 3; ++i) bv::render();
    float o[3] = {};
    for (size_t k = 0; k < bind.emitters.size(); ++k) {
        CHECK(bv::effect_origin(k, o));
        CHECK(dist(o, bind.emitters[k].origin) < 1e-3f);   // at rest: the bind pose
    }
    CHECK(!bv::effect_origin(bind.emitters.size(), o));
    bv::set_playing(false);
    bv::set_animation(idle);
    bv::set_anim_time(1.0f);
    for (int i = 0; i < 3; ++i) bv::render();
    std::vector<std::array<float, 3>> game(bind.emitters.size());
    size_t farthest = 0, moved = 0;
    float most = 0;
    for (size_t k = 0; k < bind.emitters.size(); ++k) {
        CHECK(bv::effect_origin(k, game[k].data()));
        const float d = dist(game[k].data(), bind.emitters[k].origin);
        if (d > most) most = d, farthest = k;
        if (d > 1.0f) ++moved;
    }
    std::printf("  idle at 1.0 s: %zu of %zu emitters off their bind place, emitter %zu by %.1f\n", moved, bind.emitters.size(), farthest, most);
    CHECK(most > 20.0f);
    bv::set_animation(-1);
    for (int i = 0; i < 3; ++i) bv::render();
    CHECK(bv::effect_origin(farthest, o));
    CHECK(dist(o, bind.emitters[farthest].origin) < 1e-3f);

    // Direct3D 11: the same places, and the sprites are there.
    namespace r = castlemist::render;
    HWND wnd = CreateWindowExA(0, "cm_test_gw2bgfx_reload", "d3d", WS_POPUP, 0, 0, kW, kH, nullptr, nullptr,
                               GetModuleHandleA(nullptr), nullptr);
    CHECK(wnd != nullptr);
    struct Down {   // also when a check fails: the next test makes a view of its own
        HWND wnd;
        ~Down() {
            r::clear_model();
            r::shutdown();
            DestroyWindow(wnd);
        }
    } down{wnd};
    CHECK(r::initialize(wnd));
    r::set_model(*e.model);
    r::set_show_effects(true);
    const castlemist::fxsim::Sim* sim = r::effect_sim();
    CHECK(sim != nullptr);
    if (sim) {
        int clip = -1;
        for (int i = 0; i < r::animation_count() && clip < 0; ++i)
            if (std::strncmp(r::animation_name(i), "ummidle", 7) == 0) clip = i;
        CHECK(clip >= 0);
        r::set_animation(clip);
        r::set_playing(false);
        r::set_anim_time(1.0f);
        // The emitter that moved most among those that spawn at rest and keep their sprites near.
        size_t pick = bind.emitters.size();
        float pickMoved = 0;
        r::render();
        Sleep(20);
        r::render();
        for (size_t k = 0; k < bind.emitters.size(); ++k) {
            const castlemist::fx::Vec3 at = sim->origin(k);
            const float a[3] = {at.x, at.y, at.z};
            CHECK(dist(game[k].data(), at) < 0.05f);   // both views pose the bone alike
            const auto& em = bind.emitters[k];
            const float d = dist(a, em.origin);
            if (!em.hidden && !(em.e.emitterFlags & 0x8) && em.e.spawnPeriod > 0 && em.e.spawnPeriod < 1.0f && d > pickMoved)
                pickMoved = d, pick = k;
        }
        CHECK(pick < bind.emitters.size());
        CHECK(pickMoved > 5.0f);
        if (pick < bind.emitters.size()) {
            const castlemist::fxsim::Particle* newest = nullptr;
            for (int i = 0; i < 200 && !newest; ++i) {   // real time: up to four seconds for one spawn
                Sleep(20);
                r::set_anim_time(1.0f);
                r::render();
                for (const castlemist::fxsim::Particle& p : sim->frame().particles)
                    if (p.emitter == pick && p.age < 0.05f) newest = &p;
            }
            CHECK(newest != nullptr);
            if (newest) {
                const auto& em = bind.emitters[pick];
                const castlemist::fx::Vec3 at = sim->origin(pick);
                const float c[3] = {newest->pos.x, newest->pos.y, newest->pos.z};
                // Within its spawn shape (and a frame's flight) of the posed bone; the bind place is further off.
                const float reach = std::max(std::fabs(em.e.spawnRadius[0]), std::fabs(em.e.spawnRadius[1])) * 4.0f + 2.0f;
                std::printf("  emitter %zu: bone moved %.1f, newest sprite %.1f from the posed bone, %.1f from the bind place (reach %.1f)\n",
                            pick, pickMoved, dist(c, at), dist(c, em.origin), reach);
                CHECK(dist(c, at) < dist(c, em.origin));
                CHECK(dist(c, at) <= reach);
            }
        }
        r::set_animation(-1);
        r::render();
        CHECK_NEAR(sim->origin(farthest).x, bind.emitters[farthest].origin.x, 1e-4f);
    }
}

// A material that moves by the clock keeps the view painting, and only while its part is shown.
// Most shaders declare `Time` and do nothing with it: the plant sways, and must not keep it busy without wind.
// The sword's fire slides over it without `Time` (MODL texTransforms). The swirl's picture must differ between two times, so the answer is
// about something seen, and a stopped clock moves nothing.
CM_TEST(gw2bgfx_reload, moving_materials_keep_the_view_painting) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t swirl = FIXTURE_ROW(dat, 2856860, "MODL"), plant = FIXTURE_ROW(dat, 2945813, "MODL"),
                   sword = FIXTURE_ROW(dat, 2212721, "MODL");
    {
        Surface s;
        s.start(nullptr);
        load(dat, plant);
        CHECK(bv::moves_by_itself());
        const auto a = shot("", 0.0f);
        Sleep(300);
        CHECK(differing_pixels(a, shot("", 0.0f)) > size_t(50));
        castlemist::render::set_plants_in_wind(false);
        CHECK(!bv::moves_by_itself());
        const auto still = shot("", 0.0f);
        Sleep(300);
        CHECK_EQ(differing_pixels(still, shot("", 0.0f)), size_t(0));
        castlemist::render::set_plants_in_wind(true);
        load(dat, swirl);
        CHECK(bv::moves_by_itself());
        for (uint32_t slot = 0; bv::part_state(slot) >= 0; ++slot) bv::set_part_shown(slot, false);
        CHECK(!bv::moves_by_itself());
        bv::reset_parts();
        CHECK(bv::moves_by_itself());
        load(dat, sword);
        CHECK(bv::moves_by_itself());
    }
    std::vector<uint8_t> at[2];
    for (int i = 0; i < 2; ++i) {
        Surface s;
        s.start(i ? "13.7" : "12.5");
        load(dat, swirl);
        CHECK(!bv::moves_by_itself());
        at[i] = shot("", 0.0f);
    }
    CHECK(differing_pixels(at[0], at[1]) > size_t(1000));
}

// This one's glow is black until its Launch clip lights it: the view rests with no clip and on
// its zeropose, and paints on while the clip stands paused at a lit time.
CM_TEST(gw2bgfx_reload, a_glow_the_clip_keeps_black_lets_the_view_rest) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start(nullptr);
    load(dat, FIXTURE_ROW(dat, 499225, "MODL"));
    CHECK_EQ(bv::animation_count(), 2);
    const auto moves_on = [](int clip, float at) {
        bv::set_animation(clip);
        bv::set_anim_time(at * bv::animation_duration(clip));
        bv::render();
        return bv::moves_by_itself();
    };
    CHECK(!bv::is_playing());
    CHECK(!moves_on(-1, 0.0f));
    CHECK(!moves_on(0, 0.0f));
    CHECK(moves_on(1, 0.5f));
    CHECK(!moves_on(-1, 0.0f));
}

// Their glow masks are black but for texture compression noise (at most 4 of 255, in 1600 and
// in 32 of a million texels): nothing of the pulsing glow shows.
CM_TEST(gw2bgfx_reload, a_glow_masked_by_compression_noise_lets_the_view_rest) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start(nullptr);
    for (const uint32_t file : {3701408u, 3572174u}) {
        load(dat, FIXTURE_ROW(dat, file, "MODL"));
        bv::render();
        CHECK(!bv::moves_by_itself());
    }
}

// Seeded through an override for one frame, then cleared, the tavern's next frame must match the
// unseeded one. When written (1e30269) no draw had a value for the tavern's `prjfall`, so this pinned
// the zero fallback. Since the j/z name fold (852dee1) the material supplies it (as `prkfall`), so
// this now checks that a cleared override leaves no trace, not the zero fallback itself: that is
// covered data-free in test_render_gw2bgfx_uniforms.cpp (a seeded uniform the next draw lacks).
CM_TEST(gw2bgfx_reload, uniform_without_a_value_is_zero_not_the_last_one_set) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t tavern = FIXTURE_ROW(dat, kTavernFileId, "MODL");
    Surface s;
    s.start();

    load(dat, tavern);
    const std::vector<uint8_t> plain = shot("", 0.0f);
    CHECK(foreground_pixels(plain) > size_t(kW) * kH / 20);
    // prjfall's y saturates: any value from about 10 up changes the same 118 pixels at this
    // size (measured when written; 0.5 changes one). The seed only has to show.
    bv::set_uniform_overrides({{"prjfall", {10.0f, 10.0f, 10.0f, 10.0f}}});
    const std::vector<uint8_t> seeded = shot("", 0.0f);
    bv::set_uniform_overrides({});
    const std::vector<uint8_t> after = shot("", 0.0f);
    CHECK(differing_pixels(seeded, plain) >= size_t(50));   // the seed reaches the picture
    CHECK_EQ(differing_pixels(after, plain), size_t(0));     // and is gone once cleared
}

// With the uniform budget lowered (GW2_GAME11_UNIFORM_LIMIT) until the door no longer fits,
// set_model fails and says so -- at the first draw, and part-way through at a larger limit --
// and the next load without the limit draws exactly what a load in a fresh process draws.
CM_TEST(gw2bgfx_reload, load_out_of_uniform_handles_fails_cleanly) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t door = FIXTURE_ROW(dat, kDoorFileId, "MODL");
    Surface s;
    s.start();

    load(dat, door);
    const std::vector<uint8_t> clipFirst = shot("Unlurk", 1.0f);

    // Doubling from 1: when written, 1 to 16 ran out in the first geoset, 32 in the second
    // (after a draw was built), and 64 fitted. The handles in use include bgfx's own few.
    int failures = 0;
    bool partWay = false, fitted = false;
    for (int limit = 1; limit <= 512 && !fitted; limit *= 2) {
        std::string err;
        {
            ScopedEnv lim("GW2_GAME11_UNIFORM_LIMIT", std::to_string(limit).c_str());
            fitted = bv::set_model(dat, door, err);
        }
        if (!fitted) {
            ++failures;
            if (err.find("out of uniform handles") == std::string::npos)
                ::castlemist::test::fail(__FILE__, __LINE__, "limit " + std::to_string(limit) + ": " + err);
            if (err.find("at geoset 0 ") == std::string::npos) partWay = true;
        }
        load(dat, door);
        CHECK_EQ(differing_pixels(shot("Unlurk", 1.0f), clipFirst), size_t(0));
    }
    CHECK(fitted);
    CHECK(failures >= 2);
    CHECK(partWay);
}

// The pine's shaders multiply by ModelColor, an engine value no material supplies. With no
// value it is zero and the whole tree draws black (all 3686 of its pixels when written).
CM_TEST(gw2bgfx_reload, foliage_is_not_black) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t pine = FIXTURE_ROW(dat, kPineFileId, "MODL");
    Surface s;
    s.start();

    load(dat, pine);
    const std::vector<uint8_t> bmp = shot("", 0.0f);
    size_t black = 0;
    for (size_t i = 54; i + 4 <= bmp.size(); i += 4)
        if (bmp[i] < 8 && bmp[i + 1] < 8 && bmp[i + 2] < 8) ++black;
    const size_t tree = foreground_pixels(bmp);
    CHECK(tree > size_t(1000));
    CHECK(black < tree / 2);
}

// Upstream's six props (its commit 07266b5): cylinder, display case, pine, stonework, branches
// and dock. Four carry LOD stand-ins by flag alone. Both the extract rule the Shader view
// follows and Game 1:1 draw the detail meshes only, one pass each.
CM_TEST(gw2bgfx_reload, props_draw_only_their_detail_meshes) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    struct Prop {
        uint32_t file;
        int shown, standIns;
    };
    for (const Prop& p : {Prop{3769964, 3, 0}, Prop{1011217, 4, 0}, Prop{73947, 2, 1}, Prop{3637603, 3, 1},
                          Prop{2598334, 2, 2}, Prop{909434, 3, 1}}) {
        const uint32_t row = FIXTURE_ROW(dat, p.file, "MODL");
        const ExtractedEntry entry = extract_entry(dat, row);
        CHECK(entry.model != nullptr);
        std::vector<uint32_t> flags;
        for (const auto& m : castlemist::extract::lod_view_meshes(*entry.model)) flags.push_back(m.flags);
        const std::vector<bool> shown = castlemist::extract::lod_view_default_shown(flags);
        CHECK_EQ(int(shown.size()), p.shown + p.standIns);
        CHECK_EQ(int(std::count(shown.begin(), shown.end(), true)), p.shown);

        load(dat, row);
        const std::string status = bv::last_status();
        CHECK_EQ(std::atoi(status.c_str()), p.shown + p.standIns);   // "<n> draws from ..."
        const std::string hidden = ", " + std::to_string(p.standIns) + " stand-in draws hidden";
        CHECK_EQ(status.find("stand-in") != std::string::npos, p.standIns > 0);
        if (p.standIns) CHECK(status.find(hidden) != std::string::npos);
    }
}

// The camera frames what is drawn. The hidden stand-ins of the branches and the dock reach
// 1.28 and 1.15 times as far as their detail meshes; framed with them, the props were 151 and
// 215 pixels wide in the 480 here instead of 214 and 252 (when written).
CM_TEST(gw2bgfx_reload, framing_skips_hidden_stand_ins) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    struct Prop {
        uint32_t file;
        int minWidth;
    };
    for (const Prop& p : {Prop{2598334, 185}, Prop{909434, 235}}) {
        load(dat, FIXTURE_ROW(dat, p.file, "MODL"));
        const std::vector<uint8_t> bmp = shot("", 0.0f);
        int x0 = kW, x1 = -1;
        for (size_t i = 54, n = 0; i + 4 <= bmp.size(); i += 4, ++n) {
            if (bmp[i] == 0x2b && bmp[i + 1] == 0x24 && bmp[i + 2] == 0x20) continue;
            x0 = std::min(x0, int(n % kW));
            x1 = std::max(x1, int(n % kW));
        }
        CHECK(x1 - x0 + 1 > p.minWidth);
    }
}

// Every rigid mesh with a packed tangent frame (fvf 0x80) is drawn by vertex shader variant 2,
// which unpacks it, and a skinned one still by variant 1, the one that reads the bones. Read
// from the CASTLEMIST_BGFX_TRACE dump; at least one mesh of each kind must turn up.
CM_TEST(gw2bgfx_reload, packed_tangent_frames_use_the_shader_that_unpacks_them) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const std::string name = "cm_test_gw2bgfx_" + std::to_string(GetCurrentProcessId()) + ".log";
    const std::filesystem::path path = std::filesystem::temp_directory_path() / name;
    int rigid = 0, skinned = 0;
    for (const uint32_t file : {3637603u, 909434u, kWarclawFileId}) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        {
            ScopedEnv trace("CASTLEMIST_BGFX_TRACE", name.c_str());
            load(dat, FIXTURE_ROW(dat, file, "MODL"));
            (void)shot("", 0.0f);   // the trace closes after one frame
        }
        std::string text;
        if (FILE* f = std::fopen(path.string().c_str(), "rb")) {
            char buf[4096];
            size_t got;
            while ((got = std::fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, got);
            std::fclose(f);
        }
        std::filesystem::remove(path, ec);
        unsigned fvf = 0, variant = 0;
        for (size_t at = 0; at < text.size();) {
            const size_t end = std::min(text.find('\n', at), text.size());
            const std::string line = text.substr(at, end - at);
            at = end + 1;
            size_t p;
            if ((p = line.find(" fvf 0x")) != std::string::npos) fvf = std::strtoul(&line[p + 5], nullptr, 16);
            if ((p = line.find(" variant ")) != std::string::npos) variant = std::strtoul(&line[p + 9], nullptr, 10);
            if (line.find(" draw state ") == std::string::npos || !(fvf & 0x80)) continue;
            const bool skin = line.find(" skinned") != std::string::npos;
            CHECK_EQ(variant, skin ? 1u : 2u);
            ++(skin ? skinned : rigid);
        }
    }
    CHECK(rigid > 0);
    CHECK(skinned > 0);
}

// The food on the trays of 17582 and 17576 stores no bone; it takes the tray's, in Game 1:1 and
// in the extracted model the other views and the exports use. Without that it hung in the air
// while the tray moved.
CM_TEST(gw2bgfx_reload, tray_food_follows_the_tray) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    for (const uint32_t file : {17582u, 17576u}) {
        const uint32_t row = FIXTURE_ROW(dat, file, "MODL");
        load(dat, row);
        CHECK(bv::last_status().find(" 2 rigid") != std::string::npos);

        const ExtractedEntry entry = extract_entry(dat, row);
        CHECK(entry.model != nullptr);
        const ModelMeshCPU *tray = nullptr, *food = nullptr;
        for (const auto& m : entry.model->meshes) {
            if (m.meshLabel == "tray") tray = &m;
            if (m.meshLabel.rfind("traysn", 0) == 0) food = &m;
        }
        CHECK(tray && food);
        CHECK(tray->hasSkin && food->hasSkin);
        CHECK_EQ(food->vertices.at(0).bidx[0], tray->vertices.at(0).bidx[0]);
    }
}

// The guild bow has an empty place for the guild's emblem. Game 1:1 put white in it, and the whole bow was white.
CM_TEST(gw2bgfx_reload, a_guild_bow_without_an_emblem_is_not_white) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    load(dat, FIXTURE_ROW(dat, 65766, "MODL"));
    const std::vector<uint8_t> game = shot("", 0.0f);
    const size_t drawn = foreground_pixels(game);
    std::printf("    %zu of %zu pixels white\n", white_pixels(game, 4), drawn);
    CHECK(drawn > size_t(2000));
    CHECK(white_pixels(game, 4) < drawn / 10);
}

// 17797's skin has blint 10 and a mask that masks nothing: Game 1:1 and the Shader view drew
// nearly all of it white. Held down, its colours show.
CM_TEST(gw2bgfx_reload, unmasked_back_light_does_not_turn_the_skin_white) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t row = FIXTURE_ROW(dat, 17797, "MODL");
    Surface s;
    s.start();
    load(dat, row);
    const std::vector<uint8_t> game = shot("", 0.0f);
    const size_t drawn = foreground_pixels(game);
    CHECK(drawn > size_t(5000));
    CHECK(white_pixels(game, 4) < drawn / 10);

    namespace r = castlemist::render;
    const ExtractedEntry entry = extract_entry(dat, row);
    CHECK(entry.model != nullptr);
    struct View {
        HWND wnd = CreateWindowExA(0, "STATIC", "shader view test", WS_POPUP, 0, 0, kW, kH, nullptr, nullptr,
                                   GetModuleHandleA(nullptr), nullptr);
        bool up = castlemist::render::initialize(wnd);
        ~View() {
            if (up) castlemist::render::shutdown();
            DestroyWindow(wnd);
        }
    } view;
    CHECK(view.up);
    r::on_resize(kW, kH);
    r::set_model(*entry.model);
    r::set_mode(r::RenderMode::GameShader);
    // Looked at from four sides, so the bare skin shows whichever way the view opens.
    for (int side = 0; side < 4; ++side) {
        r::reset_view();
        r::orbit(side == 3 ? 1.5708f : 0.0f, side < 3 ? 1.5708f * (side - 1) : 0.0f);
        const std::filesystem::path path = shot_dir().claim();
        r::save_screenshot(path.string().c_str());
        std::vector<uint8_t> bmp(54 + size_t(kW) * kH * 3);
        FILE* f = std::fopen(path.string().c_str(), "rb");
        CHECK(f != nullptr);
        const size_t got = std::fread(bmp.data(), 1, bmp.size(), f);
        std::fclose(f);
        CHECK_EQ(got, bmp.size());
        CHECK_EQ(int(bmp[28]), 24);   // bits per pixel
        CHECK(white_pixels(bmp, 3) < drawn / 10);
    }
}

// A woman with the game's own portrait points: both views show her from there, over the same pixels.
CM_TEST(gw2bgfx_reload, portrait_is_the_same_in_both_views) {
    namespace r = castlemist::render;
    Gw2Dat& dat = dat_or_skip();
    const uint32_t row = FIXTURE_ROW(dat, 3628514, "MODL");
    Surface s;
    s.start();
    load(dat, row);
    const ExtractedEntry entry = extract_entry(dat, row);
    CHECK(entry.model != nullptr);
    const HWND wnd = CreateWindowExA(0, "STATIC", "portrait test", WS_POPUP, 0, 0, kW, kH, nullptr, nullptr,
                                     GetModuleHandleA(nullptr), nullptr);
    CHECK(r::initialize(wnd));
    r::on_resize(kW, kH);
    r::set_model(*entry.model);
    CHECK_EQ(r::portrait_count(), 2);
    for (int side = 0; side < 2; ++side) {
        const auto camera = r::portrait_camera(side);
        CHECK(camera && camera->own);
        if (!camera) break;
        r::place_portrait(*camera);
        bv::place_portrait(*camera);
        const std::vector<uint8_t> game = shot("", 0.0f);
        CHECK(bv::at_portrait());
        std::string error;
        auto photo = r::PhotoShot::begin(kW, kH, true, 1, error);
        CHECK(photo != nullptr);
        while (photo && !photo->done())
            if (!photo->step()) break;
        const r::PhotoPixels ours = r::resolve_photo(photo->take());
        size_t both = 0, either = 0;
        for (size_t i = 0; i < size_t(kW) * kH; ++i) {
            const uint8_t* g = &game[54 + i * 4];
            const bool a = ours.rgba[i * 4 + 3] > 127, b = g[0] != 0x2b || g[1] != 0x24 || g[2] != 0x20;
            both += a && b;
            either += a || b;
        }
        std::printf("  side %d: %zu of %zu pixels in both\n", side, both, either);
        CHECK(either > size_t(kW) * kH / 8);
        CHECK(both > either * 95 / 100);
    }
    bv::orbit(0.2f, 0.0f);
    CHECK(!bv::at_portrait());
    bv::reset_view();
    CHECK(!bv::portrait());
    r::shutdown();
    DestroyWindow(wnd);
}

// Glass samples the scene behind it (AMAT texture role 36), not the flat grey stand-in. Through
// the side of the cylinder (three draws, the middle one glass) the background's blue shows at
// one point and the bronze end cap, behind the glass, at another; with the stand-in both were
// neutral greys. It must still hold after the surface is resized, which remakes the copy.
CM_TEST(gw2bgfx_reload, glass_shows_the_scene_behind_it) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t row = FIXTURE_ROW(dat, 3769964, "MODL");
    Surface s;
    s.start();
    load(dat, row);
    bv::orbit(0.5f, 0.3f);
    bv::zoom(0.8f);
    const auto check = [](const std::vector<uint8_t>& bmp) {
        const auto blue_over_red = [&](int x, int y) {
            const size_t i = 54 + (size_t(y) * kW + x) * 4;
            return int(bmp[i]) - int(bmp[i + 2]);
        };
        CHECK(blue_over_red(195, 178) > 6);     // the background (0x20242b)
        CHECK(blue_over_red(248, 198) < -10);   // the end cap
    };
    const std::vector<uint8_t> first = shot("", 0.0f);
    check(first);
    bv::on_resize(kW / 2, kH / 2);
    bv::render();
    bv::on_resize(kW, kH);
    CHECK_EQ(differing_pixels(shot("", 0.0f), first), size_t(0));
}

// What the meshes on materials that read the scene's depth add over the solid parts, in Game
// 1:1: the fire sheets of a sword (2393736) fade out where they touch the blade, as their
// shaders ask. With one far value for the depth they burn over it as if nothing were there.
// Also: a new size and back draws the same, so the depth target follows.
CM_TEST(gw2bgfx_reload, soft_edges_fade_where_they_touch_the_model) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t row = FIXTURE_ROW(dat, 2393736, "MODL");
    const auto pv = extract_entry(dat, row);
    if (!pv.model) SKIP("model 2393736 did not build on this dat");
    std::set<int> soft;   // material indices
    for (size_t i = 0; i < pv.model->gameMaterials.size(); ++i) {
        const GameMaterial& m = pv.model->gameMaterials[i];
        if (castlemist::extract::reads_scene_depth(m.psUniforms) &&
            std::any_of(m.samplers.begin(), m.samplers.end(), [](const GameSamplerCPU& s) { return s.engineRole == 35; }))
            soft.insert(int(i));
    }
    CHECK(!soft.empty());
    Surface s;
    s.start();
    load(dat, row);
    bv::set_show_effects(false);
    bv::zoom(0.5f);
    const auto show = [&](bool solid, bool glow) {
        for (int i = 0; i < bv::draw_count(); ++i) bv::set_draw_user_hidden(i, !(soft.count(bv::draw_material(i)) ? glow : solid));
        return shot("", 0.0f);
    };
    const std::vector<uint8_t> all = show(true, true), solid = show(true, false), glow = show(false, true), none = show(false, false);
    // Over the solid parts: what the glow adds before them, and what it adds before nothing.
    double before = 0, alone = 0;
    size_t pixels = 0;
    for (size_t i = 54; i + 4 <= all.size(); i += 4) {
        if (std::memcmp(&solid[i], &none[i], 3) == 0) continue;
        ++pixels;
        for (int c = 0; c < 3; ++c) {
            before += std::abs(int(all[i + c]) - int(solid[i + c]));
            alone += std::abs(int(glow[i + c]) - int(none[i + c]));
        }
    }
    std::printf("    glow over %zu pixels of the blade: %.0f with it behind, %.0f with nothing\n", pixels, before, alone);
    CHECK(pixels > size_t(500));
    CHECK(alone > 0);
    CHECK(before > 0);              // not gone altogether
    CHECK(before < alone * 0.05);   // 0.004; 0.36 with one far value
    show(true, true);
    bv::on_resize(kW / 2, kH / 2);
    bv::render();
    bv::on_resize(kW, kH);
    CHECK_EQ(differing_pixels(show(true, true), all), size_t(0));
}

// A material that moves its UV sets by itself (MODL texTransforms) scrolls in Game 1:1 as in the
// Shader view: the brazier 91494's dome has two layers of fire that do. The picture follows the
// clock, and the view keeps painting for it.
CM_TEST(gw2bgfx_reload, materials_scroll_by_themselves) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t row = FIXTURE_ROW(dat, 91494, "MODL");
    const auto at = [&](const char* time) {
        Surface s;
        s.start(time);
        load(dat, row);
        bv::set_show_effects(false);
        return shot("", 0.0f);
    };
    const std::vector<uint8_t> first = at("3"), again = at("3"), later = at("5");
    CHECK_EQ(differing_pixels(first, again), size_t(0));
    CHECK(differing_pixels(first, later) > size_t(5000));
    Surface s;
    s.start(nullptr);
    load(dat, row);
    bv::set_show_effects(false);
    CHECK(bv::moves_by_itself());
}

// Textures seen at a shallow angle stay sharp: the surface asks bgfx for the highest
// anisotropy (BGFX_RESET_MAXANISOTROPY). The samplers were anisotropic all along, but without
// that reset flag bgfx's D3D11 backend caps them at 1x, which is plain trilinear. The guild
// hall's roof from just above its edge: the mean step between neighbouring pixels across the
// roof (rows 100..134, columns 80..399 at 480x384) measured 2.04 capped and 3.34 at 16x
// (2026-12-22). The flag is upstream's 5028893 (Ridwan Hidayatullah, MIT).
CM_TEST(gw2bgfx_reload, shallow_angle_textures_use_anisotropic_filtering) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t hall = FIXTURE_ROW(dat, kHallFileId, "MODL");
    Surface s;
    s.start();
    load(dat, hall);
    bv::orbit(0.0f, 0.35f);
    bv::zoom(0.5f);
    const std::vector<uint8_t> bmp = shot("", 0.0f);
    bv::reset_view();
    if (bmp.size() != kBmpBytes) return;
    double sum = 0;
    int n = 0;
    for (int y = 100; y < 135; ++y)
        for (int x = 80; x < 399; ++x) {
            const size_t i = 54 + (size_t(y) * kW + x) * 4;
            sum += std::abs((bmp[i] + bmp[i + 1] + bmp[i + 2]) - (bmp[i + 4] + bmp[i + 5] + bmp[i + 6])) / 3.0;
            ++n;
        }
    const double step = sum / n;
    std::printf("    roof detail %.3f\n", step);
    CHECK(step > 2.8);
}

// The Direct3D surface on a window of its own, time standing still, nothing drawn but the model.
namespace r = castlemist::render;
struct FullView {
    HWND wnd = CreateWindowExA(0, "STATIC", "full view test", WS_POPUP, 0, 0, kW, kH, nullptr, nullptr,
                               GetModuleHandleA(nullptr), nullptr);
    bool up = castlemist::render::initialize(wnd);
    FullView() {
        if (!up) return;
        r::on_resize(kW, kH);
        r::set_time_pin(0.0f);
        r::set_show_grid(false);
        r::set_gizmo_mode(r::GizmoMode::None);
    }
    ~FullView() {
        r::set_time_pin(-1);   // the clock of the tests after this one
        if (up) castlemist::render::shutdown();
        DestroyWindow(wnd);
    }
    // The model at @p row from a fixed side, in @p mode: 24-bit BMP rows, bottom up.
    std::vector<uint8_t> shot(r::RenderMode mode) {
        r::set_mode(mode);
        r::reset_view();
        r::orbit(0.5f, 0.3f);
        r::zoom(0.8f);
        return save();
    }
    // As the view stands now.
    std::vector<uint8_t> save() {
        const std::filesystem::path path = shot_dir().claim();
        r::save_screenshot(path.string().c_str());
        std::vector<uint8_t> bmp(54 + size_t(kW) * kH * 3);
        FILE* f = std::fopen(path.string().c_str(), "rb");
        CHECK(f != nullptr);
        const size_t got = std::fread(bmp.data(), 1, bmp.size(), f);
        std::fclose(f);
        CHECK_EQ(got, bmp.size());
        CHECK_EQ(int(bmp[28]), 24);   // bits per pixel
        return bmp;
    }
};

/// The mean of R + G + B over the pixels of a Game 1:1 shot that show the model.
double model_luma(const std::vector<uint8_t>& bmp) {
    double sum = 0;
    size_t n = 0;
    for (size_t i = 54; i + 4 <= bmp.size(); i += 4) {
        if (bmp[i] == 0x2b && bmp[i + 1] == 0x24 && bmp[i + 2] == 0x20) continue;
        sum += bmp[i] + bmp[i + 1] + bmp[i + 2];
        ++n;
    }
    return n ? sum / double(n) : 0;
}

// The game's key light is in front, above and left. A pile of skulls leans back and up, so it is
// brighter as it opens than upside down. With the light in the wrong axes it came from below.
CM_TEST(gw2bgfx_reload, light_comes_from_above) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    std::string err;
    CHECK(bv::set_model(dat, FIXTURE_ROW(dat, 506639, "MODL"), err));
    const double upright = model_luma(shot("", 0));
    bv::orbit(3.14159265f, 0.0f);   // with the next one, half a turn about the line of sight
    bv::orbit(0.0f, 3.14159265f);
    const double rolled = model_luma(shot("", 0));
    std::printf("  upright %.1f, upside down %.1f\n", upright, rolled);
    CHECK(upright > 1.1 * rolled);

    // The Shader view opens it the same way and lights it from the same side.
    const ExtractedEntry entry = extract_entry(dat, FIXTURE_ROW(dat, 506639, "MODL"));
    CHECK(entry.model != nullptr);
    FullView view;
    CHECK(view.up);
    r::set_model(*entry.model);
    r::set_mode(r::RenderMode::GameShader);
    r::home_view(float(kW) / float(kH));
    const auto luma = [&] {
        const std::vector<uint8_t> bmp = view.save();
        double sum = 0;
        size_t n = 0;
        for (size_t i = 54; i + 3 <= bmp.size(); i += 3) {
            if (std::memcmp(&bmp[i], &bmp[54], 3) == 0) continue;   // the background, as in the corner
            sum += bmp[i] + bmp[i + 1] + bmp[i + 2];
            ++n;
        }
        CHECK(n > 5000);
        return sum / double(std::max<size_t>(n, 1));
    };
    const double shaderUpright = luma();
    r::orbit(3.14159265f, 0.0f);
    r::orbit(0.0f, 3.14159265f);
    const double shaderRolled = luma();
    std::printf("  Shader view: upright %.1f, upside down %.1f\n", shaderUpright, shaderRolled);
    CHECK(shaderUpright > 1.05 * shaderRolled);   // 1.09; Game 1:1 above has 1.13
}

/// How much brighter the left half of the model is than the right one, in a shot with @p bytes a pixel.
double left_over_right(const std::vector<uint8_t>& bmp, size_t bytes) {
    double sum[2] = {};
    size_t n[2] = {};
    for (size_t i = 54, p = 0; i + bytes <= bmp.size(); i += bytes, ++p) {
        if (std::memcmp(&bmp[i], &bmp[54], 3) == 0) continue;   // the background, as in the corner
        const size_t right = p % kW >= size_t(kW) / 2;
        sum[right] += bmp[i] + bmp[i + 1] + bmp[i + 2];
        ++n[right];
    }
    CHECK(n[0] > 1000 && n[1] > 1000);
    return (sum[0] / double(n[0])) / (sum[1] / double(n[1]));
}

// The light turns round the model in both views; at 0 it is the game's own, bit for bit.
CM_TEST(gw2bgfx_reload, light_turn_moves_the_bright_side) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t row = FIXTURE_ROW(dat, 506639, "MODL");
    Surface s;
    s.start();
    std::string err;
    CHECK(bv::set_model(dat, row, err));
    const std::vector<uint8_t> own = shot("", 0);
    bv::set_rig_turn(90, 0);
    const double left = left_over_right(shot("", 0), 4);
    bv::set_rig_turn(-90, 0);
    const double right = left_over_right(shot("", 0), 4);
    bv::set_rig_turn(180, 0);
    CHECK(model_luma(shot("", 0)) < 0.95 * model_luma(own));   // the key light is behind it now
    CHECK(bv::set_model(dat, row, err));                       // kept from model to model
    CHECK(differing_pixels(shot("", 0), own) > size_t(5000));
    bv::set_rig_turn(0, 0);
    CHECK_EQ(differing_pixels(shot("", 0), own), size_t(0));
    std::printf("  left / right: %.2f from the left, %.2f from the right\n", left, right);
    CHECK(left > 1.1 * right);

    const ExtractedEntry entry = extract_entry(dat, row);
    CHECK(entry.model != nullptr);
    FullView view;
    CHECK(view.up);
    r::set_model(*entry.model);
    r::set_mode(r::RenderMode::GameShader);
    r::home_view(float(kW) / float(kH));
    const std::vector<uint8_t> shaderOwn = view.save();
    r::set_rig_turn(90, 0);
    const double shaderLeft = left_over_right(view.save(), 3);
    r::set_rig_turn(-90, 0);
    const double shaderRight = left_over_right(view.save(), 3);
    r::set_rig_turn(0, 0);
    CHECK(view.save() == shaderOwn);
    std::printf("  Shader view: %.2f from the left, %.2f from the right\n", shaderLeft, shaderRight);
    CHECK(shaderLeft > 1.1 * shaderRight);
}

// Full draws glass see-through too. The same cylinder with its opaque ends hidden and shown: the
// pixels the glass covers must follow what stands behind it, and a bronze end must be seen
// through it. A solid tube gave the same grey both times.
CM_TEST(gw2bgfx_reload, full_view_shows_what_is_behind_glass) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t row = FIXTURE_ROW(dat, 3769964, "MODL");
    const ExtractedEntry entry = extract_entry(dat, row);
    CHECK(entry.model != nullptr);
    uint32_t glass = UINT32_MAX;
    for (size_t i = 0; i < entry.model->gameMaterials.size(); ++i)
        for (const GameSamplerCPU& s : entry.model->gameMaterials[i].samplers)
            if (s.engineRole == 36) glass = uint32_t(i);   // meshes name materials by position
    CHECK(glass != UINT32_MAX);

    FullView view;
    CHECK(view.up);
    r::set_model(*entry.model);
    const auto show = [&](bool g, bool o) {
        for (int i = 0; i < r::submesh_count(); ++i) {
            const bool is_glass = entry.model->meshes[size_t(i)].materialIndex == glass;
            r::set_part_shown(i, is_glass ? g : o);
        }
        return view.shot(r::RenderMode::Full);
    };
    const std::vector<uint8_t> none = show(false, false), tube = show(true, false), ends = show(false, true),
                               both = show(true, true);
    size_t covered = 0, solid_covered = 0, seen_through = 0;
    for (size_t i = 54; i + 2 < both.size(); i += 3) {
        const auto far_apart = [&](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
            int d = 0;
            for (size_t k = 0; k < 3; ++k) d = std::max(d, std::abs(int(a[i + k]) - int(b[i + k])));
            return d;
        };
        if (far_apart(tube, none) == 0) continue;   // not on the glass
        ++covered;
        if (tube[i] > 150 && tube[i + 1] > 150 && tube[i + 2] > 150) ++solid_covered;
        if (far_apart(both, tube) > 20 && far_apart(both, ends) > 0) ++seen_through;   // an end, tinted
    }
    CHECK(covered > 5000);
    CHECK(solid_covered < covered / 10);
    CHECK(seen_through > covered / 20);
}

// A coat's file has no colour of its own: the client paints it per character, and the paint's alpha
// says what glows. The Shader view bound the light in its place, so the whole coat glowed white.
CM_TEST(gw2bgfx_reload, a_bare_coat_does_not_glow) {
    namespace r = castlemist::render;
    Gw2Dat& dat = dat_or_skip();
    FullView view;   // its time is pinned near the top of the glow's pulse
    CHECK(view.up);
    for (const uint32_t file : {904035u, 1751187u, 1751447u}) {
        const ExtractedEntry entry = extract_entry(dat, FIXTURE_ROW(dat, file, "MODL"));
        CHECK(entry.model != nullptr);
        r::set_model(*entry.model);
        const std::vector<uint8_t> coat = view.shot(r::RenderMode::GameShader);
        for (int i = 0; i < r::submesh_count(); ++i) r::set_part_shown(i, false);
        const std::vector<uint8_t> empty = view.shot(r::RenderMode::GameShader);
        size_t drawn = 0;
        for (size_t i = 54; i + 2 < coat.size(); i += 3)
            drawn += coat[i] != empty[i] || coat[i + 1] != empty[i + 1] || coat[i + 2] != empty[i + 2];
        std::printf("  %u: %zu of %zu pixels white\n", file, white_pixels(coat, 3), drawn);
        CHECK(drawn > size_t(3000));
        CHECK(white_pixels(coat, 3) < drawn / 10);
    }
}

// The sword's stripe (AMAT 3790448) samples the scene copy for its opacity alone: it is no
// glass and keeps its own colours. Drawn as glass it was grey.
CM_TEST(gw2bgfx_reload, full_view_keeps_a_stripe_that_reads_only_the_scenes_stencil) {
    Gw2Dat& dat = dat_or_skip();
    const ExtractedEntry sword = extract_entry(dat, FIXTURE_ROW(dat, 3790473, "MODL"));
    const ExtractedEntry tube = extract_entry(dat, FIXTURE_ROW(dat, 3769964, "MODL"));
    CHECK(sword.model && tube.model);
    const auto samples = [](const ModelPreview& m) {
        return std::any_of(m.gameMaterials.begin(), m.gameMaterials.end(),
                           [](const GameMaterial& g) { return g.recipe && castlemist::extract::samples_scene(*g.recipe); });
    };
    CHECK(!samples(*sword.model));
    CHECK(samples(*tube.model));
    FullView view;
    CHECK(view.up);
    r::set_model(*sword.model);
    for (int i = 0; i < r::submesh_count(); ++i)
        r::set_part_shown(i, sword.model->materials[sword.model->meshes[size_t(i)].materialIndex].materialFile == 3790448);
    const std::vector<uint8_t> shot = view.shot(r::RenderMode::Full);
    size_t coloured = 0;
    for (size_t i = 54; i + 2 < shot.size(); i += 3) {
        const auto [lo, hi] = std::minmax({shot[i], shot[i + 1], shot[i + 2]});
        coloured += hi > 100 && hi - lo > 40;
    }
    CHECK(coloured > 50);
}

// A soap bubble (AMAT 50827) draws the scene times twice its own texture. Without the texture
// it was clear all over, one shade; some of it now lets more of a colour through than another.
CM_TEST(gw2bgfx_reload, full_view_tints_a_bubble_by_its_own_texture) {
    Gw2Dat& dat = dat_or_skip();
    const ExtractedEntry entry = extract_entry(dat, FIXTURE_ROW(dat, 58087, "MODL"));
    CHECK(entry.model != nullptr);
    FullView view;
    CHECK(view.up);
    r::set_model(*entry.model);
    const std::vector<uint8_t> on = view.shot(r::RenderMode::Full);
    for (int i = 0; i < r::submesh_count(); ++i) r::set_part_shown(i, false);
    const std::vector<uint8_t> off = view.shot(r::RenderMode::Full);
    size_t brighter = 0, darker = 0;
    for (size_t i = 54; i < on.size(); ++i) {
        brighter += on[i] > off[i] + 3;
        darker += on[i] + 3 < off[i];
    }
    CHECK(brighter > 2000);
    CHECK(darker > 2000);
}

// Bare seconds in the wave parts of `Time` held this crystal's glow dark for good.
CM_TEST(gw2bgfx_reload, shader_mode_pulses_and_a_held_time_gives_one_picture) {
    Gw2Dat& dat = dat_or_skip();
    FullView view;
    if (!view.up) SKIP_NO_DEVICE("no D3D11 device");
    const auto model = ::load_model_by_fileid(dat, 2594040, ModelLoadOptions{});
    if (!model) SKIP_NO_DATA("this Gw2.dat has no model 2594040");
    r::set_model(*model);
    const auto at = [&](float seconds) {
        r::set_time_pin(seconds);
        return view.shot(r::RenderMode::GameShader);
    };
    const auto light = [](const std::vector<uint8_t>& shot) {
        double sum = 0;
        for (const uint8_t byte : shot) sum += byte;
        return sum;
    };
    const auto low = at(72.75f), high = at(77.25f);
    CHECK(light(high) > light(low) * 1.1);
    CHECK(at(72.75f) == low);
    CHECK(at(77.25f) == high);
}

// What stood black in Shader and never in the game: Sunrise's blade, a cubemap of its own; a dagger whose cubemap
// also reads as a flat picture; a thing that takes its brightness from the model's own colour; and a khopesh inside
// a hull that paints nothing.
CM_TEST(gw2bgfx_reload, shader_mode_has_no_black_blades) {
    Gw2Dat& dat = dat_or_skip();
    FullView view;
    if (!view.up) SKIP_NO_DEVICE("no D3D11 device");
    for (const uint32_t file : {543946u, 1203873u, 1833358u, 3806614u}) {
        const auto model = ::load_model_by_fileid(dat, file, ModelLoadOptions{});
        if (!model) SKIP_NO_DATA("this Gw2.dat has no model " + std::to_string(file));
        r::set_model(*model);
        const std::vector<uint8_t> bmp = view.shot(r::RenderMode::GameShader);
        size_t shown = 0, black = 0;
        for (size_t i = 54; i + 3 <= bmp.size(); i += 3) {
            if (std::memcmp(&bmp[i], &bmp[54], 3) == 0) continue;
            ++shown;
            black += bmp[i] < 6 && bmp[i + 1] < 6 && bmp[i + 2] < 6;
        }
        std::printf("  model %u: %zu pixels, %zu black\n", file, shown, black);
        CHECK(shown > 500);
        CHECK(black * 5 < shown);
        const auto hulls = std::count_if(model->materials.begin(), model->materials.end(), [](const ModelMaterialCPU& m) { return m.paintsNothing; });
        CHECK_EQ(hulls, file == 3806614u ? 1 : 0);
    }
    const auto sunrise = ::load_model_by_fileid(dat, 543946, ModelLoadOptions{});
    CHECK(sunrise && std::any_of(sunrise->gameMaterials.begin(), sunrise->gameMaterials.end(), [](const GameMaterial& g) {
        return std::any_of(g.samplers.begin(), g.samplers.end(), [](const GameSamplerCPU& s) { return s.isCube && s.cube && s.fileId == 221585; });
    }));
}

// The Full look, which the windows with a small 3D view use too, painted that blade with the picture that only bends
// the reflection: almost black.
CM_TEST(gw2bgfx_reload, full_view_shows_the_sky_in_a_blade) {
    Gw2Dat& dat = dat_or_skip();
    FullView view;
    if (!view.up) SKIP_NO_DEVICE("no D3D11 device");
    const auto model = ::load_model_by_fileid(dat, 543946, ModelLoadOptions{});
    if (!model) SKIP_NO_DATA("this Gw2.dat has no model 543946");
    r::set_model(*model);
    for (int i = 0; i < r::submesh_count(); ++i) {
        const uint32_t mesh = r::part_slot(i);
        const uint32_t mat = mesh < model->meshes.size() ? model->meshes[mesh].materialIndex : 0;
        r::set_part_shown(i, mat < model->materials.size() && model->materials[mat].materialFile == 221571);
    }
    const auto brightness = [&](r::RenderMode mode) {
        const std::vector<uint8_t> bmp = view.shot(mode);
        double sum = 0;
        size_t n = 0;
        for (size_t i = 54; i + 3 <= bmp.size(); i += 3)
            if (std::memcmp(&bmp[i], &bmp[54], 3) != 0) sum += bmp[i] + bmp[i + 1] + bmp[i + 2], n += 3;
        return n > 1500 ? sum / double(n) : 0.0;
    };
    const double shader = brightness(r::RenderMode::GameShader), full = brightness(r::RenderMode::Full);
    std::printf("  the blade: %.1f in Shader, %.1f in Full\n", shader, full);
    CHECK(shader > 40);
    CHECK(full > shader * 0.75 && full < shader * 1.33);
}

// Solid materials whose diffuse is black and whose colour is in a second picture over it: a decal by the mask's green,
// a decal with light of its own, and a decal by its own alpha.
CM_TEST(gw2bgfx_reload, full_view_shows_a_second_picture) {
    Gw2Dat& dat = dat_or_skip();
    FullView view;
    if (!view.up) SKIP_NO_DEVICE("no D3D11 device");
    struct Sample { uint32_t model, amat; };
    for (const Sample& s : {Sample{2028697, 1601802}, {1201332, 56852}, {1202814, 24474}, {2242825, 511755}}) {
        auto model = ::load_model_by_fileid(dat, s.model, ModelLoadOptions{});
        if (!model) SKIP_NO_DATA("this Gw2.dat has no model " + std::to_string(s.model));
        const auto brightness = [&](r::RenderMode mode) {
            r::set_model(*model);
            for (int i = 0; i < r::submesh_count(); ++i) {
                const uint32_t mesh = r::part_slot(i);
                const uint32_t mat = mesh < model->meshes.size() ? model->meshes[mesh].materialIndex : 0;
                r::set_part_shown(i, mat < model->materials.size() && model->materials[mat].materialFile == s.amat);
            }
            const std::vector<uint8_t> bmp = view.shot(mode);
            double sum = 0;
            size_t n = 0;
            for (size_t i = 54; i + 3 <= bmp.size(); i += 3)
                if (std::memcmp(&bmp[i], &bmp[54], 3) != 0) sum += bmp[i] + bmp[i + 1] + bmp[i + 2], n += 3;
            return n ? sum / double(n) : 0.0;
        };
        const double shader = brightness(r::RenderMode::GameShader), full = brightness(r::RenderMode::Full);
        for (GameMaterial& g : model->gameMaterials) g.recipe.reset();   // as before: the diffuse alone
        const double alone = brightness(r::RenderMode::Full);
        std::printf("  model %u, material %u: %.1f in Shader, %.1f in Full, %.1f without it\n", s.model, s.amat, shader, full, alone);
        CHECK(full > alone * 1.05);
        if (s.amat != 511755) CHECK(full > 20);
    }
}

// Two clips at once: a part is hidden when the clips that hide it have more than half.
CM_TEST(gw2bgfx_reload, a_mix_shows_the_stronger_clips_parts) {
    Gw2Dat& dat = dat_or_skip();
    const uint32_t door = FIXTURE_ROW(dat, kDoorFileId, "MODL");
    Surface s;
    s.start();
    const LightFromBelow light;
    load(dat, door);
    const auto model = load_model_by_fileid(dat, kDoorFileId, false);
    CHECK(model != nullptr);
    int unlurk = -1;
    for (size_t i = 0; i < model->animClips.size(); ++i)
        if (model->animClips[i].name == "Unlurk") unlurk = static_cast<int>(i);
    CHECK(unlurk >= 0);
    const auto panel = [](const std::vector<uint8_t>& bmp) { return mean_luma(bmp, 229, 160, 253, 200); };
    bv::begin_pose_mix(std::make_shared<std::vector<castlemist::granny::Anim>>(model->animClips),
                       std::make_shared<std::vector<castlemist::extract::ClipVisTracks>>(model->animClipVis));
    bv::set_pose_mix({{unlurk, 0.5f, 0.6f, false}, {unlurk, 1.6f, 0.4f, false}}, 0, 0);   // 0.5 s: no door yet
    CHECK(panel(shot("", 0.0f)) < 45.0);
    bv::set_pose_mix({{unlurk, 0.5f, 0.4f, false}, {unlurk, 1.6f, 0.6f, false}}, 0, 0);
    CHECK(panel(shot("", 0.0f)) > 90.0);
    bv::end_pose_mix();
}
