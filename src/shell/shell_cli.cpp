/// @file
/// @brief The command line in the browser shell (shell_cli.h): the reference page,
///        the command bar, the argument form and the Output panel of ui/cli.slint.
///
/// A program is started by cm::ProcessRun from the bundled executable's path and
/// the form's argument vector: no shell, no command string. Only what the command
/// table has can be asked for (cm::parse_typed_line, cm::apply_args refuse the rest).

#include "shell_cli.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/core/cli_reference.h"
#include "castlemist/ui/shell_bridge.h"

#include <commdlg.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <unordered_map>

namespace castlemist::shell {
namespace {

namespace ref = castlemist::cli;
using std::chrono::milliseconds;

/// How much of each of a program's two streams is kept.
constexpr size_t kCaptureLimit = 32u << 20;
/// How much of stdout's end is on show while the program runs.
constexpr size_t kLiveTail = 48u << 10;
constexpr size_t kHistoryLimit = 50;
constexpr size_t kLogLimit = 4000;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::vector<std::string> words_of(std::string_view s) {
    std::vector<std::string> out;
    std::string cur;
    for (const char ch : s) {
        if (ch == ' ' || ch == '\t') {
            if (!cur.empty()) out.push_back(std::move(cur));
            cur.clear();
        } else {
            cur.push_back(ch);
        }
    }
    if (!cur.empty()) out.push_back(std::move(cur));
    return out;
}

bool has_all(const std::string& haystack, const std::vector<std::string>& words) {
    return std::all_of(words.begin(), words.end(), [&](const std::string& w) { return haystack.find(w) != std::string::npos; });
}

std::string seconds_text(double s) {
    char buf[48];
    if (s < 10) std::snprintf(buf, sizeof buf, "%.1f s", s);
    else if (s < 120) std::snprintf(buf, sizeof buf, "%.0f s", s);
    else std::snprintf(buf, sizeof buf, "%d min %02d s", static_cast<int>(s) / 60, static_cast<int>(s) % 60);
    return buf;
}

std::string time_stamp() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &now);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y%m%d-%H%M%S", &tm);
    return buf;
}

/// Documents\Castlemist\command-output: where a form puts a command's new output folder.
std::wstring output_root() {
    PWSTR docs = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_DEFAULT, nullptr, &docs)) && docs) out = docs;
    if (docs) CoTaskMemFree(docs);
    if (out.empty()) return {};
    return out + L"\\Castlemist\\command-output";
}

std::filesystem::path absolute_of(const std::string& utf8) {
    std::error_code ec;
    const std::filesystem::path p(to_wide(utf8));
    const std::filesystem::path abs = std::filesystem::absolute(p, ec);
    return ec ? p : abs;
}

/// Files the preview shows as more than hex: opened in Castlemist; anything else
/// is shown in Explorer.
bool previewable(const std::filesystem::path& p) {
    static const char* const kExt[] = {".png", ".jpg", ".jpeg", ".bmp", ".webp", ".avif", ".dds", ".atex", ".attx", ".atec", ".atep", ".ateu",
                                       ".atet", ".ctex", ".bik", ".bk2", ".mp3", ".ogg", ".wav"};
    const std::string ext = lower(to_utf8(p.extension().wstring()));
    return std::any_of(std::begin(kExt), std::end(kExt), [&](const char* e) { return ext == e; });
}

void reveal_in_explorer(const std::filesystem::path& p) {
    PIDLIST_ABSOLUTE item = ILCreateFromPathW(p.wstring().c_str());
    if (!item) return;
    SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
    ILFree(item);
}

