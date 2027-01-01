/// @file
/// @brief The control maps of the popups the browser shell draws itself
///        (castlemist/ui/shell_popups.h, shell_materials.h): every control of a
///        classic popup is in its map and the other way round, and every element the
///        map names exists in src/shell/ui/*.slint.
///
/// The token decoder, the bake's material selection and the UV map are created
/// here, hidden, as the shell holds them (their models). The Texture Gallery and the
/// skybox preview need an archive to exist, and Dyes the running application: their
/// maps are checked against the calls that create their controls (the screenshot
/// tour logs the live count of each on real data). Materials is Dear ImGui: its map
/// is checked against the ImGui calls of material_dialog.cpp.
///
/// No Slint here, and no window is ever shown.

#include "test_framework.h"

#include "castlemist/ui/shell_materials.h"
#include "castlemist/ui/shell_popups.h"
#include "detail/app_state.h"
#include "detail/popup_host.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#define POPUP_CHECK(expr, msg)     do {         if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg));     } while (0)

namespace shell = castlemist::ui::shell;
namespace ui = castlemist::ui;
using shell::Popup;

namespace {

std::string read_file(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

std::string source(const char* relative) {
    return read_file(std::filesystem::path(CM_SOURCE_DIR) / relative);
}

/// Every .slint file of the shell, one after the other.
const std::string& slint_sources() {
    static const std::string all = [] {
        std::string s;
        for (const auto& e : std::filesystem::directory_iterator(std::filesystem::path(CM_SOURCE_DIR) / "src/shell/ui"))
            if (e.path().extension() == ".slint") s += read_file(e.path()) + "\n";
        return s;
    }();
    return all;
}

/// True when an element (`name := ...`) or a component of that name is declared.
bool slint_declares(const std::string& name) {
    const std::string& s = slint_sources();
    return s.find(name + " :=") != std::string::npos || s.find("component " + name + " ") != std::string::npos;
}

/// What the shell registers, recording what the classic code asks of it.
struct Host {
    std::vector<Popup> presented, dismissed;
    std::vector<std::wstring> notices;
    std::function<void(bool)> answer;   // the last question's
    std::function<void()> closed;
    Host() {
        shell::PopupHost h;
        h.present = [this](Popup p) { presented.push_back(p); };
        h.dismissed = [this](Popup p) { dismissed.push_back(p); };
        h.notice = [this](const std::wstring& text, const std::wstring&, unsigned) { notices.push_back(text); };
        h.ask = [this](const std::wstring&, const std::wstring&, const std::wstring&, const std::wstring&,
                       std::function<void(bool)> a, std::function<void()> c) { answer = std::move(a), closed = std::move(c); };
        shell::set_popup_host(std::move(h));
    }
    ~Host() { shell::set_popup_host({}); }
};

/// Runs what classic code posted to the message loop.
void pump() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

/// The open popup @p p against its control map, both ways: each entry is a child of
/// the model (by id, or the n-th child without one, in creation order), and each
/// child is an entry.
void check_children(Popup p) {
    const std::string name = shell::popup_name(p);
    const HWND model = shell::popup_model(p);
    POPUP_CHECK(model != nullptr, name + ": no model");
    if (!model) return;
    POPUP_CHECK(!IsWindowVisible(model), name + ": the model is on show");
    const auto& map = shell::popup_controls(p);
    std::set<int> keys;
    for (const shell::PopupControl& c : map) {
        POPUP_CHECK(keys.insert(c.key).second, name + ": key " + std::to_string(c.key) + " is listed twice");
        POPUP_CHECK(shell::popup_control(p, c.key).exists,
                    name + ": no classic control for key " + std::to_string(c.key) + " (" + c.classic + ")");
    }
    int unnamed = 0;
    size_t children = 0;
    for (HWND c = GetWindow(model, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        ++children;
        const int id = GetDlgCtrlID(c);
        const int key = id ? id : -++unnamed;
        wchar_t text[64] = L"";
        GetWindowTextW(c, text, 64);
        std::string shown;
        for (const wchar_t* t = text; *t; ++t) shown += *t < 128 ? static_cast<char>(*t) : '?';
        POPUP_CHECK(keys.count(key) == 1,
                    name + ": the classic control with key " + std::to_string(key) + " (\"" + shown +
                        "\") is not in the control map");
    }
    CHECK_EQ(children, map.size());
}

/// How often @p needle occurs in @p text.
size_t count_of(const std::string& text, const std::string& needle) {
    size_t n = 0;
    for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size())) ++n;
    return n;
}

} // namespace

