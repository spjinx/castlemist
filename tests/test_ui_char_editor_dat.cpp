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

#include "castlemist/armor/wardrobe_look.h"
#include "castlemist/character/manifest_json.h"
#include "castlemist/character/resolver.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/npc/export.h"
#include "castlemist/npc/look.h"
#include "castlemist/render/character_rig.h"
#include "castlemist/render/aim_view.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/ground_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/photo.h"
#include "castlemist/extract/material_edit.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/guild_emblem.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/move_data.h"
#include "castlemist/ui/char_closet.h"
#include "castlemist/ui/char_closet_view.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/char_export.h"
#include "castlemist/ui/char_poses.h"
#include "castlemist/ui/char_npc_look.h"
#include "castlemist/ui/char_dyes.h"
#include "castlemist/ui/char_random.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/char_wardrobe_link.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_character.h"
#include "detail/app_state.h"

#include <d3d11.h>
#include <windows.h>
#include <psapi.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <map>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <regex>
#include <sstream>
#include <string>
#include <tuple>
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

/// Pixels more than @p levels of 255 apart in a channel, in linear light: near black one level of it is
/// a dozen of the picture's own.
int differ_by(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, float levels) {
    const auto light = [](uint8_t v) {
        const float s = v / 255.0f;
        return 255.0f * (s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f));
    };
    int n = 0;
    for (size_t i = 54; i + 3 < a.size() && i + 3 < b.size(); i += 4) {
        float most = 0;
        for (size_t c = 0; c < 3; ++c)
            if (a[i + c] != b[i + c]) most = std::max(most, std::fabs(light(a[i + c]) - light(b[i + c])));
        n += most > levels;
    }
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
            // The same in the closet, named after the clothes: never the character's name.
            CHECK(t.add_to_closet());
            castlemist::character::ClosetStore closet(castlemist::character::default_closet_file());
            std::string error;
            CHECK(closet.load(error));
            CHECK_EQ(closet.looks().size(), size_t{1});
            const auto& look = closet.looks().front();
            CHECK_EQ(look.outfit, 17u);
            CHECK(!look.outfit_helm);
            CHECK_EQ(look.race_key(), t.dressed_manifest().race + t.dressed_manifest().gender);
            CHECK(look.name != t.dressed_manifest().name);
            CHECK(castlemist::character::closet_look_to_json(look).dump().find(t.dressed_manifest().name) == std::string::npos);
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
            // A back item without the parts the game hides, then with one of them: in the picture and for the exports.
            d.select_slot(6);
            composed([&] { pick(8038); });
            CHECK_EQ(t.back_parts().size(), size_t{9});
            const auto packed = preview_frame(s, "back-item-packed");
            const auto handed = [&] {
                std::set<uint64_t> parts;
                t.on_open_game11 = [&](const auto&, const castlemist::ripper::AssemblyOptions& o, const auto&) { parts = o.back_parts; };
                t.open_game11();
                t.on_open_game11 = {};
                return parts;
            };
            CHECK(handed().empty());
            composed([&] { t.show_back_part(0, true); });
            CHECK(t.back_parts()[0].shown && !t.back_parts()[1].shown);
            CHECK_EQ(handed().size(), size_t{1});
            CHECK(changed(packed, preview_frame(s, "back-item-with-glider")) > 1000);
            composed([&] { t.show_back_part(-1, false); });
            CHECK_EQ(changed(packed, preview_frame(s, "back-item-packed-again")), size_t{0});
            composed([&] { t.show_back_part(-1, true); });
            CHECK_EQ(handed().size(), size_t{9});
            composed([&] { d.reset_all(); });
            CHECK(t.back_parts().empty() && handed().empty());   // the choice is that skin's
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

// The Ripper's pictures of hair, faces... : as large as the window draws them, one by one, those on show first.
CM_TEST(char_editor_dat, look_pictures_come_one_by_one_at_the_size_they_are_drawn) {
    Gw2Dat& dat = dat_or_skip();
    ContentMap cmap(dat);
    RipperApp app(dat);
    CHECK(app.wnd != nullptr);
    CHECK(shell::KeysTool::prepare(nullptr));
    using T = shell::RipperTool;
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point from) { return std::chrono::duration<double, std::milli>(Clock::now() - from).count(); };
    const auto ready = [](const T& t) { return t.options() && !t.options_pending(); };
    castlemist::character::FetchResult who;
    who.manifest.name = "Look pictures";
    who.manifest.race = "Norn";
    who.manifest.gender = "Female";
    const int hair = 1, pattern = T::kPatternTab;
    T t(nullptr);
    t.show_character(who);
    CHECK(pump_until([&] { return ready(t) && !t.preview_busy(); }, 180000));
    CHECK_EQ(t.options()->front().w, T::kThumb);

    // Another scale: drawn again, the ones on show stay meanwhile.
    std::vector<int> told;
    t.on_option = [&](int i) { told.push_back(i); };
    const size_t faces = t.options()->size();
    t.set_look_side(168);
    CHECK(t.options_pending());
    CHECK(t.options() && t.options()->size() == faces && t.options()->front().w == T::kThumb);
    CHECK(pump_until([&] { return ready(t); }, 180000));
    for (const auto& im : *t.options()) CHECK(im.w == 168 && im.h == 168);
    CHECK_EQ(told.size(), faces);

    // Those on show first, after the crossed-out ones (style 23 to 26), which cost nothing.
    told.clear();
    t.set_options_in_view(12, 6);
    t.set_look_tab(hair);
    CHECK(pump_until([&] { return ready(t); }, 180000));
    CHECK_EQ(told.size(), t.options()->size());
    std::erase_if(told, [&](int i) { return !t.option_available(i); });
    CHECK(t.options()->size() - told.size() >= 4);
    CHECK(std::vector<int>(told.begin(), told.begin() + 8) == (std::vector<int>{12, 13, 14, 15, 16, 17, 0, 1}));

    // Another colour while they come: the old job ends, the new one has them all.
    told.clear();
    t.set_look_tab(pattern);
    CHECK(pump_until([&] { return ready(t); }, 180000));
    CHECK(t.options()->front().w == 336 && t.options()->front().h == 168);
    t.set_look_side(T::kThumb);
    CHECK(pump_until([&] { return ready(t); }, 180000));
    CHECK(t.options()->front().w == 224 && t.options()->front().h == 112);
    t.set_look_tab(hair);
    CHECK(pump_until([&] { return t.options() && !told.empty(); }, 180000));
    t.open_palette(1);
    CHECK(t.palette().size() > 3);
    t.pick_colour(3);
    CHECK(t.options_pending());
    CHECK(pump_until([&] { return ready(t); }, 180000));
    for (const auto& im : *t.options()) CHECK(im.w == T::kThumb);
    t.set_look_tab(0);
    t.set_look_tab(hair);   // back: they are there
    CHECK(ready(t));

    // The times. "In one go" is how the window waited for them before.
    if (!std::getenv("GW2_TEST_LOOK_TIMES")) return;
    CHECK(pump_until([&] { return !t.preview_busy() && !t.busy(); }, 180000));
    t.on_option = nullptr;
    t.set_options_in_view(0, 24);
    using P = castlemist::ripper::LookPart;
    const std::pair<int, P> tabs[] = {{0, P::Face}, {hair, P::Hair}, {2, P::Ears}, {T::kBeardTab, P::Beard}, {pattern, P::Face}};
    static const char* const kNames[] = {"face", "hair", "ears", "pattern", "", "beard"};
    for (const char* gender : {"Female", "Male"}) {
        who.manifest.gender = gender;
        for (const auto& [tab, part] : tabs) {
            double was = 1e9, first[2] = {1e9, 1e9}, all[2] = {1e9, 1e9};
            size_t count = 0;
            for (int round = 0; round < 3; ++round) {
                castlemist::ripper::AssemblyOptions opt;   // the same colours as the window's
                castlemist::ripper::apply_look(opt, t.look(), who.manifest.race, gender);
                opt.glow_rgb.reset();
                auto from = Clock::now();
                const std::string file = dat.file_info.file_path;
                count = (tab == pattern ? castlemist::ripper::pattern_thumbnails(who.manifest, file, {190, 160, 120}, {40, 70, 40}, 224)
                                        : castlemist::ripper::look_thumbnails(who.manifest, file, part, opt, 112)).size();
                was = std::min(was, ms(from));
                for (int k = 0; k < 2; ++k) {
                    t.set_look_tab(T::kFaceDetailsTab);
                    t.set_look_side(k ? 168 : 112);
                    t.show_character(who);   // forgets the pictures; none are made on this tab
                    CHECK(pump_until([&] { return !t.preview_busy() && !t.busy(); }, 180000));
                    from = Clock::now();
                    t.set_look_tab(tab);
                    const auto there = [&] {
                        if (!t.options()) return false;
                        for (int i = 0; i < static_cast<int>(t.options()->size()); ++i)
                            if ((*t.options())[static_cast<size_t>(i)].w && t.option_available(i)) return true;
                        return t.options()->empty();
                    };
                    CHECK(pump_until(there, 180000));
                    first[k] = std::min(first[k], ms(from));
                    CHECK(pump_until([&] { return ready(t); }, 180000));
                    all[k] = std::min(all[k], ms(from));
                }
            }
            std::printf("  Norn %-6s %-7s %2zu pictures: in one go %5.0f ms; 100 %%: first %4.0f, all %5.0f; 150 %%: first %4.0f, all %5.0f\n", gender,
                        kNames[tab], count, was, first[0], all[0], first[1], all[1]);
        }
    }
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
        // The second hair colour: only styles with a second dyed part take it. A sylvari has one hair colour.
        t.open_palette(2);
        if (sylvari) {
            CHECK(t.palette().empty());
            CHECK_EQ(t.status(), std::string("This race has one hair color."));
        } else {
            composed([&] { t.pick_colour(static_cast<int>(t.palette().size()) / 3); });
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

    // A part the game hides while the item is worn, asked for on the View page.
    {
        const auto forged = dressed_as("Forged", "Norn", "Female", {}, "Heavy", 8038);
        const auto packed = show(forged, {}, "back-test-packed");
        AssemblyOptions fire;
        fire.back_parts = {castlemist::model::tokenizeBoneName("outerFireR")};
        CHECK(differ(packed, show(forged, fire, "back-test-fire")) > 1000);
        for (const bv::PartInfo& p : bv::equipped_parts())
            if (p.slot == static_cast<int>(Slot::Back)) CHECK_EQ(p.hidden, 8);
    }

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
    // 12625 is worn on the body, and 8038 without its glider and the fire of its jets.
    struct Worn { const char* skin; uint32_t file; const char* pose; int hidden; };
    for (const Worn& want : {Worn{"13040", 3629340, "stoweda08", 0}, Worn{"7996", 1925453, "StowedA", 0},
                             Worn{"2335", 0, "stoweda08", 0}, Worn{"12625", 0, "StowedA", 0}, Worn{"13548", 0, "stoweda08", 0}, Worn{"8038", 0, "StowedA", 9}}) {
        ce::SlotRequest wings;
        wings.kind = SourceKind::Skin;
        wings.text = want.skin;
        CHECK(ed.apply(Slot::Back, wings, err));
        for (const bv::PartInfo& p : bv::equipped_parts())
            if (p.slot == static_cast<int>(Slot::Back)) {
                CHECK_EQ(p.pose, std::string(want.pose));
                CHECK_EQ(p.hidden, want.hidden);
                CHECK(drawn(frame(("worn-" + std::string(want.skin)).c_str())) > 0);
                if (want.file) CHECK_EQ(p.fileId, want.file);
            }
    }

    // A weapon with several versions in one file shows one, that of its rest: the plain one of four pistols, the red one
    // of three.
    struct Held { const char* skin; const char* pose; const char* away; };
    for (const Held& want : {Held{"8070", "DrawnD", "StowedD"}, Held{"7977", "drawnd08", "StowedD"}, Held{"14377", "DrawnA", "StowedA"}})
        for (const bool away : {false, true}) {
            ce::SlotRequest weapon;
            weapon.kind = SourceKind::Skin;
            weapon.text = want.skin;
            weapon.wield = away ? 1 : 0;
            CHECK(ed.apply(Slot::MainHand, weapon, err));
            for (const bv::PartInfo& p : bv::equipped_parts())
                if (p.slot == static_cast<int>(Slot::MainHand)) {
                    std::printf("    %s %s: %s, %d hidden\n", want.skin, away ? "away" : "held", p.pose.c_str(), p.hidden);
                    CHECK_EQ(p.pose, std::string(away ? want.away : want.pose));
                    CHECK(p.hidden >= 1);
                }
        }

    // Another version of it, by the list. The skin stays, and the files get it too.
    const auto names = [&](Slot at) {
        std::string all;
        for (const auto& v : ed.versions(at)) all += (all.empty() ? "" : ", ") + v.name;
        return all;
    };
    CHECK_EQ(names(Slot::Back), std::string());
    CHECK_EQ(names(Slot::Chest), std::string());
    CHECK_EQ(names(Slot::OffHand), std::string());
    ce::SlotRequest pistol;
    pistol.kind = SourceKind::Skin;
    pistol.text = "8070";
    CHECK(ed.apply(Slot::MainHand, pistol, err));
    CHECK_EQ(names(Slot::MainHand), std::string("Plain, Red, Green, Blue"));
    const auto pose = [&] {
        for (const bv::PartInfo& p : bv::equipped_parts())
            if (p.slot == static_cast<int>(Slot::MainHand)) return p.pose;
        return std::string();
    };
    const auto in_files = [&] {
        castlemist::character::CharacterManifest m;
        castlemist::ripper::AssemblyOptions o;
        ed.composed(m, o);
        for (const auto& p : m.pieces)
            if (p.slot == "WeaponA1") return p.version;
        return '?';
    };
    CHECK_EQ(in_files(), '\0');
    for (const auto& v : ed.versions(Slot::MainHand)) {
        CHECK(ed.apply(Slot::MainHand, ed.with_version(Slot::MainHand, v.letter), err));
        const bool plain = v.name == "Plain";
        CHECK_EQ(ed.request(Slot::MainHand)->version, plain ? '\0' : v.letter);
        CHECK_EQ(ed.request(Slot::MainHand)->text, std::string("8070"));
        CHECK_EQ(pose(), "Drawn" + std::string(1, static_cast<char>(v.letter - 32)));
        CHECK_EQ(in_files(), plain ? '\0' : v.letter);
        CHECK(drawn(frame(("version-" + v.name).c_str())) > 0);
    }
    ed.remove(Slot::MainHand);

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
    // Another test that runs now may have its map beside the program: it is of no archive this one asks for.
    castlemist::cmap::clear();
    castlemist::db::bind_archive("an archive without a map");
    w.load(ed);
    castlemist::db::bind_archive("");
    CHECK(w.state() == ce::CharWardrobe::State::NoIndex);
    CHECK(w.rows().empty());
    CHECK(w.note().find("Help > Set up castlemist") != std::string::npos);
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
        // The first skin of these is almost white.
        const uint32_t medium = palettes.skin == 67 ? 416 : palettes.skin == 89 ? 770 : palettes.skin == 20 ? 491 : 0;
        const auto skin = medium ? castlemist::ripper::palette_shift(palettes.skin, medium) : first(palettes.skin);
        CHECK(skin && same(look.skin_tint, *skin));
        const auto mane = palettes.hair == 57 ? castlemist::ripper::palette_shift(57, 491) : first(palettes.hair);
        CHECK(mane && same(look.hair_tint, *mane));
        const castlemist::character::DyeShift second = first(palettes.accessory ? palettes.accessory : palettes.hair);
        if (!same(look.hair_tint2, second))
            std::printf("  the second hair colour of %s: {%g, %g, %g, %g, %g}\n", race.c_str(), second.brightness, second.contrast,
                        second.hue, second.saturation, second.lightness);
        CHECK(same(look.hair_tint2, second));
        // The colours of the underwear are written into the program: they are still the game's.
        for (const castlemist::character::ManifestDye& d :
             castlemist::ripper::underwear_dyes(race, std::nullopt)) {
            const auto cloth = castlemist::ripper::palette_shift(82, d.color_id);
            CHECK(cloth && same(d.shift, *cloth));
            CHECK_EQ(d.color_name, castlemist::ripper::color_name(d.color_id));
        }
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
        // The giver's second mesh (the cuff, the shaft) is not drawn under it, and is again without it.
        const auto second = [&] {
            int seen = 0, all = 0;
            for (int i = 0; i < bv::draw_count(); ++i)
                if (bv::draw_slot(i) == bv::kBaseSlot + 100 + (int)p.giver) ++all, seen += !bv::draw_user_hidden(i);
            return std::pair{all, seen};
        };
        CHECK(second().first > 0);
        CHECK_EQ(second().second, 0);
        const int off = differ(alone, only(p.taker, "t91-cuffs-both"));
        std::printf("  model %u under %u: %d of %d pixels changed\n", p.model, p.with, off, drawn(alone));
        CHECK(drawn(alone) > 5000);
        CHECK(off < 50);   // a few at the edge of the rects, by filtering
        ed.remove(p.taker);
        CHECK_EQ(second().second, second().first);
        wear(p.taker, p.model);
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
// A guild emblem on the game's own shaders: only guild gear shows it, it can change and come off without a trace, and
// a character that comes with one has it from the start.
CM_TEST(char_editor_dat, a_guild_emblem_shows_on_guild_gear_and_comes_off_without_a_trace) {
    Gw2Dat& dat = dat_or_skip();
    Surface surface;
    surface.start();
    ContentMap cmap(dat);
    ce::Editor ed(dat);
    const castlemist::character::GuildEmblem one{2, 40, {473, 673, 71}, 0}, two{3, 12, {71, 473, 673}, 4};
    const auto wear = [&](const castlemist::character::GuildEmblem& e) {
        const auto picture = castlemist::ripper::emblem_picture(dat, e);
        CHECK(picture != nullptr);
        ed.set_emblem(e, picture);
    };
    for (const char* race : {"HumanMale", "AsuraFemale", "CharrMale"}) {
        std::string err;
        if (!ed.set_race(race_named(ed, race), err)) ::castlemist::test::fail(__FILE__, __LINE__, "set_race: " + err);
        CHECK_FALSE(ed.takes_emblem());
        ce::SlotRequest shield;
        shield.kind = ce::SourceKind::Skin;
        shield.text = "4548";
        CHECK(ed.apply(Slot::Shield, shield, err));
        CHECK_EQ(err, std::string());
        CHECK(ed.takes_emblem());
        ed.set_clip(-1);
        const std::string at = std::string("emblem_") + race + "_";
        const auto bare = frame((at + "none").c_str());
        wear(one);
        const auto first = frame((at + "one").c_str());
        CHECK(differ(bare, first) > 200);
        wear(two);
        CHECK(differ(first, frame((at + "two").c_str())) > 100);
        castlemist::character::CharacterManifest m;
        castlemist::ripper::AssemblyOptions look;
        ed.composed(m, look);
        CHECK(m.emblem == two);
        ed.set_emblem({}, nullptr);
        CHECK_EQ(differ(bare, frame((at + "off").c_str())), 0);
        std::vector<std::string> notes;
        if (!ed.load_manifest(m, look, notes, err)) ::castlemist::test::fail(__FILE__, __LINE__, "load_manifest: " + err);
        CHECK(ed.emblem() == two && ed.emblem_picture() != nullptr);
        CHECK(ed.takes_emblem());
    }
}

// A sylvari in both views that use the game's shaders: the body is skin, not a lamp (Game 1:1 drew it white), and the
// pattern glows in the glow colour, only where it is.
CM_TEST(char_editor_dat, a_sylvari_glows_only_where_its_pattern_does) {
    Gw2Dat& dat = dat_or_skip();
    if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    ContentMap cmap(dat);
    RipperApp app(dat);
    ShowWindow(app.wnd, SW_SHOWNOACTIVATE);
    auto view = castlemist::ui::ModelSurface::create(app.wnd);
    CHECK(view != nullptr);
    view->place(RECT{0, 0, 420, 420});
    view->set_grid(false);
    Surface surface;
    surface.start();
    ce::Editor ed(dat);
    castlemist::ripper::CharacterComposer composer;
    const auto white = [](const std::vector<uint8_t>& a) {
        int n = 0;
        for (size_t i = 54; i + 3 < a.size(); i += 4) n += a[i] > 240 && a[i + 1] > 240 && a[i + 2] > 240;
        return n;
    };
    // Pixels that turned redder from a to b.
    const auto redder = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
        int n = 0;
        for (size_t i = 54; i + 3 < a.size() && i + 3 < b.size(); i += 4) n += b[i + 2] - a[i + 2] > 12 && b[i + 2] - a[i + 2] > b[i] - a[i];
        return n;
    };
    for (const char* gender : {"Female", "Male"}) {
        castlemist::character::CharacterManifest m;
        m.name = "x", m.race = "Sylvari", m.gender = gender;
        std::vector<uint8_t> shader[4], game[4];
        for (int k = 0; k < 4; ++k) {
            castlemist::ripper::AssemblyOptions o;
            castlemist::ripper::apply_first_colours(o, m.race, m.gender);
            o.hair = 0;
            if (k & 1) o.pattern = 0;
            if (k & 2) o.glow_rgb = std::array<uint8_t, 3>{255, 90, 0};
            const std::string stem = std::string("sylvari-") + gender + (k & 1 ? "-pattern" : "") + (k & 2 ? "-glow" : "");
            castlemist::ripper::AssemblyOptions so = o;
            so.keep_covered_body = so.game_materials = true;
            auto model = std::make_shared<ModelPreview>();
            CHECK(composer.compose(m, dat.file_info.file_path, *model, so).ok);
            for (GameMaterial& g : model->gameMaterials) castlemist::extract::set_material_uniform(g, "Time", {0, 0, 0, 0});   // the glow pulses
            castlemist::ui::fit_model_bounds(*model);
            view->set_model(model);
            view->set_mode(castlemist::ui::ModelSurface::Mode::Shader);
            shader[k] = preview_frame(*view, (stem + "-shader").c_str());
            std::string error;
            std::vector<std::string> notes;
            CHECK(ed.load_manifest(m, o, notes, error));
            ed.set_clip(-1);
            game[k] = frame((stem + "-game").c_str());
        }
        for (const auto* f : {shader, game}) {
            const int plain = redder(f[0], f[2]), lit = redder(f[1], f[3]);
            std::printf("  %s %s: white %d, glow without a pattern %d, with one %d\n", gender, f == game ? "Game 1:1" : "Shader", white(f[0]), plain, lit);
            CHECK(white(f[0]) < 500);   // the whole body was
            CHECK(lit > 1000);
            CHECK(plain * 10 < lit);    // the face's own spots
        }
    }
}