/// The native file picker (an open or a save box); "" when cancelled. A save box
/// does not ask about replacing: the form's own warning does.
std::wstring pick_file(HWND owner, bool save, const wchar_t* filter, const std::wstring& current) {
    wchar_t path[1024] = L"";
    std::error_code ec;
    const std::filesystem::path cur(current);
    std::wstring dir;
    if (!current.empty()) {
        if (save || std::filesystem::is_regular_file(cur, ec)) wcsncpy_s(path, cur.filename().c_str(), _TRUNCATE);
        for (std::filesystem::path d = cur.parent_path(); !d.empty(); d = d.parent_path()) {
            if (std::filesystem::is_directory(d, ec)) {
                dir = d.wstring();
                break;
            }
            if (d == d.parent_path()) break;
        }
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = path;
    ofn.nMaxFile = 1024;
    ofn.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
    ofn.Flags = OFN_NOCHANGEDIR | (save ? OFN_PATHMUSTEXIST : OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST);
    const BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
    return ok ? std::wstring(path) : std::wstring();
}

int CALLBACK folder_proc(HWND h, UINT msg, LPARAM, LPARAM data) {
    if (msg == BFFM_INITIALIZED && data) SendMessageW(h, BFFM_SETSELECTIONW, TRUE, data);
    return 0;
}

/// The native folder picker (it can make a new folder); "" when cancelled.
std::wstring pick_folder(HWND owner, const wchar_t* title, const std::wstring& current) {
    std::error_code ec;
    std::wstring start;
    for (std::filesystem::path d(current); !d.empty(); d = d.parent_path()) {
        if (std::filesystem::is_directory(d, ec)) {
            start = d.wstring();
            break;
        }
        if (d == d.parent_path()) break;
    }
    BROWSEINFOW bi{};
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    bi.lpfn = folder_proc;
    bi.lParam = start.empty() ? 0 : reinterpret_cast<LPARAM>(start.c_str());
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return {};
    wchar_t folder[MAX_PATH] = L"";
    const bool ok = SHGetPathFromIDListW(pidl, folder);
    CoTaskMemFree(pidl);
    return ok ? std::wstring(folder) : std::wstring();
}

/// The choices of a Choice flag ("a|b|c"), with "" first when the flag may be left out.
std::vector<std::string> choices_of(const ref::Flag& f) {
    std::vector<std::string> out;
    if (!f.required) out.emplace_back();
    std::string cur;
    for (const char ch : std::string_view(f.choices)) {
        if (ch == '|') {
            out.push_back(std::move(cur));
            cur.clear();
        } else {
            cur.push_back(ch);
        }
    }
    if (!cur.empty()) out.push_back(std::move(cur));
    return out;
}

int field_kind(const ref::Flag& f) {
    using V = ref::Value;
    switch (f.value) {
    case V::None: return 0;
    case V::Choice: return 2;
    case V::Dat:
    case V::IndexDb:
    case V::Template:
    case V::InFile:
    case V::InDir:
    case V::OutFile:
    case V::OutDir: return 3;
    default: return 1;
    }
}

std::shared_ptr<slint::Model<CliFlagRow>> flag_rows(const ref::Command& c) {
    static std::unordered_map<const ref::Command*, std::shared_ptr<slint::Model<CliFlagRow>>> cache;
    auto& slot = cache[&c];
    if (slot) return slot;
    std::vector<CliFlagRow> rows;
    for (const ref::Flag& f : c.flags) {
        CliFlagRow r{};
        r.usage = ss(ref::flag_usage(f));
        r.help = ss(f.help);
        r.fallback = ss(f.fallback);
        r.required = f.required;
        rows.push_back(r);
    }
    slot = std::make_shared<slint::VectorModel<CliFlagRow>>(std::move(rows));
    return slot;
}

std::shared_ptr<slint::Model<slint::SharedString>> choice_rows(const ref::Flag& f) {
    static std::unordered_map<const ref::Flag*, std::shared_ptr<slint::Model<slint::SharedString>>> cache;
    auto& slot = cache[&f];
    if (slot) return slot;
    std::vector<slint::SharedString> rows;
    for (const std::string& c : choices_of(f)) rows.push_back(ss(c));
    slot = std::make_shared<slint::VectorModel<slint::SharedString>>(std::move(rows));
    return slot;
}

CliMatch match_row(const cm::BarMatch& m) {
    CliMatch r{};
    r.title = ss(m.title);
    r.detail = ss(m.detail);
    r.group = ss(m.group);
    r.cli = m.cli != nullptr;
    r.runnable = m.runnable;
    return r;
}

} // namespace

CliController::CliController(App& app) : app_(app), g_(app.ui->global<Cli>()) {}

CliController::~CliController() {
    *alive_ = false;
    shutdown();
}

void CliController::shutdown() {
    poll_timer_.stop();
    process_.cancel();
    process_.wait();
    // An index closed for a gw2index run that never reported back: let dating at it again.
    for (const auto& run : runs_)
        if (run->index_held) {
            run->index_held = false;
            if (!app_.quitting) cm::end_external_index_build(run->reopen_index);
        }
}

bool CliController::running() const { return process_.running() || std::any_of(runs_.begin(), runs_.end(), [](const auto& r) { return r->capture != nullptr; }); }

void CliController::status(const std::string& text) { app_.ui->set_status_task(ss(text)); }

cm::CliContext CliController::context() const {
    cm::CliContext c;
    c.dat = to_utf8(cm::archive_path());
    c.index_db = to_utf8(cm::index_path());
    c.template_path = cm::template_path();
    if (app_.selected_base != 0 && cm::base_exists(app_.selected_base)) {
        c.has_selection = true;
        c.base_id = app_.selected_base;
        c.file_ids = cm::file_ids_of_base(app_.selected_base);
    }
    c.output_root = to_utf8(output_root());
    c.stamp = time_stamp();
    return c;
}

