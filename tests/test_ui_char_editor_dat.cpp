/// @file
/// @brief The Character Creation editor (ui/char_editor.h) on the Game 1:1 surface,
///        against a real Gw2.dat: a race playing a clip, a weapon held and dual
///        wielded, a skin pasted from a chat link, preview colours, the hide list,
///        and the editor noticing when the surface is taken for something else.
///
/// Each step is a frame read back through save_screenshot and compared with the
/// one before, so a blank or unchanged frame fails. Time is pinned (GW2_GAME11_TIME)
/// and clips are posed at a set time, not played, so frames repeat run to run.
/// With CM_CHAR_EDITOR_SHOTS=<folder> each frame is also kept there as
/// <step>.bmp for a person to look at (the folder must exist).
///
/// The second test drives the Character Ripper's View page the same way, on the
/// tests/data/character account: armor off and on, the light, Shader mode, the
/// idle and a held frame on its preview, then the character on Game 1:1.
///
/// The third moves every choice of the Ripper's Edit look page on two races and checks that
/// the preview's pixels and the exported file both change, and that a dragged face-detail
/// slider shows exactly what composing the character with that value shows.
///
/// Fixtures: Aurene's Fang (model 2596928, skin 10702, link [&Cs4pAAA=]), the
/// weapon upstream castlemist's character test holds and dual wields (2d56a6f,
/// Ridwan Hidayatullah, MIT). The content map is built from the cntc packs by
/// fileId (1282830-1282861), as test_extract_dat.cpp does, and cleared after.
///
/// Built only with external/bgfx. Skips without GW2_TEST_DAT / GW2_TEST_TEMPLATE
/// or a hardware D3D11 device.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/character/manifest_json.h"
#include "castlemist/character/resolver.h"
#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_map.h"
#include "castlemist/render/character_rig.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_character.h"
#include "detail/app_state.h"

#include <d3d11.h>
#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace bv = castlemist::gw2bgfxview;
namespace ce = castlemist::ui::char_editor;
using ce::Slot;
using ce::SourceKind;

namespace {

constexpr int kW = 640, kH = 640;
constexpr size_t kBmpBytes = 54 + size_t(kW) * kH * 4;
constexpr uint32_t kFangModel = 2596928;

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

bool have_device() {
    ID3D11Device* dev = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev,
                                 nullptr, nullptr)))
        return false;
    dev->Release();
    return true;
}

struct Surface {
    HWND wnd = nullptr;
    bool up = false;
    ~Surface() {
        if (up) bv::shutdown();
        if (wnd) DestroyWindow(wnd);
    }
    void start() {
        CHECK(bv::available());
        if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "cm_test_char_editor";
        RegisterClassA(&wc);
        wnd = CreateWindowExA(0, wc.lpszClassName, "char editor test", WS_POPUP, 0, 0, kW, kH, nullptr, nullptr,
                              wc.hInstance, nullptr);
        CHECK(wnd != nullptr);
        _putenv_s("GW2_GAME11_TIME", "1.5");
        up = bv::initialize(wnd);
        _putenv_s("GW2_GAME11_TIME", "");
        CHECK(up);
        bv::on_resize(kW, kH);
    }
};

/// The surface's next frame as BMP bytes; kept as <name>.bmp under CM_CHAR_EDITOR_SHOTS.
std::vector<uint8_t> frame(const char* name) {
    std::filesystem::path path;
    const char* keep = std::getenv("CM_CHAR_EDITOR_SHOTS");
    if (keep && *keep) path = std::filesystem::path(keep) / (std::string(name) + ".bmp");
    else path = std::filesystem::temp_directory_path() / ("cm_char_editor_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    CHECK(bv::save_screenshot(path.string().c_str()));
    std::vector<uint8_t> bmp;
    if (FILE* fp = std::fopen(path.string().c_str(), "rb")) {
        uint8_t buf[65536];
        size_t got;
        while ((got = std::fread(buf, 1, sizeof buf, fp)) > 0) bmp.insert(bmp.end(), buf, buf + got);
        std::fclose(fp);
    }
    if (!(keep && *keep)) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    CHECK_EQ(bmp.size(), kBmpBytes);
    std::printf("  frame %s: %s\n", name, bv::last_status().c_str());
    return bmp;
}

/// Pixels whose colour differs between two frames.
int differ(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    int n = 0;
    for (size_t i = 54; i + 3 < a.size() && i + 3 < b.size(); i += 4)
        n += a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2];
    return n;
}

/// Pixels that are not the clear colour (the frame's top-left pixel): what is drawn.
int drawn(const std::vector<uint8_t>& a) {
    int n = 0;
    for (size_t i = 54; i + 3 < a.size(); i += 4) n += a[i] != a[54] || a[i + 1] != a[55] || a[i + 2] != a[56];
    return n;
}

/// The content map from the cntc packs by fileId, cleared at scope end when built here.
struct ContentMap {
    bool own = !castlemist::cmap::built();
    explicit ContentMap(Gw2Dat& dat) {
        if (!own) return;
        std::vector<MftData> packs;
        std::vector<uint32_t> file_ids;
        for (uint32_t fid = 1282861; fid >= 1282830; --fid) {
            const uint32_t base = get_by_base_id(dat, fid);
            if (!base || base > dat.mft_data_list.size()) SKIP_NO_DATA("cntc fileId " + std::to_string(fid) + " is not in this Gw2.dat");
            packs.push_back(dat.mft_data_list[base - 1]);
            file_ids.push_back(fid);
        }
        castlemist::cmap::build(dat.file_info.file_path, packs, file_ids, nullptr);
    }
    ~ContentMap() {
        if (own) castlemist::cmap::clear();
    }
};

int race_named(ce::Editor& ed, const char* name) {
    const std::vector<std::string>& races = ed.races();
    for (size_t i = 0; i < races.size(); ++i)
        if (races[i] == name) return (int)i;
    return -1;
}

/// A clip that moves the body: one named like a walk or run, else the longest.
int moving_clip() {
    int best = -1;
    float longest = 0.0f;
    for (int i = 0; i < bv::animation_count(); ++i) {
        const std::string n = bv::animation_name(i);
        if (n.find("walk") != std::string::npos || n.find("Walk") != std::string::npos ||
            n.find("run") != std::string::npos || n.find("Run") != std::string::npos)
            return i;
        if (bv::animation_duration(i) > longest) longest = bv::animation_duration(i), best = i;
    }
    return best;
}

} // namespace

CM_TEST(char_editor_dat, race_clip_weapons_skin_link_colours_and_hide_list) {
    Gw2Dat& dat = dat_or_skip();
    Surface surface;
    surface.start();
    ContentMap cmap(dat);
    ce::Editor ed(dat);
    CHECK_EQ(ed.races().size(), 10u);
    const int human = race_named(ed, "HumanFemale");
    CHECK(human >= 0);
    std::string err;
    if (!ed.set_race(human, err)) ::castlemist::test::fail(__FILE__, __LINE__, "set_race: " + err);
    CHECK(ed.live());
    CHECK(bv::character_mode());
    CHECK(ed.clip_count() > 1);
    for (Slot s : {Slot::Face, Slot::Hair, Slot::Chest, Slot::Legs})
        std::printf("  race %s: %s / %s\n", castlemist::render::character::slot_label(s), ed.note(s).c_str(),
                    ed.status(s).c_str());
    bv::zoom(0.8f);

    // (a) The race in bind pose, then posed by a clip.
    ed.set_clip(-1);
    const auto bind = frame("a1_race_bind");
    CHECK(drawn(bind) > 5000);
    const int clip = moving_clip();
    CHECK(clip >= 0);
    ed.set_clip(clip);
    ed.seek(std::min(0.6f, bv::animation_duration(clip) * 0.5f));
    std::printf("  clip %s\n", ed.clip_label(clip).c_str());
    const auto posed = frame("a2_race_clip");
    CHECK(differ(bind, posed) > 1000);

    // (c) Held: Aurene's Fang in the main hand; dual: in the off hand too.
    ce::SlotRequest weapon;
    weapon.kind = SourceKind::ModelFile;
    weapon.text = std::to_string(kFangModel);
    if (!ed.apply(Slot::MainHand, weapon, err)) ::castlemist::test::fail(__FILE__, __LINE__, "main hand: " + err);
    std::printf("  main hand: %s\n", ed.status(Slot::MainHand).c_str());
    const auto held = frame("c1_held");
    CHECK(differ(posed, held) > 200);
    bool socketed = false;
    for (const bv::PartInfo& p : bv::equipped_parts())
        if (p.slot == (int)Slot::MainHand) socketed = p.socket == "actionpoint:RightHand";
    CHECK(socketed);
    if (!ed.apply(Slot::OffHand, weapon, err)) ::castlemist::test::fail(__FILE__, __LINE__, "off hand: " + err);
    std::printf("  off hand: %s\n", ed.status(Slot::OffHand).c_str());
    const auto dual = frame("c2_dual");
    CHECK(differ(held, dual) > 200);
    // A manual socket that the rig lacks is refused and leaves the slot as it was.
    ce::SlotRequest bad = weapon;
    bad.socket = "bone:NoSuchBone";
    CHECK_FALSE(ed.apply(Slot::OffHand, bad, err));
    CHECK_EQ(ed.equipped(Slot::OffHand), kFangModel);
    // Manual socket: the off-hand blade on the back holster.
    ce::SlotRequest back = weapon;
    back.wield = (int)castlemist::render::character::Wield::Stowed;
    if (ed.apply(Slot::OffHand, back, err)) {
        std::printf("  off hand stowed: %s\n", ed.status(Slot::OffHand).c_str());
        CHECK(differ(dual, frame("c3_stowed")) > 100);
    } else {
        std::printf("  off hand stowed refused: %s\n", err.c_str());
    }
    ed.remove(Slot::OffHand);

    // (b) A skin pasted from a chat link: Aurene's Fang's skin link in the main hand,
    // replacing the model-file one with the same model by another route.
    ce::SlotRequest link;
    link.kind = SourceKind::ChatLink;
    link.text = "  [&Cs4pAAA=] ";
    ed.remove(Slot::MainHand);
    const auto unarmed = frame("b0_unarmed");
    if (!ed.apply(Slot::MainHand, link, err)) ::castlemist::test::fail(__FILE__, __LINE__, "skin link: " + err);
    std::printf("  skin link: %s / %s\n", ed.note(Slot::MainHand).c_str(), ed.status(Slot::MainHand).c_str());
    CHECK_EQ(ed.equipped(Slot::MainHand), kFangModel);
    const auto linked = frame("b1_skin_link_weapon");
    CHECK(differ(unarmed, linked) > 200);
    // A weapon skin is no armour: a body slot refuses a model that binds to none of
    // the character's bones, and keeps what it had.
    {
        ce::SlotRequest weapon_in_chest;
        weapon_in_chest.kind = SourceKind::ChatLink;
        weapon_in_chest.text = "[&CmgqAAA=]";
        const uint32_t chest = ed.equipped(Slot::Chest);
        std::string why;
        CHECK_FALSE(ed.apply(Slot::Chest, weapon_in_chest, why));
        std::printf("  weapon skin in Chest refused: %s\n", why.c_str());
        CHECK_EQ(ed.equipped(Slot::Chest), chest);
    }
    // An armour skin by chat link, through the content map's token to this race's
    // piece: the first skins with a Composite token, tried in the armour slots.
    bool armour = false;
    int tries = 0;
    for (uint32_t skin = 1; skin < 20000 && !armour && tries < 40; ++skin) {
        if (castlemist::cmap::skin_token(skin) == 0) continue;
        const std::string text = castlemist::chat::encode_id(0x0A, skin);
        for (Slot s : {Slot::Chest, Slot::Legs, Slot::Boots, Slot::Gloves, Slot::Head, Slot::Shoulders}) {
            ce::SlotRequest a;
            a.kind = SourceKind::ChatLink;
            a.text = text;
            std::string why;
            ++tries;
            if (!ed.apply(s, a, why)) continue;
            std::printf("  armour link %s (skin %u) in %s: %s / %s\n", text.c_str(), skin,
                        castlemist::render::character::slot_label(s), ed.note(s).c_str(), ed.status(s).c_str());
            CHECK(ed.note(s).find("race's piece") != std::string::npos);
            CHECK(differ(linked, frame("b2_skin_link_armour")) > 200);
            armour = true;
            break;
        }
    }
    CHECK(armour);
    // Strict paste: a link with a byte too few is refused.
    ce::SlotRequest cut = link;
    cut.text = "[&Cs4pAA==]";
    CHECK_FALSE(ed.apply(Slot::MainHand, cut, err));

    // (d) Preview colours and the hide list.
    const auto before = frame("d0_before_colours");
    std::string why;
    ed.set_piece_color(Slot::Chest, ce::Rgb{200, 40, 40}, why);
    ed.set_piece_color(Slot::Legs, ce::Rgb{40, 60, 200}, why);
    ed.set_skin_tone(ce::Rgb{140, 100, 80});
    const auto coloured = frame("d1_colours");
    CHECK(differ(before, coloured) > 500);
    int base = 0;
    for (int i = 0; i < bv::draw_count(); ++i)
        if (bv::draw_slot(i) >= bv::kBaseSlot) {
            bv::set_draw_user_hidden(i, true);
            ++base;
        }
    CHECK(base > 0);
    const auto hidden = frame("d2_base_hidden");
    CHECK(differ(coloured, hidden) > 200);
    for (int i = 0; i < bv::draw_count(); ++i) bv::set_draw_user_hidden(i, false);

    // Browsing loads something else onto the surface: the editor sees it.
    const uint32_t row = get_by_base_id(dat, kFangModel);
    CHECK(row != 0);
    CHECK(bv::set_model(dat, row - 1, err));
    CHECK_FALSE(ed.live());
    CHECK_FALSE(ed.apply(Slot::MainHand, weapon, err));
}

namespace {

namespace shell = castlemist::ui::shell;
namespace pv = castlemist::ui::preview;

/// The app state the Ripper reads the open archive from, and a key store of its own.
struct RipperApp {
    std::unique_ptr<castlemist::ui::AppState> state = std::make_unique<castlemist::ui::AppState>();
    std::filesystem::path keys = std::filesystem::temp_directory_path() / ("cm_t1_keys_" + std::to_string(GetCurrentProcessId()));
    HWND wnd = nullptr;
    explicit RipperApp(const Gw2Dat& dat) {
        load_dat_file(state->data_gw2, dat.file_info.file_path);
        state->dat_loaded = true;
        castlemist::ui::bind_app_state(state.get());
        std::error_code ec;
        std::filesystem::create_directories(keys, ec);
        SetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", keys.wstring().c_str());
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"cm_test_ripper_view";
        RegisterClassW(&wc);
        wnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 560, 760, nullptr, nullptr,
                              wc.hInstance, nullptr);
    }
    ~RipperApp() {
        shell::set_ripper_http({});
        if (wnd) DestroyWindow(wnd);
        SetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", nullptr);
        std::error_code ec;
        std::filesystem::remove_all(keys, ec);
        castlemist::ui::bind_app_state(nullptr);
    }
};

bool pump_until(const std::function<bool()>& done, int budget_ms) {
    const DWORD start = GetTickCount();
    while (!done()) {
        if (GetTickCount() - start > static_cast<DWORD>(budget_ms)) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            // The window is on the desktop: somebody's mouse over it turned and zoomed the view.
            if (m.message >= WM_MOUSEFIRST && m.message <= WM_MOUSELAST) continue;
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(2);
    }
    return true;
}

