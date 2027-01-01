/// @file
/// @brief The control map of the shell's dialogs (castlemist/ui/shell_dialogs.h): every
///        control of the classic Set up castlemist, Optional setup locations, Data status
///        and Decode Chat Link dialogs has an element of src/shell/ui/dialogs.slint
///        standing for it, and the map names nothing a classic dialog lacks.
///
/// Each classic dialog is created as the shell creates it (by a host, never shown) and
/// its child windows are read off it. The Slint side is the source text of
/// dialogs.slint: an element named as the map says must be there. No Slint runs here.
///
/// Nothing is written: no archive is open (g_app is null), so opening a dialog starts
/// no check and no step; the windows read the registry's settings and are destroyed.

#include "test_framework.h"

#include "castlemist/ui/shell_dialogs.h"

#include <commctrl.h>
#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#define CHECK_MSG(expr, msg)     do {         if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg));     } while (0)

namespace shell = castlemist::ui::shell;
using shell::Dialog;
using Kind = shell::DialogControlKind;

namespace {

constexpr Dialog kDialogs[] = {Dialog::Setup, Dialog::DataStatus, Dialog::ChatLink, Dialog::Locations};

const char* name_of(Dialog d) {
    switch (d) {
    case Dialog::Setup: return "Set up castlemist";
    case Dialog::DataStatus: return "Data status";
    case Dialog::ChatLink: return "Decode a chat link";
    case Dialog::Locations: return "Optional setup locations";
    default: return "?";
    }
}

const char* name_of(Kind k) {
    switch (k) {
    case Kind::Button: return "Button";
    case Kind::Toggle: return "Toggle";
    case Kind::Label: return "Label";
    case Kind::Edit: return "Edit";
    case Kind::Progress: return "Progress";
    case Kind::List: return "List";
    }
    return "?";
}

std::string narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s += c < 128 ? static_cast<char>(c) : '?';
    return s;
}

std::wstring text_of(HWND h) {
    wchar_t buf[512];
    buf[0] = L'\0';
    GetWindowTextW(h, buf, 512);
    return buf;
}

struct Child {
    int id = 0;
    std::wstring cls;
    LONG style = 0;
    std::wstring text;
};