// ---- random picks -------------------------------------------------------------------------

namespace {

/// A random pick on the editor, start to end. "" or what did not go on. @p ms gets the time to plan, to read
/// and to put on.
std::string pick(ce::Editor& ed, Gw2Dat& dat, const ce::Editor::Picks& picks, std::array<double, 3>* ms = nullptr, std::vector<Slot>* touched = nullptr) {
    using Clock = std::chrono::steady_clock;
    const auto since = [](Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); };
    std::string error;
    auto t = Clock::now();
    const auto change = ed.plan_change(picks, error);
    if (!change) return "no plan: " + error;
    if (touched) *touched = ce::Editor::touched(*change);
    if (ms) (*ms)[0] += since(t);
    t = Clock::now();
    const auto parts = ce::Editor::read(dat, *change);
    if (ms) (*ms)[1] += since(t);
    t = Clock::now();
    ed.begin_change(change, parts);
    while (ed.change_next(error)) {}
    if (ms) (*ms)[2] += since(t);
    return error;
}

/// Undo and redo on the editor alone: the character is @p to again.
void put_back(ce::Editor& ed, Gw2Dat& dat, const std::shared_ptr<const ce::Editor::State>& to) {
    std::string error;
    const auto back = ed.plan_state(to);
    CHECK(back != nullptr);
    ed.begin_change(back, ce::Editor::read(dat, *back));
    while (ed.change_next(error)) {}
    CHECK_EQ(error, std::string());
    CHECK(ce::Editor::same(*to, *ed.state(), true));
}

std::vector<uint8_t> quiet_frame(const std::string& keep_as = {}) {
    const char* keep = std::getenv("CM_CHAR_EDITOR_SHOTS");
    const bool kept = keep && *keep && !keep_as.empty();
    const std::filesystem::path path = kept ? std::filesystem::path(keep) / (keep_as + ".bmp")
                                            : std::filesystem::temp_directory_path() / ("cm_random_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    CHECK(bv::save_screenshot(path.string().c_str()));
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> bmp((std::istreambuf_iterator<char>(in)), {});
    in.close();
    std::error_code ec;
    if (!kept) std::filesystem::remove(path, ec);
    CHECK_EQ(bmp.size(), kBmpBytes);
    return bmp;
}

/// Where the character is, three pixels in from its edge.
std::vector<uint8_t> body_mask(const std::vector<uint8_t>& bmp) {
    const auto on = [&](int x, int y) {
        const size_t i = 54 + (size_t(y) * kW + x) * 4;
        return bmp[i] != bmp[54] || bmp[i + 1] != bmp[55] || bmp[i + 2] != bmp[56];
    };
    std::vector<uint8_t> out(size_t(kW) * kH);
    for (int y = 3; y < kH - 3; ++y)
        for (int x = 3; x < kW - 3; ++x) {
            bool all = true;
            for (int d = -3; d <= 3 && all; ++d) all = on(x + d, y) && on(x, y + d);
            out[size_t(y) * kW + x] = all;
        }
    return out;
}

/// The background seen where the body is: a hole.
int holes(const std::vector<uint8_t>& body, const std::vector<uint8_t>& bmp) {
    int n = 0;
    for (size_t p = 0; p < body.size(); ++p) {
        const size_t i = 54 + p * 4;
        n += body[p] && bmp[i] == bmp[54] && bmp[i + 1] == bmp[55] && bmp[i + 2] == bmp[56];
    }
    return n;
}

ce::Editor::Picks look_pick(const ce::Editor& ed, ce::Dice& dice) {
    ce::Editor::Picks out;
    const ce::LookChoices c = ed.look_choices();
    for (int i = 0; i < 3; ++i) out.looks.push_back(ce::random_look(c, dice));
    return out;
}

} // namespace

// All ten bodies, CM_RANDOM_ROUNDS times each (1 without it): a look, a set of armor or an outfit, weapons,
// dyes. Counts what did not load, lacks a texture or leaves a hole in the body.
CM_TEST(char_random_dat, every_body_in_random_looks_and_gear) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    ce::Editor ed(dat);
    ce::CharWardrobe wardrobe(dat);
    const char* asked = std::getenv("CM_RANDOM_ROUNDS");
    const int rounds = asked && *asked ? std::atoi(asked) : 1;
    const char* first = std::getenv("CM_RANDOM_SEED");
    const uint64_t seed = first && *first ? std::strtoull(first, nullptr, 10) : 1;
    std::map<std::string, std::pair<int, std::array<double, 3>>> times;   // by what was picked
    int picks = 0, pieces = 0, failed = 0, missing = 0, not_drawn = 0, narrow = 0, holed = 0, illegal = 0, unfit = 0;
    std::string err;
    for (size_t race = 0; race < ed.races().size(); ++race) {
        const std::string who = ed.races()[race];
        CHECK(ed.set_race((int)race, err));
        bool matched = false;   // the last race's rows stay until this one's are there
        wardrobe.on_rows = [&] { matched = wardrobe.state() == ce::CharWardrobe::State::Ready || wardrobe.state() == ce::CharWardrobe::State::NoNames; };
        wardrobe.load(ed);
        CHECK(pump_until([&] { return matched; }, 120000));
        wardrobe.on_rows = nullptr;
        const std::vector<ce::WardrobeRow>& rows = wardrobe.rows();
        const auto row = [&](uint32_t skin, bool outfit) {
            return std::find_if(rows.begin(), rows.end(), [&](const ce::WardrobeRow& r) { return r.skin == skin && r.outfit == outfit && !r.infusion; });
        };
        const ce::LookChoices c = ed.look_choices();
        std::printf("  %s: %zu faces, %zu hair styles, %zu ears, %zu beards, %zu patterns, %zu body types, %zu sliders; colours: %zu skin, %zu hair, "
                    "%zu eyes, %zu pattern, %zu glow\n",
                    who.c_str(), c.faces.size(), c.hairs.size(), c.ears.size(), c.beards.size(), c.patterns.size(), c.physiques.size(),
                    c.sliders.size(), c.skin.size(), c.hair.size(), c.eyes.size(), c.pattern_colors.size(), c.glow.size());
        CHECK(!c.faces.empty() && !c.hairs.empty() && !c.skin.empty() && !c.hair.empty() && !c.eyes.empty() && !c.sliders.empty());
        ce::Dice dice(seed * 1000 + race);
        for (int round = 0; round < rounds; ++round) {
            const std::string at = who + "-" + std::to_string(seed) + "-" + std::to_string(round);
            std::vector<Slot> touched;
            const auto tried = [&](const ce::Editor::Picks& p, const char* what) {
                ++picks;
                auto& [count, ms] = times[what];
                ++count;
                const std::string why = pick(ed, dat, p, &ms, &touched);
                if (why.empty()) return;
                ++failed;
                std::printf("    %s %s: %s\n", at.c_str(), what, why.c_str());
            };
            const auto parts = [&] {
                for (const bv::PartInfo& p : bv::equipped_parts()) {
                    ++pieces;
                    missing += p.missingTextures;
                    not_drawn += p.skipped;
                    if (p.missingTextures || p.skipped || !p.draws)
                        std::printf("    %s slot %d model %u: %d draws, %d not drawn, %d missing textures\n", at.c_str(), p.slot, p.fileId, p.draws, p.skipped, p.missingTextures);
                }
            };
            // Undressed, for the body's place in the picture: without the head, of which a helm can hide any part.
            ed.remove(Slot::Outfit);
            for (const Slot slot : {Slot::MainHand, Slot::OffHand, Slot::Shield, Slot::Back, Slot::Head, Slot::Shoulders, Slot::Gloves, Slot::Boots})
                ed.remove(slot);
            for (const Slot slot : {Slot::Chest, Slot::Legs})
                if (ed.request(slot)) ed.remove(slot);
            tried(look_pick(ed, dice), "look");
            for (int i = 0; i < ed.draw_count(); ++i)
                if (const int slot = bv::draw_slot(i); (slot < 100 || slot > 103) && slot != (int)Slot::Chest && slot != (int)Slot::Legs) ed.hide_draw(i, true);
            const std::vector<uint8_t> body = body_mask(quiet_frame());
            ed.show_all_draws();
            const auto whole = [&](const char* what) {
                parts();
                const std::vector<uint8_t> bmp = quiet_frame();
                const int n = holes(body, bmp);
                if (n <= 40) return;
                // A piece can be narrower than the hand or the foot it stands for. One that draws nothing is a hole.
                std::string nothing;
                std::map<int, std::vector<int>> draws;   // by garment, its overlap mesh with it: either can be a stand-in
                for (int i = 0; i < ed.draw_count(); ++i)
                    if (const int slot = bv::draw_slot(i) % 100; !ed.draw_hidden(i) && slot >= (int)Slot::Shoulders && slot <= (int)Slot::Outfit &&
                                                                 bv::draw_slot(i) / 100 != 1)
                        draws[slot].push_back(i);
                for (const auto& [slot, own] : draws) {
                    for (const int i : own) ed.hide_draw(i, true);
                    if (quiet_frame() == bmp) nothing += " " + std::to_string(slot);
                    for (const int i : own) ed.hide_draw(i, false);
                }
                nothing.empty() ? ++narrow : ++holed;
                std::printf("    %s %s: %d pixels of the body are gone; draws nothing:%s. Worn:", at.c_str(), what, n, nothing.empty() ? " none" : nothing.c_str());
                for (int i = 0; i < castlemist::render::character::kSlotCount; ++i)
                    if (const ce::SlotRequest* rq = ed.request((Slot)i)) std::printf(" %d=%s", i, rq->text.c_str());
                std::printf("\n");
                quiet_frame("hole-" + at + "-" + what);
            };
            const bool outfit = round % 4 == 3;
            ce::Editor::Picks armor;
            if (outfit) armor.outfits = ce::random_outfits(rows, 0, dice), armor.skins[Slot::Back] = ce::random_back(rows, dice);
            else armor.skins = ce::random_armor(rows, dice).slots;
            tried(armor, outfit ? "outfit" : "armor");
            whole(outfit ? "outfit" : "armor");
            for (const Slot slot : touched) {
                const ce::SlotRequest* rq = ed.request(slot);
                CHECK(rq != nullptr);
                const auto r = row(static_cast<uint32_t>(std::stoul(rq->text)), slot == Slot::Outfit);
                unfit += r == rows.end() || !r->fits || !(r->slots & (1u << (int)slot));
            }
            ce::Editor::Picks dyes;
            dyes.dyes = ce::random_dyes(castlemist::ripper::dye_palette(), dice);
            tried(dyes, "dyes");
            ce::Editor::Picks weapons;
            weapons.skins = ce::random_weapons(rows, dice).slots;
            tried(weapons, "weapons");
            parts();
            const uint32_t main = ed.equipped(Slot::MainHand), off = ed.equipped(Slot::OffHand), shield = ed.equipped(Slot::Shield);
            const auto part_of = [&](Slot slot) { return row(static_cast<uint32_t>(std::stoul(ed.request(slot)->text)), false)->facts.part; };
            illegal += !main || (off && shield) || (!off && !shield ? !ce::two_handed(part_of(Slot::MainHand))
                                                                    : !ce::weapons_pair(part_of(Slot::MainHand), part_of(off ? Slot::OffHand : Slot::Shield)));
            if (round < 4) quiet_frame("random-" + at);
        }
        std::printf("  %s: %d picks, %d parts put on; %d passed over, %d did not go on, %d textures missing, %d meshes not drawn, %d narrower than the body, %d with a hole, "
                    "%d weapons that do not pair, %d that do not fit\n",
                    who.c_str(), picks, pieces, ed.passed_over(), failed, missing, not_drawn, narrow, holed, illegal, unfit);
        std::fflush(stdout);
    }
    for (const auto& [what, t] : times)
        std::printf("  %s: %d times, on average %.0f ms to plan, %.0f to read, %.0f to put on\n", what.c_str(), t.first,
                    t.second[0] / t.first, t.second[1] / t.first, t.second[2] / t.first);
    CHECK_EQ(failed, 0);
    CHECK_EQ(missing, 0);
    CHECK_EQ(holed, 0);
    CHECK_EQ(illegal, 0);
    CHECK_EQ(unfit, 0);
}