/// The preview's next frame, as frame() gives Game 1:1's.
std::vector<uint8_t> preview_frame(castlemist::ui::ModelSurface& s, const char* name) {
    const char* keep = std::getenv("CM_CHAR_EDITOR_SHOTS");
    const std::filesystem::path path = keep && *keep ? std::filesystem::path(keep) / (std::string(name) + ".bmp")
                                                     : std::filesystem::temp_directory_path() / (std::string(name) + "_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    InvalidateRect(s.window(), nullptr, FALSE);
    UpdateWindow(s.window());
    RECT at{};
    if (!IsWindowVisible(s.window()))
        std::printf("  hidden: own style %d, parent %p visible %d, iconic %d\n", (GetWindowLongW(s.window(), GWL_STYLE) & WS_VISIBLE) != 0,
                    static_cast<void*>(GetParent(s.window())), IsWindowVisible(GetParent(s.window())), IsIconic(GetParent(s.window())));
    CHECK(s.save_frame(path.string(), at));
    std::vector<uint8_t> bmp;
    if (FILE* fp = std::fopen(path.string().c_str(), "rb")) {
        uint8_t buf[65536];
        size_t got;
        while ((got = std::fread(buf, 1, sizeof buf, fp)) > 0) bmp.insert(bmp.end(), buf, buf + got);
        std::fclose(fp);
    }
    std::error_code ec;
    if (!(keep && *keep)) std::filesystem::remove(path, ec);
    CHECK(bmp.size() > 54);
    return bmp;
}

/// Bytes that differ between two frames of one size.
size_t changed(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    CHECK_EQ(a.size(), b.size());
    size_t n = 0;
    for (size_t i = 54; i < a.size() && i < b.size(); ++i) n += a[i] != b[i];
    return n;
}

double brightness(const std::vector<uint8_t>& a) {
    double sum = 0;
    for (size_t i = 54; i < a.size(); ++i) sum += a[i];
    return a.size() > 54 ? sum / static_cast<double>(a.size() - 54) : 0.0;
}

} // namespace