/// The controls of @p dialog itself: a list view's header is the list's, not the dialog's.
std::vector<Child> children_of(HWND dialog) {
    struct Ctx {
        HWND dialog;
        std::vector<Child> out;
    } ctx{dialog, {}};
    EnumChildWindows(
        dialog,
        [](HWND h, LPARAM lp) -> BOOL {
            auto& c = *reinterpret_cast<Ctx*>(lp);
            if (GetParent(h) != c.dialog) return TRUE;
            wchar_t cls[64] = L"";
            GetClassNameW(h, cls, 64);
            c.out.push_back({GetDlgCtrlID(h), cls, GetWindowLongW(h, GWL_STYLE), text_of(h)});
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    return ctx.out;
}

/// What the classic window class and style say the control is; nullopt for a class the
/// map has no kind for (a new sort of control needs a kind and an element).
std::optional<Kind> kind_of(const Child& c) {
    std::wstring cls = c.cls;
    std::transform(cls.begin(), cls.end(), cls.begin(), [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    if (cls == L"button") {
        const LONG type = c.style & BS_TYPEMASK;
        return type == BS_AUTOCHECKBOX || type == BS_CHECKBOX ? Kind::Toggle : Kind::Button;
    }
    if (cls == L"static") return Kind::Label;
    if (cls == L"edit") return Kind::Edit;
    if (cls == L"msctls_progress32") return Kind::Progress;
    if (cls == L"syslistview32") return Kind::List;
    return std::nullopt;
}

/// The classic dialog of @p d, created hidden; destroyed with the object.
struct Model {
    explicit Model(Dialog d) {
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&icc);
        hwnd = shell::create_dialog_model_for_test(d);
    }
    ~Model() {
        if (hwnd && IsWindow(hwnd)) DestroyWindow(hwnd);
        pump();
    }
    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;
    /// Runs what was posted (a click, a close).
    static void pump() {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    HWND hwnd = nullptr;
};

std::string slint_source() {
    std::ifstream in(std::string(CM_SHELL_UI_DIR) + "/dialogs.slint", std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/// True when dialogs.slint has an element named @p id ("id := Element {").
bool has_element(const std::string& source, const std::string& id) {
    const std::regex re("(^|[^A-Za-z0-9_-])" + id + "[ \\t]*:=[ \\t]*[A-Z]");
    return std::regex_search(source, re);
}

} // namespace

// The map by itself: one entry per id, each with an element or a reason for none.
CM_TEST(ui_shell_dialogs, map_entries_are_unique_and_complete) {
    for (Dialog d : kDialogs) {
        const auto& controls = shell::dialog_controls(d);
        CHECK_MSG(!controls.empty(), name_of(d));
        std::set<int> ids;
        for (const shell::DialogControl& c : controls) {
            const std::string where = std::string(name_of(d)) + " control " + std::to_string(c.id);
            CHECK_MSG(ids.insert(c.id).second, where + ": listed twice");
            CHECK_MSG(c.classic && *c.classic, where + ": no description");
            CHECK_MSG((c.slint && *c.slint) != (c.why_none && *c.why_none),
                      where + ": needs an element or a reason for none, not both");
            CHECK_MSG(shell::find_dialog_control(d, c.id) == &c, where + ": find_dialog_control");
        }
        CHECK(shell::find_dialog_control(d, -12345) == nullptr);
    }
    // What the port covers: a control added to a classic dialog changes these.
    CHECK_EQ(shell::dialog_controls(Dialog::Setup).size(), size_t{29});
    CHECK_EQ(shell::dialog_controls(Dialog::Locations).size(), size_t{27});
    CHECK_EQ(shell::dialog_controls(Dialog::DataStatus).size(), size_t{8});
    CHECK_EQ(shell::dialog_controls(Dialog::ChatLink).size(), size_t{12});
    // Nothing is left without an element.
    for (Dialog d : kDialogs)
        for (const shell::DialogControl& c : shell::dialog_controls(d))
            CHECK_MSG(c.slint != nullptr, std::string(name_of(d)) + ": " + c.classic + " has no element");
}

// Classic -> map: every child window of each classic dialog is in the map with the
// kind its window class says, and the map names no control the dialog lacks.
CM_TEST(ui_shell_dialogs, every_classic_control_is_mapped) {
    for (Dialog d : kDialogs) {
        Model model(d);
        CHECK_MSG(model.hwnd != nullptr, std::string(name_of(d)) + ": the classic dialog was not created");
        if (!model.hwnd) continue;
        // Created as the shell creates it: the classic window is not on show.
        if (d != Dialog::Locations) {
            CHECK_MSG(!IsWindowVisible(model.hwnd), std::string(name_of(d)) + ": the model is on show");
            CHECK(shell::dialog_model(d) == model.hwnd);
            CHECK(shell::dialog_open(d));
        }
        CHECK_EQ(narrow(text_of(model.hwnd)), std::string(name_of(d)));

        std::map<int, Child> seen;
        for (const Child& c : children_of(model.hwnd)) {
            const std::string where = std::string(name_of(d)) + ": " + narrow(c.cls) + " " + std::to_string(c.id) +
                                      " \"" + narrow(c.text) + "\"";
            CHECK_MSG(seen.emplace(c.id, c).second, where + ": two controls share the id");
            const shell::DialogControl* entry = shell::find_dialog_control(d, c.id);
            CHECK_MSG(entry != nullptr, where + ": not in the control map");
            if (!entry) continue;
            const std::optional<Kind> kind = kind_of(c);
            CHECK_MSG(kind.has_value(), where + ": a window class the map has no kind for");
            if (kind) CHECK_MSG(*kind == entry->kind, where + ": mapped as " + name_of(entry->kind));
        }
        for (const shell::DialogControl& c : shell::dialog_controls(d))
            CHECK_MSG(seen.count(c.id) == 1,
                      std::string(name_of(d)) + ": the map lists " + c.classic + " (" + std::to_string(c.id) +
                          "), which the classic dialog does not have");
        CHECK_EQ(seen.size(), shell::dialog_controls(d).size());
    }
    // Closed again: nothing is left behind for the next open.
    for (Dialog d : {Dialog::Setup, Dialog::DataStatus, Dialog::ChatLink}) {
        CHECK(shell::dialog_model(d) == nullptr);
        CHECK(!shell::dialog_open(d));
    }
}

// Map -> Slint: the element each control is mapped to exists in dialogs.slint.
CM_TEST(ui_shell_dialogs, every_mapped_element_exists_in_slint) {
    const std::string source = slint_source();
    CHECK_MSG(!source.empty(), std::string("could not read ") + CM_SHELL_UI_DIR + "/dialogs.slint");
    if (source.empty()) return;
    CHECK(!has_element(source, "no-such-element"));
    std::set<std::string> elements;
    for (Dialog d : kDialogs)
        for (const shell::DialogControl& c : shell::dialog_controls(d)) {
            if (!c.slint) continue;
            elements.insert(c.slint);
            CHECK_MSG(has_element(source, c.slint),
                      std::string(name_of(d)) + ": " + c.classic + " is mapped to \"" + c.slint +
                          "\", which dialogs.slint does not have");
        }
    // The three windows the shell shows them in.
    for (const char* window : {"SetupDialog", "DataStatusDialog", "ChatLinkDialog"})
        CHECK_MSG(source.find(std::string("export component ") + window + " inherits Window") != std::string::npos,
                  std::string(window) + " is not an exported window of dialogs.slint");
    CHECK_EQ(elements.size(), size_t{41});
}

// The model is read and driven without being shown: what the shell's window does.
CM_TEST(ui_shell_dialogs, hidden_model_is_read_and_driven) {
    {
        Model model(Dialog::ChatLink);
        CHECK(model.hwnd != nullptr);
        if (!model.hwnd) return;
        const shell::DialogControlState label = shell::dialog_control(Dialog::ChatLink, shell::chat_ctl::kLabel);
        CHECK(label.exists && label.shown);
        CHECK_EQ(narrow(label.text), std::string("Paste a chat link, like [&AgH1WQAA]:"));
        CHECK_EQ(narrow(shell::dialog_control(Dialog::ChatLink, shell::chat_ctl::kDecode).text), std::string("Decode"));
        CHECK(!shell::dialog_control(Dialog::ChatLink, 1).exists);

        // The link typed in the shell's box, then its Decode button.
        shell::dialog_set_text(Dialog::ChatLink, shell::chat_ctl::kInput, L"[&AgH1WQAA]");
        shell::dialog_click(Dialog::ChatLink, shell::chat_ctl::kDecode);
        CHECK(shell::dialog_control(Dialog::ChatLink, shell::chat_ctl::kOutput).text.empty());  // posted, not run yet
        Model::pump();
        const std::string out = narrow(shell::dialog_control(Dialog::ChatLink, shell::chat_ctl::kOutput).text);
        CHECK_MSG(out.find("Item id = 23029") != std::string::npos, "the readout: " + out);
        CHECK_EQ(narrow(shell::dialog_control(Dialog::ChatLink, shell::chat_ctl::kStatus).text),
                 std::string("Ready to search for: Item id 23029"));
        // Words nobody pasted from the game, and what to do about it.
        shell::dialog_set_text(Dialog::ChatLink, shell::chat_ctl::kInput, L"hello");
        shell::dialog_click(Dialog::ChatLink, shell::chat_ctl::kDecode);
        Model::pump();
        CHECK_EQ(narrow(shell::dialog_control(Dialog::ChatLink, shell::chat_ctl::kStatus).text),
                 std::string("This is not a chat link. One looks like [&AgH1WQAA]."));
        CHECK(!IsWindowVisible(model.hwnd));

        // Its Close button ends the model.
        shell::dialog_click(Dialog::ChatLink, shell::chat_ctl::kClose);
        Model::pump();
        CHECK(shell::dialog_model(Dialog::ChatLink) == nullptr);
        CHECK(!shell::dialog_control(Dialog::ChatLink, shell::chat_ctl::kLabel).exists);
    }
    {
        Model model(Dialog::DataStatus);
        CHECK(model.hwnd != nullptr);
        if (!model.hwnd) return;
        const shell::DialogList list = shell::dialog_list(Dialog::DataStatus, shell::data_ctl::kList);
        std::vector<std::string> columns;
        for (const std::wstring& c : list.columns) columns.push_back(narrow(c));
        CHECK(columns == (std::vector<std::string>{"File", "Status", "Details", "Used for", "Location"}));
        CHECK_EQ(narrow(shell::dialog_control(Dialog::DataStatus, shell::data_ctl::kRefresh).text), std::string("Refresh"));
        // The title bar's close button, as the shell passes it on.
        shell::dialog_close(Dialog::DataStatus);
        Model::pump();
        CHECK(shell::dialog_model(Dialog::DataStatus) == nullptr);
    }
    {
        Model model(Dialog::Setup);
        CHECK(model.hwnd != nullptr);
        if (!model.hwnd) return;
        for (int step = 0; step < shell::setup_ctl::kStepCount; ++step) {
            CHECK(shell::dialog_control(Dialog::Setup, shell::setup_ctl::kTitleFirst + step).exists);
            CHECK(shell::dialog_control(Dialog::Setup, shell::setup_ctl::kRunFirst + step).exists);
        }
        CHECK_EQ(narrow(shell::dialog_control(Dialog::Setup, shell::setup_ctl::kTitleFirst + 2).text),
                 std::string("3. Index (gw2_index.db)"));
        // A progress bar only where a step has one, hidden until the step runs.
        CHECK(!shell::dialog_control(Dialog::Setup, shell::setup_ctl::kProgressFirst).exists);
        const shell::DialogControlState bar = shell::dialog_control(Dialog::Setup, shell::setup_ctl::kProgressFirst + 2);
        CHECK(bar.exists && !bar.shown);
        CHECK_EQ(bar.max, 1000);
        shell::dialog_close(Dialog::Setup);
        Model::pump();
        CHECK(shell::dialog_model(Dialog::Setup) == nullptr);
    }
}