// Undo gives each picture back to the pixel; the same seed the same character.
CM_TEST(char_random_dat, undo_and_the_seed) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    ce::Editor ed(dat);
    ce::CharWardrobe wardrobe(dat);
    std::string err;
    for (const char* who : {"SylvariFemale", "NornMale"}) {
        CHECK(ed.set_race(race_named(ed, who), err));
        wardrobe.load(ed);
        CHECK(pump_until([&] { return wardrobe.state() == ce::CharWardrobe::State::Ready || wardrobe.state() == ce::CharWardrobe::State::NoNames; }, 120000));
        const auto all = [&](std::vector<std::vector<uint8_t>>& frames, std::vector<std::shared_ptr<const ce::Editor::State>>& states) {
            ce::Dice dice(77);
            const auto next = [&](const ce::Editor::Picks& p) {
                frames.push_back(quiet_frame());
                states.push_back(ed.state());
                CHECK_EQ(pick(ed, dat, p), std::string());
            };
            ce::Editor::Picks p;
            p.skins = ce::random_armor(wardrobe.rows(), dice).slots;
            next(p);
            next(look_pick(ed, dice));
            p.skins = ce::random_weapons(wardrobe.rows(), dice).slots;
            next(p);
            p = {};
            p.dyes = ce::random_dyes(castlemist::ripper::dye_palette(), dice);
            next(p);
            p = {};
            p.outfits = ce::random_outfits(wardrobe.rows(), 0, dice);
            next(p);
            p.outfits = ce::random_outfits(wardrobe.rows(), ed.outfit(), dice);
            next(p);
            next(look_pick(ed, dice));
            frames.push_back(quiet_frame());
        };
        std::vector<std::vector<uint8_t>> once, twice;
        std::vector<std::shared_ptr<const ce::Editor::State>> states, others;
        all(once, states);
        for (size_t i = 1; i < once.size(); ++i) CHECK(differ(once[i - 1], once[i]) > 200);
        for (size_t i = states.size(); i-- > 0;) {
            put_back(ed, dat, states[i]);
            const int n = differ(once[i], quiet_frame());
            std::printf("  %s: back to %zu: %d pixels differ\n", who, i, n);
            CHECK_EQ(n, 0);
        }
        CHECK_EQ(ed.outfit(), 0u);
        CHECK_EQ(ed.equipped(Slot::MainHand), 0u);
        CHECK(ed.request(Slot::Chest) == nullptr);
        all(twice, others);
        for (size_t i = 0; i < once.size(); ++i) CHECK_EQ(differ(once[i], twice[i]), 0);
        // From any to any other one.
        for (const size_t i : {size_t{0}, size_t{5}, size_t{2}}) {
            put_back(ed, dat, others[i]);
            CHECK_EQ(differ(twice[i], quiet_frame()), 0);
        }
    }
    // The random look goes to the other views too: what is put together there has it.
    castlemist::character::CharacterManifest m;
    castlemist::ripper::AssemblyOptions before, after;
    ed.composed(m, before);
    ce::Dice dice(5);
    const ce::Editor::Picks p = look_pick(ed, dice);
    CHECK_EQ(pick(ed, dat, p), std::string());
    ed.composed(m, after);
    CHECK_EQ(after.face, p.looks[0].face);
    CHECK_EQ(after.hair, p.looks[0].hair);
    CHECK_EQ(after.beard, p.looks[0].beard);
    CHECK_EQ(after.physique, p.looks[0].physique);
    CHECK(after.face_sliders == p.looks[0].sliders);
}

// The window's own way: read on the worker, a second click takes the first one's place, undo in steps.
CM_TEST(char_random_dat, the_window_stays_free) {
    Gw2Dat& dat = dat_or_skip();
    Surface main;
    main.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    app.state->hwnd_model_bgfx = main.wnd;
    std::string err;
    ce::CharCreator c(app.wnd, dat);
    ce::CharWardrobe wardrobe(dat);
    int said = 0;
    std::string error;
    std::vector<Slot> touched;
    c.on_picked = [&](const std::vector<Slot>& slots, const std::string& why) { ++said, touched = slots, error = why; };
    c.randomize(ce::RandomPick::Look, {});   // nothing built
    CHECK_EQ(said, 1);
    CHECK_FALSE(error.empty());
    CHECK_FALSE(c.can_undo());
    CHECK(c.build(race_named(c.editor(), "HumanMale"), err));
    CHECK(pump_until([&] { return !c.building(); }, 180000));
    wardrobe.load(c.editor());
    CHECK(pump_until([&] { return wardrobe.state() == ce::CharWardrobe::State::Ready || wardrobe.state() == ce::CharWardrobe::State::NoNames; }, 120000));
    c.seed(9);
    c.randomize(ce::RandomPick::Dyes, wardrobe.rows());   // only underwear on
    CHECK_FALSE(error.empty());
    said = 0;
    const auto settle = [&](const char* what) {
        LARGE_INTEGER hz, start, from, now;
        QueryPerformanceFrequency(&hz);
        QueryPerformanceCounter(&start);
        from = start;
        double most = 0;
        CHECK(pump_until(
            [&] {
                QueryPerformanceCounter(&now);
                most = std::max(most, 1000.0 * double(now.QuadPart - from.QuadPart) / double(hz.QuadPart));
                from = now;
                return !c.changing();
            },
            180000));
        std::printf("  %s: %.0f ms, longest stop %.0f ms\n", what, 1000.0 * double(now.QuadPart - start.QuadPart) / double(hz.QuadPart), most);
        CHECK(most < 2000);
        if (!c.editor().passed_over()) CHECK_EQ(c.editor().read_late(), 0);
    };
    const uint32_t bare = c.editor().equipped(Slot::Chest);
    const auto clip = [&] { return c.clip(); };
    c.play_clip(3);
    for (int i = 0; i < 4; ++i) {
        c.randomize(ce::RandomPick::Armor, wardrobe.rows());
        CHECK(c.changing());
        settle("armor");
        c.randomize(ce::RandomPick::Weapons, wardrobe.rows());
        settle("weapons");
        c.randomize(ce::RandomPick::Look, wardrobe.rows());
        settle("look");
        c.randomize(ce::RandomPick::Dyes, wardrobe.rows());
        settle("dyes");
    }
    CHECK_EQ(said, 16);
    CHECK_EQ(error, std::string());
    CHECK_EQ(clip(), 3);   // the clip plays on
    CHECK(c.live());
    // Three clicks before the first is read: one pick comes, and one step back.
    const uint32_t coat = c.editor().equipped(Slot::Chest);
    said = 0;
    for (int i = 0; i < 3; ++i) c.randomize(ce::RandomPick::Armor, wardrobe.rows());
    settle("three clicks");
    CHECK_EQ(said, 1);
    CHECK(c.editor().equipped(Slot::Chest) != coat);
    c.undo();
    settle("undo");
    CHECK_EQ(c.editor().equipped(Slot::Chest), coat);
    // Undo while a pick is read: it never comes.
    c.randomize(ce::RandomPick::Armor, wardrobe.rows());
    c.undo();
    CHECK_FALSE(c.changing());
    pump_until([] { return false; }, 1500);
    CHECK_EQ(c.editor().equipped(Slot::Chest), coat);
    // A version of a weapon is a step of its own.
    ce::SlotRequest pistol;
    pistol.kind = SourceKind::Skin;
    pistol.text = "8070";
    c.wear(Slot::MainHand, pistol);
    settle("a pistol");
    const auto version = [&] { return c.editor().request(Slot::MainHand)->version; };
    c.wear(Slot::MainHand, c.editor().with_version(Slot::MainHand, 'b'));
    settle("green");
    CHECK_EQ(version(), 'b');
    c.undo();
    settle("undo");
    CHECK_EQ(c.editor().equipped(Slot::MainHand) != 0, true);
    CHECK_EQ(version(), 0);
    c.undo();
    settle("undo");
    // Two at once are two steps; then all of them, down to the body as it was built.
    c.undo();
    c.undo();
    settle("two back");
    int steps = 2;
    for (; c.can_undo(); ++steps) {
        c.undo();
        settle("undo");
    }
    CHECK_EQ(steps, 16);
    CHECK_EQ(c.editor().equipped(Slot::Chest), bare);
    CHECK_EQ(c.editor().equipped(Slot::MainHand), 0u);
    // A piece put on by hand while a pick is read: both are on.
    ce::SlotRequest fang;
    fang.kind = SourceKind::ModelFile;
    fang.text = std::to_string(kFangModel);
    c.randomize(ce::RandomPick::Armor, wardrobe.rows());
    c.wear(Slot::MainHand, fang);
    settle("and one by hand");
    CHECK_EQ(c.editor().equipped(Slot::MainHand), kFangModel);
    CHECK(c.editor().equipped(Slot::Chest) != bare);
    // Another character is a step too, and a pick still being read is dropped.
    c.randomize(ce::RandomPick::Look, wardrobe.rows());
    CHECK(c.build(race_named(c.editor(), "CharrFemale"), err));
    CHECK_FALSE(c.picking());
    CHECK(pump_until([&] { return !c.building(); }, 180000));
    CHECK_EQ(c.undo_what(), std::string("Change to Charr Female"));
    const uint32_t armor = c.editor().equipped(Slot::Chest);
    c.undo();
    CHECK(pump_until([&] { return !c.building() && !c.changing(); }, 180000));
    CHECK_EQ(c.editor().race(), race_named(c.editor(), "HumanMale"));
    CHECK_EQ(c.editor().equipped(Slot::MainHand), kFangModel);
    CHECK(c.editor().equipped(Slot::Chest) != armor);
    // Closed while one is read.
    c.randomize(ce::RandomPick::Look, wardrobe.rows());
}

// Boots all of materials with a colour spot in the atlas instead of UVs into it drew nothing, and the feet were gone.
CM_TEST(char_random_dat, a_piece_of_colour_spots_is_drawn) {
    constexpr uint32_t kDecadesPathBoots = 10994;
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    ce::Editor ed(dat);
    std::string err;
    CHECK(ed.set_race(race_named(ed, "AsuraFemale"), err));
    ce::Editor::Picks p;
    p.skins[Slot::Boots] = {kDecadesPathBoots};
    CHECK_EQ(pick(ed, dat, p), std::string());
    const std::vector<uint8_t> on = quiet_frame();
    for (int i = 0; i < ed.draw_count(); ++i)
        if (bv::draw_slot(i) % 100 == (int)Slot::Boots) ed.hide_draw(i, true);
    const std::vector<uint8_t> off = quiet_frame();
    int changed = 0;
    for (size_t i = 54; i + 4 <= on.size(); i += 4) changed += !std::equal(on.begin() + i, on.begin() + i + 4, off.begin() + i);
    CHECK(changed > 1000);
}

// Bracelets are gloves whose hideFlags name no part: the hands are seen with them. Other gloves take their place.
CM_TEST(char_random_dat, bracelets_leave_the_hands) {
    constexpr uint32_t kSunshineBracelet = 13103, kPlainGloves = 166;
    constexpr int kBareHands = 102;
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    ce::Editor ed(dat);
    std::string err;
    CHECK(ed.set_race(race_named(ed, "HumanFemale"), err));
    for (const auto& [skin, hidden] : {std::pair{kSunshineBracelet, false}, std::pair{kPlainGloves, true}}) {
        ce::Editor::Picks p;
        p.skins[Slot::Gloves] = {skin};
        CHECK_EQ(pick(ed, dat, p), std::string());
        int hands = 0;
        for (int i = 0; i < ed.draw_count(); ++i)
            if (bv::draw_slot(i) == kBareHands) {
                ++hands;
                CHECK_EQ(ed.draw_hidden(i), hidden);
            }
        CHECK(hands > 0);
    }
}

// The body types that change the race's size (a norn man half as tall) are NPCs'.
CM_TEST(char_random_dat, body_types_keep_the_size) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    ce::Editor ed(dat);
    std::string err;
    CHECK(ed.set_race(race_named(ed, "NornMale"), err));
    CHECK((ed.look_choices().physiques == std::vector<int>{0, 1, 3, 4}));
    CHECK(ed.set_race(race_named(ed, "NornFemale"), err));
    CHECK((ed.look_choices().physiques == std::vector<int>{2, 3, 4, 5}));
    CHECK(ed.set_race(race_named(ed, "HumanMale"), err));
    CHECK_EQ(ed.look_choices().physiques.size(), size_t{8});
}

namespace {

namespace chat = castlemist::chat;

// Red, blue, green and yellow: a dye on the wrong channel is seen.
constexpr std::array<uint16_t, 4> kFourDyes = {1659, 1653, 1657, 1664};

chat::LookLink template_of(std::initializer_list<std::pair<int, uint16_t>> skins, std::array<uint16_t, 4> dyes) {
    chat::LookLink l;
    l.slots.resize(chat::look_slots(chat::kWardrobeLink).size());
    l.shown = 0x7fff;
    for (const auto& [at, skin] : skins) {
        l.slots[static_cast<size_t>(at)].skin = skin;
        if (chat::look_slots(chat::kWardrobeLink)[static_cast<size_t>(at)].dyes) l.slots[static_cast<size_t>(at)].dyes = dyes;
    }
    return l;
}
/// Requiem (light) with a staff, whose pieces all have four channels.
chat::LookLink dyed_template() { return template_of({{2, 8420}, {3, 8367}, {4, 8368}, {5, 8348}, {6, 8340}, {7, 8392}, {11, 4094}}, kFourDyes); }
/// The same under an outfit, with a greatsword.
chat::LookLink outfit_template() {
    chat::LookLink l = dyed_template();
    l.slots[8] = {9, {1653, 1664, 1659, 1657}};
    l.slots[11].skin = 4055;
    return l;
}
/// Runic Slayer (heavy) with a sword and a shield, without its helm and shoulders on show.
chat::LookLink hidden_template() {
    chat::LookLink l = template_of({{2, 9302}, {3, 9260}, {4, 9266}, {5, 9257}, {6, 9318}, {7, 9300}, {11, 4047}, {12, 4012}}, {1657, 1, 1659, 1});
    l.shown &= static_cast<uint16_t>(~(1u << 5 | 1u << 7));
    return l;
}
/// One the game made, from guildjen.com: its outfit and back item are hidden.
constexpr const char* kGameTemplate =
    "[&D7UfoRkBAAEAAQABACkDGQDmBEoAAQCCBRkADwDmBAEA9wDfBA8AAQABAOMHGQAPAOIBAQAeAw8A5gRKAAEAUx4BADEGAQDmBAkASgVKBUoFSgVLET8SQC/"
    "RHw4vCS/9fg==]";

/// The race's body with @p link on, as Character Creation puts it there.
std::vector<uint8_t> wear(ce::Editor& ed, const chat::LookLink& link, int race, const std::string& shot, std::string* said = nullptr) {
    const ce::WardrobeChange to = ce::with_wardrobe_link(ed, link, race);
    CHECK_EQ(to.error, std::string());
    if (said) *said = to.said + (to.said.empty() || to.hidden.empty() ? "" : " ") + to.hidden;
    std::vector<std::string> notes;
    std::string err;
    if (!ed.load_manifest(to.manifest, to.options, notes, err, to.outfit)) ::castlemist::test::fail(__FILE__, __LINE__, "load_manifest: " + err);
    for (const std::string& n : notes) std::printf("  %s: %s\n", shot.c_str(), n.c_str());
    CHECK(notes.empty());
    bv::zoom(0.8f);
    return frame(shot.c_str());
}

/// Each channel @p pieces have shows the link's dye for it.
int channels_right(const std::vector<castlemist::character::ManifestDye>& dyes, const chat::LookLink::Slot& slot) {
    int n = 0;
    for (const auto& d : dyes) {
        const uint16_t want = slot.dyes.at(static_cast<size_t>(d.slot));
        if (want <= chat::LookLink::kNoDye) continue;
        CHECK_EQ(d.color_id, uint32_t{want});
        ++n;
    }
    return n;
}

} // namespace

CM_TEST(char_wardrobe_link_dat, templates_on_two_races) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    ce::Editor ed(dat);
    std::string why;
    const auto game = ce::read_wardrobe_link(kGameTemplate, why);
    CHECK(game.has_value());
    const std::vector<std::pair<const char*, chat::LookLink>> all = {
        {"dyes", dyed_template()}, {"outfit", outfit_template()}, {"hidden", hidden_template()}, {"game", *game}};
    const auto in = [](const castlemist::character::CharacterManifest& m, const std::string& slot) {
        const auto it = std::find_if(m.pieces.begin(), m.pieces.end(), [&](const auto& p) { return p.slot == slot; });
        return it == m.pieces.end() ? nullptr : &*it;
    };
    for (const char* race_key : {"HumanFemale", "CharrMale"}) {
        const int race = race_named(ed, race_key);
        std::map<std::string, std::vector<uint8_t>> shots;
        for (const auto& [name, link] : all) {
            const std::string shot = std::string("wl-") + race_key + "-" + name;
            std::string said;
            shots[name] = wear(ed, link, race, shot, &said);
            std::printf("  %s: %s\n", shot.c_str(), said.c_str());
            castlemist::character::CharacterManifest worn, seen;
            castlemist::ripper::AssemblyOptions look;
            castlemist::character::WornOutfit over;
            ed.composed(worn, look, &over);
            ed.composed(seen, look);
            // All of it is on, each dye on its own channel.
            int channels = 0;
            for (size_t i = 1; i < 13; ++i) {
                if (!link.slots[i].skin || i == 9 || i == 10) continue;
                if (i == 8) {
                    CHECK_EQ(over.id, uint32_t{link.slots[i].skin});
                    for (const auto& [slot, dyes] : over.dyes) channels += channels_right(dyes, link.slots[i]);
                    continue;
                }
                const auto* p = in(worn, castlemist::armor::kWardrobeSlots[i]);
                if (!p) ::castlemist::test::fail(__FILE__, __LINE__, shot + ": nothing in " + castlemist::armor::kWardrobeSlots[i]);
                if (i >= 2 && i <= 7) channels += channels_right(p->dyes, link.slots[i]);
                if (over.hidden.count(p->slot) || (over.id && !over.hidden.count("Outfit"))) continue;
                CHECK(in(seen, p->slot) != nullptr);
            }
            std::printf("  %s: %d channels dyed\n", shot.c_str(), channels);
            CHECK(channels >= (std::string(name) == "dyes" ? 20 : 8));
            // The files and the photo have what is seen, no more.
            for (const std::string& gone : over.hidden) CHECK(gone == "Outfit" || in(seen, gone) == nullptr);
            // The way back is the link it came from.
            std::vector<std::string> lost;
            const auto back = ce::wardrobe_link_on_show(ed, link, lost);
            CHECK(back && lost.empty());
            CHECK_EQ(chat::encode_look(*back), chat::encode_look(link));
            // And on its own it is the same look.
            const auto made = ce::wardrobe_link_on_show(ed, std::nullopt, lost);
            CHECK(made.has_value());
            CHECK_EQ(differ(shots[name], wear(ed, *made, race, "wl-again")), 0);
            if (std::string_view(name) != "outfit" && std::string_view(name) != "hidden") continue;
            const auto dir = std::filesystem::temp_directory_path() / ("cm_wardrobe_link_" + std::to_string(GetCurrentProcessId()));
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            look.animations = false;
            const auto report = castlemist::ripper::assemble_character(seen, dat.file_info.file_path, (dir / "look.glb").string(), look);
            CHECK_EQ(report.error, std::string());
            CHECK(report.ok && std::filesystem::file_size(dir / "look.glb", ec) > 100000);
            std::filesystem::remove_all(dir, ec);
        }
        CHECK(differ(shots["dyes"], shots["outfit"]) > 5000);
        // Hidden pieces look as if they were not there, and come back with one click.
        chat::LookLink less = hidden_template();
        less.slots[5] = less.slots[7] = {};
        CHECK_EQ(differ(shots["hidden"], wear(ed, less, race, "wl-less")), 0);
        CHECK_EQ(differ(shots["hidden"], wear(ed, hidden_template(), race, "wl-hidden-again")), 0);
        ed.show_piece(Slot::Head, true);
        ed.show_piece(Slot::Shoulders, true);
        const auto whole = frame((std::string("wl-") + race_key + "-hidden-shown").c_str());
        CHECK(differ(shots["hidden"], whole) > 500);
        less = hidden_template();
        less.shown = 0x7fff;
        CHECK_EQ(differ(whole, wear(ed, less, race, "wl-whole")), 0);
        std::vector<std::string> lost;
        ed.show_piece(Slot::Head, false);
        CHECK_EQ(ce::wardrobe_link_on_show(ed, less, lost)->shown, uint16_t{0x7fff & ~(1u << 5)});
        // A hidden outfit covers nothing.
        less = *game;
        less.slots[8] = {};
        CHECK_EQ(differ(shots["game"], wear(ed, less, race, "wl-no-outfit")), 0);
    }
}