void CliController::wire() {
    g_.set_groups(groups_);
    g_.set_cards(cards_);
    g_.set_hooks(hooks_);
    g_.set_matches(matches_);
    g_.set_fields(fields_);
    g_.set_form_warnings(warnings_);
    g_.set_runs(run_items_);
    g_.set_out_rows(out_rows_);
    g_.set_out_log(out_log_);
    g_.set_out_state(-1);
    g_.set_current_run(-1);

    g_.on_reference_filter([this] { fill_reference(); });
    g_.on_card_toggle([this](int i) {
        if (i < 0 || static_cast<size_t>(i) >= card_commands_.size()) return;
        const ref::Command* c = card_commands_[i];
        const bool open = cards_->rows()[i].open;
        if (open) open_cards_.erase(c);
        else open_cards_.insert(c);
        // A card open only because it is the single match: closing it has to stick.
        CliCard card = cards_->rows()[i];
        card.open = !open;
        std::vector<CliCard> rows = cards_->rows();
        rows[i] = card;
        cards_->update(std::move(rows));
        g_.set_reference_current(i);
    });
    g_.on_card_copy([this](int i, int what) {
        if (i < 0 || static_cast<size_t>(i) >= card_commands_.size()) return;
        const ref::Command& c = *card_commands_[i];
        const std::string text = what == 0 ? std::string(c.example) : std::string(c.program) + " " + ref::synopsis(c);
        copy_text(app_.top, to_wide(text));
        status(std::string(what == 0 ? "Copied the example of " : "Copied the synopsis of ") + ref::title(c));
    });
    g_.on_card_run([this](int i) {
        if (i < 0 || static_cast<size_t>(i) >= card_commands_.size()) return;
        const ref::Command& c = *card_commands_[i];
        if (std::string_view(c.program) == "castlemist") {
            status("castlemist.exe is listed for reference: running it here would open a second window.");
            return;
        }
        open_form(cm::make_form(c, context()));
    });
    g_.on_hook_copy([this](int i) {
        if (i < 0 || static_cast<size_t>(i) >= hook_rows_.size()) return;
        copy_text(app_.top, to_wide(hook_rows_[i]->name));
        status(std::string("Copied ") + hook_rows_[i]->name);
    });

    g_.on_bar_run([this](int i) { bar_run(i); });
    g_.on_bar_complete([this](int i) { bar_complete(i); });

    g_.on_field_edited([this](int i, slint::SharedString text) {
        if (i < 0 || static_cast<size_t>(i) >= form_.fields.size()) return;
        cm::CliField& field = form_.fields[i];
        std::string value = str(text);
        if (field.value == value) return;
        cm::set_field(form_, field, std::move(value));
        refresh_form(true);
    });
    g_.on_field_toggled([this](int i) {
        if (i < 0 || static_cast<size_t>(i) >= form_.fields.size()) return;
        form_.fields[i].on = !form_.fields[i].on;
        refresh_form(true);
    });
    g_.on_field_step([this](int i, int step) {
        if (i < 0 || static_cast<size_t>(i) >= form_.fields.size()) return;
        cm::CliField& field = form_.fields[i];
        const std::vector<std::string> choices = choices_of(*field.flag);
        if (choices.empty()) return;
        const auto at = std::find(choices.begin(), choices.end(), field.value);
        const int n = static_cast<int>(choices.size());
        const int cur = at == choices.end() ? (step > 0 ? -1 : 0) : static_cast<int>(at - choices.begin());
        field.value = choices[static_cast<size_t>(((cur + step) % n + n) % n)];
        refresh_form(true);
    });
    g_.on_field_browse([this](int i) {
        // The picker runs its own message loop: not from inside the click's callback.
        slint::invoke_from_event_loop([this, i, alive = std::weak_ptr<bool>(alive_)] {
            if (!alive.expired()) browse(i);
        });
    });
    g_.on_form_run([this] { run_form(); });
    g_.on_form_copy([this] {
        copy_text(app_.top, to_wide(cm::form_command_line(form_)));
        status("Copied the command line");
    });
    g_.on_form_cancel([this] { close_form(); });

    g_.on_run_selected([this](int i) {
        if (i < 0 || static_cast<size_t>(i) >= runs_.size()) return;
        show_run(i, true);
    });
    g_.on_out_toggle([this](int row) {
        if (current_ < 0 || static_cast<size_t>(current_) >= runs_.size()) return;
        CliRunState& run = *runs_[current_];
        if (run.state == 0 || row < 0 || static_cast<size_t>(row) >= run.shown.size() || !run.shown[row].container) return;
        run.tree.toggle(run.shown[row].id);
        refresh_output(run);
    });
    g_.on_out_link([this](int row) { follow_link(row); });
    g_.on_out_cancel([this] {
        process_.cancel();
        status("Cancelling the command...");
    });
    g_.on_out_again([this] {
        if (current_ < 0 || static_cast<size_t>(current_) >= runs_.size()) return;
        const cm::CliForm form = runs_[current_]->form;
        // What writes files goes through its form again, so the paths are checked again.
        std::string error;
        if (form.command->writes && !form.help) open_form(form);
        else if (!start(form, error)) status(error);
    });
    g_.on_out_copy([this] { copy_output(); });
    g_.on_out_open_all([this](bool open) {
        if (current_ < 0 || static_cast<size_t>(current_) >= runs_.size()) return;
        CliRunState& run = *runs_[current_];
        if (run.state == 0) return;
        run.tree.set_all_open(open);
        refresh_output(run);
    });
    g_.on_output_closed([this] { app_.ui->invoke_focus_list(); });
}

// -------------------------------------------------------------- reference --