CM_TEST(char_editor_dat, the_rippers_view_page_and_its_character_on_game11) {
    Gw2Dat& dat = dat_or_skip();
    if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    ContentMap cmap(dat);
    castlemist::character::CharacterManifest shown;
    castlemist::ripper::AssemblyOptions look;
    {
        RipperApp app(dat);
        CHECK(app.wnd != nullptr);
        CHECK(shell::KeysTool::prepare(nullptr));
        {
            shell::KeysTool keys(app.wnd);
            keys.set_name("Fixture");
            keys.set_field_text(L"NOT-A-REAL-KEY-0003");
            keys.save();
        }
        shell::use_ripper_fixture(CM_TEST_DATA_DIR "/character");
        shell::RipperTool t(app.wnd);
        CHECK(t.surface() != nullptr);
        SetWindowPos(app.wnd, nullptr, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        castlemist::ui::ModelSurface& s = *t.surface();
        s.place(RECT{0, 0, 560, 760});
        s.set_grid(false);
        t.start(nullptr);
        t.select_key(0);
        t.fetch_characters();
        CHECK(pump_until([&] { return !t.busy(); }, 20000));
        const auto it = std::find(t.characters().begin(), t.characters().end(), std::string("Test Character"));
        CHECK(it != t.characters().end());
        t.select_character(static_cast<int>(it - t.characters().begin()));
        // Every change that composes again: wait for the preview it asks for.
        const auto composed = [&](const std::function<void()>& change) {
            const unsigned before = t.previews_done();
            change();
            CHECK(pump_until([&] { return t.previews_done() > before && !t.preview_busy() && !t.busy(); }, 180000));
            CHECK(s.has_model());
        };
        composed([] {});
        std::printf("  %s\n", t.preview_note().c_str());
        const auto row = [&](const std::string& name) {
            for (const auto& p : t.parts())
                if (p.name == name) return p.status;
            return std::string("-");
        };
        for (const auto& p : t.parts()) std::printf("  part %s: %s (%s)\n", p.name.c_str(), p.status.c_str(), p.reason.c_str());

        // 1. Armor: dressed, no coat, none, dressed again.
        // The rows say what the file holds: the whole body, or with "Hide body under armor" not what is covered.
        const auto why = [&](const std::string& name) {
            for (const auto& p : t.parts())
                if (p.name == name) return p.reason;
            return std::string("-");
        };
        const auto chest = [&](const std::string& kept) {
            CHECK_EQ(row("body chest"), std::string("used"));
            CHECK_EQ(why("body chest"), kept);
            t.set_hide_covered(true);
            CHECK_EQ(row("body chest"), std::string("hidden"));
            t.set_hide_covered(false);
        };
        CHECK_EQ(row("Coat"), std::string("used"));
        chest("in the file; the picture hides it under the Coat");
        const auto dressed = preview_frame(s, "t1-1-armor-on");
        composed([&] { t.set_armor_shown(2, false); });
        CHECK_EQ(row("Coat"), std::string("used"));
        CHECK_EQ(why("Coat"), std::string("in the file; taken off in the picture (View page)"));
        chest("in the file, under the Coat");
        CHECK(changed(dressed, preview_frame(s, "t1-1-coat-off")) > 1000);
        composed([&] { t.set_all_armor(false); });
        const auto bare = preview_frame(s, "t1-1-armor-off");
        CHECK(changed(dressed, bare) > 5000);
        composed([&] { t.set_all_armor(true); });
        chest("in the file; the picture hides it under the Coat");
        CHECK_EQ(changed(dressed, preview_frame(s, "t1-1-armor-on-again")), size_t{0});   // and the view stayed

        // 2. The light: swung round, brighter, darker, reset.
        pv::Light l;
        pv::set_turn(l, 100.0f);
        t.set_light(l);
        CHECK(changed(dressed, preview_frame(s, "t1-2-light-turned")) > 5000);
        l = pv::Light{};
        l.brightness = 2.0f;
        l.ambient = 1.6f;
        t.set_light(l);
        CHECK(brightness(preview_frame(s, "t1-2-light-bright")) > brightness(dressed));
        l.brightness = 0.3f;
        l.ambient = 0.4f;
        t.set_light(l);
        CHECK(brightness(preview_frame(s, "t1-2-light-dim")) < brightness(dressed));
        t.set_light(pv::Light{});
        CHECK_EQ(changed(dressed, preview_frame(s, "t1-2-light-reset")), size_t{0});

        // 3. Shader mode: the game's own shaders on every part.
        CHECK(s.shader_available());
        s.set_mode(castlemist::ui::ModelSurface::Mode::Shader);
        CHECK(s.mode() == castlemist::ui::ModelSurface::Mode::Shader);
        const auto shader = preview_frame(s, "t1-3-shader");
        CHECK(changed(dressed, shader) > 5000);
        composed([&] { t.set_all_armor(false); });
        CHECK(changed(shader, preview_frame(s, "t1-3-shader-armor-off")) > 5000);
        composed([&] { t.set_all_armor(true); });
        s.set_mode(castlemist::ui::ModelSurface::Mode::Full);

        // 3b. An outfit over the armor, in every view; without its headgear; off again.
        CHECK(t.outfits().size() >= 138);
        composed([&] { t.set_outfit(17); });
        CHECK_EQ(t.outfit(), 17u);
        CHECK_EQ(row("Coat"), std::string("used"));
        CHECK_EQ(row("Leggings"), std::string("-"));
        CHECK_EQ(why("body chest"), std::string("in the file; the picture hides it under the Coat"));
        const auto outfit = preview_frame(s, "t80-view-full");
        CHECK(changed(dressed, outfit) > 5000);
        using Mode = castlemist::ui::ModelSurface::Mode;
        for (const auto& [mode, name] : {std::pair{Mode::Plain, "t80-view-plain"}, {Mode::Wireframe, "t80-view-wire"}, {Mode::Shader, "t80-view-shader"}}) {
            s.set_mode(mode);
            CHECK(changed(outfit, preview_frame(s, name)) > 5000);
        }
        s.set_mode(Mode::Full);
        // What the exports write: the outfit in place of the armor, the weapons as they were.
        const auto slots = [&] {
            std::vector<std::string> out;
            for (const auto& p : t.dressed_manifest().pieces)
                if (p.skin_type == "Armor" && p.slot != "HelmAquatic") out.push_back(p.slot);   // the breather stays
            return out;
        };
        const std::vector<std::string> with = {"Coat", "Helm"}, without = {"Coat"};
        CHECK(slots() == with);
        CHECK(!t.dressed_manifest().pieces.back().skin_name.empty());
        composed([&] { t.show_outfit_helm(false); });
        CHECK(slots() == without);
        CHECK(changed(outfit, preview_frame(s, "t80-view-full-no-helm")) > 50);
        // Character Creation is given the armor, and the outfit apart.
        {
            size_t armor = 0;
            castlemist::character::WornOutfit handed;
            t.on_open_game11 = [&](const castlemist::character::CharacterManifest& m, const castlemist::ripper::AssemblyOptions&,
                                   const castlemist::character::WornOutfit& o) {
                handed = o;
                for (const auto& p : m.pieces) armor += p.slot == "Leggings" || p.slot == "Boots";
            };
            t.open_game11();
            CHECK_EQ(armor, size_t{2});
            CHECK_EQ(handed.id, 17u);
            CHECK(!handed.helm);
        }
        composed([&] { t.show_outfit_helm(true); });
        composed([&] { t.set_outfit(0); });
        CHECK_EQ(changed(dressed, preview_frame(s, "t80-view-off")), size_t{0});

        // 3c. Dress up: a light coat over heavy legs, a dye, saved, reset, loaded again.
        {
            shell::DressTool& d = t.dress();
            d.open();
            CHECK(pump_until([&] { return !d.rows().empty(); }, 120000));
            d.select_slot(2);
            CHECK(!d.found().empty());
            const auto pick = [&](uint32_t skin) {
                for (size_t i = 0; i < d.found().size(); ++i)
                    if (d.found()[i] < d.rows().size() && d.rows()[d.found()[i]].skin == skin) return d.pick(static_cast<int>(i));
                CHECK(false);
            };
            const auto timed = [&](const char* what, const std::function<void()>& change) {
                const DWORD start = GetTickCount();
                composed(change);
                std::printf("  %s: on show after %lu ms\n", what, GetTickCount() - start);
            };
            timed("another coat", [&] { pick(1314); });
            CHECK(d.slot_changed());
            const auto coat = preview_frame(s, "t110-coat");
            CHECK(changed(dressed, coat) > 1000);
            d.open_channel(shell::DressTool::kAllChannels);
            CHECK(d.palette().size() > 100);
            timed("a dye", [&] { d.pick_dye(5); });
            const auto dyed = preview_frame(s, "t110-dyed");
            CHECK(changed(coat, dyed) > 500);
            size_t light = 0;   // what every export is given
            for (const auto& p : t.dressed_manifest().pieces) light += p.slot == "Coat" && p.skin_id == 1314;
            CHECK_EQ(light, size_t{1});
            timed("its own color", [&] { d.own_color(); });
            CHECK_EQ(changed(coat, preview_frame(s, "t110-own-color")), size_t{0});
            composed([&] { d.pick_dye(5); });
            d.save_look("Test");
            composed([&] { d.reset_all(); });
            CHECK(!t.dress().changed());
            CHECK_EQ(changed(dressed, preview_frame(s, "t110-reset")), size_t{0});
            timed("a look", [&] { d.load_look("Test"); });
            CHECK_EQ(changed(dyed, preview_frame(s, "t110-loaded")), size_t{0});
            // Two picks at once: the last one stays.
            composed([&] { pick(694); pick(1314); });
            CHECK(pump_until([&] { return !t.preview_busy(); }, 60000));
            CHECK_EQ(d.dressed().manifest.pieces.size(), t.dressed_manifest().pieces.size());
            composed([&] { d.reset_all(); });
            CHECK_EQ(changed(dressed, preview_frame(s, "t110-reset-again")), size_t{0});
            CHECK_EQ(row("Coat"), std::string("used"));
        }

        // 5. The idle from nothing loaded, a held frame of it, kept through an armor change, then at rest.
        composed([&] { t.idle_pose(); });
        CHECK(t.pose().kind == pv::Pose::Kind::Playing);
        CHECK(!t.clips().empty());
        CHECK(t.clips()[static_cast<size_t>(t.pose().clip)].name.find("ugmidle") != std::string::npos);
        CHECK(s.playing());
        t.pause_on_frame(10);
        CHECK(t.pose().kind == pv::Pose::Kind::Paused && !s.playing());
        CHECK_EQ(t.frame(), 10);
        const auto idle = preview_frame(s, "t1-5-idle-frame-10");
        CHECK(changed(dressed, idle) > 5000);
        CHECK_EQ(changed(idle, preview_frame(s, "t1-5-idle-frame-10")), size_t{0});   // it holds
        composed([&] { t.set_armor_shown(0, false); });
        CHECK_EQ(t.frame(), 10);
        composed([&] { t.set_armor_shown(0, true); });
        CHECK_EQ(changed(idle, preview_frame(s, "t1-5-idle-frame-10-again")), size_t{0});
        // Every move of the race; one that is not the idle plays.
        composed([&] { t.set_preview_moves(true); });
        std::printf("  %zu clips\n", t.clips().size());
        CHECK(t.clips().size() > 100);
        int run = -1;
        for (size_t i = 0; i < t.clips().size() && run < 0; ++i)
            if (t.clips()[i].name.rfind("ugmrun", 0) == 0) run = static_cast<int>(i);
        CHECK(run >= 0);
        t.play_clip(run);
        CHECK(t.pose().kind == pv::Pose::Kind::Playing && s.playing());
        t.pause_on_frame(5);
        CHECK(changed(idle, preview_frame(s, "t1-5-run-frame-5")) > 5000);
        t.bind_pose();
        CHECK_EQ(changed(dressed, preview_frame(s, "t1-5-bind-pose")), size_t{0});

        // 4. What Game 1:1 is handed.
        t.on_open_game11 = [&](const castlemist::character::CharacterManifest& m, const castlemist::ripper::AssemblyOptions& o,
                                const castlemist::character::WornOutfit& outfit) {
            CHECK_EQ(outfit.id, 0u);
            shown = m;
            look = o;
        };
        t.open_game11();
        CHECK(!shown.pieces.empty());
    }

    // 4. The same character on Game 1:1, dyed as it is; then without its coat.
    Surface surface;
    surface.start();
    ce::Editor ed(dat);
    std::string err;
    std::vector<std::string> notes;
    if (!ed.load_manifest(shown, look, notes, err)) ::castlemist::test::fail(__FILE__, __LINE__, "load_manifest: " + err);
    for (const std::string& n : notes) std::printf("  left out: %s\n", n.c_str());
    for (Slot slot : {Slot::Head, Slot::Shoulders, Slot::Chest, Slot::Gloves, Slot::Legs, Slot::Boots}) {
        std::printf("  %s: %s / %s\n", castlemist::render::character::slot_label(slot), ed.note(slot).c_str(), ed.status(slot).c_str());
        CHECK(ed.equipped(slot) != 0);
    }
    bv::zoom(0.8f);
    const auto dyed = frame("t1-4-game11");
    CHECK(drawn(dyed) > 5000);
    // In an outfit picked on the View page: what its coat covers is hidden, as in the preview.
    {
        notes.clear();
        CHECK(ed.load_manifest(shown, look, notes, err, {17, true}));
        CHECK_EQ(ed.outfit(), 17u);
        bv::zoom(0.8f);
        CHECK(differ(dyed, frame("t80-game11-from-ripper")) > 5000);
        for (int i = 0; i < bv::draw_count(); ++i)
            if (bv::draw_slot(i) == bv::kBaseSlot) CHECK(bv::draw_user_hidden(i));   // the chest
        ed.remove(Slot::Outfit);   // the character's own armor is under it, dyed
        CHECK_EQ(differ(dyed, frame("t80-game11-from-ripper-off")), size_t{0});
    }
    // Its dyes: the same pieces undyed look different.
    castlemist::character::CharacterManifest plain = shown;
    for (auto& p : plain.pieces) p.dyes.clear();
    notes.clear();
    CHECK(ed.load_manifest(plain, look, notes, err));
    bv::zoom(0.8f);
    CHECK(differ(dyed, frame("t1-4-game11-undyed")) > 1000);
    int hidden = 0;
    for (int i = 0; i < bv::draw_count(); ++i) hidden += bv::draw_user_hidden(i);
    CHECK(hidden > 0);   // the body under the coat
    // The gauntlets' overlap mesh is on too, and claims the atlas rects the gloves do, not the coat's.
    const auto comp = castlemist::ripper::load_composite(dat, nullptr);
    CHECK(comp.has_value());
    const uint32_t gloves = ed.equipped(Slot::Gloves);
    uint32_t overlap = 0;
    for (const auto& race : comp->races)
        for (const auto& fd : race.file_data_entries)
            if (!overlap && fd.mesh_base == gloves) overlap = fd.mesh_overlap;
    CHECK(overlap != 0);
    const auto rects = [&](uint32_t file) {
        const auto mp = ::load_model_by_fileid(dat, file, false);
        CHECK(mp != nullptr);
        const auto tex = castlemist::ripper::build_part_preview(dat, get_by_base_id(dat, file) - 1, *mp, {});
        CHECK(tex.has_value());
        return tex->rects;
    };
    CHECK(!rects(gloves).empty());
    CHECK(rects(gloves) == rects(overlap));
    const auto slots = [] {
        std::vector<int> out;
        for (int i = 0; i < bv::draw_count(); ++i)
            if (std::find(out.begin(), out.end(), bv::draw_slot(i)) == out.end()) out.push_back(bv::draw_slot(i));
        return out.size();
    };
    const size_t with_gloves = slots();
    ed.remove(Slot::Gloves);
    CHECK_EQ(slots(), with_gloves - 2);   // both meshes come off
    hidden = 0;                           // the hands are back already
    for (int i = 0; i < bv::draw_count(); ++i) hidden += bv::draw_user_hidden(i);
    ed.remove(Slot::Chest);
    int still = 0;
    for (int i = 0; i < bv::draw_count(); ++i) still += bv::draw_user_hidden(i);
    CHECK_EQ(still, hidden);
    CHECK(ed.equipped(Slot::Chest) != 0);   // the underwear is back on, and stands in for the chest too
    ed.remove(Slot::Chest);
    still = 0;
    for (int i = 0; i < bv::draw_count(); ++i) still += bv::draw_user_hidden(i);
    CHECK(still < hidden);
    CHECK_EQ(ed.equipped(Slot::Chest), 0u);  // and off when asked again
}

namespace {

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

/// The head of @p model close up, its blend shapes at @p values, kept as <name>.bmp.
void face_shot(castlemist::ui::ModelSurface& close, const ModelPreview& model, const castlemist::ripper::FaceRig& rig, const std::map<std::string, float>& values,
               const std::string& name) {
    auto m = std::make_shared<ModelPreview>(model);
    float head[3] = {0, 0, 0};
    for (const ModelJoint& j : m->joints)
        if (j.name == "bone:Head") std::copy_n(j.pos, 3, head);
    for (ModelMeshCPU& mesh : m->meshes) {   // only what is near the head: the camera frames all it is given
        std::vector<uint32_t> keep;
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
            if (mesh.vertices[mesh.indices[i]].pz < head[2] + 4.0f) keep.insert(keep.end(), &mesh.indices[i], &mesh.indices[i] + 3);
        mesh.indices = std::move(keep);
        mesh.lodIndices.clear();
        std::vector<bool> used(mesh.vertices.size(), false);
        for (const uint32_t i : mesh.indices) used[i] = true;
        for (size_t v = 0; v < used.size(); ++v)
            if (!used[v]) mesh.vertices[v].px = head[0], mesh.vertices[v].py = head[1], mesh.vertices[v].pz = head[2];
    }
    std::copy_n(head, 3, m->center);
    m->radius = 0.0f;
    castlemist::ui::fit_model_bounds(*m);
    close.set_model(m);
    std::vector<castlemist::ui::ModelSurface::MeshVertices> meshes;
    for (size_t i = 0; i < m->meshes.size(); ++i) {
        const std::vector<float> w = castlemist::ripper::face_morph_weights(m->meshes[i], rig, values);
        meshes.push_back({i, shaped_vertices(m->meshes[i], &w)});
    }
    CHECK(close.update_vertices(meshes));
    preview_frame(close, name.c_str());
}

} // namespace

// The game's face sliders in Game 1:1: each end draws another face, Reset draws the first one
// again, another face keeps the settings, and the exports are given them.
CM_TEST(char_editor_dat, the_face_sliders_show_in_the_game_view) {
    Gw2Dat& dat = dat_or_skip();
    Surface surface;
    surface.start();
    ce::Editor ed(dat);
    const auto comp = castlemist::ripper::load_composite(dat);
    CHECK(comp.has_value());
    const std::vector<std::string> races = ed.races();
    const std::pair<const char*, std::vector<std::string>> all[] = {
        {"HumanFemale", {"Eye Angle", "Nose Length", "Jaw Width", "Lower Jaw", "Head Size"}},
        {"AsuraFemale", {"Ear Length", "Eye Size", "Jaw Width", "Nose Placement", "Head Size"}},
        {"CharrMale", {"Horn Length", "Ear Length", "Tilt of Muzzle", "Eye Size", "Head Size"}},
        {"NornMale", {"Chin Length", "Nose Width at Base", "Jaw Width", "Mouth Width", "Head Size"}},
        {"SylvariMale", {"Ear Length", "Ear Tips", "Nose Length", "Jaw Width", "Head Size"}}};
    for (const auto& [name, shown] : all) {
        const auto at = std::find(races.begin(), races.end(), name);
        CHECK(at != races.end());
        std::string err;
        if (!ed.set_race(static_cast<int>(at - races.begin()), err)) ::castlemist::test::fail(__FILE__, __LINE__, err);
        const castlemist::face::SliderSet* set = ed.face_sliders();
        CHECK(set != nullptr);
        if (!set) continue;
        ed.set_clip(-1);
        const auto bones = load_model_by_fileid(dat, comp->race(name)->skeleton_file, false);
        CHECK(bones != nullptr);
        for (const ModelJoint& j : bones->joints)   // the head fills the picture
            if (j.name == "bone:Head") bv::set_character_bounds(j.pos, std::string(name) == "CharrMale" ? 9.0f : 6.0f);
        bv::orbit(0.5f, 0.0f);
        const std::string stem = std::string("t123-") + name + "-";
        const auto first = frame((stem + "middle").c_str());
        CHECK(drawn(first) > 5000);
        // The ears and horns are there: their sliders would do nothing else (asura had none).
        std::vector<bool> hidden;
        for (int i = 0; i < bv::draw_count(); ++i) {
            hidden.push_back(bv::draw_user_hidden(i));
            bv::set_draw_user_hidden(i, bv::draw_slot(i) != bv::kBaseSlot + 4);
        }
        CHECK(drawn(frame("t123-other-ears")) > 500);
        for (int i = 0; i < bv::draw_count(); ++i) bv::set_draw_user_hidden(i, hidden[(size_t)i]);
        CHECK(differ(first, frame("t123-other-back")) <= 4);
        int noise = 0;   // the same picture, nothing changed
        for (int i = 0; i < 40; ++i) noise = std::max(noise, differ(first, frame("t123-other-back")));
        std::printf("  %s: %d pixels differ with nothing changed\n", name, noise);
        int back = 0;
        for (const castlemist::face::Slider& s : set->sliders) {
            const bool keep = std::find(shown.begin(), shown.end(), s.name) != shown.end();
            for (const float end : {0.0f, 1.0f}) {
                ed.set_face_slider(s.name, end);
                CHECK_EQ(ed.face_slider(s.name), end);
                const auto now = frame(((keep ? stem + s.name : std::string("t123-other")) + (end > 0 ? "-high" : "-low")).c_str());
                std::printf("  %s %s at %g: %d pixels\n", name, s.name.c_str(), end, differ(first, now));
                // Asura jaws only grow, from the middle too: every end differs from the middle.
                CHECK(differ(first, now) > 20);
            }
            CHECK(ed.face_slider_works(s));
            ed.reset_face();
            back = std::max(back, differ(first, frame("t123-other-back")));
        }
        std::printf("  %s: %d pixels differ after a reset\n", name, back);
        CHECK(back <= 4);   // a slider at its end moves hundreds
        // The settings go with the character: to another face, and to the exports.
        ed.set_face_slider("Head Size", 0.0f);
        const auto small = frame("t123-other-small");
        CHECK(ed.step(Slot::Face, 1, err));
        const auto other = frame("t123-other-face");
        CHECK(differ(small, other) > 0);
        CHECK_EQ(ed.face_slider("Head Size"), 0.0f);
        castlemist::character::CharacterManifest manifest;
        castlemist::ripper::AssemblyOptions look;
        ed.composed(manifest, look);
        CHECK_EQ(look.face_sliders.at("Head Size"), 0.0f);
        CHECK_EQ(look.face_sliders.size(), size_t{1});
        CHECK(look.face_morphs);
        // A look with an older name: the same slider, and what the race does not have is said.
        look.face_sliders = {{"Eye Openness", 1.0f}, {"Cheeks", 1.0f}, {"Iris Size", 0.0f}};
        std::vector<std::string> notes;
        if (!ed.load_manifest(manifest, look, notes, err)) ::castlemist::test::fail(__FILE__, __LINE__, err);
        CHECK_EQ(ed.face_slider("Iris Size"), 0.0f);
        const bool cheeks = std::string(name) == "HumanFemale" || std::string(name) == "AsuraFemale";
        CHECK_EQ(std::count(notes.begin(), notes.end(), "the face setting Cheeks"), cheeks ? 0 : 1);
        ed.reset_face();
    }
    // A named character's face: no slider moves it, and each one says so.
    const auto man = std::find(races.begin(), races.end(), "HumanMale");
    CHECK(man != races.end());
    std::string err;
    if (!ed.set_race(static_cast<int>(man - races.begin()), err)) ::castlemist::test::fail(__FILE__, __LINE__, err);
    castlemist::character::CharacterManifest manifest;
    castlemist::ripper::AssemblyOptions look;
    ed.composed(manifest, look);
    look.face = 5;
    std::vector<std::string> notes;
    if (!ed.load_manifest(manifest, look, notes, err)) ::castlemist::test::fail(__FILE__, __LINE__, err);
    CHECK(ed.face_sliders() != nullptr);
    if (!ed.face_sliders()) return;
    ed.set_clip(-1);
    const auto rest = frame("t123-other-named");
    for (const castlemist::face::Slider& s : ed.face_sliders()->sliders) {
        CHECK(!ed.face_slider_works(s));
        ed.set_face_slider(s.name, 1.0f);
    }
    CHECK(differ(rest, frame("t123-other-named")) <= 4);
}

CM_TEST(char_editor_dat, every_look_choice_shows_in_the_preview_and_in_the_file) {
    Gw2Dat& dat = dat_or_skip();
    if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    ContentMap cmap(dat);
    RipperApp app(dat);
    CHECK(app.wnd != nullptr);
    CHECK(shell::KeysTool::prepare(nullptr));
    const std::filesystem::path glb = app.keys / "look.glb";
    SetWindowPos(app.wnd, nullptr, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    for (const auto& [race, gender] : {std::pair{"Human", "Male"}, {"Sylvari", "Female"}}) {
        using T = shell::RipperTool;
        const bool sylvari = std::string(race) == "Sylvari";
        std::printf("  ---- %s %s\n", race, gender);
        T t(app.wnd);
        CHECK(t.surface() != nullptr);
        castlemist::ui::ModelSurface& s = *t.surface();
        s.place(RECT{0, 0, 560, 760});
        s.set_grid(false);
        const auto composed = [&](const std::function<void()>& change) {
            const unsigned before = t.previews_done();
            change();
            CHECK(pump_until([&] { return t.previews_done() > before && !t.preview_busy() && !t.busy() && !t.options_pending() && !t.face_busy(); },
                             180000));
            CHECK(s.has_model());
        };
        castlemist::character::FetchResult r;
        r.manifest.name = std::string("Look ") + race;
        r.manifest.race = race;
        r.manifest.gender = gender;
        composed([&] { t.show_character(r); });
        CHECK(pump_until([&] { return t.physiques().size() > 1; }, 60000));
        std::printf("  %s\n", t.preview_note().c_str());

        const auto exported = [&] {
            const auto rep = castlemist::ripper::assemble_character(r.manifest, dat.file_info.file_path, glb.string(), t.assembly_options(false));
            CHECK(rep.ok);
            std::ifstream f(glb, std::ios::binary);
            return std::vector<char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        };
        const auto look_now = [&] { return preview_frame(s, "t16-tmp"); };
        auto picture = look_now();
        auto file = exported();
        CHECK(file == exported());   // the same look, the same bytes
        // One choice after another, each against the look before it.
        const auto step = [&](const std::string& what, bool works) {
            const auto now = look_now();
            const auto written = exported();
            const size_t pixels = changed(picture, now);
            const bool other = written != file;
            std::printf("  %-20s preview: %7zu bytes differ, file: %s\n", what.c_str(), pixels, other ? "changes" : "the same");
            CHECK_EQ(pixels > 0, works);
            CHECK_EQ(other, works);
            picture = now;
            file = written;
        };
        const auto pick = [&](int tab, int option, const char* what) {
            t.set_look_tab(tab);
            CHECK(pump_until([&] { return t.options() && !t.options_pending(); }, 180000));
            if (option >= static_cast<int>(t.options()->size())) {
                std::printf("  %-20s none for this race\n", what);
                return;
            }
            composed([&] { t.pick_option(option); });
            step(what, true);
        };
        const auto colour = [&](int which, const char* what, bool works = true) {
            t.open_palette(which);
            CHECK(t.palette().size() > 3);
            composed([&] { t.pick_colour(static_cast<int>(t.palette().size()) / 2); });
            step(what, works);
        };
        CHECK(!t.glow_note().empty());   // no glow colour: the slider says why it does nothing
        pick(0, 8, "Face");   // one the creator offers: the sliders do nothing on a named character's
        pick(1, 3, "Hair");
        pick(2, 1, "Ears");
        colour(0, "Skin colour");
        colour(1, "Hair colour");
        // The second hair colour: only styles with a second dyed part take it (a sylvari's is its first).
        t.open_palette(2);
        composed([&] { t.pick_colour(static_cast<int>(t.palette().size()) / 3); });
        {
            const auto now = look_now();
            const auto written = exported();
            std::printf("  %-20s preview: %7zu bytes differ, file: %s\n", "Hair 2 colour", changed(picture, now), written != file ? "changes" : "the same");
            if (changed(picture, now) > 0) CHECK(written != file);
            picture = now;
            file = written;
        }
        colour(3, "Eye colour");
        pick(T::kPatternTab, 0, "Pattern");
        colour(4, "Pattern colour");
        if (sylvari) {
            colour(5, "Glow colour");
            CHECK_EQ(t.glow_note(), std::string());
        } else {
            CHECK_EQ(t.glow_note(), std::string("Only sylvari glow."));
        }
        composed([&] { t.set_glow(30); });
        step("Glow intensity", sylvari);
        composed([&] { t.set_physique(3); });
        step("Physique", true);
        pick(T::kBeardTab, 2, "Beard");

        // The face-detail sliders: each drawn at once, with nothing composed again.
        t.set_look_tab(T::kFaceDetailsTab);
        const unsigned previews = t.previews_done();
        const auto rows = t.face_sliders();
        double call = 0, until_drawn = 0;
        const auto posed = [&](int i, int percent) {
            const unsigned before = t.faces_posed();
            const auto t0 = std::chrono::steady_clock::now();
            t.set_face_slider(i, percent, false);
            call = std::max(call, ms_since(t0));
            CHECK(pump_until([&] { return t.faces_posed() > before && !t.face_busy(); }, 20000));
            UpdateWindow(s.window());
            until_drawn = std::max(until_drawn, ms_since(t0));
        };
        const auto middle = picture;
        const auto middle_file = file;
        for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
            const auto& row = rows[static_cast<size_t>(i)];
            posed(i, 100);
            step(row.name, row.note.empty());   // one that does nothing says so
            if (!row.note.empty()) std::printf("    says: %s\n", row.note.c_str());
            posed(i, 50);
            CHECK_EQ(changed(middle, look_now()), size_t{0});   // and back
            picture = middle;
            file = middle_file;
        }
        std::printf("  a slider step: %.2f ms in the call, %.2f ms until drawn (the slowest of %zu)\n", call, until_drawn, rows.size() * 2);
        CHECK_EQ(t.previews_done(), previews);
        CHECK(t.look_dirty());

        // A fast drag: steps come quicker than they are drawn, and the last one is what stays,
        // the same picture as composing the character with it.
        const auto index = [&](const char* name) {
            for (size_t i = 0; i < rows.size(); ++i)
                if (rows[i].name == name) return static_cast<int>(i);
            return -1;
        };
        const auto same_as_composed = [&](const char* where) {
            CHECK(pump_until([&] { return !t.face_busy(); }, 20000));
            const auto dragged = look_now();
            composed([&] { t.set_preview_weapons(!t.preview_weapons()); });   // it has none: the same character
            const size_t off = changed(dragged, look_now());
            std::printf("  %s: %zu bytes off the composed one\n", where, off);
            CHECK_EQ(off, size_t{0});
            CHECK(changed(middle, dragged) > 0);
        };
        const unsigned before = t.faces_posed();
        for (int p = 50; p <= 95; ++p) t.set_face_slider(index("Jaw Width"), p, p == 95);
        CHECK(pump_until([&] { return !t.face_busy(); }, 20000));
        CHECK(t.faces_posed() - before < 45);   // steps were skipped, not queued
        CHECK_EQ(t.face_sliders()[static_cast<size_t>(index("Jaw Width"))].percent, 95);
        same_as_composed("a fast drag");

        // A slider moved while the character is being composed: the composed one takes it.
        composed([&] {
            t.set_preview_weapons(!t.preview_weapons());
            t.set_face_slider(index("Jaw Width"), 10);
            t.set_face_slider(index("Nose Length"), 100);
        });
        same_as_composed("moved while composing");

        // Shader mode and a held frame of a clip show them too.
        s.set_mode(castlemist::ui::ModelSurface::Mode::Shader);
        CHECK(s.mode() == castlemist::ui::ModelSurface::Mode::Shader);
        auto was = look_now();
        posed(index("Head Size"), 90);
        CHECK(changed(was, look_now()) > 0);
        s.set_mode(castlemist::ui::ModelSurface::Mode::Full);
        composed([&] { t.idle_pose(); });
        t.pause_on_frame(10);
        was = look_now();
        posed(index("Head Size"), 20);
        CHECK(changed(was, look_now()) > 0);
        CHECK_EQ(t.frame(), 10);
        same_as_composed("on a held frame");

        // Pictures for a person: the head as it is, and with some sliders at their ends.
        if (const char* keep = std::getenv("CM_CHAR_EDITOR_SHOTS"); keep && *keep) {
            t.surface()->hide();
            const auto close = castlemist::ui::ModelSurface::create(app.wnd);
            CHECK(close != nullptr);
            close->place(RECT{0, 0, 560, 560});
            close->set_grid(false);
            const std::string stem = std::string("t16-") + race + "-";
            const auto comp = castlemist::ripper::load_composite(dat);
            CHECK(comp.has_value());
            const auto rig = castlemist::ripper::load_face_rig(dat, *comp->race(std::string(race) + gender), 4);
            CHECK(rig != nullptr);
            face_shot(*close, *s.model(), *rig, {}, stem + "0-before");
            for (const auto& row : rows) {
                std::string file_name = row.name;
                std::replace(file_name.begin(), file_name.end(), ' ', '-');
                face_shot(*close, *s.model(), *rig, {{row.name, 1.0f}}, stem + file_name + "-100");
                face_shot(*close, *s.model(), *rig, {{row.name, 0.0f}}, stem + file_name + "-0");
            }
        }
    }
}

// Alita's black cape (skin 10084, 2026-12-21): its texture is a red dye master with four dyes of its own, the API names
// none of them, and its cloth has no tangents in the file. Both previews and the exports start from what is checked here.
CM_TEST(char_editor_dat, a_cape_with_no_dyes_chosen_wears_its_own) {
    Gw2Dat& dat = dat_or_skip();
    ContentMap cmap(dat);
    namespace ch = castlemist::character;
    ch::CharacterManifest m;
    m.name = "Cape";
    m.race = "Norn";
    m.gender = "Female";
    ch::ManifestPiece back;
    back.slot = "Backpack";
    back.skin_id = 10084;
    back.status = ch::PieceStatus::Ok;
    back.file_ids = castlemist::cmap::resolve_all(castlemist::cmap::CONTENT_TYPE_SKIN, back.skin_id);
    if (back.file_ids.empty()) SKIP_NO_DATA("skin 10084 is not in this Gw2.dat");
    m.pieces = {back};
    ch::CharacterManifest dyed = m;
    ch::add_back_dyes(dyed, ch::CmapAssetLookup{});
    const std::vector<ch::ManifestDye>& dyes = dyed.pieces[0].dyes;
    CHECK_EQ(dyes.size(), size_t{4});
    if (dyes.size() == 4) {
        CHECK_EQ(dyes[0].color_id, 137u);
        CHECK_EQ(dyes[0].material, std::string("cloth"));
        CHECK(dyes[0].shift && std::abs(dyes[0].shift->hue - 180.0f) < 0.5f);
    }
    // Backs that take no dye: nothing to add.
    CHECK(castlemist::cmap::back_dyes(8184).empty());
    CHECK(castlemist::cmap::back_dyes(5544).empty());

    castlemist::ripper::AssemblyOptions opt;
    opt.weapons = castlemist::ripper::WeaponPlacement::None;
    opt.game_materials = true;
    ModelPreview model;
    castlemist::ripper::assemble_character_model(dyed, dat.file_info.file_path, model, opt);
    int cloth = 0, no_frame = 0;
    for (const ModelMeshCPU& mesh : model.meshes) {
        if (mesh.meshName != "Backpack") continue;
        ++cloth;
        for (const GVertex& v : mesh.vertices)
            no_frame += std::abs(v.tx) + std::abs(v.ty) + std::abs(v.tz) < 1e-6f ||
                        std::abs(v.bx) + std::abs(v.by) + std::abs(v.bz) < 1e-6f;
        const ModelTextureCPU& t = model.textures[(size_t)model.materials[mesh.materialIndex].diffuseTex];
        uint64_t sum[3] = {};
        for (size_t i = 0; i + 3 < t.rgba.size(); i += 4)
            for (size_t c = 0; c < 3; ++c) sum[c] += t.rgba[i + c];
        CHECK(sum[1] > sum[0] && sum[2] > sum[0]);   // teal; the master is red
    }
    CHECK_EQ(cloth, 2);      // the brooch and the hanging cloth
    CHECK_EQ(no_frame, 0);   // normalize(0) is NaN, and NaN is black

    // Game 1:1, by skin id: nothing of the red master is left on the wings of 10079.
    Surface surface;
    surface.start();
    ce::Editor ed(dat);
    std::string err;
    const int norn = race_named(ed, "NornFemale");
    CHECK(norn >= 0);
    if (!ed.set_race(norn, err)) ::castlemist::test::fail(__FILE__, __LINE__, "set_race: " + err);
    ed.set_clip(-1);
    bv::orbit(3.14159f, 0.0f);
    const auto red = [](const std::vector<uint8_t>& f) {
        int n = 0;
        for (size_t i = 54; i + 3 < f.size(); i += 4) n += f[i + 2] > 180 && f[i] < 60 && f[i + 1] < 60;
        return n;
    };
    const auto bare = frame("t15_bare");
    ce::SlotRequest wings;
    wings.kind = SourceKind::Skin;
    wings.text = "10079";
    if (!ed.apply(Slot::Back, wings, err)) ::castlemist::test::fail(__FILE__, __LINE__, "wings: " + err);
    const auto worn = frame("t15_wings");
    CHECK(differ(bare, worn) > 300);
    CHECK(red(worn) < red(bare) + 50);
}

namespace {

/// A character for the pictures: armor skins by id, as the API names them.
castlemist::character::CharacterManifest dressed_as(const char* name, const char* race, const char* gender,
                                                    const std::vector<std::pair<const char*, uint32_t>>& armor,
                                                    const char* weight, uint32_t back) {
    namespace ch = castlemist::character;
    ch::CharacterManifest m;
    m.name = name;
    m.race = race;
    m.gender = gender;
    for (const auto& [slot, skin] : armor) {
        ch::ManifestPiece p;
        p.slot = slot;
        p.skin_id = skin;
        p.skin_type = "Armor";
        p.weight_class = weight;
        p.skin_token = castlemist::cmap::skin_token(skin);
        p.file_ids = castlemist::cmap::resolve_all(castlemist::cmap::CONTENT_TYPE_SKIN, skin);
        p.status = ch::PieceStatus::Ok;
        m.pieces.push_back(p);
    }
    if (back) {
        ch::ManifestPiece p;
        p.slot = "Backpack";
        p.skin_id = back;
        p.status = ch::PieceStatus::Ok;
        p.file_ids = castlemist::cmap::resolve_all(castlemist::cmap::CONTENT_TYPE_SKIN, back);
        m.pieces.push_back(p);
        ch::add_back_dyes(m, ch::CmapAssetLookup{});
    }
    return m;
}

const std::vector<std::pair<const char*, uint32_t>> kDraconic = {
    {"Coat", 131}, {"Leggings", 132}, {"Shoulders", 138}, {"Boots", 140}, {"Helm", 152}, {"Gloves", 246}};
const std::vector<std::pair<const char*, uint32_t>> kHolographic = {
    {"Coat", 517}, {"Leggings", 512}, {"Shoulders", 9472}, {"Boots", 10875}, {"Helm", 8826}, {"Gloves", 10026}};
const std::vector<std::pair<const char*, uint32_t>> kBarbaric = {
    {"Leggings", 197}, {"Coat", 199}, {"Shoulders", 206}, {"Boots", 232}, {"Gloves", 245}};

/// What every mesh of the assembled character is drawn with.
void print_materials(const ModelPreview& m) {
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        const ModelMeshCPU& mesh = m.meshes[i];
        const ModelMaterialCPU& mat = m.materials[mesh.materialIndex];
        std::printf("  mesh %2zu %-18s mat %u '%s' amat %u fx %d diff %d uv %d nrm %d emis %d mr %d atlasUv %d metal %.2f%s\n", i,
                    mesh.meshName.c_str(), mesh.materialIndex, mat.materialName.c_str(), mat.materialFile, mat.isEffect,
                    mat.diffuseTex, mat.diffuseUv, mat.normalTex, mat.emissiveTex, mat.metalRoughTex, mat.atlasDiffuseUv,
                    mat.metallic, mesh.uvDiscarded ? " (covered)" : "");
        if (mat.materialFile && std::getenv("CM_CHAR_EDITOR_SHOTS")) {
            for (const auto& [name, v] : mat.namedConstantVectors)
                std::printf("      %s = %.3f %.3f %.3f %.3f\n", name.c_str(), v[0], v[1], v[2], v[3]);
            for (const auto& ex : mat.extraTextures)
                std::printf("      texture '%s' %d uv %d file %u\n", ex.role.c_str(), ex.texIndex, ex.uvIndex, ex.fileId);
        }
    }
}

} // namespace