CM_TEST(shell_popups, a_question_can_tell_a_close_from_a_no) {
    Host host;
    std::string said;
    castlemist::ui::popup_ask(nullptr, L"All?", L"Animations", L"Yes", L"No", [&](bool yes) { said = yes ? "yes" : "no"; }, [&] { said = "closed"; });
    CHECK(static_cast<bool>(host.answer) && static_cast<bool>(host.closed));
    host.answer(false);
    CHECK_EQ(said, std::string("no"));
    host.closed();
    CHECK_EQ(said, std::string("closed"));
    // A question that does not care: the shell answers its close with no.
    castlemist::ui::popup_ask(nullptr, L"Replace?", L"Unity", L"Replace", L"Cancel", [&](bool) {});
    CHECK_FALSE(static_cast<bool>(host.closed));
}

CM_TEST(shell_popups, every_mapped_control_names_an_element_of_the_slint_files) {
    CHECK(!slint_sources().empty());
    for (int i = 0; i < shell::kPopupCount; ++i) {
        const Popup p = static_cast<Popup>(i);
        const std::string name = shell::popup_name(p);
        if (p == Popup::Materials) {
            CHECK(shell::popup_controls(p).empty());  // materials_controls() is its map
            continue;
        }
        POPUP_CHECK(!shell::popup_controls(p).empty(), name + ": no control map");
        for (const shell::PopupControl& c : shell::popup_controls(p)) {
            if (!c.element) {
                POPUP_CHECK(c.why_none && *c.why_none, name + ": \"" + c.classic + "\" has no element and no reason");
                continue;
            }
            POPUP_CHECK(slint_declares(c.element),
                        name + ": no element " + c.element + " in src/shell/ui for \"" + c.classic + "\"");
        }
    }
    for (const shell::MaterialsControl& c : shell::materials_controls())
        POPUP_CHECK(c.element && slint_declares(c.element),
                    std::string("materials: no element ") + (c.element ? c.element : "(null)") + " for " + c.imgui);
}

CM_TEST(shell_popups, without_a_host_the_classic_windows_are_their_own) {
    shell::set_popup_host({});
    CHECK(!shell::popup_hosted());
    CHECK(!ui::present_in_shell(Popup::TokenDecoder, nullptr));
    CHECK(!ui::open_materials_in_shell());
    for (int i = 0; i < shell::kPopupCount; ++i) {
        const Popup p = static_cast<Popup>(i);
        CHECK(!shell::popup_open(p));
        CHECK(shell::popup_model(p) == nullptr);
        CHECK(!shell::popup_control(p, 2400).exists);
    }
    // A picker opened from a popup belongs to the classic window then.
    const HWND desktop = GetDesktopWindow();
    CHECK(ui::popup_owner(Popup::Gallery, desktop) == desktop);
}

CM_TEST(shell_popups, a_notice_that_asks_nothing_goes_to_the_host) {
    Host host;
    CHECK(shell::popup_hosted());
    ui::popup_notice(nullptr, L"Select a model entry first.", L"castlemist", MB_OK | MB_ICONINFORMATION);
    CHECK_EQ(host.notices.size(), size_t{1});
    if (!host.notices.empty()) CHECK(host.notices[0] == L"Select a model entry first.");
}