void CliController::fill_reference() {
    const std::vector<std::string> words = words_of(lower(str(g_.get_reference_query())));
    const std::vector<const char*>& groups = ref::groups();
    const int hooks_group = static_cast<int>(groups.size()) + 1;
    const int group = std::clamp(g_.get_reference_group(), 0, hooks_group);

    const auto matches = [&words](const ref::Command& c) {
        if (words.empty()) return true;
        std::string hay = ref::title(c) + " " + c.summary + " " + c.group + " " + c.notes + " " + c.example;
        for (const ref::Flag& f : c.flags) hay += std::string(" --") + f.name + " " + f.hint + " " + f.help;
        return has_all(lower(hay), words);
    };
    std::vector<const ref::Command*> found;
    std::unordered_map<std::string_view, int> per_group;
    for (const ref::Command& c : ref::commands()) {
        if (!matches(c)) continue;
        found.push_back(&c);
        ++per_group[c.group];
    }
    std::vector<const ref::EnvHook*> hooks_found;
    for (const ref::EnvHook& h : ref::env_hooks()) {
        if (!words.empty() && !has_all(lower(std::string(h.name) + " " + h.area + " " + h.value + " " + h.help), words)) continue;
        hooks_found.push_back(&h);
    }

    std::vector<CliGroup> group_rows;
    group_rows.push_back(CliGroup{"All commands", ss(std::to_string(found.size()))});
    for (const char* name : groups) group_rows.push_back(CliGroup{ss(name), ss(std::to_string(per_group[name]))});
    group_rows.push_back(CliGroup{"Developer hooks", ss(std::to_string(hooks_found.size()))});
    groups_->update(std::move(group_rows));
    if (g_.get_reference_group() != group) g_.set_reference_group(group);

    card_commands_.clear();
    if (group != hooks_group) {
        for (const ref::Command* c : found)
            if (group == 0 || std::string_view(c->group) == groups[static_cast<size_t>(group) - 1]) card_commands_.push_back(c);
    }
    std::vector<CliCard> cards;
    const bool single = card_commands_.size() == 1 && !words.empty();
    for (const ref::Command* c : card_commands_) {
        CliCard card{};
        card.title = ss(ref::title(*c));
        card.group = ss(c->group);
        card.summary = ss(c->summary);
        card.synopsis = ss(std::string(c->program) + " " + ref::synopsis(*c));
        card.example = ss(c->example);
        card.notes = ss(c->notes);
        card.writes = c->writes;
        card.online = c->online;
        card.runnable = std::string_view(c->program) != "castlemist";
        card.open = single || open_cards_.count(c) != 0;
        card.flags = flag_rows(*c);
        cards.push_back(card);
    }
    cards_->update(std::move(cards));
    if (g_.get_reference_current() >= static_cast<int>(card_commands_.size())) g_.set_reference_current(0);

    hook_rows_.clear();
    if (group == 0 || group == hooks_group) hook_rows_ = hooks_found;
    std::vector<CliHook> hook_models;
    const char* area = nullptr;
    for (const ref::EnvHook* h : hook_rows_) {
        CliHook row{};
        row.name = ss(h->name);
        row.value = ss(h->value);
        row.help = ss(h->help);
        row.area = ss(h->area);
        row.first = area == nullptr || std::string_view(area) != h->area;
        area = h->area;
        hook_models.push_back(row);
    }
    hooks_->update(std::move(hook_models));
    const size_t all_hooks = ref::env_hooks().size();
    g_.set_hooks_title(ss(words.empty() ? "Developer hooks (" + std::to_string(all_hooks) + ")"
                                        : "Developer hooks (" + std::to_string(hooks_found.size()) + " of " + std::to_string(all_hooks) + " match)"));
    // Shown unfolded where they are all there is to see.
    if (group == hooks_group || (!words.empty() && card_commands_.empty() && !hook_rows_.empty())) g_.set_hooks_open(true);
}

void CliController::open_reference(const std::string& query) {
    app_.focus_shell();
    app_.ui->set_palette_open(false);
    app_.ui->set_about_open(false);
    app_.ui->set_shortcuts_open(false);
    app_.ui->global<NewVersion>().set_settings_open(false);
    if (g_.get_bar_open()) close_bar();
    g_.set_reference_query(ss(query));
    g_.set_reference_group(0);
    g_.set_reference_current(0);
    g_.set_hooks_open(false);
    fill_reference();
    g_.set_reference_open(true);
    app_.ui->invoke_focus_cli_reference();
}

// ---------------------------------------------------------------- the bar --

void CliController::set_bar_note(const std::string& text, bool error) {
    g_.set_bar_note(ss(text));
    g_.set_bar_note_error(error);
}