// Every preview mode of the same characters, from the front and from behind. The pictures are for a
// person (CM_CHAR_EDITOR_SHOTS); CM_CHAR_EDITOR_MANIFESTS=<a.json;b.json> adds characters saved by
// `gw2dat_cli character --out` (m0, m1, ...), and a name in that list ("m0;holo") keeps only the named ones.
CM_TEST(char_editor_dat, characters_in_every_preview_mode) {
    const char* keep_shots = std::getenv("CM_CHAR_EDITOR_SHOTS");
    if (!keep_shots || !*keep_shots) SKIP_OPT_IN("a picture maker: set CM_CHAR_EDITOR_SHOTS=<folder>");
    Gw2Dat& dat = dat_or_skip();
    if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    ContentMap cmap(dat);
    namespace ch = castlemist::character;
    using T = shell::RipperTool;
    struct Shown {
        std::string stem;
        ch::CharacterManifest manifest;
        castlemist::ripper::AssemblyOptions look;
        bool beard = false, details = false;
    };
    std::vector<Shown> all;
    std::vector<std::string> only;
    if (const char* chosen = std::getenv("CM_CHAR_EDITOR_MANIFESTS"); chosen && *chosen) {
        std::stringstream list(chosen);
        for (std::string path; std::getline(list, path, ';');) {
            if (path.find(".json") == std::string::npos) {
                only.push_back(path);
                continue;
            }
            std::ifstream f(path);
            all.push_back({"m" + std::to_string(all.size()), ch::manifest_from_json(nlohmann::json::parse(f)), {}, false, false});
        }
    }
    all.push_back({"holo", dressed_as("Holo", "Sylvari", "Female", kHolographic, "Heavy", 0), {}, false, false});
    all.push_back({"norn", dressed_as("Cape", "Norn", "Female", {}, "Heavy", 10084), {}, false, true});
    all.push_back({"human", dressed_as("Gold", "Human", "Male", kDraconic, "Heavy", 0), {}, true, true});
    all.push_back({"human-bare", dressed_as("Bare", "Human", "Male", {}, "Heavy", 0), {}, true, true});
    all.push_back({"charr", dressed_as("Charr", "Charr", "Male", kBarbaric, "Heavy", 0), {}, false, true});
    if (!only.empty()) std::erase_if(all, [&](const Shown& c) { return std::find(only.begin(), only.end(), c.stem) == only.end(); });
    {
        RipperApp app(dat);
        CHECK(app.wnd != nullptr);
        CHECK(shell::KeysTool::prepare(nullptr));
        SetWindowPos(app.wnd, nullptr, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        for (Shown& c : all) {
            std::printf("  ---- %s\n", c.stem.c_str());
            T t(app.wnd);
            CHECK(t.surface() != nullptr);
            castlemist::ui::ModelSurface& s = *t.surface();
            s.place(RECT{0, 0, 560, 760});
            s.set_grid(false);
            const auto composed = [&](const std::function<void()>& change) {
                const unsigned before = t.previews_done();
                change();
                CHECK(pump_until([&] { return t.previews_done() > before && !t.preview_busy() && !t.busy() && !t.options_pending() && !t.face_busy(); },
                                 180000));
                CHECK(s.has_model());
            };
            ch::FetchResult r;
            r.manifest = c.manifest;
            composed([&] { t.show_character(r); });
            CHECK(pump_until([&] { return t.physiques().size() > 1; }, 60000));
            const auto pick = [&](int tab, int option) {
                t.set_look_tab(tab);
                CHECK(pump_until([&] { return t.options() && !t.options_pending(); }, 180000));
                if (option < static_cast<int>(t.options()->size())) composed([&] { t.pick_option(option); });
            };
            if (c.beard) pick(T::kBeardTab, 2);
            if (c.details) {
                pick(T::kPatternTab, 1);
                t.open_palette(3);
                composed([&] { t.pick_colour(static_cast<int>(t.palette().size()) / 2); });
                composed([&] { t.set_physique(3); });
                t.set_look_tab(T::kFaceDetailsTab);
                t.set_face_slider(0, 100, true);
                CHECK(pump_until([&] { return !t.face_busy(); }, 20000));
            }
            std::printf("  %s\n", t.preview_note().c_str());
            print_materials(*s.model());
            using Mode = castlemist::ui::ModelSurface::Mode;
            for (const auto& [mode, name] : {std::pair{Mode::Full, "full"}, {Mode::Plain, "plain"}, {Mode::Shader, "shader"}}) {
                s.set_mode(mode);
                CHECK(s.mode() == mode);
                CHECK(brightness(preview_frame(s, ("t40-" + c.stem + "-" + name).c_str())) > 0);
            }
            s.set_mode(Mode::Full);
            t.on_open_game11 = [&](const ch::CharacterManifest& m, const castlemist::ripper::AssemblyOptions& o, const ch::WornOutfit&) {
                c.manifest = m;
                c.look = o;
            };
            t.open_game11();
        }
    }
    Surface surface;
    surface.start();
    ce::Editor ed(dat);
    for (const Shown& c : all) {
        std::string err;
        std::vector<std::string> notes;
        if (!ed.load_manifest(c.manifest, c.look, notes, err)) ::castlemist::test::fail(__FILE__, __LINE__, "load_manifest: " + err);
        for (const std::string& n : notes) std::printf("  %s left out: %s\n", c.stem.c_str(), n.c_str());
        ed.set_clip(-1);
        bv::zoom(0.8f);
        const auto front = frame(("t40-" + c.stem + "-game").c_str());
        CHECK(drawn(front) > 5000);
        bv::orbit(3.14159f, 0.0f);
        frame(("t40-" + c.stem + "-game-back").c_str());
        bv::orbit(-3.14159f, 0.0f);
    }
}

// Game 1:1 shows what the Ripper's preview does: a cape with its cloth on the body, the beard, the
// skin pattern, the eye colour, the body type and the face settings, and no hair under a closed helm.
CM_TEST(char_editor_dat, a_ripped_character_is_whole_on_game_1_1) {
    Gw2Dat& dat = dat_or_skip();
    if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    ContentMap cmap(dat);
    using castlemist::ripper::AssemblyOptions;
    Surface surface;
    surface.start();
    ce::Editor ed(dat);
    const auto show = [&](const castlemist::character::CharacterManifest& m, const AssemblyOptions& look, const char* shot) {
        std::string err;
        std::vector<std::string> notes;
        if (!ed.load_manifest(m, look, notes, err)) ::castlemist::test::fail(__FILE__, __LINE__, "load_manifest: " + err);
        for (const std::string& n : notes) std::printf("  %s left out: %s\n", shot, n.c_str());
        CHECK_EQ(notes.size(), size_t{0});
        bv::zoom(0.8f);
        return frame(shot);
    };
    const auto norn = dressed_as("Cape", "Norn", "Female", {}, "Heavy", 10084);
    const auto caped = show(norn, {}, "t40-test-cape");
    bool back = false;
    for (const bv::PartInfo& p : bv::equipped_parts())
        if (p.slot == static_cast<int>(Slot::Back)) {
            back = true;
            CHECK(p.socket.empty());         // on the body, not hung from the holster
            CHECK_EQ(p.skinned, 2);          // the brooches and the cloth
        }
    CHECK(back);
    AssemblyOptions tattoos;   // humans have none
    tattoos.pattern = 1;
    CHECK(differ(caped, show(norn, tattoos, "t40-test-pattern")) > 100);
    show(norn, {}, "t40-test-cape");
    ed.remove(Slot::Back);
    CHECK(differ(caped, frame("t40-test-no-cape")) > 1000);

    const auto human = dressed_as("Bare", "Human", "Male", {}, "Heavy", 0);
    const AssemblyOptions plain;
    const auto bare = show(human, plain, "t40-test-plain");
    const auto changes = [&](const char* what, const std::function<void(AssemblyOptions&)>& set) {
        AssemblyOptions look = plain;
        set(look);
        const size_t n = differ(bare, show(human, look, what));
        std::printf("  %s: %zu pixels\n", what, n);
        return n;
    };
    CHECK_EQ(changes("t40-test-same", [](AssemblyOptions&) {}), size_t{0});
    CHECK(changes("t40-test-beard", [](AssemblyOptions& o) { o.beard = 2; }) > 20);
    CHECK(changes("t40-test-body", [](AssemblyOptions& o) { o.physique = 3; }) > 1000);
    CHECK(changes("t40-test-eyes", [](AssemblyOptions& o) {
              castlemist::character::DyeShift red;
              red.hue = 180;
              red.saturation = 2;
              o.eye_tint = red;
          }) > 2);

    // Hair under a helm that hides it, and back when the helm comes off.
    AssemblyOptions hair;
    hair.hair = 1;
    show(dressed_as("Helm", "Human", "Male", kDraconic, "Heavy", 0), hair, "t40-test-helm");
    const auto hair_draws = [] {
        std::pair<int, int> n;   // all, hidden
        for (int i = 0; i < bv::draw_count(); ++i)
            if (bv::draw_slot(i) == static_cast<int>(Slot::Hair)) ++n.first, n.second += bv::draw_user_hidden(i);
        return n;
    };
    // The strands only: the scalp shows where the helm leaves the head open.
    std::printf("  under the helm: %d of %d hair meshes hidden\n", hair_draws().second, hair_draws().first);
    CHECK(hair_draws().second > 0);
    CHECK(hair_draws().second < hair_draws().first);
    // The user's own choice stays, whatever the helm does.
    int strand = -1, scalp = -1;
    for (int i = 0; i < bv::draw_count(); ++i)
        if (bv::draw_slot(i) == static_cast<int>(Slot::Hair)) (bv::draw_user_hidden(i) ? strand : scalp) = i;
    const std::string strand_label = bv::draw_label(strand), scalp_label = bv::draw_label(scalp);
    const auto hidden = [&](const std::string& label) {
        for (int i = 0; i < bv::draw_count(); ++i)
            if (bv::draw_label(i) == label) return ed.draw_hidden(i);
        return false;
    };
    ed.hide_draw(scalp, true);
    ed.remove(Slot::Head);
    CHECK(hidden(scalp_label));
    CHECK_FALSE(hidden(strand_label));
    ed.show_all_draws();
    CHECK_EQ(hair_draws().second, 0);
    for (int i = 0; i < bv::draw_count(); ++i)
        if (bv::draw_label(i) == strand_label) ed.hide_draw(i, true);
    const uint32_t helm = [&] {
        for (uint32_t m : ed.wardrobe(Slot::Head)) {   // any helm that hides hair
            castlemist::ui::char_editor::SlotRequest rq;
            rq.kind = SourceKind::ModelFile;
            rq.text = std::to_string(m);
            const int before = hair_draws().second;
            if (std::string no; ed.apply(Slot::Head, rq, no) && hair_draws().second > before) return m;
        }
        return 0u;
    }();
    std::printf("  a helm over hair hidden by hand: %u\n", helm);
    ed.remove(Slot::Head);
    CHECK(hidden(strand_label));          // hidden by hand before the helm: still hidden
    CHECK(hair_draws().second < hair_draws().first);
}

// The wardrobe on the real archive: what each slot lists can be worn, and the icons come in on
// the worker, no more of them kept than the limit.
CM_TEST(char_editor_dat, the_wardrobe_lists_what_the_race_can_wear) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    ce::Editor ed(dat);
    std::string err;
    ce::CharWardrobe w(dat);
    CHECK(w.state() == ce::CharWardrobe::State::NoRace);
    const auto listed = [&] {
        return w.state() == ce::CharWardrobe::State::Ready || w.state() == ce::CharWardrobe::State::NoNames;
    };
    CHECK(ed.set_race(race_named(ed, "CharrFemale"), err));
    w.load(ed);
    CHECK(pump_until(listed, 60000));
    CHECK(w.rows().size() > 9000);
    for (Slot slot : {Slot::MainHand, Slot::OffHand, Slot::Shield, Slot::Back, Slot::Head, Slot::Shoulders, Slot::Chest,
                      Slot::Gloves, Slot::Legs, Slot::Boots}) {
        std::vector<uint32_t> found = ce::find_in_wardrobe(w.rows(), slot, "");
        std::printf("  %s: %zu\n", castlemist::render::character::slot_label(slot), found.size());
        CHECK(found.size() > 150);
        // A few from all over the list.
        int worn = 0, tried = 0;
        for (size_t i = 0; i < 4 && !found.empty(); ++i, ++tried) {
            ce::SlotRequest rq;
            rq.kind = SourceKind::Skin;
            rq.text = std::to_string(w.rows()[found[(2 * i + 1) * found.size() / 8]].skin);
            if (ed.apply(slot, rq, err)) ++worn;
            else std::printf("    skin %s: %s\n", rq.text.c_str(), err.c_str());
        }
        CHECK_EQ(worn, tried);
    }
    // Every outfit is made for every body. Without downloaded names all of them are there by number.
    size_t outfits = 0;
    for (const ce::WardrobeRow& r : w.rows())
        if (r.outfit) {
            ++outfits;
            CHECK(r.fits);
            CHECK_EQ(r.icons.size(), size_t{1});
        }
    std::printf("  outfits: %zu, listed %zu\n", outfits, ce::find_in_wardrobe(w.rows(), Slot::Outfit, "").size());
    CHECK(outfits >= 138);
    // Bundles, last in the main hand's list: every listed one can be held.
    {
        const std::vector<uint32_t> main = ce::find_in_wardrobe(w.rows(), Slot::MainHand, "");
        std::vector<uint32_t> bundles;
        for (uint32_t i : main)
            if (ce::is_bundle(w.rows()[i].facts)) bundles.push_back(i);
            else CHECK(bundles.empty());
        std::printf("  bundles: %zu\n", bundles.size());
        CHECK(bundles.size() > 200);
        for (size_t i = 0; i < 12; ++i) {
            ce::SlotRequest rq;
            rq.kind = SourceKind::Skin;
            rq.text = std::to_string(w.rows()[bundles[(2 * i + 1) * bundles.size() / 24]].skin);
            const bool on = ed.apply(Slot::MainHand, rq, err);
            if (!on) std::printf("    bundle %s: %s\n", rq.text.c_str(), err.c_str());
            CHECK(on);
        }
        ed.remove(Slot::MainHand);
    }
    // "Not made for" is said only of what another race can wear; what no race has a model for says so.
    const auto row = [&](uint32_t skin) {
        for (const ce::WardrobeRow& r : w.rows())
            if (r.skin == skin) return r;
        return ce::WardrobeRow{};
    };
    size_t no_model = 0;
    for (const ce::WardrobeRow& r : w.rows())
        if (r.facts.type == castlemist::cmap::SkinFacts::kArmor && !r.model) ++no_model;
    std::printf("  armor skins with no model: %zu\n", no_model);
    CHECK(no_model >= 30 && no_model < 60);
    // No token (2258), and leggings whose record names the top of a human's boots (1107).
    for (uint32_t skin : {2258u, 1107u})
        CHECK_EQ(ce::wardrobe_detail(row(skin), "Charr Female"), std::string("No piece for any race"));

    // Wings with a rig of their own hang from the back, also when their root has the name of a
    // bone of the body (Archdemon and Aurene Wings lay at the feet).
    for (const char* model : {"2467772", "2571078", "1701080"}) {
        ce::SlotRequest wings;
        wings.kind = SourceKind::ModelFile;
        wings.text = model;
        CHECK(ed.apply(Slot::Back, wings, err));
        for (const bv::PartInfo& p : bv::equipped_parts())
            if (p.slot == static_cast<int>(Slot::Back)) CHECK_EQ(p.socket, std::string("actionpoint:CHolsterBack"));
    }

    // So do a pet, a rucksack and a bag whose bones are named like the body's, or that have no stow point:
    // the Ripper's rule (extract/back_item.h). They stood at the feet.
    for (const char* skin : {"7996", "2350", "7755", "2375"}) {
        ce::SlotRequest pack;
        pack.kind = SourceKind::Skin;
        pack.text = skin;
        CHECK(ed.apply(Slot::Back, pack, err));
        for (const bv::PartInfo& p : bv::equipped_parts())
            if (p.slot == static_cast<int>(Slot::Back)) CHECK_EQ(p.socket, std::string("actionpoint:CHolsterBack"));
    }
    // In the pose they are worn in, and the model made for her: wings whose clips have no capital letter stood
    // spread out, the pet was the one of the glider, whose file comes first, and 2335 has its clips in another file.
    struct Worn { const char* skin; uint32_t file; const char* pose; };
    for (const Worn& want : {Worn{"13040", 3629340, "stoweda08"}, Worn{"7996", 1925453, "StowedA"},
                             Worn{"2335", 0, "stoweda08"}}) {
        ce::SlotRequest wings;
        wings.kind = SourceKind::Skin;
        wings.text = want.skin;
        CHECK(ed.apply(Slot::Back, wings, err));
        for (const bv::PartInfo& p : bv::equipped_parts())
            if (p.slot == static_cast<int>(Slot::Back)) {
                CHECK_EQ(p.pose, std::string(want.pose));
                if (want.file) CHECK_EQ(p.fileId, want.file);
            }
    }

    // Icons: asked for by the rows on show, there after a moment.
    const std::vector<uint32_t> found = ce::find_in_wardrobe(w.rows(), Slot::Chest, "");
    const auto drawn_rows = [&](size_t from) {
        size_t there = 0;
        for (size_t i = from; i < from + 14; ++i) {
            const ce::WardrobeIcon* icon = w.icon(w.rows()[found[i]]);
            there += icon && icon->width > 0 && icon->width <= ce::CharWardrobe::kIconSide &&
                     icon->rgba.size() == static_cast<size_t>(icon->width) * icon->height * 4;
        }
        return there;
    };
    CHECK_EQ(drawn_rows(0), size_t{0});   // nothing is read on this thread
    CHECK(pump_until([&] { return drawn_rows(0) == 14; }, 20000));
    // A long scroll: only the rows it ends on have to come.
    for (size_t at = 0; at + 14 < found.size(); at += 5) drawn_rows(at);
    const size_t last = found.size() - 14;
    CHECK(pump_until([&] { return drawn_rows(last) == 14; }, 20000));
    std::printf("  icons kept: %zu\n", w.icons_kept());
    CHECK(w.icons_kept() < 120);

    // No content map and no index to make one from: the list says what to do, and is there once they are.
    castlemist::cmap::clear();
    w.load(ed);
    CHECK(w.state() == ce::CharWardrobe::State::NoIndex);
    CHECK(w.rows().empty());
    CHECK(w.note().find("Tools > Set up castlemist") != std::string::npos);
    cmap.own = true;
    {
        ContentMap again(dat);
        again.own = false;
    }
    w.load(ed);
    CHECK(pump_until(listed, 60000));
    CHECK(w.rows().size() > 9000);
}