// Dressed by hand on the Ripper's Dress up page with the same skins and dyes: the same picture.
CM_TEST(char_wardrobe_link_dat, a_link_looks_as_the_same_dyes_in_the_ripper) {
    Gw2Dat& dat = dat_or_skip();
    if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    ContentMap cmap(dat);
    RipperApp app(dat);
    CHECK(shell::KeysTool::prepare(nullptr));
    {
        shell::KeysTool keys(app.wnd);
        keys.set_name("Fixture");
        keys.set_field_text(L"NOT-A-REAL-KEY-0004");
        keys.save();
    }
    shell::use_ripper_fixture(CM_TEST_DATA_DIR "/character");
    struct Handed {
        castlemist::character::CharacterManifest manifest;
        castlemist::ripper::AssemblyOptions look;
        castlemist::character::WornOutfit outfit;
    };
    std::vector<Handed> handed;
    {
        shell::RipperTool t(app.wnd);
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
        CHECK(pump_until([&] { return s.has_model() && !t.preview_busy() && !t.busy(); }, 180000));
        shell::DressTool& d = t.dress();
        d.open();
        CHECK(pump_until([&] { return !d.rows().empty(); }, 120000));
        const auto dress = [&](const char* key, const chat::LookLink::Slot& want) {
            const auto& slots = castlemist::armor::kDressSlots;
            d.select_slot(static_cast<int>(std::find_if(slots.begin(), slots.end(), [&](const auto& x) { return std::string_view(x.key) == key; }) - slots.begin()));
            if (std::string_view(key) == castlemist::armor::kOutfitSlot) d.set_outfit(want.skin);
            else
                for (size_t i = 0; i < d.found().size(); ++i)
                    if (d.rows()[d.found()[i]].skin == want.skin) {
                        d.pick(static_cast<int>(i));
                        break;
                    }
            for (int k = 0; k < 4; ++k) {
                if (d.channel() != k) d.open_channel(k);
                if (d.channel() != k) continue;   // the piece has no such channel
                const auto& cells = d.palette();
                const auto cell = std::find_if(cells.begin(), cells.end(), [&](const auto& c) { return c.id == want.dyes[static_cast<size_t>(k)]; });
                CHECK(cell != cells.end());
                d.pick_dye(static_cast<int>(cell - cells.begin()));
            }
        };
        t.on_open_game11 = [&](const auto& m, const auto& o, const auto& outfit) { handed.push_back({m, o, outfit}); };
        const auto picture = [&](const char* name) {
            CHECK(pump_until([&] { return !t.preview_busy() && !t.busy(); }, 180000));
            pump_until([] { return false; }, 400);
            CHECK(pump_until([&] { return !t.preview_busy() && !t.busy(); }, 180000));
            preview_frame(s, name);
            t.open_game11();
        };
        const chat::LookLink link = outfit_template();
        for (size_t i = 2; i < 8; ++i) dress(castlemist::armor::kWardrobeSlots[i], link.slots[i]);
        picture("wl-ripper-dyes");
        dress(castlemist::armor::kOutfitSlot, link.slots[8]);
        picture("wl-ripper-outfit");
    }
    CHECK_EQ(handed.size(), size_t{2});
    CHECK_EQ(handed[1].outfit.id, 9u);
    Surface surface;
    surface.start();
    ce::Editor ed(dat);
    for (size_t i = 0; i < handed.size(); ++i) {
        Handed& h = handed[i];
        std::erase_if(h.manifest.pieces, [](const auto& p) { return p.skin_type != "Armor"; });   // the link here has no weapons
        std::vector<std::string> notes;
        std::string err;
        if (!ed.load_manifest(h.manifest, h.look, notes, err, h.outfit)) ::castlemist::test::fail(__FILE__, __LINE__, "load_manifest: " + err);
        bv::zoom(0.8f);
        const auto ripper = frame(i ? "wl-game-ripper-outfit" : "wl-game-ripper-dyes");
        chat::LookLink link = i ? outfit_template() : dyed_template();
        link.slots[11] = {};
        CHECK_EQ(differ(ripper, wear(ed, link, ed.race(), i ? "wl-game-link-outfit" : "wl-game-link-dyes")), 0);
    }
}

namespace {

/// What is drawn over the flat background of a pane's frame, one byte a pixel, top row first.
struct Shape {
    int w = 0, h = 0, left = 0, right = -1, top = 0, bottom = -1, pixels = 0;
    std::vector<uint8_t> on;
};
Shape shape_of(const std::vector<uint8_t>& bmp) {
    Shape s;
    int32_t w = 0, h = 0;
    uint16_t bits = 0;
    std::memcpy(&w, &bmp[18], 4);
    std::memcpy(&h, &bmp[22], 4);
    std::memcpy(&bits, &bmp[28], 2);
    const int bytes = bits / 8;
    const size_t stride = (static_cast<size_t>(w) * bytes + 3) & ~size_t{3};
    s.w = s.left = w;
    s.h = s.top = std::abs(h);
    s.on.resize(static_cast<size_t>(s.w) * s.h);
    const auto at = [&](int x, int y) { return &bmp[54 + stride * static_cast<size_t>(h > 0 ? s.h - 1 - y : y) + static_cast<size_t>(x) * bytes]; };
    const uint8_t* back = at(0, 0);
    for (int y = 0; y < s.h; ++y)
        for (int x = 0; x < s.w; ++x) {
            const uint8_t* p = at(x, y);
            if (std::abs(p[0] - back[0]) + std::abs(p[1] - back[1]) + std::abs(p[2] - back[2]) < 12) continue;
            s.on[static_cast<size_t>(y) * s.w + x] = 1;
            ++s.pixels;
            s.left = std::min(s.left, x), s.right = std::max(s.right, x);
            s.top = std::min(s.top, y), s.bottom = std::max(s.bottom, y);
        }
    return s;
}

} // namespace

// The game's own cameras: every body is whole in Game preview, whatever the window's shape, and stands at
// the same place and as big in Full as in Game 1:1. CM_CHAR_EDITOR_SHOTS keeps the pictures.
CM_TEST(char_camera_dat, every_body_is_whole_and_the_same_in_both_renderers) {
    using Camera = castlemist::ui::CharacterView::Camera;
    Gw2Dat& dat = dat_or_skip();
    Surface main;
    main.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    app.state->hwnd_model_bgfx = main.wnd;
    SetWindowPos(app.wnd, nullptr, 0, 0, 1000, 760, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(app.wnd, SW_SHOWNOACTIVATE);
    const char* keep = std::getenv("CM_CHAR_EDITOR_SHOTS");
    const std::filesystem::path dir = keep && *keep ? std::filesystem::path(keep) : std::filesystem::temp_directory_path();
    const auto pane = [&](ce::CharCreator& c, const std::string& name) {
        const std::filesystem::path path = dir / (name + (keep && *keep ? "" : std::to_string(GetCurrentProcessId())) + ".bmp");
        RECT at{};
        CHECK(c.save_frame(path.string(), at));
        std::ifstream in(path, std::ios::binary);
        const std::vector<uint8_t> bmp((std::istreambuf_iterator<char>(in)), {});
        in.close();
        std::error_code ec;
        if (!(keep && *keep)) std::filesystem::remove(path, ec);
        return shape_of(bmp);
    };
    ce::CharCreator c(app.wnd, dat);
    CHECK_EQ(c.error(), std::string());
    CHECK(c.camera() == Camera::Preview);
    std::string why;
    c.on_built = [&why](const std::string& error, const std::vector<std::string>&) { why = error; };
    const RECT game_window{0, 0, 494, 670};
    for (const std::string race : {"AsuraMale", "AsuraFemale", "CharrMale", "CharrFemale", "HumanMale", "HumanFemale", "NornMale",
                                   "NornFemale", "SylvariMale", "SylvariFemale"}) {
        std::string error;
        why = "not built";
        c.set_mode(ce::PaneMode::Game11);
        CHECK(c.build(race_named(c.editor(), race.c_str()), error));
        CHECK(pump_until([&] { return !c.building(); }, 180000));
        CHECK_EQ(why, std::string());
        std::map<std::string, Shape> seen;
        for (const bool full : {false, true}) {
            if (full) {
                const int n = c.composed_count();
                c.set_mode(ce::PaneMode::Full);
                CHECK(pump_until([&] { return c.composed_count() > n && !c.busy(); }, 180000));
                c.set_grid(false);
            }
            for (const auto& [camera, called] : {std::pair{Camera::Free, "free"}, std::pair{Camera::Preview, "preview"}, std::pair{Camera::Face, "face"}}) {
                c.place(game_window);
                c.set_camera(camera);
                pump_until([] { return false; }, 250);   // the glide
                const std::string name = race + "-" + called + (full ? "-full" : "-game");
                const Shape s = seen[name] = pane(c, "camera-" + name);
                std::printf("  %s: x %d..%d of %d, y %d..%d of %d\n", name.c_str(), s.left, s.right, s.w, s.top, s.bottom, s.h);
                if (camera != Camera::Preview) continue;
                CHECK(s.pixels > 10000);
                for (const RECT& r : {game_window, RECT{0, 0, 900, 500}, RECT{0, 0, 300, 700}}) {
                    c.place(r);
                    const Shape any = pane(c, "camera-" + name + "-" + std::to_string(r.right));
                    CHECK(any.top > 2 && any.bottom < any.h - 3 && any.left > 2 && any.right < any.w - 3);
                    CHECK(std::abs(any.left + any.right - any.w) < any.w / 5);
                }
            }
        }
        for (const char* called : {"preview", "face"}) {
            const Shape &a = seen[race + "-" + called + "-game"], &b = seen[race + "-" + called + "-full"];
            int both = 0;
            for (size_t i = 0; i < a.on.size(); ++i) both += a.on[i] && b.on[i];
            const double alike = double(both) / std::max(1, a.pixels + b.pixels - both);
            std::printf("  %s %s: the two renderers cover %.1f %% alike\n", race.c_str(), called, 100 * alike);
            CHECK(alike > 0.95);
        }
    }
}

// ---- an NPC's look ----------------------------------------------------------------------

namespace {

namespace npc = castlemist::npc;

struct KnownNpc {
    uint32_t id;
    const char* race;
    uint64_t look;
    std::vector<npc::Weapon> weapons;
    const char* name;   // of its look
};
/// Well-known ones and nameless guards of the five races, from the catalogue of 2026-12-30.
const std::vector<KnownNpc>& known_npcs() {
    static const std::vector<KnownNpc> all = {
        {5717, "humanfemale", 0x101738aaull, {}, "jennah"},
        {1203, "humanmale", 0x38277b250ull, {{200, 0, 4522, 64488}, {208, 0, 3432, 64478}}, "prlogan"},
        {21538, "humanmale", 0x22e5738277b250ull, {{200, 0, 4522, 64488}, {208, 0, 3432, 64478}}, "prlogannewh"},   // an outfit
        {1269, "humanmale", 0x100000009100c8b3ull, {{200, 0, 4522, 64488}, {208, 0, 4012, 57013}}, "seraphb"},
        {2545, "humanfemale", 0x100000066c873d2cull, {{200, 0, 4609, 64572}}, "lionhvy"},
        {1697, "nornfemale", 0x1249650ull, {{200, 0, 4703, 64468}}, "preir"},
        {11884, "nornmale", 0xd905a140642ull, {{200, 0, 3713, 561594}, {208, 0, 3722, 561585}}, "brahamarm"},
        {5384, "nornmale", 0x1000000028c73d2cull, {{200, 0, 4602, 64539}, {208, 0, 4601, 64650}}, "lionlt"},
        {1694, "charrmale", 0xb1bd94cca50ull, {{200, 0, 3540, 1767446}}, "prrytlock"},
        {11879, "charrfemale", 0x30f90e0eull, {{200, 0, 3372, 561576}}, "npcrox"},
        {5377, "charrfemale", 0x200000066c873d2cull, {{200, 0, 3555, 64529}, {208, 0, 4622, 64524}}, "lionhvyb"},
        {3048, "asurafemale", 0x54a7ea50ull, {{200, 0, 5061, 63039}, {208, 0, 3346, 64492}}, "przojja"},
        {13013, "asurafemale", 0x96a434ull, {}, "taimi"},
        {6038, "asuramale", 0x245585a5184b0ull, {{200, 0, 4062, 64037}}, "peacemaker"},
        {3580, "sylvarifemal", 0x2a28908e50ull, {{200, 0, 5101, 64463}, {208, 0, 5101, 64463}}, "prcaithe"},
        {3149, "sylvarimale", 0x15d20950195250ull, {}, "prtrahearne"},
        {3980, "sylvarimale", 0x1000000028c73d2cull, {{200, 0, 4602, 64539}, {208, 0, 4601, 64650}}, "lionlts"},
    };
    return all;
}
npc::NpcRecord record_of(const KnownNpc& k) {
    npc::NpcRecord r;
    r.id = k.id, r.race = k.race, r.looks = {{k.race, k.look}}, r.weapons = k.weapons;
    return r;
}

ce::NpcLookChange wear_npc(ce::Editor& ed, const npc::NpcRecord& of, bool whole, int race, const std::string& what) {
    ce::NpcLookChange to = ce::with_npc_look(ed, of, whole, race);
    if (!to.error.empty()) ::castlemist::test::fail(__FILE__, __LINE__, what + ": " + to.error);
    std::vector<std::string> notes;
    std::string err;
    if (!ed.load_manifest(to.manifest, to.options, notes, err, to.outfit)) ::castlemist::test::fail(__FILE__, __LINE__, what + ": " + err);
    for (const std::string& n : notes) ::castlemist::test::fail(__FILE__, __LINE__, what + ": " + n);
    std::printf("  %s: %s\n", what.c_str(), to.said.c_str());
    return to;
}

/// The character on show as Full and the files make it.
std::shared_ptr<ModelPreview> composed_model(const ce::Editor& ed, Gw2Dat& dat, const std::function<void(castlemist::ripper::AssemblyOptions&)>& change) {
    castlemist::character::CharacterManifest m;
    castlemist::ripper::AssemblyOptions look;
    ed.composed(m, look);
    change(look);
    auto model = std::make_shared<ModelPreview>();
    const auto report = castlemist::ripper::assemble_character_model(m, dat.file_info.file_path, *model, look);
    CHECK_EQ(report.error, std::string());
    CHECK(report.ok);
    castlemist::ui::fit_model_bounds(*model);
    return model;
}

} // namespace

// All of an NPC on a character: the Ripper makes the same picture of it as the NPC catalogue of the NPC.
CM_TEST(char_npc_look_dat, the_whole_look_is_the_npc) {
    Gw2Dat& dat = dat_or_skip();
    if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    ContentMap cmap(dat);
    RipperApp app(dat);
    ShowWindow(app.wnd, SW_SHOWNOACTIVATE);
    auto view = castlemist::ui::ModelSurface::create(app.wnd);
    CHECK(view != nullptr);
    view->place(RECT{0, 0, kW, kH});
    view->set_grid(false);
    Surface surface;
    surface.start();
    ce::Editor ed(dat);
    using Mode = castlemist::ui::ModelSurface::Mode;
    for (const KnownNpc& k : known_npcs()) {
        const std::string stem = std::string("npc-") + k.name;
        const npc::NpcRecord of = record_of(k);
        const auto made = npc::npc_model(dat, of);
        CHECK(made.model != nullptr);
        castlemist::ui::fit_model_bounds(*made.model);
        view->set_mode(Mode::Full);
        view->set_model(made.model);
        const auto theirs = preview_frame(*view, (stem + "-npc-full").c_str());
        view->set_mode(Mode::Shader);
        preview_frame(*view, (stem + "-npc-shader").c_str());

        const auto to = wear_npc(ed, of, true, -1, stem);
        ed.set_clip(-1);
        bv::zoom(0.8f);
        frame((stem + "-char-game11").c_str());
        view->set_mode(Mode::Full);
        view->set_model(composed_model(ed, dat, [](auto& o) { o.hide_covered_body = true; }));
        preview_frame(*view, (stem + "-char-full").c_str());
        // With its weapons away and its helm's paint on the face, as an NPC has them.
        view->set_model(composed_model(ed, dat, [](auto& o) {
            o.hide_covered_body = o.painted_skin = true;
            o.weapons = castlemist::ripper::WeaponPlacement::Stowed;
        }));
        const auto ours = preview_frame(*view, (stem + "-char-as-npc").c_str());
        std::printf("  %s: %d of %d pixels differ, %d by more than 3 levels of light\n", stem.c_str(), differ(theirs, ours), drawn(theirs), differ_by(theirs, ours, 3));
        CHECK(drawn(theirs) > 5000);
        // The dyes' own numbers for the look's bytes round a level or two apart; anything else would show.
        CHECK(differ_by(theirs, ours, 3) * 1000 < drawn(theirs));

        // Piece by piece: the same place in the Composite file.
        std::string why;
        const auto look = npc::npc_assembly(of, 0, *ed.composite_file(), &why);
        CHECK(look.has_value());
        castlemist::character::CharacterManifest seen;
        castlemist::ripper::AssemblyOptions options;
        ed.composed(seen, options);
        for (const auto& p : look->manifest.pieces) {
            if (p.slot == "HelmAquatic") continue;
            const auto on = std::find_if(seen.pieces.begin(), seen.pieces.end(), [&](const auto& q) { return q.slot == p.slot; });
            if (on == seen.pieces.end()) ::castlemist::test::fail(__FILE__, __LINE__, stem + ": nothing in " + p.slot);
            if (p.skin_type == "Armor") CHECK_EQ(on->skin_token, p.skin_token);
        }
        CHECK_EQ(options.face, look->options.face);
        CHECK_EQ(options.hair, look->options.hair);
        CHECK(options.physique == look->options.physique && options.npc_build == look->options.npc_build);
        CHECK_EQ(to.outfit.id != 0, k.id == 21538);
    }
}

// The clothes alone, on the character on show and on other races, and as a link.
CM_TEST(char_npc_look_dat, the_clothes_go_on_other_races_and_into_a_link) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    ce::Editor ed(dat);
    const std::array<const char*, 4> races = {"NornFemale", "CharrMale", "AsuraFemale", "HumanMale"};
    size_t at = 0;
    for (const KnownNpc& k : known_npcs()) {
        const npc::NpcRecord of = record_of(k);
        const std::string stem = std::string("npc-") + k.name;
        std::string err;
        // Somebody of another race is on show, with a face of its own.
        const int race = race_named(ed, races[at++ % races.size()]);
        CHECK(ed.set_race(race, err));
        castlemist::character::CharacterManifest before, after;
        castlemist::ripper::AssemblyOptions was, now;
        ed.composed(before, was);
        ce::NpcLookChange to = wear_npc(ed, of, false, race, stem + " on " + ed.races()[(size_t)race]);
        ed.composed(after, now);
        CHECK_EQ(before.race + before.gender, after.race + after.gender);
        CHECK(was.face == now.face && was.hair == now.hair && was.skin_tint == now.skin_tint && now.npc_build == -1);
        bv::zoom(0.8f);
        const auto first = frame((stem + "-clothes-" + ed.races()[(size_t)race]).c_str());
        CHECK(drawn(first) > 5000);

        // The pieces no player has are left out of the link, and the rest of it is the same clothes.
        std::vector<std::string> left_out;
        bool close = false;
        const auto link = ce::wardrobe_link_on_show(ed, std::nullopt, left_out, &close);
        CHECK(link.has_value());
        std::printf("    link: %zu left out (%s)%s\n", left_out.size(), ce::words_of(left_out).c_str(), close ? ", close dyes" : "");
        castlemist::character::WornOutfit over;
        ed.composed(after, now, &over);
        const auto again = ce::with_wardrobe_link(ed, *link, race);
        CHECK_EQ(again.outfit.id, over.id);
        for (const auto& p : again.manifest.pieces) {
            const auto on = std::find_if(after.pieces.begin(), after.pieces.end(), [&](const auto& q) { return q.slot == p.slot; });
            CHECK(on != after.pieces.end());
            if (p.skin_type == "Armor") CHECK_EQ(on->skin_token, p.skin_token);
        }
        CHECK_EQ(again.manifest.pieces.size() + left_out.size(), after.pieces.size());

        // On to the NPC's own race: what the race before had no model of is there again.
        const int own = race_named(ed, npc::player_race(of, 0).c_str());
        to = ce::with_clothes_on(ed, to.kept, own);
        CHECK_EQ(to.error, std::string());
        std::vector<std::string> notes;
        CHECK(ed.load_manifest(to.manifest, to.options, notes, err, to.outfit));
        CHECK(notes.empty() && to.kept.empty());
        ed.composed(after, now);
        const auto look = npc::npc_assembly(of, 0, *ed.composite_file());
        for (const auto& p : look->manifest.pieces)
            if (p.slot != "HelmAquatic")
                CHECK(std::any_of(after.pieces.begin(), after.pieces.end(), [&](const auto& q) { return q.slot == p.slot && (p.skin_type != "Armor" || q.skin_token == p.skin_token); }));
    }
}