bool CliController::on_search(const std::string& text) {
    const cm::BarInput in = cm::parse_bar(text);
    if (!in.commands) {
        if (g_.get_bar_open()) {
            g_.set_bar_open(false);
            bar_rows_.clear();
        }
        return false;
    }
    bar_query_ = in.query;
    bar_rows_.clear();
    std::string note;
    bool bad = false;
    const cm::TypedLine typed = cm::parse_typed_line(in.query);
    if (!typed.is_line) {
        bar_rows_ = cm::bar_matches(in.query);
    } else if (typed.command == nullptr) {
        note = typed.error;
        bad = true;
    } else {
        for (cm::BarMatch& m : cm::bar_matches({}))
            if (m.cli == typed.command) bar_rows_.push_back(std::move(m));
        cm::CliForm form = cm::make_form(*typed.command, context());
        const std::string refused = cm::apply_args(form, typed.args);
        const std::string missing = refused.empty() ? cm::form_error(form) : std::string();
        if (!refused.empty()) {
            note = refused;
            bad = true;
        } else if (form.help) {
            note = "Enter prints this command's help.";
        } else if (!missing.empty()) {
            note = "Enter opens the form: " + missing;
        } else if (typed.command->writes) {
            note = "Enter opens the form: this command writes files, so check where first.";
        } else {
            note = "Enter runs  " + cm::form_command_line(form);
        }
    }
    std::vector<CliMatch> rows;
    rows.reserve(bar_rows_.size());
    for (const cm::BarMatch& m : bar_rows_) rows.push_back(match_row(m));
    matches_->update(std::move(rows));
    g_.set_bar_current(0);
    set_bar_note(note, bad);
    app_.ui->set_palette_open(false);
    g_.set_bar_open(true);
    return true;
}

void CliController::open_bar() {
    app_.focus_shell();
    app_.ui->set_palette_open(false);
    app_.ui->set_about_open(false);
    app_.ui->set_shortcuts_open(false);
    app_.ui->global<NewVersion>().set_settings_open(false);
    g_.set_reference_open(false);
    if (g_.get_form_open()) g_.set_form_open(false);
    app_.ui->set_search_text(">");
    on_search(">");
    app_.ui->invoke_focus_search_at(1);
}

void CliController::close_bar() {
    app_.ui->set_search_text("");
    g_.set_bar_open(false);
    bar_rows_.clear();
    bar_query_.clear();
}

void CliController::bar_complete(int row) {
    if (row < 0 || static_cast<size_t>(row) >= bar_rows_.size()) return;
    const cm::BarMatch& m = bar_rows_[row];
    // A line already typed keeps what follows the command.
    if (cm::parse_typed_line(bar_query_).is_line) return;
    const std::string text = "> " + m.title + (m.cli && m.runnable ? " " : "");
    app_.ui->set_search_text(ss(text));
    on_search(text);
    app_.ui->invoke_focus_search_at(static_cast<int>(text.size()));
}

bool CliController::run_typed(const std::string& query) {
    const cm::TypedLine typed = cm::parse_typed_line(query);
    if (!typed.is_line) return false;
    if (typed.command == nullptr) {
        set_bar_note(typed.error, true);
        return false;
    }
    cm::CliForm form = cm::make_form(*typed.command, context());
    const std::string refused = cm::apply_args(form, typed.args);
    if (!refused.empty()) {
        set_bar_note(refused, true);
        return false;
    }
    if (form.help || (cm::form_error(form).empty() && !typed.command->writes)) {
        std::string error;
        if (!start(form, error)) {
            set_bar_note(error, true);
            return false;
        }
        close_bar();
        return true;
    }
    close_bar();
    open_form(form);
    return true;
}

void CliController::bar_run(int row) {
    if (cm::parse_typed_line(bar_query_).is_line) {
        run_typed(bar_query_);
        return;
    }
    if (row < 0 || static_cast<size_t>(row) >= bar_rows_.size()) return;
    const cm::BarMatch m = bar_rows_[row];
    close_bar();
    if (m.shell != nullptr) {
        const std::string id = m.shell->id;
        // From the event loop: a command may open a dialog with its own message loop.
        slint::invoke_from_event_loop([this, id, alive = std::weak_ptr<bool>(alive_)] {
            if (!alive.expired()) app_.run_command(id);
        });
        app_.ui->invoke_focus_list();
    } else if (m.cli != nullptr && !m.runnable) {
        open_reference(m.title);
    } else if (m.cli != nullptr) {
        open_form(cm::make_form(*m.cli, context()));
    }
}

// --------------------------------------------------------------- the form --

std::vector<std::string> CliController::form_warnings() const {
    if (form_.command == nullptr) return {};
    std::error_code ec;
    std::vector<std::string> out = cm::overwrite_warnings(form_, std::filesystem::current_path(ec));
    if (std::string_view(form_.command->program) == "gw2index" && !form_.help) {
        for (const cm::WriteTarget& t : cm::write_targets(form_))
            if (cm::index_is_file(absolute_of(t.path).wstring()))
                out.push_back("This is the index Castlemist has open. It is closed while gw2index runs and opened again when it ends.");
    }
    return out;
}