// Outfits on four bodies: over the armor and off again, by link and by number, their dyes, their headgear,
// what shows under them, and the same character for the exports.
CM_TEST(char_editor_dat, an_outfit_goes_over_the_armor_and_off_again) {
    namespace ch = castlemist::character;
    namespace rp = castlemist::ripper;
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    ce::Editor ed(dat);
    std::string err;
    const auto by = [](SourceKind kind, const std::string& text) {
        ce::SlotRequest rq;
        rq.kind = kind;
        rq.text = text;
        return rq;
    };
    const auto shown = [](int from, int to) {   // the meshes seen of these surface slots
        int n = 0;
        for (int i = 0; i < bv::draw_count(); ++i) {
            const int at = bv::draw_slot(i);
            n += at >= from && at < to && !bv::draw_user_hidden(i);
        }
        return n;
    };
    constexpr int kOutfitSlots = bv::kBaseSlot + 200;
    // Separate pieces, whole-body coats, one with no helm, one with bare hands, a crown.
    const uint32_t picked[] = {2, 6, 8, 9, 17, 20};
    for (const char* race : {"HumanFemale", "CharrMale", "AsuraFemale", "NornMale"}) {
        std::printf("  %s\n", race);
        CHECK(ed.set_race(race_named(ed, race), err));
        const std::vector<uint32_t> all = ed.wardrobe(Slot::Outfit);
        CHECK(all.size() >= 138);
        for (Slot slot : {Slot::Head, Slot::Shoulders, Slot::Chest, Slot::Gloves, Slot::Legs, Slot::Boots})
            CHECK(ed.apply(slot, by(SourceKind::ModelFile, std::to_string(ed.wardrobe(slot)[7])), err));
        CHECK(ed.set_piece_color(Slot::Chest, ce::Rgb{255, 120, 120}, err));
        const uint32_t coat = ed.equipped(Slot::Chest);
        const std::string name = std::string("t80-") + race;
        const std::vector<uint8_t> armored = frame((name + "-armor").c_str());
        std::vector<uint8_t> last = armored;
        for (uint32_t id : picked) {
            const std::string link = castlemist::chat::encode_id(0x0B, id);
            const ce::SlotRequest rq = id % 2 ? by(SourceKind::Outfit, std::to_string(id)) : by(SourceKind::ModelFile, link);
            const auto wanted = ed.want_apply(Slot::Outfit, rq, err);
            CHECK(wanted != nullptr);
            const int late = ed.read_late();
            ed.stock(ce::Editor::read(dat, *wanted));
            CHECK(ed.apply(Slot::Outfit, rq, err));
            ed.stock(nullptr);
            CHECK_EQ(ed.read_late(), late);
            CHECK_EQ(ed.outfit(), id);
            CHECK(ed.equipped(Slot::Outfit) != 0);
            CHECK_EQ(ed.equipped(Slot::Chest), coat);   // still there, not seen
            for (Slot slot : {Slot::Head, Slot::Shoulders, Slot::Chest, Slot::Gloves, Slot::Legs, Slot::Boots})
                CHECK_EQ(shown((int)slot, (int)slot + 1), 0);
            CHECK(shown(kOutfitSlots, kOutfitSlots + 200) > 0);
            CHECK_EQ(shown(bv::kBaseSlot, bv::kBaseSlot + 1), 0);   // the chest is under every coat
            const std::vector<uint8_t> worn = frame((name + "-" + std::to_string(id)).c_str());
            CHECK(differ(last, worn) > 2000);
            last = worn;
            CHECK_EQ(ed.outfit_has_helm(), id != 9);
            if (ed.outfit_has_helm()) {
                ed.show_outfit_helm(false);
                // On a charr the Mad Prince's is a face paint and no mesh: a character's face stays bare.
                const size_t gone = differ(worn, frame((name + "-" + std::to_string(id) + "-no-helm").c_str()));
                CHECK(gone > 50 || id == 6);
                ed.show_outfit_helm(true);
                CHECK_EQ(differ(worn, frame("t80-helm-again")), 0);
            }

            // For the exports: the outfit's pieces with their dyes in place of the armor.
            ch::CharacterManifest m;
            rp::AssemblyOptions look;
            ed.composed(m, look);
            size_t dyes = 0;
            for (const ch::ManifestPiece& p : m.pieces) {
                CHECK(p.skin_id != 0);
                CHECK(p.file_ids[0] != coat);
                for (const ch::ManifestDye& d : p.dyes) dyes += d.color_id && d.shift;
            }
            CHECK_EQ(m.pieces.front().slot, std::string("Coat"));
            CHECK(dyes >= 1);
        }
        ed.remove(Slot::Outfit);
        CHECK_EQ(ed.outfit(), 0u);
        CHECK_EQ(ed.equipped(Slot::Outfit), 0u);
        CHECK_EQ(differ(armored, frame("t80-off-again")), 0);
        // Armor changed under an outfit is there when it comes off.
        CHECK(ed.apply(Slot::Outfit, by(SourceKind::Outfit, "8"), err));
        ed.remove(Slot::Boots);
        CHECK_EQ(ed.equipped(Slot::Boots), 0u);
        ed.remove(Slot::Outfit);
        CHECK(differ(armored, frame("t80-no-boots")) > 50);
        // Step by step through the list, and what is no outfit.
        CHECK(ed.step(Slot::Outfit, 1, err));
        CHECK_EQ(ed.outfit(), all.front());
        CHECK(ed.step(Slot::Outfit, 1, err));
        CHECK_EQ(ed.outfit(), all[1]);
        // Every one is reached, also those that share their coat's mesh with another.
        uint32_t at = 0;
        std::set<uint32_t> reached;
        for (size_t i = 0; i < all.size(); ++i) reached.insert(at = ed.next(Slot::Outfit, 1, at));
        CHECK_EQ(reached.size(), all.size());
        CHECK_FALSE(ed.apply(Slot::Outfit, by(SourceKind::Outfit, "96"), err));
        CHECK_FALSE(ed.apply(Slot::Chest, by(SourceKind::ChatLink, castlemist::chat::encode_id(0x0B, 8)), err));
        CHECK_EQ(ed.outfit(), all[1]);
        ed.set_piece_color(Slot::Chest, std::nullopt, err);
    }
}