CM_TEST(shell_popups, token_decoder_controls_match_the_map_and_answer) {
    Host host;
    ui::open_token_decoder(nullptr);
    CHECK(shell::popup_open(Popup::TokenDecoder));
    CHECK_EQ(host.presented.size(), size_t{1});
    check_children(Popup::TokenDecoder);
    CHECK(shell::popup_caption(Popup::TokenDecoder) == L"Decode a token");

    // Typing and a click reach the classic code: the log gets its line.
    namespace td = shell::td_ctl;
    CHECK(shell::popup_control(Popup::TokenDecoder, td::kOutput).text.empty());
    shell::popup_set_text(Popup::TokenDecoder, td::kBoneIn, L"Rig1:bone:BSpine01");
    CHECK(shell::popup_control(Popup::TokenDecoder, td::kBoneIn).text == L"Rig1:bone:BSpine01");
    shell::popup_click(Popup::TokenDecoder, td::kBoneEncode);
    const std::wstring log = shell::popup_control(Popup::TokenDecoder, td::kOutput).text;
    CHECK(log.find(L"BSpine01") != std::wstring::npos);
    const auto last = [&](int box, const wchar_t* text, int button) {
        shell::popup_set_text(Popup::TokenDecoder, box, text);
        shell::popup_click(Popup::TokenDecoder, button);
        const std::wstring all = shell::popup_control(Popup::TokenDecoder, td::kOutput).text;
        return all.substr(0, all.find(L"\r\n"));
    };
    CHECK(last(td::kShaderIn, L"BEF8FD7F", td::kShaderDecode) == L"Token BEF8FD7F: \"gloover\"");
    CHECK(last(td::kShaderIn, L"gloover", td::kShaderEncode) == L"\"gloover\": token BEF8FD7F");
    CHECK(last(td::kShaderIn, L"Jazz", td::kShaderEncode) ==
          L"\"Jazz\" has no token. Use only small letters, without j, q and z.");
    CHECK(last(td::kFidIn, L"8F 03", td::kFidDecode) == L"Give 8 bytes, two digits each. You gave 2.");
    CHECK(last(td::kFidIn, L"00 00 00 00 00 00 00 00", td::kFidDecode) == L"These bytes name no file.");
    CHECK(last(td::kFidIn, L"8F 03 01 01 00 00 00 00", td::kFidDecode).rfind(L"File ID ", 0) == 0);
    CHECK(shell::popup_control(Popup::TokenDecoder, td::kShaderLabel).text.rfind(L"Shader or setting token", 0) == 0);

    // Asked for again it is raised, not made twice; closing it tells the host.
    ui::open_token_decoder(nullptr);
    CHECK_EQ(host.presented.size(), size_t{2});
    shell::popup_close(Popup::TokenDecoder);
    pump();
    CHECK(!shell::popup_open(Popup::TokenDecoder));
    CHECK(shell::popup_model(Popup::TokenDecoder) == nullptr);
    CHECK_EQ(host.dismissed.size(), size_t{1});
}

CM_TEST(shell_popups, bake_select_controls_match_the_map_and_its_answer_continues) {
    Host host;
    ModelPreview model;
    for (uint32_t i = 0; i < 3; ++i) {
        ModelMaterialCPU m;
        m.index = i;
        m.materialName = "Mat" + std::to_string(i);
        m.textureFileIds = {100 + i, 200 + i};
        model.materials.push_back(m);
    }
    for (uint32_t i = 0; i < 2; ++i) {  // material 2 is used by no mesh: it gets no row
        ModelMeshCPU mesh;
        mesh.vertices.resize(3);
        mesh.indices = {0, 1, 2};
        mesh.materialIndex = i;
        model.meshes.push_back(mesh);
    }
    int answers = 0;
    ui::BakeSelectResult got;
    ui::begin_bake_select(nullptr, model, [&](ui::BakeSelectResult r) {
        ++answers;
        got = std::move(r);
    });
    CHECK(shell::popup_open(Popup::BakeSelect));
    check_children(Popup::BakeSelect);

    auto rows = shell::bake_rows();
    CHECK_EQ(rows.size(), size_t{2});
    if (rows.size() == 2) {
        CHECK(rows[0].material == L"Mat0");
        CHECK(rows[1].submeshes == L"1");
        CHECK(rows[1].textures == L"101, 201");
        CHECK(rows[0].checked && rows[1].checked);  // everything is baked unless unchecked
    }
    shell::popup_click(Popup::BakeSelect, shell::bs_ctl::kNone);
    rows = shell::bake_rows();
    CHECK(rows.size() == 2 && !rows[0].checked && !rows[1].checked);
    shell::bake_set_checked(1, true);
    rows = shell::bake_rows();
    CHECK(rows.size() == 2 && !rows[0].checked && rows[1].checked);

    // No light unless asked for.
    auto light_on = [](int key) { return shell::popup_control(Popup::BakeSelect, key).checked; };
    CHECK(light_on(shell::bs_ctl::kLightNone) && !light_on(shell::bs_ctl::kLightGame));
    shell::popup_click(Popup::BakeSelect, shell::bs_ctl::kLightGame);
    CHECK(!light_on(shell::bs_ctl::kLightNone) && light_on(shell::bs_ctl::kLightGame));

    CHECK_EQ(answers, 0);
    shell::popup_click(Popup::BakeSelect, shell::bs_ctl::kOk);
    pump();
    CHECK_EQ(answers, 1);
    CHECK(got.proceed);
    CHECK(got.selected == std::set<uint32_t>{1});
    CHECK(got.gameLight);
    CHECK(!shell::popup_open(Popup::BakeSelect));
    CHECK_EQ(host.dismissed.size(), size_t{1});

    // The title bar's close is Cancel.
    ui::begin_bake_select(nullptr, model, [&](ui::BakeSelectResult r) {
        ++answers;
        got = std::move(r);
    });
    CHECK(shell::popup_open(Popup::BakeSelect));
    shell::popup_close(Popup::BakeSelect);
    pump();
    CHECK_EQ(answers, 2);
    CHECK(!got.proceed);
    CHECK(!shell::popup_open(Popup::BakeSelect));
}