void CliController::refresh_form(bool fields_too) {
    if (fields_too) {
        std::vector<CliField> rows;
        for (const cm::CliField& field : form_.fields) {
            const ref::Flag& f = *field.flag;
            CliField r{};
            r.name = ss(std::string("--") + f.name);
            r.hint = ss(f.hint);
            // Alternatives: one of the group is needed, not each.
            r.help = ss(f.one_of != 0 && f.required ? std::string(f.help) + " One of these alternatives is needed." : std::string(f.help));
            r.fallback = ss(f.fallback);
            r.value = ss(field.value);
            r.kind = field_kind(f);
            r.on = field.on;
            r.required = f.required && f.one_of == 0;
            r.choices = f.value == ref::Value::Choice ? choice_rows(f) : std::shared_ptr<slint::Model<slint::SharedString>>();
            rows.push_back(r);
        }
        fields_->update(std::move(rows));
    }
    g_.set_form_line(ss(cm::form_command_line(form_)));
    g_.set_form_error(ss(cm::form_error(form_)));
    std::vector<std::string> warnings = form_warnings();
    if (warnings != warned_) armed_ = false;
    warned_ = std::move(warnings);
    std::vector<slint::SharedString> rows;
    for (const std::string& w : warned_) rows.push_back(ss(w));
    warnings_->update(std::move(rows));
    g_.set_form_armed(armed_);
}

void CliController::open_form(const cm::CliForm& form) {
    if (form.command == nullptr) return;
    app_.focus_shell();
    form_ = form;
    armed_ = false;
    warned_.clear();
    fields_->update({});  // new rows: a field of the form before takes no text along
    g_.set_form_title(ss(ref::title(*form.command)));
    g_.set_form_summary(ss(form.command->summary));
    g_.set_form_writes(form.command->writes);
    g_.set_form_online(form.command->online);
    refresh_form(true);
    g_.set_form_open(true);
    app_.ui->invoke_focus_cli_form();
}

void CliController::close_form() {
    g_.set_form_open(false);
    if (g_.get_reference_open()) app_.ui->invoke_focus_cli_reference();
    else app_.ui->invoke_focus_list();
}

void CliController::browse(int i) {
    if (i < 0 || static_cast<size_t>(i) >= form_.fields.size() || !g_.get_form_open()) return;
    cm::CliField& field = form_.fields[i];
    const std::wstring current = field.value.empty() ? std::wstring() : absolute_of(field.value).wstring();
    using V = ref::Value;
    std::wstring picked;
    switch (field.flag->value) {
    case V::Dat: picked = pick_file(app_.top, false, L"Guild Wars 2 Archive (*.dat)\0*.dat\0All Files\0*.*\0", current); break;
    case V::IndexDb: picked = pick_file(app_.top, false, L"gw2index database (*.db)\0*.db\0All Files\0*.*\0", current); break;
    case V::Template: picked = pick_file(app_.top, false, L"Struct template (*.json)\0*.json\0All Files\0*.*\0", current); break;
    case V::InFile: picked = pick_file(app_.top, false, L"All Files\0*.*\0", current); break;
    case V::OutFile: picked = pick_file(app_.top, true, L"All Files\0*.*\0", current); break;
    case V::InDir: picked = pick_folder(app_.top, L"The folder the command reads:", current); break;
    case V::OutDir:
        picked = pick_folder(app_.top, L"The folder the command writes into (a new, empty one is safest):",
                             current.empty() ? output_root() : current);
        break;
    default: return;
    }
    app_.focus_shell();
    if (picked.empty()) return;
    field.value = to_utf8(picked);
    field.prefilled = false;
    refresh_form(true);
}

void CliController::run_form() {
    if (form_.command == nullptr || !g_.get_form_open()) return;
    refresh_form(false);
    const std::string missing = cm::form_error(form_);
    if (!missing.empty()) return;  // the form says what
    // Never over something that is there without a second, informed press.
    if (!warned_.empty() && !armed_) {
        armed_ = true;
        g_.set_form_armed(true);
        return;
    }
    std::string error;
    if (!start(form_, error)) {
        g_.set_form_error(ss(error));
        return;
    }
    g_.set_form_open(false);
    g_.set_reference_open(false);
}

// ---------------------------------------------------------------- running --