// Two outfits can share a coat mesh and differ in its texture, dye masks and hideFlags.
CM_TEST(char_editor_dat, outfits_with_one_coat_mesh_have_their_own_textures) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    ce::Editor ed(dat);
    std::string err;
    CHECK(ed.set_race(race_named(ed, "AsuraMale"), err));
    std::vector<std::vector<uint8_t>> pictures;
    std::vector<uint32_t> coats;
    for (const char* id : {"59", "64"}) {
        ce::SlotRequest rq;
        rq.kind = SourceKind::Outfit;
        rq.text = id;
        CHECK(ed.apply(Slot::Outfit, rq, err));
        coats.push_back(ed.equipped(Slot::Outfit));
        pictures.push_back(frame((std::string("t80-AsuraMale-") + id).c_str()));
    }
    CHECK_EQ(coats[0], coats[1]);
    CHECK(differ(pictures[0], pictures[1]) > 2000);
    // The coat's own texture, and the first piece's with that mesh when the piece is not known.
    const auto comp = castlemist::ripper::load_composite(dat, nullptr);
    CHECK(comp.has_value());
    const uint32_t row = get_by_base_id(dat, coats[0]) - 1;
    const auto mesh = ::load_model_by_fileid(dat, coats[0], false);
    CHECK(mesh != nullptr);
    std::set<uint32_t> textures;
    for (uint32_t id : {59u, 64u}) {
        const auto pieces = castlemist::character::outfit_pieces(id, *comp, "AsuraMale", castlemist::character::CmapAssetLookup{});
        CHECK(!pieces.empty());
        const auto* race = comp->race("AsuraMale");
        const auto tex = castlemist::ripper::build_part_preview(dat, row, *mesh, {}, std::nullopt, 0, {"AsuraMale", pieces.front().skin_token});
        CHECK(tex.has_value());
        CHECK_EQ(tex->diffuse.fileId, comp->piece(*race, pieces.front().skin_token)->texture_base);
        textures.insert(tex->diffuse.fileId);
    }
    CHECK_EQ(textures.size(), size_t{2});
    CHECK(castlemist::ripper::build_part_preview(dat, row, *mesh, {}).has_value());
}

// Trying on item after item: what the last one's shaders and textures took is given back. It was kept, and
// after some 420 items every further one was refused ("out of uniform handles (512 of 512)"). A smaller
// budget shows the same with fewer items.
CM_TEST(char_editor_dat, any_number_of_items_can_be_tried_on) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    ce::Editor ed(dat);
    std::string err;
    ce::CharWardrobe w(dat);
    _putenv_s("GW2_GAME11_UNIFORM_LIMIT", "160");
    struct Restore {
        ~Restore() { _putenv_s("GW2_GAME11_UNIFORM_LIMIT", ""); }
    } restore;
    CHECK(ed.set_race(race_named(ed, "HumanFemale"), err));
    w.load(ed);
    CHECK(pump_until([&] { return w.state() == ce::CharWardrobe::State::Ready || w.state() == ce::CharWardrobe::State::NoNames; },
                     60000));
    int worn = 0, refused = 0;
    for (Slot slot : {Slot::MainHand, Slot::Back, Slot::Head}) {
        const std::vector<uint32_t> found = ce::find_in_wardrobe(w.rows(), slot, "");
        for (size_t i = 0; i < 40; ++i) {
            ce::SlotRequest rq;
            rq.kind = SourceKind::Skin;
            rq.text = std::to_string(w.rows()[found[i * found.size() / 40]].skin);
            if (ed.apply(slot, rq, err)) ++worn;
            else if (err.find("uniform") != std::string::npos && !refused++)
                std::printf("  item %d, skin %s: %s\n", worn + refused, rq.text.c_str(), err.c_str());
        }
    }
    std::printf("  %d items worn, %d refused\n", worn, refused);
    CHECK(worn > 115);
    CHECK_EQ(refused, 0);
    CHECK(drawn(frame("t42b-many-items")) > 1000);
}

// Character Creation's own 3D pane: whatever it does, the main Game 1:1 view keeps its picture.
CM_TEST(char_editor_dat, character_creation_draws_in_a_pane_of_its_own) {
    Gw2Dat& dat = dat_or_skip();
    Surface main;
    main.start();
    std::string err;
    const uint32_t row = get_by_base_id(dat, kFangModel);
    CHECK(row != 0);
    CHECK(bv::set_model(dat, row - 1, err));
    const auto before = frame("p0_main_before");
    CHECK(drawn(before) > 200);
    const auto main_untouched = [&](const char* name) {
        CHECK(bv::current_view() == nullptr);
        CHECK_FALSE(bv::character_mode());
        CHECK_EQ(differ(before, frame(name)), 0);
    };

    RipperApp app(dat);
    app.state->hwnd_model_bgfx = main.wnd;
    ShowWindow(app.wnd, SW_SHOWNOACTIVATE);
    const auto pane = [&](ce::CharCreator& c, const char* name) {
        const char* keep = std::getenv("CM_CHAR_EDITOR_SHOTS");
        const std::filesystem::path path =
            keep && *keep ? std::filesystem::path(keep) / (std::string(name) + ".bmp")
                          : std::filesystem::temp_directory_path() / (std::string(name) + "_" + std::to_string(GetCurrentProcessId()) + ".bmp");
        RECT at{};
        CHECK(c.save_frame(path.string(), at));
        std::ifstream in(path, std::ios::binary);
        std::vector<uint8_t> bmp((std::istreambuf_iterator<char>(in)), {});
        in.close();
        std::error_code ec;
        if (!(keep && *keep)) std::filesystem::remove(path, ec);
        return bmp;
    };
    std::string why;   // the last build's error
    const auto build = [&](ce::CharCreator& c, int race) {
        c.on_built = [&why](const std::string& error, const std::vector<std::string>&) { why = error; };
        why = "not built";
        std::string error;
        return c.build(race, error) && pump_until([&] { return !c.building(); }, 180000) && why.empty();
    };
    {
        ce::CharCreator c(app.wnd, dat);
        CHECK_EQ(c.error(), std::string());
        CHECK_EQ(bv::view_count(), 1);
        c.place(RECT{0, 0, 400, 500});
        CHECK_FALSE(c.live());
        c.play_clip(3);   // nothing built: nothing happens
        c.pause_on_frame(3);
        CHECK_EQ(c.clip(), -1);
        CHECK_FALSE(c.build(999, err));
        CHECK_FALSE(c.building());
        // Asked twice: the second race is the one that comes, and the first never shows.
        CHECK(c.build(race_named(c.editor(), "CharrMale"), err = {}));
        CHECK(c.building());
        CHECK_FALSE(c.live());   // read and painted on the worker, not here
        int built = 0;
        CHECK(build(c, race_named(c.editor(), "HumanFemale")));
        c.on_built = [&](const std::string&, const std::vector<std::string>&) { ++built; };
        CHECK_EQ(c.editor().race(), race_named(c.editor(), "HumanFemale"));
        pump_until([] { return false; }, 200);
        CHECK_EQ(built, 0);
        CHECK(c.live());
        const auto bind = pane(c, "p1_pane_bind");
        CHECK_EQ(bind.size(), size_t{54 + 400 * 500 * 4});
        CHECK(drawn(bind) > 5000);
        main_untouched("p1_main");

        // The clip: played, held on a frame, played on from there.
        std::vector<std::string> names;
        for (int i = 0; i < c.editor().clip_count(); ++i) names.push_back(c.editor().clip_name(i));
        const int idle = pv::idle_clip(names);
        CHECK(idle >= 0);
        c.play_clip(idle);
        CHECK(c.playing());
        CHECK(c.frame_count() > 30);
        CHECK(pump_until([&] { return c.frame() >= 3; }, 5000));
        c.pause_on_frame(20);
        CHECK_FALSE(c.playing());
        CHECK_EQ(c.frame(), 20);
        const auto held = pane(c, "p2_pane_held");
        CHECK(differ(bind, held) > 1000);
        c.toggle_playing();
        CHECK(pump_until([&] { return c.frame() > 22; }, 5000));
        c.pause_on_frame(20);
        CHECK_EQ(differ(held, pane(c, "p2_pane_held_again")), 0);

        // The other modes: put together off the UI thread, on the same frame.
        const auto composed = [&](const std::function<void()>& change) {
            const int n = c.composed_count();
            change();
            CHECK(pump_until([&] { return c.composed_count() > n && !c.busy(); }, 180000));
        };
        CHECK_FALSE(c.has_grid());
        composed([&] { c.set_mode(ce::PaneMode::Full); });
        CHECK(c.has_grid());
        CHECK_EQ(c.frame(), 20);
        const auto full = pane(c, "p3_pane_full");
        c.set_mode(ce::PaneMode::Shader);   // the same character: no second wait
        CHECK_FALSE(c.busy());
        CHECK(changed(full, pane(c, "p3_pane_shader")) > 1000);
        // An edit while it is on show composes again: a blade in the hand.
        ce::SlotRequest blade;
        blade.kind = SourceKind::ModelFile;
        blade.text = std::to_string(kFangModel);
        c.set_mode(ce::PaneMode::Full);
        composed([&] {
            CHECK(c.editor().apply(Slot::MainHand, blade, err));
            c.edited();
        });
        CHECK(changed(full, pane(c, "p4_pane_blade")) > 200);
        c.set_mode(ce::PaneMode::Game11);
        CHECK_EQ(c.frame(), 20);
        main_untouched("p4_main");

        // Resized over and over, hidden, shown, with a second window's pane beside it.
        for (int w = 100; w <= 500; w += 80) {
            c.place(RECT{0, 0, w, 460});
            pump_until([] { return false; }, 20);
        }
        CHECK_EQ(pane(c, "p5_pane_resized").size(), size_t{54 + 500 * 460 * 4});
        c.hide();
        {
            ce::CharCreator other(app.wnd, dat);
            CHECK_EQ(bv::view_count(), 2);
            other.place(RECT{0, 460, 300, 760});
            CHECK(build(other, race_named(other.editor(), "AsuraMale")));
            CHECK(drawn(pane(other, "p6_pane_other")) > 1000);
            CHECK(c.live());
        }
        CHECK_EQ(bv::view_count(), 1);
        c.place(RECT{0, 0, 400, 500});
        CHECK(drawn(pane(c, "p7_pane_after")) > 5000);
        main_untouched("p7_main");
        // Closed while a character is still being put together, or built.
        c.set_mode(ce::PaneMode::Full);
        c.edited();
        pump_until([&] { return c.busy(); }, 2000);
        CHECK(c.build(race_named(c.editor(), "AsuraMale"), err));
    }
    CHECK_EQ(bv::view_count(), 0);
    main_untouched("p8_main");

    // The main window going first (the application closes): the pane lets go, and draws nothing.
    ce::CharCreator last(app.wnd, dat);
    CHECK(build(last, race_named(last.editor(), "HumanFemale")));
    last.place(RECT{0, 0, 200, 200});
    bv::shutdown();
    main.up = false;
    CHECK_FALSE(last.live());
    // A reset of the graphics card looks the same to it: it says so, and Build brings the character back.
    int emptied = 0;
    last.on_emptied = [&] { ++emptied; };
    for (const auto& [owner, tell] : app.state->on_game_views_emptied) tell();
    CHECK_EQ(emptied, 1);
    CHECK_EQ(last.note(), std::string("The graphics card was reset. Press Build to see it again."));
    CHECK_FALSE(build(last, 0));
    pump_until([] { return false; }, 50);
    CHECK(bv::initialize(main.wnd));
    main.up = true;
    CHECK(build(last, race_named(last.editor(), "HumanFemale")));
    CHECK(last.live());
    CHECK(drawn(pane(last, "p9_pane_again")) > 1000);
}