namespace {

namespace character = castlemist::character;

struct ClosetFolder {
    std::filesystem::path dir = std::filesystem::temp_directory_path() / ("cm_closet_dat_" + std::to_string(GetCurrentProcessId()));
    ClosetFolder() { std::filesystem::create_directories(dir); }
    ~ClosetFolder() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

size_t private_mb() {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof pmc;
    return GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof pmc) ? pmc.PrivateUsage >> 20 : 0;
}

} // namespace

// Saved, lost, read from the file and put on again: the same picture. Its small picture is drawn once. Two of
// them side by side are the same too, turned and zoomed by one hand. CM_CHAR_EDITOR_SHOTS keeps the pictures.
CM_TEST(char_closet_dat, a_saved_look_comes_back_as_it_was) {
    using Camera = castlemist::ui::CharacterView::Camera;
    Gw2Dat& dat = dat_or_skip();
    Surface main;
    main.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    app.state->hwnd_model_bgfx = main.wnd;
    SetWindowPos(app.wnd, nullptr, 0, 0, 1000, 760, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(app.wnd, SW_SHOWNOACTIVATE);
    const char* keep = std::getenv("CM_CHAR_EDITOR_SHOTS");
    const std::filesystem::path shots = keep && *keep ? std::filesystem::path(keep) : std::filesystem::temp_directory_path();
    const auto pane = [&](ce::CharCreator& c, const std::string& name) {
        pump_until([] { return false; }, 260);   // the glide
        const std::filesystem::path path = shots / ("closet-" + name + (keep && *keep ? "" : std::to_string(GetCurrentProcessId())) + ".bmp");
        RECT at{};
        CHECK(c.save_frame(path.string(), at));
        std::ifstream in(path, std::ios::binary);
        std::vector<uint8_t> bmp((std::istreambuf_iterator<char>(in)), {});
        in.close();
        std::error_code ec;
        if (!(keep && *keep)) std::filesystem::remove(path, ec);
        return bmp;
    };
    ce::CharCreator c(app.wnd, dat);
    CHECK_EQ(c.error(), std::string());
    c.place(RECT{0, 0, 490, 700});
    std::string why, error;
    const auto built = [&](bool started) {
        CHECK_EQ(error, std::string());
        CHECK(started);
        CHECK(pump_until([&] { return !c.building(); }, 180000));
        CHECK_EQ(why, std::string());
    };
    c.on_built = [&why](const std::string& e, const std::vector<std::string>& notes) {
        why = e;
        for (const std::string& n : notes) std::printf("  left out: %s\n", n.c_str());
    };
    CHECK(!c.editor().races().empty());   // reads it
    const auto comp = c.editor().composite_file();
    CHECK(comp != nullptr);
    const auto stand = [&](ce::CharCreator& who) {
        std::vector<std::string> names;
        for (int i = 0; i < who.editor().clip_count(); ++i) names.push_back(who.editor().clip_name(i));
        who.play_clip(pv::idle_clip(names));
        who.pause_on_frame(12);
    };

    ClosetFolder folder;
    character::ClosetStore store(folder.dir / "closet.json");
    CHECK(store.load(error));
    std::map<std::string, std::vector<uint8_t>> seen;
    std::vector<std::string> ids;
    for (const auto& [name, race, link] : {std::tuple{"dyed", "HumanFemale", dyed_template()}, std::tuple{"hidden", "CharrMale", hidden_template()},
                                           std::tuple{"outfit", "SylvariMale", outfit_template()}}) {
        const ce::WardrobeChange to = ce::with_wardrobe_link(c.editor(), link, race_named(c.editor(), race));
        CHECK_EQ(to.error, std::string());
        built(c.build(to.manifest, to.options, error, to.outfit));
        stand(c);
        const auto fresh = pane(c, std::string(name) + "-fresh");
        const ce::ClosetChange same = ce::with_closet_look(*ce::closet_look_on_show(c.editor()), *comp);
        built(c.build(same.manifest, same.options, error, same.outfit, same.extras));
        stand(c);
        CHECK_EQ(differ(fresh, pane(c, std::string(name) + "-fresh-again")), 0);
        // What only this window has: another hair, a colour, an empty slot.
        c.on_changed = [&](Slot, const std::string& e) { CHECK_EQ(e, std::string()); };
        c.step(Slot::Hair, 1);
        if (std::string(name) == "dyed") c.remove(Slot::Gloves);
        CHECK(pump_until([&] { return !c.changing(); }, 60000));
        CHECK(c.editor().set_piece_color(Slot::Hair, ce::Rgb{230, 60, 40}, error));
        c.edited();
        c.on_changed = {};
        stand(c);
        seen[name] = pane(c, std::string(name) + "-saved");
        CHECK(drawn(seen[name]) > 10000);
        std::optional<character::ClosetLook> look = ce::closet_look_on_show(c.editor());
        CHECK(look.has_value());
        look->name = name;
        for (const auto& p : look->pieces) CHECK(p.skin != 0);
        CHECK(store.add(*look, error));
        ids.push_back(look->id);
        std::printf("  %s is called \"%s\"\n", name, ce::closet_name_for(*look, {}).c_str());
    }

    // As if the program had been closed.
    character::ClosetStore again(folder.dir / "closet.json");
    CHECK(again.load(error));
    CHECK_EQ(again.looks().size(), size_t{3});
    for (const std::string& id : ids) {
        const character::ClosetLook look = *again.find(id);
        const ce::ClosetChange to = ce::with_closet_look(look, *comp);
        CHECK_EQ(to.error, std::string());
        CHECK(to.left_out.empty());
        built(c.build(to.manifest, to.options, error, to.outfit, to.extras));
        stand(c);
        const auto worn = pane(c, look.name + "-worn");
        // The hair was changed after the build, and the view's depth goes by the size of what was built: where two
        // surfaces all but touch, a pixel can turn. Built from a look both times there is no difference at all.
        const int off = differ(seen[look.name], worn);
        const ce::ClosetChange twice = ce::with_closet_look(*ce::closet_look_on_show(c.editor()), *comp);
        built(c.build(twice.manifest, twice.options, error, twice.outfit, twice.extras));
        stand(c);
        const int off_twice = differ(worn, pane(c, look.name + "-worn-twice"));
        std::printf("  %s: %d pixels differ, %d the second time\n", look.name.c_str(), off, off_twice);
        CHECK(off < 50);   // of 343000
        CHECK_EQ(off_twice, 0);
        for (const auto& d : ce::closet_differences(look, *ce::closet_look_on_show(c.editor()))) std::printf("  %s: %s | %s\n", d.what.c_str(), d.left.c_str(), d.right.c_str());
        CHECK(ce::closet_differences(look, *ce::closet_look_on_show(c.editor())).empty());
    }

    // Only the clothes, on the sylvari who is there now: its body stays, what does not fit is said.
    {
        const auto before = *ce::closet_look_on_show(c.editor());
        for (size_t i = 0; i < 2; ++i) {
            const character::ClosetLook& look = *again.find(ids[i]);
            const ce::ClosetChange to = ce::with_closet_clothes(c.editor(), look);
            CHECK_EQ(to.error, std::string());
            for (const std::string& s : to.left_out) std::printf("  %s\n", s.c_str());
            built(c.build(to.manifest, to.options, error, to.outfit, to.extras));
            stand(c);
            CHECK(drawn(pane(c, look.name + "-on-sylvari")) > 10000);
            const auto now = *ce::closet_look_on_show(c.editor());
            CHECK_EQ(now.race_key(), std::string("SylvariMale"));
            CHECK(now.face == before.face && now.hair == before.hair);
            CHECK_EQ(now.outfit, 0u);
            CHECK_EQ(now.pieces.size() + to.left_out.size(), look.pieces.size());
            for (const auto& d : ce::closet_differences(look, now))
                if (d.what != "Race" && to.left_out.empty()) ::castlemist::test::fail(__FILE__, __LINE__, look.name + ": " + d.what + ": " + d.left + " | " + d.right);
        }
    }

    // The small pictures: drawn once, then read; made anew they are the same.
    std::map<std::string, std::vector<uint8_t>> small;
    const auto pictures = [&](int drawn_now) {
        ce::ClosetPictures p(app.wnd, dat);
        const DWORD start = GetTickCount();
        for (const std::string& id : ids) p.get(*again.find(id), again.picture(id), comp);
        CHECK(pump_until([&] { return !p.busy() && std::all_of(ids.begin(), ids.end(), [&](const std::string& id) { return p.get(*again.find(id), again.picture(id), comp); }); }, 180000));
        std::printf("  3 small pictures, %d drawn: %lu ms\n", p.drawn(), GetTickCount() - start);
        CHECK_EQ(p.drawn(), drawn_now);
        for (const std::string& id : ids) {
            const auto* one = p.get(*again.find(id), again.picture(id), comp);
            CHECK_EQ(one->px.size(), size_t{ce::ClosetPictures::kWidth * ce::ClosetPictures::kHeight * 4});
            int on = 0;
            for (size_t i = 3; i < one->px.size(); i += 4) on += one->px[i] > 200;
            CHECK(on > 5000);
            if (small.count(id)) CHECK(small[id] == one->px);
            small[id] = one->px;
        }
        pump_until([] { return false; }, 300);   // the files
    };
    pictures(3);
    for (const std::string& id : ids) {
        CHECK(std::filesystem::file_size(again.picture(id)) > 5000);
        if (keep && *keep) std::filesystem::copy_file(again.picture(id), shots / ("closet-small-" + again.find(id)->name + ".png"), std::filesystem::copy_options::overwrite_existing);
    }
    pictures(0);
    std::filesystem::remove(again.picture(ids[0]));
    std::ofstream(again.picture(ids[1]), std::ios::binary | std::ios::trunc) << "no picture";
    pictures(2);

    // Side by side.
    {
        const size_t before = private_mb();
        ce::SideBySide two(app.wnd, dat, c);
        const character::ClosetLook& look = *again.find(ids[0]);
        const DWORD start = GetTickCount();
        CHECK(two.show(nullptr, look, *comp, error));
        two.place(RECT{0, 0, 1000, 700}, 2);
        CHECK(pump_until([&] { return !two.busy(); }, 180000));
        std::printf("  the second one: %lu ms, %zu MB more\n", GetTickCount() - start, private_mb() - before);
        CHECK_EQ(bv::view_count(), 2);
        CHECK(two.left() == &c && two.right()->live());
        // The same look left and right is the same picture, whatever is done to one of them. A pixel at an edge
        // can turn: the two were built at different times.
        CHECK(two.show(&look, look, *comp, error));
        two.place(RECT{0, 0, 1000, 700}, 2);
        CHECK(pump_until([&] { return !two.busy(); }, 180000));
        CHECK_EQ(bv::view_count(), 3);
        std::printf("  three views: %zu MB more\n", private_mb() - before);
        CHECK(two.left() != &c);
        for (const Camera camera : {Camera::Face, Camera::Preview}) {
            two.left()->set_camera(camera);
            CHECK(two.right()->camera() == camera);
            CHECK(c.camera() == camera);
            const std::string name = camera == Camera::Face ? "two-face" : "two-preview";
            const auto left = pane(*two.left(), name + "-left"), right = pane(*two.right(), name + "-right");
            CHECK(drawn(left) > 10000);
            CHECK(differ(left, right) < 20);
        }
        two.right()->play_clip(-1);
        two.follow();   // the clip and the moment of the one on show
        CHECK(differ(pane(*two.left(), "two-left"), pane(*two.right(), "two-right")) < 20);
        two.hide();
    }
    CHECK_EQ(bv::view_count(), 1);
    c.place(RECT{0, 0, 490, 700});
    CHECK(c.live());
    CHECK(drawn(pane(c, "after")) > 10000);
}

namespace {

/// The numbers of a file, for whether two are the same.
std::string file_print(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    uint64_t h = 1469598103934665603ull, n = 0;
    for (std::istreambuf_iterator<char> at(in), end; at != end; ++at, ++n) h = (h ^ static_cast<uint8_t>(*at)) * 1099511628211ull;
    return std::to_string(n) + ":" + std::to_string(h);
}

} // namespace

// Everything Character Creation can change, one after another, then all the way back and all the way on again, the
// window's own way: at each step the same state, the same picture and the same file as it was there.
CM_TEST(char_undo_dat, every_change_goes_back_and_comes_again) {
    Gw2Dat& dat = dat_or_skip();
    Surface main;
    main.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    app.state->hwnd_model_bgfx = main.wnd;
    ShowWindow(app.wnd, SW_SHOWNOACTIVATE);
    const char* keep = std::getenv("CM_CHAR_EDITOR_SHOTS");
    const bool kept = keep && *keep;
    const std::filesystem::path shots = kept ? std::filesystem::path(keep) : std::filesystem::temp_directory_path();
    const std::string pid = std::to_string(GetCurrentProcessId());
    ce::CharCreator c(app.wnd, dat);
    CHECK_EQ(c.error(), std::string());
    c.place(RECT{0, 0, 420, 560});
    c.set_camera(castlemist::ui::CharacterView::Camera::Preview);
    c.seed(21);
    std::string error, failed;
    const auto fails = [&](const std::string& why) {
        if (!why.empty()) failed += (failed.empty() ? "" : "; ") + why;
    };
    c.on_built = [&](const std::string& e, const std::vector<std::string>&) { fails(e); };
    c.on_changed = [&](Slot, const std::string& e) { fails(e); };
    c.on_infused = [&](const std::string& e) { fails(e); };
    std::string undone;
    c.on_undone = [&](const std::string& what, bool again, const std::string& e) { undone = (again ? "+" : "-") + what, fails(e); };
    ce::CharWardrobe wardrobe(dat);
    const auto still = [&] { CHECK(pump_until([&] { return !c.building() && !c.changing(); }, 180000)); };

    struct Seen {
        std::string what;   // the step that led here
        std::shared_ptr<const ce::Editor::State> state;
        std::vector<uint8_t> picture;
        std::string file;
    };
    const auto look_at = [&](const std::string& name) {
        Seen s;
        s.state = c.editor().state();
        c.reset_view();
        const std::filesystem::path bmp = shots / ("undo-" + name + (kept ? "" : pid) + ".bmp");
        // The view glides there: until two pictures in a row are the same.
        int off = 1;
        for (int i = 0; i < 12 && off; ++i) {
            pump_until([] { return false; }, 260);
            RECT at{};
            CHECK(c.save_frame(bmp.string(), at));
            std::ifstream in(bmp, std::ios::binary);
            std::vector<uint8_t> now((std::istreambuf_iterator<char>(in)), {});
            off = s.picture.empty() ? 1 : differ(s.picture, now);
            s.picture = std::move(now);
            if (off && i > 1) std::printf("    %s: picture %d still moves, %d pixels\n", name.c_str(), i, off);
        }
        std::error_code ec;
        if (!kept) std::filesystem::remove(bmp, ec);
        CHECK(drawn(s.picture) > 5000);
        castlemist::character::CharacterManifest m;
        castlemist::ripper::AssemblyOptions look;
        c.editor().composed(m, look);
        look.animations = false;
        const std::filesystem::path glb = std::filesystem::temp_directory_path() / ("cm_undo_" + pid + ".glb");
        const auto report = castlemist::ripper::assemble_character(m, dat.file_info.file_path, glb.string(), look);
        CHECK_EQ(report.error, std::string());
        s.file = file_print(glb);
        std::filesystem::remove(glb, ec);
        return s;
    };

    std::vector<Seen> seen;
    const auto step = [&](const std::string& what, const std::function<void()>& change) {
        change();
        still();
        if (!failed.empty()) ::castlemist::test::fail(__FILE__, __LINE__, what + ": " + failed);
        const std::string said = c.undo_what();
        if (what.back() == '*' ? said.rfind(what.substr(0, what.size() - 1), 0) != 0 : said != what)
            ::castlemist::test::fail(__FILE__, __LINE__, what + ": it says \"" + said + "\"");
        CHECK_FALSE(c.can_redo());
        seen.push_back(look_at(std::to_string(seen.size())));
        seen.back().what = said;
        const Seen &before = seen[seen.size() - 2], &now = seen.back();
        CHECK_FALSE(ce::Editor::same(*before.state, *now.state));
        std::printf("  %2zu %s: %d pixels differ%s\n", seen.size() - 1, said.c_str(), differ(before.picture, now.picture), before.file == now.file ? ", the same file" : "");
        std::fflush(stdout);
    };
    const auto ask = [](SourceKind kind, uint32_t id) {
        ce::SlotRequest rq;
        rq.kind = kind;
        rq.text = std::to_string(id);
        return rq;
    };

    CHECK_FALSE(c.can_undo());
    CHECK(c.build(race_named(c.editor(), "HumanFemale"), error));
    CHECK_FALSE(c.can_undo());
    still();
    CHECK_FALSE(c.can_undo());   // the first one is where it starts
    CHECK_EQ(c.undo_tip(), std::string("Nothing to undo"));
    wardrobe.load(c.editor());
    CHECK(pump_until([&] { return wardrobe.state() == ce::CharWardrobe::State::Ready || wardrobe.state() == ce::CharWardrobe::State::NoNames; }, 120000));
    seen.push_back(look_at("0"));

    step("Chest armor", [&] { c.wear(Slot::Chest, ask(SourceKind::Skin, 131)); });
    CHECK_EQ(c.undo_tip(), std::string("Undo: Chest armor (Ctrl+Z)"));
    step("Leg armor", [&] { c.wear(Slot::Legs, ask(SourceKind::Skin, 132)); });
    step("Gloves", [&] { c.wear(Slot::Gloves, ask(SourceKind::Skin, 246)); });
    step("Boots", [&] { c.wear(Slot::Boots, ask(SourceKind::Skin, 140)); });
    step("Boots", [&] { c.step(Slot::Boots, 1); });
    step("Hair", [&] { c.step(Slot::Hair, 1); });
    step("Face", [&] { c.step(Slot::Face, 1); });
    step("Back item", [&] { c.wear(Slot::Back, ask(SourceKind::Skin, 10084)); });
    ce::SlotRequest fang = ask(SourceKind::ModelFile, kFangModel);
    step("Main hand", [&] { c.wear(Slot::MainHand, fang); });
    fang.wield = static_cast<int>(castlemist::render::character::Wield::Stowed);
    step("Main hand", [&] { c.wear(Slot::MainHand, fang); });
    // One set of dyes, on all of it.
    const castlemist::cmap::Palette* palette = castlemist::ripper::dye_palette();
    CHECK(palette != nullptr);
    const std::vector<ce::DyeColour> book = ce::dye_book(*palette);
    ce::DyeSet set{};
    for (size_t i = 0; i < 4; ++i) set[i] = book[(i * 2 + 1) * book.size() / 8].id;
    step("Dyes", [&] { c.dye(ce::set_picks(*palette, ce::dyeable(c.editor()), set)); });
    // A slider is held, pulled and let go.
    const castlemist::face::SliderSet* sliders = c.editor().face_sliders();
    CHECK(sliders && !sliders->sliders.empty());
    const auto works = std::find_if(sliders->sliders.begin(), sliders->sliders.end(), [&](const auto& s) { return c.editor().face_slider_works(s); });
    CHECK(works != sliders->sliders.end());
    const std::string slider = works->name;
    const auto pull = [&](int to, bool held) { c.edit([&](ce::Editor& ed) { ed.set_face_slider(slider, static_cast<float>(to) / 100.0f); }, held); };
    step(works->group + ": " + works->label, [&] {
        for (int v = 50; v <= 100; v += 5) pull(v, true);
        pull(100, false);
    });
    const size_t steps_before = seen.size();
    pull(20, true);   // and back to where it was: no step
    pull(100, true);
    pull(100, false);
    CHECK_EQ(c.undo_what(), seen.back().what);
    CHECK(ce::Editor::same(*c.editor().state(), *seen.back().state, true));
    step("Skin tone", [&] { c.edit([](ce::Editor& ed) { ed.set_skin_tone(ce::Rgb{120, 80, 60}); }); });
    step("Color of the hair", [&] { c.edit([&](ce::Editor& ed) { CHECK(ed.set_piece_color(Slot::Hair, ce::Rgb{230, 60, 40}, error)); }); });
    step("Hide the gloves", [&] { c.edit([](ce::Editor& ed) { ed.show_piece(Slot::Gloves, false); }); });
    step("Meshes", [&] { c.edit([](ce::Editor& ed) { for (int i = 0; i < ed.draw_count() / 2; ++i) ed.hide_draw(i, true); }); });
    c.edit([](ce::Editor& ed) { ed.flip(); });   // only another way to look at it
    c.edit([](ce::Editor& ed) { ed.flip(); });
    CHECK_EQ(c.undo_what(), std::string("Meshes"));
    step("Infusion", [&] { c.infuse(79639); });
    step("Outfit", [&] { c.wear(Slot::Outfit, ask(SourceKind::Outfit, 9)); });
    if (c.editor().outfit_has_helm()) step("Hide the outfit's headgear", [&] { c.edit([](ce::Editor& ed) { ed.show_outfit_helm(false); }); });
    step("Dyes", [&] { c.dye(ce::set_picks(*palette, ce::dyeable(c.editor()), {set[2], set[3], set[0], set[1]})); });
    step("Hide the outfit", [&] { c.edit([](ce::Editor& ed) { ed.show_piece(Slot::Outfit, false); }); });
    step("Outfit", [&] { c.remove(Slot::Outfit); });
    step("Random look", [&] { c.randomize(ce::RandomPick::Look, wardrobe.rows()); });
    step("Random armor", [&] { c.randomize(ce::RandomPick::Armor, wardrobe.rows()); });
    step("Random weapons", [&] { c.randomize(ce::RandomPick::Weapons, wardrobe.rows()); });
    step("Random dyes", [&] { c.randomize(ce::RandomPick::Dyes, wardrobe.rows()); });
    step("Boots", [&] { c.remove(Slot::Boots); });
    step("Infusion", [&] { c.infuse(0); });
    // Whole characters: a wardrobe link, a look of the closet, an NPC, another race, the same one anew.
    const auto dressed = std::make_shared<std::string>("link");
    step("Wardrobe link", [&] {
        const auto to = ce::with_wardrobe_link(c.editor(), hidden_template(), c.editor().race());
        CHECK(c.build(to.manifest, to.options, error, to.outfit, nullptr, "Wardrobe link"));
    });
    c.keep(dressed);
    step("Look from the closet", [&] {
        auto look = *ce::closet_look_on_show(c.editor());
        const auto& styles = c.editor().composite_file()->race(look.race_key())->hair_styles;
        look.hair.index = look.hair.index == 2 ? 3 : 2;
        look.hair.token = styles[static_cast<size_t>(look.hair.index)];
        const auto to = ce::with_closet_look(look, *c.editor().composite_file());
        CHECK(c.build(to.manifest, to.options, error, to.outfit, to.extras, "Look from the closet"));
    });
    step("Look of Rytlock", [&] {
        const auto& all = known_npcs();
        const auto k = std::find_if(all.begin(), all.end(), [](const KnownNpc& n) { return n.id == 1694; });
        const auto to = ce::with_npc_look(c.editor(), record_of(*k), true, -1);
        CHECK_EQ(to.error, std::string());
        CHECK(c.build(to.manifest, to.options, error, to.outfit, nullptr, "Look of Rytlock"));
    });
    step("Chest armor", [&] { c.remove(Slot::Chest); });
    step("Change to Sylvari Female", [&] { CHECK(c.build(race_named(c.editor(), "SylvariFemale"), error)); });
    step("Shoulder armor", [&] { c.wear(Slot::Shoulders, ask(SourceKind::Skin, 320)); });
    step("Rebuild", [&] { CHECK(c.build(c.editor().race(), error)); });
    std::printf("  %zu steps, %zu of them before the slider\n", seen.size() - 1, steps_before - 1);

    // Armor hides the body in the file, and all of the body is still in it.
    {
        castlemist::character::CharacterManifest m;
        castlemist::ripper::AssemblyOptions look;
        const auto body = [&](std::string& covered) {
            c.editor().composed(m, look);
            ModelPreview model;
            CHECK(castlemist::ripper::assemble_character_model(m, dat.file_info.file_path, model, look).ok);
            size_t triangles = 0;
            covered.clear();
            for (const auto& mesh : model.meshes)
                if (mesh.partNote && mesh.partNote->part.rfind("body", 0) == 0) triangles += mesh.indices.size() / 3, covered += mesh.partNote->part + ": " + mesh.partNote->coveredBy + ". ";
            return triangles;
        };
        std::string bare, under, again;
        const size_t whole = body(bare);
        c.wear(Slot::Chest, ask(SourceKind::Skin, 131));
        still();
        const size_t armored = body(under);
        c.undo();
        still();
        const size_t back = body(again);
        std::printf("  the body has %zu triangles, %zu under a coat, %zu after undo\n    %s\n    %s\n", whole, armored, back, bare.c_str(), under.c_str());
        CHECK(whole > 0 && whole == armored && back == whole);
        CHECK(under.find("Coat") != std::string::npos && bare.find("Coat") == std::string::npos);
        CHECK_EQ(again, bare);
        CHECK(c.can_redo());
    }

    int wrong = 0;   // all of them are told before it fails
    // Drawing the same twice can leave one pixel another way, now here and now there: where two faces meet.
    constexpr int kSamePicture = 2;
    const auto check = [&](size_t at, const char* way, double ms) {
        const Seen now = look_at(std::string(way) + std::to_string(at));
        const int pixels = differ(seen[at].picture, now.picture);
        const bool state = ce::Editor::same(*seen[at].state, *now.state, true), file = seen[at].file == now.file;
        std::printf("  %s to %zu (%s): %.0f ms, %d pixels differ%s%s\n", way, at, undone.c_str(), ms, pixels, state ? "" : ", ANOTHER STATE", file ? "" : ", ANOTHER FILE");
        std::fflush(stdout);
        CHECK(failed.empty());
        wrong += !state || !file || pixels > kSamePicture;
    };
    const auto timed = [&](const std::function<void()>& go) {
        const auto from = std::chrono::steady_clock::now();
        go();
        still();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
    };
    for (size_t i = seen.size() - 1; i-- > 0;) {
        CHECK_EQ(c.undo_what(), seen[i + 1].what);
        const double ms = timed([&] { c.undo(); });
        CHECK_EQ(undone, "-" + seen[i + 1].what);
        check(i, "back", ms);
        if (seen[i].what == "Wardrobe link") CHECK(c.kept() == dressed);
    }
    CHECK_FALSE(c.can_undo());
    CHECK(c.kept() == nullptr);
    c.undo();   // nothing left
    CHECK_FALSE(c.changing());
    for (size_t i = 1; i < seen.size(); ++i) {
        CHECK_EQ(c.redo_what(), seen[i].what);
        const double ms = timed([&] { c.redo(); });
        CHECK_EQ(undone, "+" + seen[i].what);
        check(i, "on", ms);
    }

    // A key pressed in the pane, which has the keyboard after a click into it, goes to the window.
    WPARAM key = 0;
    c.on_key = [&](WPARAM vk) { return key = vk, true; };
    for (const ce::PaneMode mode : {ce::PaneMode::Game11, ce::PaneMode::Full}) {
        c.set_mode(mode);
        CHECK(pump_until([&] { return !c.busy(); }, 180000));
        key = 0;
        const POINT middle{210, 280};
        const HWND pane = ChildWindowFromPointEx(app.wnd, middle, CWP_SKIPINVISIBLE);
        CHECK(pane && pane != app.wnd);
        SendMessageW(pane, WM_KEYDOWN, 'Z', 0);
        CHECK_EQ(key, WPARAM{'Z'});
    }
    c.set_mode(ce::PaneMode::Game11);

    // Pressed many times at once, over other races too: it ends where it says.
    const size_t last = seen.size() - 1;
    double ms = timed([&] {
        for (size_t i = 0; i < last - 3; ++i) c.undo();
        CHECK_EQ(c.undo_what(), seen[3].what);
    });
    check(3, "all-at-once", ms);
    ms = timed([&] {
        for (int i = 0; i < 9; ++i) c.redo();
        c.undo();
    });
    check(11, "eight-on", ms);

    // Pressed while something still loads: that stops, and the character stays as it is.
    std::optional<std::optional<Slot>> stopped;
    c.on_stopped = [&](std::optional<Slot> at) { stopped = at; };
    c.wear(Slot::Chest, ask(SourceKind::Skin, 9));
    CHECK_EQ(c.undo_tip(), std::string("Stop what is still loading (Ctrl+Z)"));
    CHECK_FALSE(c.can_redo());
    c.undo();
    CHECK(stopped && *stopped == Slot::Chest);
    CHECK_FALSE(c.changing());
    pump_until([] { return false; }, 1500);
    CHECK(c.can_redo());
    check(11, "stopped", 0);
    // Something else while an undo loads: the undo is done first, then the other goes on top.
    c.undo();
    c.wear(Slot::Boots, ask(SourceKind::Skin, 30));
    still();
    CHECK_EQ(c.undo_what(), std::string("Boots"));
    CHECK_FALSE(c.can_redo());
    c.undo();
    still();
    check(10, "under-the-boots", 0);
    // An undo to another race, and a new character while it is on its way.
    CHECK(c.build(race_named(c.editor(), "AsuraMale"), error));
    still();
    c.undo();
    CHECK(c.building());
    CHECK(c.build(race_named(c.editor(), "NornMale"), error));
    still();
    CHECK_EQ(c.editor().race(), race_named(c.editor(), "NornMale"));
    CHECK(c.undo_what().rfind("Change to Norn Male", 0) == 0);
    c.undo();
    still();
    CHECK(failed.empty());
    CHECK(c.live());

    CHECK_EQ(wrong, 0);

}

// What a step of undo keeps in memory: numbers and names, no models and no pictures.
CM_TEST(char_undo_dat, a_step_is_small) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap(dat);
    ce::Editor ed(dat);
    std::string err;
    CHECK(ed.set_race(race_named(ed, "HumanFemale"), err));
    const auto put = [&](Slot slot, SourceKind kind, uint32_t id) {
        ce::SlotRequest rq;
        rq.kind = kind;
        rq.text = std::to_string(id);
        if (!ed.apply(slot, rq, err)) ::castlemist::test::fail(__FILE__, __LINE__, std::to_string(id) + ": " + err);
    };
    for (const auto& [slot, skin] : {std::pair{Slot::Chest, 131u}, {Slot::Legs, 132u}, {Slot::Shoulders, 138u}, {Slot::Boots, 140u}, {Slot::Head, 152u}, {Slot::Gloves, 246u}, {Slot::Back, 10084u}})
        put(slot, SourceKind::Skin, skin);
    put(Slot::MainHand, SourceKind::ModelFile, kFangModel);
    put(Slot::Outfit, SourceKind::Outfit, 9);
    for (const auto& one : ed.face_sliders()->sliders) ed.set_face_slider(one.name, 0.7f);
    // The memory of the whole program, so many steps: HeapSummary can go round for ever while the
    // driver's threads use the heap.
    constexpr size_t kMany = 30000;
    std::vector<std::shared_ptr<const ce::Editor::State>> many;
    many.reserve(kMany);
    const size_t before = private_mb();
    for (size_t i = 0; i < kMany; ++i) many.push_back(ed.state());
    const size_t after = private_mb();
    const size_t bytes = after > before ? ((after - before) << 20) / kMany : 0;
    std::printf("  a step: about %zu bytes, 50 of them %zu KB\n", bytes, bytes * 50 / 1024);
    CHECK(bytes > 1000 && bytes < 50000);
}