CM_TEST(shell_popups, uv_map_controls_match_the_map) {
    Host host;
    ui::open_uv_map_viewer(nullptr);
    CHECK(shell::popup_open(Popup::UvMap));
    check_children(Popup::UvMap);
    // With no model on show the plot is empty, never a crash.
    const shell::PopupImage img = shell::uv_map_image(64, 48);
    CHECK(img.rgba.empty() || img.rgba.size() == static_cast<size_t>(img.width) * static_cast<size_t>(img.height) * 4);
    shell::popup_click(Popup::UvMap, shell::uv_ctl::kClose);
    pump();
    CHECK(!shell::popup_open(Popup::UvMap));
}

// The Texture Gallery and the skybox preview exist only over an archive, and Dyes
// only in the running application (it reads the application's state, which a test
// cannot give the ui library). Each control they have is made by one mk(...) call
// (the gallery's four kind boxes by one call in a loop, each of Dyes' four channels
// by four): a control added there without an entry in the map fails here.
CM_TEST(shell_popups, gallery_sky_preview_and_dyes_maps_cover_every_control_their_code_creates) {
    const auto calls = [](const char* file) {
        const std::string s = source(file);
        CHECK(!s.empty());
        return count_of(s, " mk(");
    };
    CHECK_EQ(calls("src/ui/texture_gallery.cpp") + 3, shell::popup_controls(Popup::Gallery).size());
    CHECK_EQ(calls("src/ui/sky_preview_dialog.cpp"), shell::popup_controls(Popup::SkyPreview).size());
    CHECK_EQ(calls("src/ui/dye_dialog.cpp") + 3 * 4, shell::popup_controls(Popup::Dyes).size());
    for (const Popup p : {Popup::Gallery, Popup::SkyPreview, Popup::Dyes}) {
        std::set<int> keys;
        int labels = 0;
        for (const shell::PopupControl& c : shell::popup_controls(p)) {
            CHECK(keys.insert(c.key).second);
            if (c.key < 0) CHECK_EQ(c.key, -++labels);  // the children without an id, in order
        }
    }
}

// Materials: every ImGui call of the classic window that draws something to act on,
// by the label it passes, against materials_controls(), both ways.
CM_TEST(shell_popups, materials_map_covers_every_imgui_control_of_the_classic_window) {
    const std::string s = source("src/ui/material_dialog.cpp");
    CHECK(!s.empty());
    std::set<std::string> mapped;
    for (const shell::MaterialsControl& c : shell::materials_controls()) {
        mapped.insert(c.imgui);
        // A whole string, or the end of one ("... (Material)###inspector").
        POPUP_CHECK(s.find(std::string(c.imgui) + "\"") != std::string::npos,
                    std::string("materials: material_dialog.cpp has no \"") + c.imgui + "\"");
    }
    const std::regex call(std::string(R"re((ImGui::(?:Begin|BeginChild|BeginCombo|BeginPopupContextItem)re") +
                          R"re(|BeginTabBar)re" +
                          R"re(|BeginTabItem|BeginTable|Button|SmallButton|InvisibleButton|Combo|InputTextWithHint)re" +
                          R"re(|MenuItem|Selectable|SliderFloat|AcceptDragDropPayload|CollapsingHeader|Checkbox)re" +
                          R"re(|ColorEdit4|ColorPicker4|DragFloat4|DragFloat)|section)\("([^"]*)")re");
    size_t calls = 0;
    for (std::sregex_iterator it(s.begin(), s.end(), call), end; it != end; ++it) {
        ++calls;
        const std::string label = (*it)[2].str();
        POPUP_CHECK(mapped.count(label) == 1,
                    "materials: " + (*it)[1].str() + "(\"" + label + "\") is not in materials_controls()");
    }
    CHECK(calls >= 30);
}