namespace {

/// The mean colour (r, g, b) of the middle @p side x @p side pixels of a w x h frame.
std::array<int, 3> middle_colour(const std::vector<uint8_t>& bmp, int w, int h, int side) {
    std::array<int, 3> sum{};
    for (int y = (h - side) / 2; y < (h + side) / 2; ++y)
        for (int x = (w - side) / 2; x < (w + side) / 2; ++x)
            for (int c = 0; c < 3; ++c) sum[c] += bmp[54 + (static_cast<size_t>(y) * w + x) * 4 + 2 - c];
    for (int& c : sum) c /= side * side;
    return sum;
}

} // namespace

// A race built by hand: its skin, hair and eyes have the first colours of the game's own palettes (a
// medium skin for humans and norn) in every view, and no body shows through the underwear it starts in.
CM_TEST(char_editor_dat, a_new_character_has_its_colours_and_no_body_through_the_underwear) {
    Gw2Dat& dat = dat_or_skip();
    Surface surface;
    surface.start();
    RipperApp app(dat);
    ShowWindow(app.wnd, SW_SHOWNOACTIVATE);
    std::unique_ptr<castlemist::ui::ModelSurface> full = castlemist::ui::ModelSurface::create(app.wnd);
    CHECK(full != nullptr);
    full->place(RECT{0, 0, 560, 560});
    full->set_grid(false);
    ContentMap cmap(dat);
    ce::Editor ed(dat);
    std::vector<std::pair<std::string, castlemist::ripper::AssemblyOptions>> expected;   // each race's first colours
    for (const std::string race : {"HumanFemale", "HumanMale", "NornFemale", "AsuraMale", "CharrFemale", "SylvariFemale"}) {
        std::string err;
        CHECK(ed.set_race(race_named(ed, race.c_str()), err));
        ed.set_clip(-1);
        std::printf("  %s hair %s\n", race.c_str(), ed.note(Slot::Hair).c_str());
        castlemist::character::CharacterManifest m;
        castlemist::ripper::AssemblyOptions look;
        ed.composed(m, look);
        // The colours are the view's and the exports' alike, with or without the content map.
        const std::string name = race.substr(0, race.find_first_of("FM", 1));
        const castlemist::ripper::RacePalettes palettes = castlemist::ripper::race_palettes(name, "");
        const auto first = [](uint32_t palette) {
            return castlemist::ripper::to_dye_shift(castlemist::cmap::palette(palette)->colors.front().materials[0]);
        };
        const auto same = [](const std::optional<castlemist::character::DyeShift>& a, const castlemist::character::DyeShift& b) {
            return a && std::memcmp(&*a, &b, sizeof b) == 0;
        };
        const auto medium = castlemist::ripper::palette_shift(67, 416);
        CHECK(medium);
        CHECK(same(look.skin_tint, palettes.skin == 67 ? *medium : first(palettes.skin)));
        CHECK(same(look.hair_tint, first(palettes.hair)));
        CHECK(same(look.hair_tint2, first(palettes.hair)));
        CHECK(same(look.eye_tint, first(palettes.eye)));
        expected.emplace_back(name, look);
        look.keep_covered_body = look.game_materials = true;
        auto model = std::make_shared<ModelPreview>();
        const auto report = castlemist::ripper::assemble_character_model(m, dat.file_info.file_path, *model, look);
        CHECK(report.ok);
        // The body part the underwear stands in for is hidden, not gone: chest (women only) and legs.
        const bool woman = race.find("Female") != std::string::npos;
        std::array<int, 4> shown{}, hidden{};
        for (int i = 0; i < bv::draw_count(); ++i)
            if (const int k = bv::draw_slot(i) - bv::kBaseSlot; k >= 0 && k < 4) ++(bv::draw_user_hidden(i) ? hidden : shown)[k];
        CHECK_EQ(shown[0] == 0, woman);
        CHECK_EQ(hidden[0] > 0, woman);
        CHECK(shown[3] == 0 && hidden[3] > 0);
        CHECK(shown[1] > 0 && shown[2] > 0 && !hidden[1] && !hidden[2]);
        size_t discarded = 0;
        for (const ModelMeshCPU& mesh : model->meshes) discarded += mesh.uvDiscarded;
        CHECK_EQ(discarded, static_cast<size_t>(hidden[0] + hidden[3]));
        castlemist::ui::fit_model_bounds(*model);
        const auto joint = [&](const char* name) {
            for (const ModelJoint& j : model->joints)
                if (j.name == name) return std::array<float, 3>{j.pos[0], j.pos[1], j.pos[2]};
            ::castlemist::test::fail(__FILE__, __LINE__, std::string("no joint ") + name);
        };
        const std::array<float, 3> head = joint("bone:Head");
        const float tall = -head[2];
        for (const auto& [what, at, radius] :
             {std::tuple{"body", std::array<float, 3>{0, 0, -0.62f * tall}, 0.26f * tall},
              std::tuple{"head", std::array<float, 3>{0, head[1], head[2] - 0.05f * tall}, 0.14f * tall}}) {
            bv::set_character_bounds(at.data(), radius);
            const std::string name = "t42b-" + race + "-" + what;
            const auto game = frame((name + "-game11").c_str());
            auto close = std::make_shared<ModelPreview>(*model);
            for (ModelMeshCPU& mesh : close->meshes) {   // the camera frames all it is given: only what is near
                std::vector<uint32_t> keep;
                std::vector<bool> used(mesh.vertices.size(), false);
                for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
                    if (std::abs(mesh.vertices[mesh.indices[i]].pz - at[2]) < radius)
                        for (size_t k = i; k < i + 3; ++k) keep.push_back(mesh.indices[k]), used[mesh.indices[k]] = true;
                mesh.indices = std::move(keep);
                mesh.lodIndices.clear();
                for (size_t v = 0; v < used.size(); ++v)
                    if (!used[v]) mesh.vertices[v].px = at[0], mesh.vertices[v].py = at[1], mesh.vertices[v].pz = at[2];
            }
            std::copy(at.begin(), at.end(), close->center);
            close->radius = 0.0f;
            castlemist::ui::fit_model_bounds(*close);
            full->set_model(close);
            const auto other = preview_frame(*full, (name + "-full").c_str());
            const auto a = middle_colour(game, kW, kH, 40), b = middle_colour(other, 560, 560, 40);
            std::printf("  %s: middle %d,%d,%d in Game 1:1, %d,%d,%d in Full\n", name.c_str(), a[0], a[1], a[2], b[0], b[1], b[2]);
        }
    }
    // The same without the content map, and while another thread fills it (read_map false).
    const auto same = [](const auto& a, const auto& b) { return a && b && std::memcmp(&*a, &*b, sizeof *a) == 0; };
    for (const bool map : {true, false}) {
        if (!map) castlemist::cmap::clear();
        for (const auto& [name, want] : expected) {
            castlemist::ripper::AssemblyOptions o;
            castlemist::ripper::apply_first_colours(o, name, "", !map);
            CHECK(same(o.skin_tint, want.skin_tint));
            CHECK(same(o.hair_tint, want.hair_tint));
            CHECK(same(o.hair_tint2, want.hair_tint2));
            CHECK(same(o.eye_tint, want.eye_tint));
        }
    }
}

// Another hair or face brings the skin painted for it: the old strands go, and the eye colour, the skin pattern
// and the beard stay. So the character is the one a build with that head gives.
CM_TEST(char_editor_dat, a_step_of_the_hair_or_the_face_is_a_build_with_it) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    ce::Editor ed(dat);
    std::string err;
    castlemist::ripper::AssemblyOptions look;
    castlemist::ripper::apply_first_colours(look, "Human", "Male");
    look.face = 2;
    look.hair = 3;
    look.beard = 3;
    look.pattern = 2;
    look.eye_tint = castlemist::character::DyeShift{40, 1.4f, 120, 0.6f, 1.6f};
    castlemist::character::CharacterManifest who;
    who.name = "Test Character";
    who.race = "Human";
    who.gender = "Male";
    std::vector<std::string> notes;
    CHECK(ed.load_manifest(who, look, notes, err));
    float head[3] = {0, 0, -1.0f};
    const auto shot = [&](const std::string& name) {
        ed.set_clip(-1);
        // The head, from the same place whatever the hair adds to the bounds.
        if (head[2] == -1.0f) head[2] = -[&] {
            const auto rig = load_model_by_fileid(dat, castlemist::ripper::load_composite(dat)->race("HumanMale")->skeleton_file, false);
            for (const ModelJoint& j : rig->joints)
                if (j.name == "bone:Head") return -j.pos[2] + 2.0f;
            return 0.0f;
        }();
        bv::set_character_bounds(head, 9.0f);
        return frame(name.c_str());
    };
    auto last = shot("t42c-head-a");
    for (const auto& [slot, name] : {std::pair{Slot::Hair, "hair"}, std::pair{Slot::Face, "face"}})
        for (int i = 0; i < 3; ++i) {
            CHECK(ed.step(slot, 1, err));
            castlemist::character::CharacterManifest m;
            castlemist::ripper::AssemblyOptions with;
            ed.composed(m, with);
            const std::string at = std::string("t42c-") + name + std::to_string(i + 1);
            const auto stepped = shot(at + "-step");
            CHECK(ed.load_manifest(m, with, notes, err));
            const auto built = shot(at + "-build");
            std::printf("  %s %d: face %d, hair %d, %d pixels from the last, %d from a build\n", name, i + 1, with.face, with.hair,
                        differ(last, stepped), differ(stepped, built));
            CHECK(differ(last, stepped) > 500);
            CHECK_EQ(differ(stepped, built), 0);
            last = built;
        }
    ed.remove(Slot::Hair);
    CHECK(differ(last, shot("t42c-hair-off")) > 500);
}

// The atlas is painted again when a piece's overlap mesh goes and none comes: the last pair's texture stayed.
CM_TEST(char_editor_dat, gloves_and_boots_leave_nothing_of_the_last_pair) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    RipperApp app(dat);
    ce::Editor ed(dat);
    std::string err;
    CHECK(ed.set_race(race_named(ed, "HumanFemale"), err));
    ed.set_clip(-1);
    const auto comp = castlemist::ripper::load_composite(dat);
    int stale = 0;
    for (const auto& [slot, type] : {std::pair{Slot::Gloves, 10}, std::pair{Slot::Boots, 8}}) {
        std::vector<uint32_t> with, without;
        for (const auto& fd : comp->race("HumanFemale")->file_data_entries)
            if (fd.type == type && fd.mesh_base) (fd.mesh_overlap ? with : without).push_back(fd.mesh_base);
        CHECK(with.size() > 10 && without.size() >= 4);
        const auto wear = [&](uint32_t model) {
            ce::SlotRequest rq;
            rq.kind = SourceKind::ModelFile;
            rq.text = std::to_string(model);
            CHECK(ed.apply(slot, rq, err));
        };
        for (size_t i = 0; i < 4; ++i) {
            const uint32_t plain = without[i * without.size() / 4];
            ed.remove(slot);
            wear(plain);
            const auto alone = frame("t42c-pair-alone");
            wear(with[i * with.size() / 4]);
            wear(plain);
            const int off = differ(alone, frame("t42c-pair-after"));
            std::printf("  %s %u: %d pixels of the last pair\n", castlemist::render::character::slot_label(slot), plain, off);
            stale += off;
        }
    }
    CHECK_EQ(stale, 0);
}