// Pictures for a person (CM_CHAR_EDITOR_SHOTS): a human and a norn on a slope, from the side, standing and
// walking, in Full and in Game 1:1, and a head that looks at the camera with its eyes and without them.
CM_TEST(char_editor_dat, characters_on_a_slope) {
    namespace r = castlemist::render;
    using castlemist::extract::SlopedGround;
    const char* keep = std::getenv("CM_CHAR_EDITOR_SHOTS");
    if (!keep || !*keep) SKIP_OPT_IN("a picture maker: set CM_CHAR_EDITOR_SHOTS=<folder>");
    Gw2Dat& dat = dat_or_skip();
    if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    ContentMap cmap(dat);
    const auto path = [&](const std::string& name) { return (std::filesystem::path(keep) / (name + ".bmp")).string(); };
    const std::pair<const char*, SlopedGround> grounds[] = {{"off", {}}, {"00", {true, 0, 0, 0}}, {"20", {true, 20, 0, 0}}, {"40", {true, 40, 0, 0}},
                                                            {"20-down", {true, 20, 180, 0}}, {"step", {true, 0, 0, 10}}};
    // From the model's left side: uphill, ahead, is to one side of the picture.
    const auto side = [](float distance) {
        r::reset_view();
        r::orbit(0, 1.5707963f);
        r::orbit(1.5707963f, 0);
        r::Camera c = r::camera();
        c.distance = distance;
        r::set_camera(c);
    };
    HWND wnd = CreateWindowExA(0, "STATIC", "slope", WS_POPUP, 0, 0, 700, 800, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
    CHECK(r::initialize(wnd));
    r::on_resize(700, 800);
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_time_pin(1.0f);
    for (const char* race : {"Human", "Norn"}) {
        const auto manifest = dressed_as(race, race, "Male", {}, "Heavy", 0);
        castlemist::ripper::AssemblyOptions opt;
        opt.animations = true;
        opt.clip_prefixes = {"ugmidle", "ugmwalk"};
        ModelPreview m;
        const auto report = castlemist::ripper::assemble_character_model(manifest, dat.file_info.file_path, m, opt);
        if (!report.ok) ::castlemist::test::fail(__FILE__, __LINE__, report.error);
        castlemist::ripper::glow_into_diffuse(m);
        castlemist::ui::fit_model_bounds(m);
        CHECK(m.rigProps.foot_ik);
        r::set_model(m);
        CHECK(r::can_stand_on_ground());
        r::set_show_grid(true);
        r::home_view(700.0f / 800.0f);
        const float away = r::camera().distance * 0.8f;
        int stand = -1, walk = -1;
        for (int i = 0; i < r::animation_count(); ++i) {
            const std::string n = r::animation_name(i);
            std::printf("  clip %d %s\n", i, n.c_str());
            if (stand < 0 && castlemist::ripper::clean_clip_name(n) == "ugmidle") stand = i;
            if (walk < 0 && castlemist::ripper::clean_clip_name(n) == "ugmwalk_f") walk = i;
        }
        CHECK(stand >= 0 && walk >= 0);
        const auto shots = [&](const std::string& stem, int clip, float part) {
            r::set_animation(clip);
            r::set_anim_time(r::animation_duration(clip) * part);
            for (const auto& [name, ground] : grounds) {
                r::set_ground(ground);
                side(away);
                r::render();
                r::save_screenshot(path(std::string(race) + "-" + stem + "-" + name).c_str());
            }
            r::set_ground({});
        };
        shots("stand", stand, 0);
        for (int i = 0; i < 4; ++i) shots("walk" + std::to_string(i), walk, float(i) / 4);

        // The head, big, from a little to its left and above.
        r::set_show_grid(false);
        r::set_animation(stand);
        for (const auto& [name, eyes, on] : {std::tuple{"off", true, false}, {"no-eyes", false, true}, {"eyes", true, true}}) {
            ModelPreview copy = m;
            if (!eyes)
                for (ModelJoint& j : copy.joints)
                    if (j.name.find("Eye") != std::string::npos && j.name.find("IK") == std::string::npos) j.name += "x";
            r::set_model(copy);
            r::set_show_grid(false);
            r::set_animation(stand);
            r::set_anim_time(0);
            r::home_view(1);
            const float near_by = r::camera().distance;
            for (const float yaw : {0.0f, 0.5f, -0.9f}) {
                r::reset_view();
                r::orbit(0, 1.5707963f);
                r::orbit(yaw, 0);
                r::Camera c = r::camera();
                c.distance = near_by;
                r::set_camera(c);
                r::set_look_at_camera(on, true);
                r::render();
                std::string error;
                const auto shot = r::PhotoShot::begin(3000, 3000, false, 1, error);
                CHECK(shot != nullptr);
                while (!shot->done()) CHECK(shot->step());
                const r::PhotoPixels px = r::resolve_photo(shot->take());
                std::ofstream f((std::filesystem::path(keep) / (std::string(race) + "-look-" + name + "-" + std::to_string(int(yaw * 10)) + ".ppm")).string(), std::ios::binary);
                f << "P6\n3000 3000\n255\n";
                for (size_t i = 0; i + 3 < px.rgba.size(); i += 4) f.write(reinterpret_cast<const char*>(&px.rgba[i]), 3);
            }
            r::set_look_at_camera(false, true);
        }
    }
    r::set_time_pin(-1.0f);
    r::shutdown();
    DestroyWindow(wnd);

    Surface surface;
    surface.start();
    ce::Editor ed(dat);
    for (const char* race : {"Human", "Norn"}) {
        std::string err;
        std::vector<std::string> notes;
        if (!ed.load_manifest(dressed_as(race, race, "Male", {}, "Heavy", 0), {}, notes, err)) ::castlemist::test::fail(__FILE__, __LINE__, "load_manifest: " + err);
        CHECK(bv::can_stand_on_ground());
        bv::reset_view();
        bv::orbit(1.5707963f, 0);
        int stand = -1, walk = -1;
        for (int i = 0; i < ed.clip_count(); ++i) {
            const std::string n = ed.clip_name(i);
            if (stand < 0 && castlemist::ripper::clean_clip_name(n) == "ugmidle") stand = i;
            if (walk < 0 && castlemist::ripper::clean_clip_name(n) == "ugmwalk_f") walk = i;
        }
        std::printf("  %s: %d clips in Game 1:1\n", race, ed.clip_count());
        CHECK(stand >= 0 && walk >= 0);
        for (const auto& [stem, clip] : {std::pair{"stand", stand}, {"walk", walk}}) {
            ed.set_clip(clip);
            ed.seek(0.2f);
            std::vector<uint8_t> plain;
            for (const auto& [name, ground] : grounds) {
                bv::set_ground(ground);
                const auto shown = frame((std::string(race) + "-game-" + stem + "-" + name).c_str());
                if (plain.empty()) plain = shown;
                const int n = differ(plain, shown);
                CHECK(ground.slope > 0 || ground.step > 0 ? n > 500 : n == 0);
            }
            bv::set_ground({});
        }
    }
}

// Chosen bodies in chosen gear, for before and after pictures: each in the Ripper's picture and on Game 1:1, front and
// back from the same place, with its manifest and its .glb beside them. CM_CHAR_EDITOR_LOOKS=<list.json>:
// [{"name", "race", "gender", "weight", "armor": {slot: skin}, "back": skin, "weapons": {slot: skin},
//   "shift": [brightness, contrast, hue, saturation, lightness] on every dye channel,
//   "look": {"skin", "hair", "face", "pattern", "physique"}, "glb": bool, "turns": [radians]}]
CM_TEST(char_editor_dat, chosen_looks_in_both_views) {
    const char* keep_shots = std::getenv("CM_CHAR_EDITOR_SHOTS");
    const char* list = std::getenv("CM_CHAR_EDITOR_LOOKS");
    if (!keep_shots || !*keep_shots || !list || !*list) SKIP_OPT_IN("a picture maker: set CM_CHAR_EDITOR_SHOTS and CM_CHAR_EDITOR_LOOKS");
    Gw2Dat& dat = dat_or_skip();
    if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    ContentMap cmap(dat);
    namespace ch = castlemist::character;
    namespace rp = castlemist::ripper;
    std::ifstream f(list);
    const nlohmann::json looks = nlohmann::json::parse(f);
    constexpr int kSide = 1200;
    Surface surface;
    surface.start();
    bv::on_resize(kSide, kSide);
    ce::Editor ed(dat);
    RipperApp app(dat);
    CHECK(app.wnd != nullptr);
    SetWindowPos(app.wnd, nullptr, -9000, -9000, kSide, kSide, SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOZORDER);
    CHECK(shell::KeysTool::prepare(nullptr));
    shell::RipperTool tool(app.wnd);   // for its picture
    CHECK(tool.surface() != nullptr);
    castlemist::ui::ModelSurface& s = *tool.surface();
    s.place(RECT{0, 0, kSide, kSide});
    s.set_grid(false);
    const std::filesystem::path folder = keep_shots;
    for (const nlohmann::json& j : looks) {
        const std::string name = j.at("name");
        std::vector<std::pair<std::string, uint32_t>> worn;
        std::vector<std::pair<const char*, uint32_t>> armor;
        const nlohmann::json armor_of = j.value("armor", nlohmann::json::object()), weapons_of = j.value("weapons", nlohmann::json::object());
        for (const auto& [slot, skin] : armor_of.items()) worn.emplace_back(slot, skin.get<uint32_t>());
        for (const auto& [slot, skin] : worn) armor.emplace_back(slot.c_str(), skin);
        const std::string race = j.at("race"), gender = j.at("gender"), weight = j.value("weight", "Heavy");
        ch::CharacterManifest m = dressed_as(name.c_str(), race.c_str(), gender.c_str(), armor, weight.c_str(), j.value("back", 0u));
        if (const auto it = j.find("shift"); it != j.end())
            for (ch::ManifestPiece& p : m.pieces)
                for (int c = 0; c < 4 && p.skin_type == "Armor"; ++c) {
                    ch::ManifestDye d;
                    d.slot = c;
                    d.shift = ch::DyeShift{it->at(0), it->at(1), it->at(2), it->at(3), it->at(4)};
                    p.dyes.push_back(d);
                }
        for (const auto& [slot, skin] : weapons_of.items()) {
            ch::ManifestPiece p;
            p.slot = slot;
            p.skin_id = skin.get<uint32_t>();
            p.skin_type = "Weapon";
            p.file_ids = castlemist::cmap::resolve_all(castlemist::cmap::CONTENT_TYPE_SKIN, p.skin_id);
            p.status = ch::PieceStatus::Ok;
            m.pieces.push_back(p);
        }
        rp::AssemblyOptions opt;
        rp::apply_first_colours(opt, race, gender);
        if (const auto it = j.find("look"); it != j.end()) {
            ch::CharacterLook look;
            look.skin_color = it->value("skin", 0u);
            look.hair_color = it->value("hair", 0u);
            look.face = it->value("face", 0);
            look.pattern = it->value("pattern", -1);
            look.physique = it->value("physique", -1);
            rp::apply_look(opt, look, race, gender);
        }
        std::ofstream(folder / (name + ".json")) << ch::manifest_to_json(m).dump(1);
        const std::vector<float> turns = j.value("turns", std::vector<float>{0.0f, 3.14159f});
        rp::AssemblyOptions shown = opt;
        shown.hide_covered_body = shown.keep_covered_body = shown.game_materials = true;
        auto model = std::make_shared<ModelPreview>();
        const rp::AssemblyReport rep = rp::assemble_character_model(m, dat.file_info.file_path, *model, shown);
        CHECK(rep.ok);
        std::printf("  ---- %s\n", name.c_str());
        for (const rp::AssemblyPart& p : rep.parts) std::printf("  %-20s %-8s %s\n", p.name.c_str(), p.status.c_str(), p.reason.c_str());
        castlemist::ui::fit_model_bounds(*model);
        s.set_model(model);
        for (size_t t = 0; t < turns.size(); ++t) {
            s.turn(turns[t], 0);
            preview_frame(s, (name + "-ripper-" + std::to_string(t)).c_str());
            s.turn(-turns[t], 0);
        }
        s.set_mode(castlemist::ui::ModelSurface::Mode::Shader);
        preview_frame(s, (name + "-shader-0").c_str());
        s.set_mode(castlemist::ui::ModelSurface::Mode::Full);
        std::string err;
        std::vector<std::string> notes;
        if (!ed.load_manifest(m, opt, notes, err)) ::castlemist::test::fail(__FILE__, __LINE__, "load_manifest: " + err);
        for (const std::string& n : notes) std::printf("  %s left out: %s\n", name.c_str(), n.c_str());
        ed.set_clip(-1);
        for (size_t t = 0; t < turns.size(); ++t) {
            bv::orbit(-turns[t], 0.0f);
            CHECK(bv::save_screenshot((folder / (name + "-game-" + std::to_string(t) + ".bmp")).string().c_str()));
            bv::orbit(turns[t], 0.0f);
        }
        if (j.value("glb", false)) {
            rp::AssemblyOptions file = opt;
            const rp::AssemblyReport out = rp::assemble_character(m, dat.file_info.file_path, (folder / (name + ".glb")).string(), file);
            CHECK(out.ok);
        }
    }
}

namespace {

/// The meshes, joints, clips and pictures of a .glb, without the text before them: that has the names of the pieces.
std::string glb_print(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    const std::string all((std::istreambuf_iterator<char>(in)), {});
    uint32_t text = 0;
    if (all.size() > 20) std::memcpy(&text, all.data() + 12, 4);
    if (all.size() < 28 || 28 + size_t{text} > all.size()) return "not a .glb";
    const std::string data = all.substr(28 + text);
    return std::to_string(data.size()) + ":" + std::to_string(std::hash<std::string>{}(data));
}

/// Every file under @p dir by its place there, with what is in it. "parts/Test Character/01_Coat_Warden_Coat.glb" is
/// "parts/Coat.glb": the number, the character and the piece have other names in another window.
std::map<std::string, std::string> files_in(const std::filesystem::path& dir) {
    static const std::regex numbered(R"(^\d\d_([A-Za-z0-9]+)_.*?((_particles|_fxstats)?\.\w+)$)");
    std::map<std::string, std::string> out;
    for (const auto& f : std::filesystem::recursive_directory_iterator(dir)) {
        if (!f.is_regular_file()) continue;
        const std::string top = f.path().lexically_relative(dir).begin()->string();
        const std::string file = std::regex_replace(castlemist::ui::wide_to_utf8(f.path().filename().wstring()), numbered, "$1$2");
        const std::string name = top == castlemist::ui::wide_to_utf8(f.path().filename().wstring()) ? file : top + "/" + file;
        CHECK(!out.count(name));
        out[name] = f.path().extension() == ".glb" ? glb_print(f.path()) : file_print(f.path());
    }
    return out;
}

/// Runs an export of @p e and waits for it; @p said: its status line.
void exported(castlemist::ui::CharacterExporter& e, const std::string& said, const std::function<void()>& go) {
    go();
    CHECK(e.busy());
    CHECK(pump_until([&] { return !e.busy(); }, 300000));
    std::printf("    %s\n", said.c_str());
}

/// The whole character as one file and in parts, its pieces and its manifest, each in a folder of its own in @p dir.
std::map<std::string, std::string> all_exports(castlemist::ui::CharacterExporter& e, const std::string& said, const std::filesystem::path& dir) {
    for (const char* sub : {"parts", "pieces"}) std::filesystem::create_directories(dir / sub);
    CHECK_EQ(e.blocker(), std::string());
    e.set_combine(true);
    exported(e, said, [&] { e.export_character((dir / "whole.glb").wstring()); });
    e.set_combine(false);
    exported(e, said, [&] { e.export_character((dir / "parts").wstring()); });
    exported(e, said, [&] { e.export_pieces((dir / "pieces").wstring()); });
    e.save_manifest((dir / "manifest.json").wstring());
    std::printf("    %s\n", said.c_str());
    return files_in(dir);
}

struct ExportFolder {
    std::filesystem::path dir = std::filesystem::temp_directory_path() / ("cm_char_export_" + std::to_string(GetCurrentProcessId()));
    ExportFolder() { std::filesystem::create_directories(dir); }
    ~ExportFolder() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

} // namespace

// The made-up account's character: its files from the Character Ripper, and those from Character Creation after "Show in
// Game 1:1" brought it there. Then what only the window shows, a hidden piece and a dye.
CM_TEST(char_export_dat, the_ripper_and_character_creation_write_the_same_files) {
    Gw2Dat& dat = dat_or_skip();
    Surface main;
    main.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    app.state->hwnd_model_bgfx = main.wnd;
    ShowWindow(app.wnd, SW_SHOWNOACTIVATE);
    CHECK(shell::KeysTool::prepare(nullptr));
    {
        shell::KeysTool keys(app.wnd);
        keys.set_name("Fixture");
        keys.set_field_text(L"NOT-A-REAL-KEY-0005");
        keys.save();
    }
    shell::use_ripper_fixture(CM_TEST_DATA_DIR "/character");
    ExportFolder folder;
    std::map<std::string, std::string> ripper;
    castlemist::character::CharacterManifest manifest;
    castlemist::ripper::AssemblyOptions look;
    castlemist::character::WornOutfit outfit;
    {
        shell::RipperTool t(app.wnd);
        t.start(nullptr);
        t.select_key(0);
        t.fetch_characters();
        CHECK(pump_until([&] { return !t.busy(); }, 20000));
        const auto it = std::find(t.characters().begin(), t.characters().end(), std::string("Test Character"));
        CHECK(it != t.characters().end());
        t.select_character(static_cast<int>(it - t.characters().begin()));
        CHECK(pump_until([&] { return !t.preview_busy() && !t.busy(); }, 180000));
        ripper = all_exports(t.exporter(), t.status(), folder.dir / "ripper");
        t.on_open_game11 = [&](const auto& m, const auto& o, const auto& worn) { manifest = m, look = o, outfit = worn; };
        t.open_game11();
    }
    CHECK(!manifest.pieces.empty());

    ce::CharCreator c(app.wnd, dat);
    CHECK_EQ(c.error(), std::string());
    c.place(RECT{0, 0, 420, 560});
    castlemist::ui::CharacterExporter& e = c.exporter();
    CHECK_FALSE(e.blocker().empty());   // nobody yet
    std::string said, error;
    c.on_export_said = [&](const std::string& s) { said = s; };
    const auto still = [&] { CHECK(pump_until([&] { return !c.building() && !c.changing(); }, 180000)); };
    CHECK(c.build(manifest, look, error, outfit));
    CHECK_FALSE(e.blocker().empty());   // on its way
    still();
    CHECK_EQ(ce::not_in_files(c.editor()), std::string());
    // This window has the weapons in the hands, and so has its file. The Ripper's has them put away: the same here.
    CHECK(e.options(false).weapons == castlemist::ripper::WeaponPlacement::Hands);
    for (const Slot s : {Slot::MainHand, Slot::OffHand, Slot::Shield}) {
        if (!c.editor().equipped(s)) continue;
        const ce::SlotRequest* const now = c.editor().request(s);
        CHECK(now != nullptr);
        ce::SlotRequest away = *now;
        away.wield = static_cast<int>(castlemist::render::character::Wield::Stowed);
        c.wear(s, away);
        still();
    }
    CHECK(e.options(false).weapons == castlemist::ripper::WeaponPlacement::Stowed);
    const std::string first = c.editor().races()[static_cast<size_t>(c.editor().race())];
    auto mine = all_exports(e, said, folder.dir / "creation");
    size_t models = 0;
    std::string off;
    for (const auto& [here, print] : ripper) {
        if (here.rfind("pieces/HelmAquatic", 0) == 0) continue;   // it is worn under water only: this window has no place for it
        const auto at = mine.find(here);
        const bool model = here.size() > 4 && here.substr(here.size() - 4) == ".glb";
        std::printf("  %s: %s, %s\n", here.c_str(), print.c_str(), at == mine.end() ? "not there" : at->second == print ? "the same" : at->second.c_str());
        if (at == mine.end() || (model && at->second != print)) off += (off.empty() ? "" : ", ") + here;
        models += model;
        if (at != mine.end()) mine.erase(at);
    }
    for (const auto& [file, print] : mine) std::printf("  only here: %s\n", file.c_str());
    CHECK_EQ(off, std::string());
    CHECK(mine.empty());
    CHECK(models > 8);

    // A color by hand and a mesh hidden by hand: the window says so, and the file is as it was.
    const auto whole = [&] {
        e.set_combine(true);
        const std::filesystem::path glb = folder.dir / "one.glb";
        exported(e, said, [&] { e.export_character(glb.wstring()); });
        return file_print(glb);
    };
    const std::string before = whole();
    c.edit([&](ce::Editor& ed) { ed.set_piece_color(Slot::Chest, ce::Rgb{200, 30, 30}, error); });
    CHECK_EQ(ce::not_in_files(c.editor()), std::string("Not in the files: the colors you picked."));
    c.edit([&](ce::Editor& ed) { ed.hide_draw(0, true); });
    CHECK_EQ(ce::not_in_files(c.editor()), std::string("Not in the files: the colors you picked and the meshes you hid or showed."));
    CHECK_EQ(whole(), before);
    // A hidden piece is not in the file, and that is no surprise: it is not on show either.
    c.edit([&](ce::Editor& ed) { ed.show_piece(Slot::Gloves, false); });
    CHECK(whole() != before);
    CHECK_EQ(e.options(false).hide_covered_body, false);
    // Another folder for another character with the same name.
    e.set_combine(false);
    exported(e, said, [&] { e.export_character((folder.dir / "creation" / "parts").wstring()); });
    CHECK(std::filesystem::exists(folder.dir / "creation" / "parts" / (e.file_name() + L" 2")));
    shell::use_ripper_fixture("");
}

// All four weapon sets from one wardrobe link: which one is in the hands, what fits it, what undo keeps, and the files.
CM_TEST(char_undo_dat, weapon_sets) {
    Gw2Dat& dat = dat_or_skip();
    Surface main;
    main.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    app.state->hwnd_model_bgfx = main.wnd;
    ShowWindow(app.wnd, SW_SHOWNOACTIVATE);
    ce::CharCreator c(app.wnd, dat);
    CHECK_EQ(c.error(), std::string());
    c.place(RECT{0, 0, 420, 560});
    c.seed(3);
    std::string error, failed;
    c.on_built = [&](const std::string& e, const std::vector<std::string>&) { failed += e; };
    c.on_changed = [&](Slot, const std::string& e) { failed += e; };
    c.on_weapon_set = [&](const std::string& e) { failed += e; };
    c.on_undone = [&](const std::string&, bool, const std::string& e) { failed += e; };
    const auto still = [&] {
        CHECK(pump_until([&] { return !c.building() && !c.changing(); }, 180000));
        CHECK_EQ(failed, std::string());
    };
    const auto show = [&](int set) { c.show_weapon_set(set); still(); CHECK_EQ(c.editor().weapon_set(), set); };
    const auto held = [&](Slot s) { return c.editor().equipped(s); };

    // Skins of the game, by what they are.
    CHECK(c.build(race_named(c.editor(), "HumanFemale"), error));
    still();
    ce::CharWardrobe wardrobe(dat);
    wardrobe.load(c.editor());
    CHECK(pump_until([&] { return wardrobe.state() == ce::CharWardrobe::State::Ready || wardrobe.state() == ce::CharWardrobe::State::NoNames; }, 120000));
    const auto skin = [&](int part, size_t nth = 0) {
        for (const ce::WardrobeRow& r : wardrobe.rows())
            if (r.fits && r.model && r.facts.type == castlemist::cmap::SkinFacts::kWeapon && r.facts.part == part && !r.facts.place && nth-- == 0) return r.skin;
        return 0u;
    };
    const uint32_t sword = skin(0), shield = skin(16), greatsword = skin(6), bow = skin(2), trident = skin(21), gun = skin(20);
    for (const uint32_t s : {sword, shield, greatsword, bow, trident, gun}) CHECK(s != 0);
    chat::LookLink link;
    link.slots.resize(castlemist::armor::kWardrobeSlots.size());
    link.shown = 0x7fff;
    const auto put = [&](const char* key, uint32_t id) {
        const auto& slots = castlemist::armor::kWardrobeSlots;
        link.slots[static_cast<size_t>(std::find_if(slots.begin(), slots.end(), [&](const auto& k) { return std::string_view(k) == key; }) - slots.begin())].skin = id;
    };
    put("WeaponA1", sword), put("WeaponA2", shield), put("WeaponB1", greatsword), put("WeaponAquaticA", trident), put("WeaponAquaticB", gun);
    ce::WardrobeChange to = ce::with_wardrobe_link(c.editor(), link, c.editor().race());
    CHECK_EQ(to.error, std::string());
    std::printf("  the link: %s\n", to.said.c_str());
    CHECK(c.build(to.manifest, to.options, error, to.outfit, nullptr, "Wardrobe link"));
    still();
    CHECK_EQ(c.editor().weapon_set(), 0);
    for (int set = 0; set < ce::kWeaponSets; ++set) CHECK(c.editor().weapon_set_filled(set));
    std::vector<std::string> left_out;
    CHECK(ce::wardrobe_link_on_show(c.editor(), link, left_out) == link);

    // Each set in the hands: other weapons, no step for undo, and the link stays whole.
    const auto start = c.editor().state();
    std::vector<uint32_t> mains;
    for (int set = 0; set < ce::kWeaponSets; ++set) {
        show(set);
        mains.push_back(held(Slot::MainHand));
        std::printf("  %s: main hand %u, off hand %u, shield %u\n", ce::weapon_set_label(set), held(Slot::MainHand), held(Slot::OffHand), held(Slot::Shield));
        CHECK(held(Slot::MainHand) != 0);
        CHECK_EQ(held(Slot::Shield) != 0 || held(Slot::OffHand) != 0, set == 0);
        CHECK_EQ(c.undo_what(), std::string("Wardrobe link"));
        CHECK(ce::Editor::same(*start, *c.editor().state()));
        CHECK(ce::wardrobe_link_on_show(c.editor(), link, left_out) == link);
        // The file has this set in its hands, and the whole of it.
        castlemist::character::CharacterManifest m;
        castlemist::ripper::AssemblyOptions o;
        ce::composed_for_files(c.editor(), m, o);
        const auto main_hand = std::find_if(m.pieces.begin(), m.pieces.end(), [](const auto& p) { return p.slot == "WeaponA1"; });
        CHECK(main_hand != m.pieces.end());
        CHECK_EQ(main_hand->file_ids.front(), mains.back());
        CHECK_EQ(main_hand->skin_id, (std::array{sword, greatsword, trident, gun}[static_cast<size_t>(set)]));
        std::set<std::string> names;
        for (const auto& p : m.pieces) CHECK(names.insert(p.slot).second);
        CHECK(o.weapons == castlemist::ripper::WeaponPlacement::Hands);
    }
    CHECK_EQ(std::set<uint32_t>(mains.begin(), mains.end()).size(), size_t{4});

    // Under water nothing goes in the other hand.
    const auto ask = [](uint32_t id) {
        ce::SlotRequest rq;
        rq.kind = SourceKind::Skin;
        rq.text = std::to_string(id);
        return rq;
    };
    std::string why;
    const auto on_changed = c.on_changed;
    c.on_changed = [&](Slot, const std::string& e) { why = e; };
    c.wear(Slot::Shield, ask(shield));
    CHECK_EQ(why, std::string("a water weapon needs both hands"));
    c.on_changed = on_changed;

    // Another weapon in set 2 is a step; undo shows the set it was in.
    show(1);
    c.wear(Slot::MainHand, ask(bow));
    still();
    const uint32_t bow_model = held(Slot::MainHand);
    CHECK(bow_model != mains[1]);
    CHECK_EQ(c.undo_what(), std::string("Main hand"));
    show(0);
    CHECK_EQ(held(Slot::MainHand), mains[0]);
    CHECK(c.can_undo());
    c.undo();
    still();
    CHECK_EQ(c.editor().weapon_set(), 1);
    CHECK_EQ(held(Slot::MainHand), mains[1]);
    CHECK(ce::Editor::same(*start, *c.editor().state()));
    show(3);
    c.redo();
    still();
    CHECK_EQ(c.editor().weapon_set(), 1);
    CHECK_EQ(held(Slot::MainHand), bow_model);

    // A weapon for both hands takes the shield off, in one step; a shield takes that weapon off.
    show(0);
    c.wear(Slot::MainHand, ask(greatsword));
    still();
    CHECK_EQ(held(Slot::Shield), 0u);
    CHECK_EQ(held(Slot::OffHand), 0u);
    c.wear(Slot::Shield, ask(shield));
    still();
    CHECK_EQ(held(Slot::MainHand), 0u);
    c.undo();
    still();
    CHECK(held(Slot::MainHand) != 0);
    CHECK_EQ(held(Slot::Shield), 0u);
    c.undo();
    still();
    CHECK_EQ(held(Slot::MainHand), mains[0]);
    CHECK(held(Slot::Shield) != 0 || held(Slot::OffHand) != 0);

    // Random weapons for a water set are water weapons.
    show(2);
    bool picked = false;
    c.on_picked = [&](const std::vector<Slot>&, const std::string& e) { failed += e, picked = true; };
    c.randomize(ce::RandomPick::Weapons, wardrobe.rows());
    still();
    CHECK(picked);
    const auto facts = castlemist::cmap::weapon_facts(0, held(Slot::MainHand));
    CHECK(facts && facts->part >= 19 && facts->part <= 21);

    // The closet keeps all of them, and the one in the hands.
    const auto kept = ce::closet_look_on_show(c.editor());
    CHECK(kept.has_value());
    CHECK_EQ(kept->weapon_set, 2);
    CHECK_EQ(kept->other_sets.size(), size_t{3});
    const ce::ClosetChange back = ce::with_closet_look(*kept, *c.editor().composite_file());
    CHECK_EQ(back.error, std::string());
    const auto all_sets = [&] {
        std::vector<std::pair<uint32_t, ce::SlotRequest>> out;
        for (const int set : {0, 1, 3, 2}) {
            show(set);
            for (const Slot hand : {Slot::MainHand, Slot::OffHand, Slot::Shield})
                if (held(hand)) out.emplace_back(held(hand), *c.editor().request(hand));
        }
        return out;
    };
    const auto weapons = all_sets();
    CHECK_EQ(weapons.size(), size_t{5});
    CHECK(c.build(race_named(c.editor(), "CharrMale"), error));
    still();
    CHECK(c.build(back.manifest, back.options, error, back.outfit, back.extras, "Look from the closet"));
    still();
    CHECK_EQ(c.editor().weapon_set(), 2);
    for (int set = 0; set < ce::kWeaponSets; ++set) show(set);
    const auto again = all_sets();
    if (again != weapons)   // the weapons come by chance: say which it was
        for (const auto* sets : {&weapons, &again})
            for (const auto& [model, r] : *sets)
                std::printf("  %s: model %u, %s, skin %u, wield %d, socket '%s', grip '%s', item pose %d, token %llx\n", sets == &again ? "after" : "before",
                            model, r.text.c_str(), r.skin, r.wield, r.socket.c_str(), r.grip.c_str(), r.item_pose, static_cast<unsigned long long>(r.token));
    CHECK(again == weapons);
}

// The round pad on the character: it runs on while clothes, weapons and the view change, and it is no step for undo.
CM_TEST(char_move_dat, the_character_runs_while_it_is_dressed) {
    Gw2Dat& dat = dat_or_skip();
    const char* index = std::getenv("GW2_TEST_INDEX_DB");
    std::string why;
    if (!index || !std::filesystem::exists(index)) SKIP_NO_DATA("no index (set GW2_TEST_INDEX_DB)");
    if (!castlemist::db::is_open() && !castlemist::db::open(std::filesystem::path(index).wstring(), why)) SKIP_NO_DATA("the index did not open: " + why);
    Surface main;
    main.start();
    ContentMap cmap(dat);
    RipperApp app(dat);
    app.state->hwnd_model_bgfx = main.wnd;
    ShowWindow(app.wnd, SW_SHOWNOACTIVATE);
    ce::CharCreator c(app.wnd, dat);
    CHECK_EQ(c.error(), std::string());
    c.place(RECT{0, 0, 420, 560});
    std::string error, failed;
    c.on_built = [&](const std::string& e, const std::vector<std::string>&) { failed += e; };
    c.on_changed = [&](Slot, const std::string& e) { failed += e; };
    const auto still = [&] {
        CHECK(pump_until([&] { return !c.building() && !c.changing(); }, 180000));
        CHECK_EQ(failed, std::string());
    };
    const auto read = [&] {
        CHECK(pump_until([&] { return !c.moving_about() || (c.pad() && c.move_note().empty()); }, 180000));
        CHECK(c.pad() != nullptr);
    };
    const std::filesystem::path bmp = std::filesystem::temp_directory_path() / ("cm_char_move_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    const auto picture = [&] {
        RECT at{};
        CHECK(c.save_frame(bmp.string(), at));
        std::ifstream in(bmp, std::ios::binary);
        std::vector<uint8_t> out((std::istreambuf_iterator<char>(in)), {});
        in.close();
        std::error_code ec;
        std::filesystem::remove(bmp, ec);
        return out;
    };
    const auto wait = [&](int ms) { pump_until([] { return false; }, ms); };
    // Two pictures a moment apart: does it move?
    const auto moves = [&](const char* what) {
        wait(300);
        const auto a = picture();
        wait(170);
        const int off = differ(a, picture());
        std::printf("  %s: %d pixels moved\n", what, off);
        return off;
    };
    CHECK(c.build(race_named(c.editor(), "HumanFemale"), error));
    still();
    // Poses: the race has them all.
    std::vector<std::string> clips;
    for (int i = 0; i < c.editor().clip_count(); ++i) clips.push_back(c.editor().clip_name(i));
    for (const ce::ReadyPose& p : ce::ready_poses(clips, std::nullopt, false)) std::printf("  pose %s: %s\n", p.label.c_str(), clips[static_cast<size_t>(p.clip)].c_str());
    CHECK_EQ(ce::ready_poses(clips, std::nullopt, false).size(), size_t{15});
    c.play_clip(ce::ready_poses(clips, std::nullopt, false)[4].clip);
    CHECK(c.playing());

    c.move_about(true);
    CHECK_FALSE(c.playing());
    CHECK_EQ(c.clip(), -1);
    CHECK_FALSE(c.move_note().empty());
    read();
    CHECK_EQ(c.moves()->setup.stance, 'u');
    wait(2500);   // the camera is there
    c.ask(0.0f, 5.0f);
    CHECK(moves("it runs") > 2000);
    ce::SlotRequest coat;
    coat.kind = SourceKind::Skin;
    coat.text = "131";
    const auto* pad = c.pad();
    c.wear(Slot::Chest, coat);
    still();
    CHECK(c.pad() == pad);
    CHECK_EQ(c.undo_what(), std::string("Chest armor"));
    CHECK(moves("in another coat") > 2000);
    c.undo();
    still();
    CHECK(c.pad() == pad);
    CHECK(moves("after an undo") > 2000);
    // In the other views, which put the character together anew.
    c.set_mode(ce::PaneMode::Full);
    CHECK(pump_until([&] { return !c.busy() && c.model_view(); }, 180000));
    CHECK(moves("in Full") > 2000);
    c.redo();
    still();
    CHECK(pump_until([&] { return !c.busy() && c.model_view(); }, 180000));
    CHECK(moves("in Full, dressed again") > 2000);
    c.set_mode(ce::PaneMode::Game11);
    CHECK(moves("back in Game 1:1") > 2000);
    // A weapon brings its own steps, until a stance is picked.
    ce::SlotRequest fang;
    fang.kind = SourceKind::Skin;
    fang.text = "10702";
    c.wear(Slot::MainHand, fang);
    still();
    read();
    CHECK(c.editor().weapon_drawn().has_value());
    CHECK_EQ(c.moves()->setup.stance, ce::weapon_stance(*c.editor().weapon_drawn(), false));
    CHECK_EQ(c.pad()->asked_ahead(), 5.0f);
    CHECK(c.moves()->stances.size() > 3);
    c.set_stance('u');
    read();
    CHECK_EQ(c.moves()->setup.stance, 'u');
    // The same race anew goes on, another one too with its own moves.
    CHECK(c.build(c.editor().race(), error));
    still();
    CHECK(c.pad() != nullptr);
    CHECK(moves("built anew") > 2000);
    CHECK(c.build(race_named(c.editor(), "AsuraFemale"), error));
    still();
    read();
    CHECK(c.pad() != pad);
    CHECK(moves("another race") > 1000);
    // A clip ends it, and so does the button.
    c.play_clip(0);
    CHECK_FALSE(c.moving_about());
    CHECK(c.pad() == nullptr);
    c.move_about(true);
    read();
    c.move_about(false);
    CHECK(c.pad() == nullptr);
    CHECK_EQ(moves("standing still"), 0);
}