bool CliController::start(const cm::CliForm& form, std::string& error) {
    if (form.command == nullptr) {
        error = "no command";
        return false;
    }
    const ref::Command& c = *form.command;
    if (running()) {
        g_.set_output_open(true);
        error = "A command is still running: cancel it in the Output panel, or wait for it.";
        return false;
    }
    const std::filesystem::path exe = cm::bundled_program(c.program);
    if (exe.empty()) {
        error = std::string(c.program) + ".exe is not beside castlemist.exe, so it cannot run from here.";
        return false;
    }
    // The folders the command writes into exist before it starts.
    const std::vector<cm::WriteTarget> targets = cm::write_targets(form);
    for (const cm::WriteTarget& t : targets) {
        const std::filesystem::path p = absolute_of(t.path);
        const std::filesystem::path folder = t.folder ? p : p.parent_path();
        std::error_code ec;
        if (!folder.empty()) std::filesystem::create_directories(folder, ec);
        if (ec) {
            error = "Could not make the folder " + to_utf8(folder.wstring()) + ": " + ec.message();
            return false;
        }
    }

    auto run = std::make_unique<CliRunState>();
    if (std::string_view(c.program) == "gw2index" && !form.help) {
        for (const cm::WriteTarget& t : targets) {
            if (!cm::index_is_file(absolute_of(t.path).wstring())) continue;
            run->reopen_index = cm::index_path();
            if (!cm::begin_external_index_build()) {
                error = "Castlemist's own index build is running: wait for it, then run gw2index.";
                return false;
            }
            run->index_held = true;
            break;
        }
    }

    run->form = form;
    run->title = ref::title(c);
    run->line = cm::form_command_line(form);
    run->started = std::chrono::steady_clock::now();
    run->capture = std::make_shared<Capture>();
    cm::RunSink sink;
    sink.output = [cap = run->capture](bool is_stderr, std::string bytes) {
        std::lock_guard<std::mutex> lock(cap->mutex);
        std::string& to = is_stderr ? cap->err : cap->out;
        if (to.size() + bytes.size() > kCaptureLimit) {
            cap->truncated = true;
            bytes.resize(kCaptureLimit - std::min(kCaptureLimit, to.size()));
        }
        to += bytes;
    };
    sink.done = [this, cap = run->capture, alive = std::weak_ptr<bool>(alive_)](int exit_code, bool cancelled, double seconds, std::string err) {
        {
            std::lock_guard<std::mutex> lock(cap->mutex);
            cap->done = true;
            cap->exit_code = exit_code;
            cap->cancelled = cancelled;
            cap->seconds = seconds;
            cap->error = std::move(err);
        }
        slint::invoke_from_event_loop([this, alive] {
            if (!alive.expired()) poll();
        });
    };
    if (!process_.start(exe, cm::form_args(form), {}, std::move(sink), error)) {
        if (run->index_held) cm::end_external_index_build(run->reopen_index);
        return false;
    }

    runs_.push_front(std::move(run));
    while (runs_.size() > kHistoryLimit) runs_.pop_back();
    refresh_run_items();
    g_.set_output_open(true);
    g_.set_out_tab(0);
    show_run(0, true);
    status("Running " + runs_.front()->line);
    poll_timer_.start(slint::TimerMode::Repeated, milliseconds(120), [this] { poll(); });
    app_.ui->invoke_focus_cli_output();
    return true;
}

void CliController::poll() {
    const auto it = std::find_if(runs_.begin(), runs_.end(), [](const auto& r) { return r->capture != nullptr; });
    if (it == runs_.end()) {
        poll_timer_.stop();
        return;
    }
    CliRunState& run = **it;
    std::string err_new;
    bool done = false;
    {
        std::lock_guard<std::mutex> lock(run.capture->mutex);
        const Capture& cap = *run.capture;
        if (cap.out.size() != run.out_seen) {
            run.out_seen = cap.out.size();
            run.live_tail = cap.out.size() > kLiveTail ? cap.out.substr(cap.out.size() - kLiveTail) : cap.out;
        }
        if (cap.err.size() > run.err_seen) {
            err_new = cap.err.substr(run.err_seen);
            run.err_seen = cap.err.size();
        }
        done = cap.done;
    }
    // stderr by line; a lone carriage return (a progress line redrawn) starts the line again.
    for (size_t i = 0; i < err_new.size(); ++i) {
        const char ch = err_new[i];
        if (ch == '\n') {
            run.log.push_back(std::move(run.err_partial));
            run.err_partial.clear();
        } else if (ch == '\r') {
            if (i + 1 < err_new.size() && err_new[i + 1] == '\n') continue;
            if (i + 1 < err_new.size()) run.err_partial.clear();
        } else {
            run.err_partial.push_back(ch);
        }
    }
    if (run.log.size() > kLogLimit) run.log.erase(run.log.begin(), run.log.begin() + static_cast<std::ptrdiff_t>(run.log.size() - kLogLimit));
    if (done) finish(run);
    refresh_run_items();
    if (current_ >= 0 && static_cast<size_t>(current_) < runs_.size() && runs_[current_].get() == &run) refresh_output(run);
}

void CliController::finish(CliRunState& run) {
    std::string out, error;
    bool cancelled = false, truncated = false;
    {
        std::lock_guard<std::mutex> lock(run.capture->mutex);
        Capture& cap = *run.capture;
        out = std::move(cap.out);
        error = cap.error;
        cancelled = cap.cancelled;
        truncated = cap.truncated;
        run.exit_code = cap.exit_code;
        run.seconds = cap.seconds;
    }
    run.capture.reset();
    poll_timer_.stop();
    if (!run.err_partial.empty()) {
        run.log.push_back(std::move(run.err_partial));
        run.err_partial.clear();
    }
    if (!error.empty()) run.log.push_back(error);
    run.state = cancelled ? 3 : (run.exit_code == 0 && error.empty()) ? 1 : 2;
    if (truncated) run.note = "output cut at 32 MB";
    run.live_tail.clear();
    run.tree.set_text(out);
    if (run.index_held) {
        run.index_held = false;
        if (!cm::end_external_index_build(run.reopen_index)) run.note += run.note.empty() ? "the index was not opened again" : "; the index was not opened again";
    }
    status(run.title + (run.state == 3 ? " was cancelled after " : " ended with exit code " + std::to_string(run.exit_code) + " in ") +
           seconds_text(run.seconds));
}

