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

#include "castlemist/render/gw2bgfx_view.h"

#include <d3d11.h>
#include <windows.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace bv = castlemist::gw2bgfxview;

namespace {

constexpr uint32_t kDoorFileId = 499261;      // the haunted door: clips, a rig, 11 draws
constexpr uint32_t kWarclawFileId = 3376226;  // Aurene's Prismatic Warclaw
constexpr uint32_t kHallFileId = 1018796;     // the guild hall
constexpr uint32_t kTavernFileId = 2602147;   // the guild tavern: declares `prjfall`, its material sets it (as `prkfall`)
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
    void start() {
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
            ScopedEnv pin("GW2_GAME11_TIME", "12.5");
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

/// Loads MFT row @p row, failing the test when it does not load.
void load(Gw2Dat& dat, uint32_t row) {
    std::string err;
    if (!bv::set_model(dat, row, err)) ::castlemist::test::fail(__FILE__, __LINE__, "set_model failed: " + err);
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

    load(dat, door);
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
        load(dat, door);
        CHECK_EQ(differing_pixels(shot("Unlurk", 1.0f), clipFirst), size_t(0));
        CHECK_EQ(differing_pixels(shot("", 0.0f), restFirst), size_t(0));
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