// A coat whose hideFlags take the gloves' cuffs, and leggings that take the boots', keep their own paint there, as
// on a ripped character: the gloves and boots were painted after them (3,328 of 8,976 pixels, 7,335 of 19,953).
CM_TEST(char_editor_dat, gloves_and_boots_leave_the_cuffs_other_pieces_take) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    RipperApp app(dat);
    ce::Editor ed(dat);
    std::string err;
    CHECK(ed.set_race(race_named(ed, "HumanMale"), err));
    ed.set_clip(-1);
    const auto wear = [&](Slot slot, uint32_t model) {
        ce::SlotRequest rq;
        rq.kind = SourceKind::ModelFile;
        rq.text = std::to_string(model);
        CHECK(ed.apply(slot, rq, err));
    };
    const auto only = [&](Slot slot, const char* name) {
        for (int i = 0; i < bv::draw_count(); ++i) bv::set_draw_user_hidden(i, bv::draw_slot(i) != (int)slot);
        return frame(name);
    };
    struct Pair {
        Slot taker, giver;
        uint32_t model, with;
    };
    for (const Pair& p : {Pair{Slot::Chest, Slot::Gloves, 36042, 2021795}, Pair{Slot::Legs, Slot::Boots, 36224, 2021792}}) {
        wear(p.taker, p.model);
        const auto alone = only(p.taker, "t91-cuffs-alone");
        wear(p.giver, p.with);
        const int off = differ(alone, only(p.taker, "t91-cuffs-both"));
        std::printf("  model %u under %u: %d of %d pixels changed\n", p.model, p.with, off, drawn(alone));
        CHECK(drawn(alone) > 5000);
        CHECK(off < 50);   // a few at the edge of the rects, by filtering
        ed.remove(p.giver);
    }
}

// Builds and changes of a slot read their models on the worker: the window goes on. The newest change of a
// slot wins, and closing the pane, or putting another archive in place, is safe at any moment.
CM_TEST(char_editor_dat, building_and_dressing_leave_the_window_free) {
    Gw2Dat dat;   // its own: it is replaced below
    dat_or_skip();
    load_dat_file(dat, std::getenv("GW2_TEST_DAT"));
    Surface main;
    main.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    app.state->hwnd_model_bgfx = main.wnd;
    ShowWindow(app.wnd, SW_SHOWNOACTIVATE);
    std::string err;
    // The longest the message loop stood still until @p done.
    const auto longest = [](const std::function<bool()>& done) {
        LARGE_INTEGER hz, from, now;
        QueryPerformanceFrequency(&hz);
        QueryPerformanceCounter(&from);
        double most = 0;
        CHECK(pump_until(
            [&] {
                QueryPerformanceCounter(&now);
                most = std::max(most, 1000.0 * static_cast<double>(now.QuadPart - from.QuadPart) / static_cast<double>(hz.QuadPart));
                from = now;
                return done();
            },
            180000));
        return most;
    };
    const auto skin = [](uint32_t id) {
        ce::SlotRequest rq;
        rq.kind = SourceKind::Skin;
        rq.text = std::to_string(id);
        return rq;
    };
    auto c = std::make_unique<ce::CharCreator>(app.wnd, dat);
    c->place(RECT{0, 0, 400, 500});
    const int human = race_named(c->editor(), "HumanFemale");
    std::vector<std::string> said;
    const auto listen = [&] {
        c->on_changed = [&](Slot slot, const std::string& error) {
            said.push_back(std::to_string(static_cast<int>(slot)) + (error.empty() ? "" : ": " + error));
        };
    };
    listen();
    c->wear(Slot::Chest, skin(1));   // nothing built yet: said at once
    CHECK_EQ(said.size(), size_t{1});
    CHECK(c->build(human, err));
    // A part at a time: the loop turns in between. The limit is generous: a part takes
    // 0.05 s, one with shaders never met before 0.7 s, and more on a busy machine.
    constexpr double kLongestStop = 2000;
    const auto building = [&](const char* what) {
        std::set<int> seen;
        const double stop = longest([&] {
            seen.insert(c->editor().draw_count());
            return !c->building();
        });
        std::printf("  %s: longest stop %.0f ms, %zu times in between\n", what, stop, seen.size());
        CHECK(stop < kLongestStop);
        CHECK(seen.size() > 6);
    };
    building("build");
    CHECK(c->live());
    CHECK_EQ(c->editor().read_late(), 0);

    // A ripped character with armor and a weapon: read ahead too.
    const std::vector<uint32_t> coats = c->editor().wardrobe(Slot::Chest);
    CHECK(coats.size() > 20);
    castlemist::ripper::AssemblyOptions look;
    look.face = 1;
    look.hair = 3;
    look.physique = 2;
    castlemist::character::CharacterManifest test;
    test.name = "Test Character";
    test.race = "Human";
    test.gender = "Female";
    const std::pair<const char*, uint32_t> worn[] = {
        {"Coat", coats[3]}, {"Gloves", c->editor().wardrobe(Slot::Gloves)[4]}, {"WeaponA1", kFangModel}};
    for (const auto& [slot, file] : worn) {
        castlemist::character::ManifestPiece p;
        p.slot = slot;
        p.file_ids = {file};
        test.pieces.push_back(p);
    }
    CHECK(c->build(test, look, err));
    building("ripped character");
    CHECK_EQ(c->editor().equipped(Slot::MainHand), kFangModel);
    CHECK_EQ(c->editor().equipped(Slot::Chest), coats[3]);
    CHECK_EQ(c->editor().read_late(), 0);
    c->remove(Slot::Chest);
    longest([&] { return !c->changing(); });
    // Two coats in a row: only the second is put on, and said once.
    said.clear();
    ce::SlotRequest coat;
    coat.kind = SourceKind::ModelFile;
    coat.text = std::to_string(coats[5]);
    c->wear(Slot::Chest, coat);
    CHECK(c->changing());
    coat.text = std::to_string(coats[9]);
    c->wear(Slot::Chest, coat);
    const uint32_t under = c->editor().equipped(Slot::Chest);
    CHECK(under != coats[5] && under != coats[9]);   // not yet
    std::printf("  coat: longest stop %.0f ms\n", longest([&] { return !c->changing(); }));
    CHECK_EQ(c->editor().equipped(Slot::Chest), coats[9]);
    CHECK_EQ(said.size(), size_t{1});
    CHECK_EQ(said[0], std::to_string(static_cast<int>(Slot::Chest)));
    // Three steps before the first is there: three coats on.
    for (int i = 0; i < 3; ++i) c->step(Slot::Chest, 1);
    longest([&] { return !c->changing(); });
    CHECK_EQ(c->editor().equipped(Slot::Chest), coats[12]);
    // Off again: the underwear is back. A slot of its own does not disturb it.
    c->remove(Slot::Chest);
    c->step(Slot::Boots, 1);
    longest([&] { return !c->changing(); });
    CHECK_EQ(c->editor().equipped(Slot::Chest), under);
    CHECK(c->editor().equipped(Slot::Boots) != 0);
    for (Slot slot : {Slot::Head, Slot::Gloves, Slot::Legs, Slot::Hair, Slot::Face}) {
        c->step(slot, 1);
        const double stop = longest([&] { return !c->changing(); });
        std::printf("  %s: longest stop %.0f ms\n", castlemist::render::character::slot_label(slot), stop);
    }
    // Hair and face asked for together: each is painted with the other.
    c->step(Slot::Hair, 1);
    c->step(Slot::Face, 1);
    longest([&] { return !c->changing(); });
    c->remove(Slot::Hair);
    longest([&] { return !c->changing(); });
    CHECK_EQ(c->editor().equipped(Slot::Hair), 0u);
    CHECK_EQ(c->editor().read_late(), 0);
    // A second build while the first is going on, part by part: the second is the one that comes.
    {
        int built = 0;
        c->on_built = [&](const std::string&, const std::vector<std::string>&) { ++built; };
        const int draws = c->editor().draw_count();
        CHECK(c->build(human, err));
        CHECK(pump_until([&] { return c->editor().draw_count() != draws; }, 180000));
        CHECK(c->building());
        CHECK_FALSE(c->live());
        CHECK(c->build(test, look, err));
        longest([&] { return !c->building(); });
        CHECK_EQ(built, 1);
        CHECK(c->live());
        CHECK_EQ(c->editor().equipped(Slot::Chest), coats[3]);
        c->on_built = nullptr;
    }
    said.clear();
    c->wear(Slot::Chest, skin(4000000000u));
    CHECK_EQ(said.size(), size_t{1});
    CHECK(said[0].size() > 4);   // no such skin: said why

    // A build drops what is still being read.
    said.clear();
    c->step(Slot::Chest, 1);
    CHECK(c->build(race_named(c->editor(), "AsuraMale"), err));
    CHECK_FALSE(c->changing());
    c->wear(Slot::Chest, coat);   // refused meanwhile
    CHECK_EQ(said.size(), size_t{1});
    longest([&] { return !c->building(); });
    CHECK_EQ(said.size(), size_t{1});
    CHECK_EQ(c->editor().race(), race_named(c->editor(), "AsuraMale"));

    // The main window is resized while the pane is open: neither view takes the other's size.
    for (int w = 200; w <= 800; w += 150) {
        SetWindowPos(main.wnd, nullptr, 0, 0, w, 300, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        bv::on_resize(w, 300);
        bv::render();
        pump_until([] { return false; }, 30);
    }
    const auto shot = [&] {
        const std::filesystem::path path = std::filesystem::temp_directory_path() / ("cm_pane_" + std::to_string(GetCurrentProcessId()) + ".bmp");
        RECT at{};
        CHECK(c->save_frame(path.string(), at));
        std::ifstream in(path, std::ios::binary);
        std::vector<uint8_t> bmp((std::istreambuf_iterator<char>(in)), {});
        in.close();
        std::error_code ec;
        std::filesystem::remove(path, ec);
        return bmp;
    };
    const auto small = shot();
    CHECK_EQ(small.size(), size_t{54 + 400 * 500 * 4});
    CHECK(drawn(small) > 1000);
    bv::on_resize(kW, kH);
    CHECK_EQ(differ(small, shot()), 0);

    // Another archive in the same Gw2Dat, while a piece is read and while a character is built: the pane goes
    // first (file_ops.cpp, install_loaded_dat), and one on the new archive works.
    for (const bool build : {false, true}) {
        if (build) CHECK(c->build(human, err));
        else c->step(Slot::Chest, 1);
        said.clear();
        Gw2Dat fresh;
        load_dat_file(fresh, std::getenv("GW2_TEST_DAT"));
        dat = std::move(fresh);
        c = std::make_unique<ce::CharCreator>(app.wnd, dat);
        listen();
        c->place(RECT{0, 0, 400, 500});
        pump_until([] { return false; }, 100);
        CHECK(said.empty());
        CHECK_FALSE(c->live());
        CHECK_EQ(bv::view_count(), 1);
        CHECK(c->build(human, err));
        longest([&] { return !c->building(); });
        CHECK(c->live());
    }
    // An archive that is gone: the build says so, and the character on show stays.
    const std::string path = std::exchange(dat.file_info.file_path, "C:/no/such/Gw2.dat");
    std::string why;
    c->on_built = [&](const std::string& error, const std::vector<std::string>&) { why = error; };
    CHECK(c->build(human, err));
    longest([&] { return !c->building(); });
    CHECK_FALSE(why.empty());
    CHECK(c->live());
    // That one fails while the build before it is still going on: that character comes, and the window
    // hears of it before it hears of the failure.
    dat.file_info.file_path = path;
    std::vector<std::string> heard;
    c->on_built = [&](const std::string& error, const std::vector<std::string>&) {
        heard.push_back(error.empty() ? "built" + std::to_string(c->editor().race()) + (c->building() ? "" : " alone") : "error");
    };
    const int draws = c->editor().draw_count(), norn = race_named(c->editor(), "NornMale");
    CHECK(c->build(norn, err));
    CHECK(pump_until([&] { return c->editor().draw_count() != draws; }, 180000));
    dat.file_info.file_path = "C:/no/such/Gw2.dat";
    CHECK(c->build(human, err));
    longest([&] { return !c->building(); });
    CHECK_EQ(heard.size(), size_t{2});
    CHECK_EQ(heard.front(), "built" + std::to_string(norn));
    CHECK_EQ(heard.back(), std::string("error"));
    CHECK(c->live());
    CHECK_EQ(c->editor().race(), norn);
    c->step(Slot::Chest, 1);
    longest([&] { return !c->changing(); });
    CHECK_EQ(said.size(), size_t{1});
    CHECK(said[0].find("the archive does not open") != std::string::npos);
    dat.file_info.file_path = path;
    // Closed during a build and during a change.
    CHECK(c->build(human, err));
    c.reset();
    pump_until([] { return false; }, 100);
    CHECK_EQ(bv::view_count(), 0);
}

// An infusion on the game's own shaders: it changes the picture, goes on what is put on later, and
// taking it off gives the first picture back to the pixel.
CM_TEST(char_editor_dat, an_infusion_shows_and_comes_off_without_a_trace) {
    Gw2Dat& dat = dat_or_skip();
    Surface surface;
    surface.start();
    ContentMap cmap(dat);
    ce::Editor ed(dat);
    const auto wear = [&](uint32_t id, const char* race) {
        std::string why;
        ed.set_infusion(id, ce::Editor::read_infusion(dat, id, race));
        int drawn_again = 0;
        const auto from = std::chrono::steady_clock::now();
        while (ed.infuse_next(why)) ++drawn_again;
        CHECK_EQ(why, std::string());
        std::printf("  %u on %s: %d parts drawn again, %lld ms\n", id, race, drawn_again,
                    (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - from).count());
        return drawn_again;
    };
    for (const char* race : {"HumanFemale", "CharrMale"}) {
        std::string err;
        if (!ed.set_race(race_named(ed, race), err)) ::castlemist::test::fail(__FILE__, __LINE__, "set_race: " + err);
        bv::zoom(0.8f);
        ed.set_clip(-1);
        const std::string at = std::string("inf_") + race + "_";
        const auto bare = frame((at + "none").c_str());
        CHECK_EQ(ed.infusion(), 0u);
        for (const uint32_t id : {79639u, 81612u, 89005u, 88522u, 81761u, 89010u, 94481u, 86401u, 89382u, 91897u, 93720u, 97993u, 99869u,
                                  101124u, 101199u, 109921u}) {
            CHECK(wear(id, race) > 0);
            CHECK_EQ(ed.infusion(), id);
            CHECK(differ(bare, frame((at + std::to_string(id)).c_str())) > 3000);
        }
        // Only an effect around the body: nothing here to draw.
        wear(77274, race);
        CHECK_EQ(differ(bare, frame((at + "77274").c_str())), 0);
        wear(79639, race);
        castlemist::character::CharacterManifest m;
        castlemist::ripper::AssemblyOptions look;
        ed.composed(m, look);
        CHECK_EQ(m.infusion, 79639u);
        wear(0, race);
        CHECK_EQ(ed.infusion(), 0u);
        CHECK_EQ(differ(bare, frame((at + "off").c_str())), 0);

        // A character that comes with one has it from the start.
        std::vector<std::string> notes;
        if (!ed.load_manifest(m, look, notes, err)) ::castlemist::test::fail(__FILE__, __LINE__, "load_manifest: " + err);
        CHECK_EQ(ed.infusion(), 79639u);
        CHECK(differ(bare, frame((at + "sent").c_str())) > 3000);
    }
}