void CliController::refresh_run_items() {
    std::vector<CliRun> rows;
    for (const auto& run : runs_) {
        CliRun r{};
        r.title = ss(run->title);
        r.state = run->state;
        const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - run->started).count();
        r.detail = ss(run->state == 0   ? "running, " + seconds_text(elapsed)
                      : run->state == 3 ? "cancelled after " + seconds_text(run->seconds)
                                        : "exit " + std::to_string(run->exit_code) + " in " + seconds_text(run->seconds));
        rows.push_back(r);
    }
    run_items_->update(std::move(rows));
}

void CliController::show_run(int index, bool reset_view) {
    if (index < 0 || static_cast<size_t>(index) >= runs_.size()) return;
    current_ = index;
    g_.set_current_run(index);
    if (reset_view) {
        g_.set_out_current(-1);
        out_rows_->update({});
        out_log_->update({});
    }
    refresh_output(*runs_[index]);
}

void CliController::refresh_output(CliRunState& run) {
    g_.set_out_line(ss(run.line));
    g_.set_out_state(run.state);
    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - run.started).count();
    std::string text = run.state == 0   ? "running, " + seconds_text(elapsed)
                       : run.state == 3 ? "cancelled after " + seconds_text(run.seconds)
                                        : "exit " + std::to_string(run.exit_code) + " in " + seconds_text(run.seconds);
    if (!run.note.empty()) text += " (" + run.note + ")";
    g_.set_out_status(ss(text));
    g_.set_out_latest(ss(run.state == 0 ? (!run.err_partial.empty() ? run.err_partial : run.log.empty() ? std::string() : run.log.back())
                                        : std::string()));

    std::vector<CliOutRow> rows;
    if (run.state == 0) {
        // While it runs: the end of what it wrote so far, as lines.
        run.shown.clear();
        size_t start = 0;
        const std::string& t = run.live_tail;
        while (start < t.size()) {
            size_t end = t.find('\n', start);
            if (end == std::string::npos) end = t.size();
            std::string_view line(t.data() + start, end - start);
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            CliOutRow r{};
            r.value = ss(line.substr(0, 2000));
            r.type = 6;
            rows.push_back(r);
            start = end + 1;
        }
    } else {
        run.shown = run.tree.rows();
        rows.reserve(run.shown.size());
        for (const cm::JsonRow& j : run.shown) {
            CliOutRow r{};
            r.depth = j.depth;
            r.key = ss(j.key);
            r.value = ss(j.value);
            r.type = static_cast<int>(j.type);
            r.container = j.container;
            r.open = j.open;
            r.link = !j.link.empty();
            rows.push_back(r);
        }
    }
    out_rows_->update(std::move(rows));
    std::vector<slint::SharedString> log;
    log.reserve(run.log.size() + 1);
    for (const std::string& line : run.log) log.push_back(ss(std::string_view(line).substr(0, 2000)));
    if (!run.err_partial.empty()) log.push_back(ss(run.err_partial));
    out_log_->update(std::move(log));
    // Nothing on stdout but something said: show that.
    if (run.state > 1 && run.shown.empty() && !run.log.empty() && g_.get_out_tab() == 0) g_.set_out_tab(1);
}

void CliController::toggle_output() {
    const bool open = !g_.get_output_open();
    g_.set_output_open(open);
    if (!open) {
        app_.ui->invoke_focus_list();
        return;
    }
    app_.focus_shell();
    if (current_ >= 0) show_run(current_, false);
    app_.ui->invoke_focus_cli_output();
}

void CliController::follow_link(int row) {
    if (current_ < 0 || static_cast<size_t>(current_) >= runs_.size()) return;
    const CliRunState& run = *runs_[current_];
    if (row < 0 || static_cast<size_t>(row) >= run.shown.size() || run.shown[row].link.empty()) return;
    const std::filesystem::path p = absolute_of(run.shown[row].link);
    std::error_code ec;
    if (!std::filesystem::exists(p, ec)) {
        status(to_utf8(p.wstring()) + " is no longer there.");
        return;
    }
    if (std::filesystem::is_regular_file(p, ec) && previewable(p)) {
        // On the next turn: a file that cannot be read says so in a message box.
        slint::invoke_from_event_loop([this, p, alive = std::weak_ptr<bool>(alive_)] {
            if (!alive.expired() && cm::open_loose_file(p.wstring())) status("Opened " + to_utf8(p.wstring()));
        });
    } else {
        reveal_in_explorer(p);
        status("Shown in Explorer: " + to_utf8(p.wstring()));
    }
}

void CliController::copy_output() {
    if (current_ < 0 || static_cast<size_t>(current_) >= runs_.size()) return;
    const CliRunState& run = *runs_[current_];
    std::string text;
    if (g_.get_out_tab() == 1) {
        for (const std::string& line : run.log) text += line + "\r\n";
    } else {
        text = run.state == 0 ? run.live_tail : run.tree.pretty();
    }
    copy_text(app_.top, to_wide(text));
    status(g_.get_out_tab() == 1 ? "Copied the messages" : "Copied the output");
}

} // namespace castlemist::shell
