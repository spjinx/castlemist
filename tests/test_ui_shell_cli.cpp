/// @file
/// @brief The shell's command bar, argument forms, output tree and process
///        runner (castlemist/ui/shell_cli.h), without a window.

#include "test_framework.h"

#include "castlemist/ui/shell_cli.h"

#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

namespace castlemist::test {
/// Vectors of ids and names, for CHECK_EQ's failure message.
template <typename T>
std::string show(const std::vector<T>& v) {
    std::string s = "[";
    for (size_t i = 0; i < v.size(); ++i) s += (i ? ", " : "") + show(v[i]);
    return s + "]";
}
} // namespace castlemist::test

namespace shell = castlemist::ui::shell;
namespace ref = castlemist::cli;
namespace fs = std::filesystem;

namespace {

std::wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string narrow(const std::wstring& w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

/// What a Windows program would get for @p args after a program name.
std::vector<std::string> windows_argv(const std::vector<std::string>& args) {
    const std::wstring line = L"prog.exe " + wide(shell::join_command_line(args));
    int n = 0;
    LPWSTR* argv = CommandLineToArgvW(line.c_str(), &n);
    std::vector<std::string> out;
    for (int i = 1; argv && i < n; ++i) out.push_back(narrow(argv[i]));
    if (argv) LocalFree(argv);
    return out;
}

shell::CliContext context() {
    shell::CliContext ctx;
    ctx.dat = "G:\\Games\\Guild Wars 2\\Gw2.dat";
    ctx.index_db = "C:\\cm data\\gw2_index.db";
    ctx.template_path = "C:\\cm data\\gw2_packfile.json";
    ctx.has_selection = true;
    ctx.base_id = 477426;
    ctx.file_ids = {1200313, 1200314};
    ctx.output_root = "C:\\Users\\me\\Documents\\Castlemist\\cli output";
    ctx.stamp = "20261218-101500";
    return ctx;
}

const shell::CliField* field(const shell::CliForm& form, const char* name) {
    for (const shell::CliField& f : form.fields)
        if (std::string(f.flag->name) == name) return &f;
    return nullptr;
}

shell::CliField* field(shell::CliForm& form, const char* name) {
    return const_cast<shell::CliField*>(field(static_cast<const shell::CliForm&>(form), name));
}

std::string value_of(const shell::CliForm& form, const char* name) {
    const shell::CliField* f = field(form, name);
    return f ? f->value : std::string("<no such field>");
}

/// A new empty folder under the temp directory, removed at the end of the test.
struct TempDir {
    fs::path path;
    TempDir() {
        path = fs::temp_directory_path() / ("cm cli test " + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

/// A run's whole result, collected from its worker threads.
struct Collected {
    std::mutex mutex;
    std::string out, err;
    std::atomic<bool> done{false};
    int code = -1;
    bool cancelled = false;
    double seconds = 0;
    std::string error;

    shell::RunSink sink() {
        shell::RunSink s;
        s.output = [this](bool is_stderr, std::string bytes) {
            std::lock_guard<std::mutex> lock(mutex);
            (is_stderr ? err : out) += bytes;
        };
        s.done = [this](int c, bool was_cancelled, double secs, std::string e) {
            code = c;
            cancelled = was_cancelled;
            seconds = secs;
            error = std::move(e);
            done.store(true);
        };
        return s;
    }
};

} // namespace

// ------------------------------------------------------------- the > bar --

CM_TEST(shell_cli, a_leading_angle_switches_the_bar_to_commands) {
    CHECK_FALSE(shell::parse_bar("").commands);
    CHECK_FALSE(shell::parse_bar("waypoint").commands);
    CHECK_EQ(shell::parse_bar("  waypoint 12 ").query, std::string("waypoint 12"));
    CHECK(shell::parse_bar(">").commands);
    CHECK_EQ(shell::parse_bar(">").query, std::string());
    CHECK(shell::parse_bar("  > lookup").commands);
    CHECK_EQ(shell::parse_bar("  >  lookup --index 3 ").query, std::string("lookup --index 3"));
    // Only a leading one: a name search may hold the character.
    CHECK_FALSE(shell::parse_bar("a > b").commands);
    CHECK_EQ(shell::parse_bar("a > b").query, std::string("a > b"));
    // A second '>' is part of the query, not another switch.
    CHECK_EQ(shell::parse_bar(">> x").query, std::string("> x"));
}

CM_TEST(shell_cli, fuzzy_scores_prefer_starts_and_whole_words) {
    CHECK(shell::fuzzy_score("zzq", "world-export") < 0);
    CHECK(shell::fuzzy_score("exportx", "export") < 0);
    CHECK(shell::fuzzy_score("", "anything") > 0);
    // Letters in order match; a substring beats them; a start beats the middle.
    CHECK(shell::fuzzy_score("wexp", "world-export") > 0);
    CHECK(shell::fuzzy_score("export", "world-export") > shell::fuzzy_score("wexp", "world-export"));
    CHECK(shell::fuzzy_score("world", "world-export") > shell::fuzzy_score("export", "world-export"));
    CHECK(shell::fuzzy_score("export", "world-export") > shell::fuzzy_score("xport", "world-export"));
    CHECK(shell::fuzzy_score("LOOKUP", "lookup") > shell::fuzzy_score("lookup", "lookup-more"));
}

CM_TEST(shell_cli, the_bar_lists_shell_commands_and_every_cli_command) {
    const auto all = shell::bar_matches("");
    CHECK_EQ(all.size(), shell::commands().size() + ref::commands().size());
    CHECK(all.front().shell != nullptr);  // the shell's own first

    const auto lookup = shell::bar_matches("lookup");
    CHECK(!lookup.empty());
    if (lookup.empty()) return;
    CHECK(lookup.front().cli != nullptr);
    CHECK_EQ(lookup.front().title, std::string("gw2dat_cli lookup"));
    CHECK(lookup.front().detail.find("--dat <Gw2.dat>") != std::string::npos);
    CHECK_EQ(lookup.front().group, std::string("Inspect"));
    CHECK(lookup.front().runnable);

    // Fuzzy: letters in order find the command; two words must both match.
    const auto wexp = shell::bar_matches("wexp");
    CHECK(std::any_of(wexp.begin(), wexp.end(), [](const shell::BarMatch& m) { return m.title == "gw2dat_cli world-export"; }));
    const auto two = shell::bar_matches("npc exp");
    CHECK(!two.empty());
    if (!two.empty()) CHECK_EQ(two.front().title, std::string("gw2dat_cli npc-export"));
    // A shell command by its title, with its shortcut.
    const auto open = shell::bar_matches("open .dat");
    CHECK(!open.empty());
    if (!open.empty()) {
        CHECK(open.front().shell != nullptr);
        CHECK_EQ(open.front().detail, std::string("Ctrl+O"));
    }
    // A word of a summary finds the command, below the name matches.
    const auto summary = shell::bar_matches("waypoint");
    CHECK(shell::bar_matches("minipets").size() >= 1);
    (void)summary;
    // castlemist.exe is listed, not run; gw2index runs.
    const auto app = shell::bar_matches("castlemist");
    const auto it = std::find_if(app.begin(), app.end(), [](const shell::BarMatch& m) { return m.title == "castlemist"; });
    CHECK(it != app.end());
    if (it != app.end()) CHECK_FALSE(it->runnable);
    const auto index = shell::bar_matches("gw2index");
    CHECK(!index.empty());
    if (!index.empty()) {
        CHECK_EQ(index.front().title, std::string("gw2index"));
        CHECK(index.front().runnable);
    }
    CHECK(shell::bar_matches("zzzz-nothing-qqq").empty());
}

// ------------------------------------------------------- command lines --

CM_TEST(shell_cli, split_command_line_follows_the_windows_rules) {
    using V = std::vector<std::string>;
    CHECK_EQ(shell::split_command_line(""), V{});
    CHECK_EQ(shell::split_command_line("   "), V{});
    CHECK_EQ(shell::split_command_line("lookup --index 12"), (V{"lookup", "--index", "12"}));
    CHECK_EQ(shell::split_command_line("  a\t b  "), (V{"a", "b"}));
    CHECK_EQ(shell::split_command_line("--dat \"E:\\Guild Wars 2\\Gw2.dat\" x"), (V{"--dat", "E:\\Guild Wars 2\\Gw2.dat", "x"}));
    // Backslashes are literal, except before a quote.
    CHECK_EQ(shell::split_command_line("C:\\a\\b\\ c"), (V{"C:\\a\\b\\", "c"}));
    CHECK_EQ(shell::split_command_line("\"C:\\dir with space\\\\\" next"), (V{"C:\\dir with space\\", "next"}));
    CHECK_EQ(shell::split_command_line("say \\\"hi\\\""), (V{"say", "\"hi\""}));
    CHECK_EQ(shell::split_command_line("\"\" b"), (V{"", "b"}));
    CHECK_EQ(shell::split_command_line("a\"b c\"d"), (V{"ab cd"}));
}

CM_TEST(shell_cli, quoting_gives_each_argument_back_unchanged) {
    CHECK_EQ(shell::quote_argument("plain"), std::string("plain"));
    CHECK_EQ(shell::quote_argument("C:\\dir\\file.bin"), std::string("C:\\dir\\file.bin"));
    CHECK_EQ(shell::quote_argument("a b"), std::string("\"a b\""));
    CHECK_EQ(shell::quote_argument(""), std::string("\"\""));
    CHECK_EQ(shell::quote_argument("C:\\dir with space\\"), std::string("\"C:\\dir with space\\\\\""));
    CHECK_EQ(shell::quote_argument("say \"hi\""), std::string("\"say \\\"hi\\\"\""));

    const std::vector<std::vector<std::string>> cases = {
        {"lookup", "--dat", "G:\\Games\\Guild Wars 2\\Gw2.dat", "--file-id", "12"},
        {"--out", "C:\\Users\\me\\My Documents\\out dir\\"},
        {"--name", "say \"hi\" \\ there", ""},
        {"a\\\\\"b", "tab\there", "back\\slash", "\\\\server\\share\\a b\\c.png"},
        {"& del /q *", "| more", "> out.txt", "%PATH%", "^caret", "$(x)", "`y`", "a;b", "(c)"},
        {"--character", "N\xC3\xA1me W\xC3\xAEth \xC3\x9Cml\xC3\xA4ut"},
    };
    for (const auto& args : cases) {
        // Our own splitter and Windows' agree with what went in.
        CHECK_EQ(shell::split_command_line(shell::join_command_line(args)), args);
        CHECK_EQ(windows_argv(args), args);
    }
}

CM_TEST(shell_cli, a_typed_line_names_a_known_command_or_is_refused) {
    {
        const auto t = shell::parse_typed_line("gw2dat_cli lookup --index 1234");
        CHECK(t.is_line);
        CHECK(t.error.empty());
        CHECK(t.command == ref::find_command("gw2dat_cli", "lookup"));
        CHECK_EQ(t.args, (std::vector<std::string>{"--index", "1234"}));
    }
    {   // The program's file name, any case; the program left out when flags follow.
        const auto t = shell::parse_typed_line("GW2DAT_CLI.EXE info --dat \"E:\\Guild Wars 2\\Gw2.dat\"");
        CHECK(t.command == ref::find_command("gw2dat_cli", "info"));
        CHECK_EQ(t.args, (std::vector<std::string>{"--dat", "E:\\Guild Wars 2\\Gw2.dat"}));
        const auto bare = shell::parse_typed_line("lookup --file-id 5");
        CHECK(bare.is_line);
        CHECK(bare.command == ref::find_command("gw2dat_cli", "lookup"));
    }
    {   // Two-word commands.
        const auto t = shell::parse_typed_line("gw2dat_cli history events --history h.db --since 0");
        CHECK(t.command == ref::find_command("gw2dat_cli", "history events"));
        CHECK_EQ(t.args, (std::vector<std::string>{"--history", "h.db", "--since", "0"}));
        CHECK(shell::parse_typed_line("history list --history h.db").command == ref::find_command("gw2dat_cli", "history list"));
        const auto none = shell::parse_typed_line("gw2dat_cli history --history h.db");
        CHECK(none.is_line);
        CHECK(none.command == nullptr);
        CHECK(none.error.find("record, list, events, backfill") != std::string::npos);
    }
    {
        const auto t = shell::parse_typed_line("gw2index --dat a.dat --out b.db --full");
        CHECK(t.command == ref::find_command("gw2index", ""));
        CHECK_EQ(t.args.size(), size_t{5});
    }
    // Words to search for are not a line.
    CHECK_FALSE(shell::parse_typed_line("lookup").is_line);
    CHECK_FALSE(shell::parse_typed_line("world export").is_line);
    CHECK_FALSE(shell::parse_typed_line("").is_line);
    // Unknown commands and other programs are refused, never run and never searched.
    for (const char* bad : {"gw2dat_cli no-such-command --dat x", "gw2dat_cli", "castlemist --classic", "cmd /c del x",
                            "cmd.exe /c dir", "powershell -Command x", "C:\\Windows\\System32\\cmd.exe", "format c: /q",
                            ".\\gw2dat_cli.exe info", "..\\other\\gw2index.exe --dat x", "notepad.exe"}) {
        const auto t = shell::parse_typed_line(bad);
        CHECK(t.is_line);
        CHECK(t.command == nullptr);
        CHECK_FALSE(t.error.empty());
    }
}

// -------------------------------------------------------- argument form --

CM_TEST(shell_cli, a_form_is_filled_from_the_open_files_and_the_selection) {
    const shell::CliContext ctx = context();
    const shell::CliForm lookup = shell::make_form(*ref::find_command("gw2dat_cli", "lookup"), ctx);
    CHECK_EQ(value_of(lookup, "dat"), ctx.dat);
    CHECK(field(lookup, "dat")->prefilled);
    // One alternative of the group: the file id when the selection has one.
    CHECK_EQ(value_of(lookup, "file-id"), std::string("1200313"));
    CHECK_EQ(value_of(lookup, "base-id"), std::string());
    CHECK_EQ(value_of(lookup, "search-file-id"), std::string());
    CHECK(shell::form_error(lookup).empty());
    CHECK_EQ(shell::form_args(lookup), (std::vector<std::string>{"lookup", "--dat", ctx.dat, "--file-id", "1200313"}));
    CHECK_EQ(shell::form_command_line(lookup), std::string("gw2dat_cli lookup --dat \"G:\\Games\\Guild Wars 2\\Gw2.dat\" --file-id 1200313"));

    // Without a file id: the base id. The MFT row (base id - 1) only when it is all there is.
    shell::CliContext base_only = ctx;
    base_only.file_ids.clear();
    CHECK_EQ(value_of(shell::make_form(*ref::find_command("gw2dat_cli", "sniff"), base_only), "base-id"), std::string("477426"));
    CHECK_EQ(value_of(shell::make_form(*ref::find_command("gw2dat_cli", "sniff"), base_only), "index"), std::string());

    // The index database and an MFT row share the name --index; each command has its own kind.
    const shell::CliForm users = shell::make_form(*ref::find_command("gw2dat_cli", "users"), ctx);
    CHECK_EQ(value_of(users, "index"), ctx.index_db);
    CHECK_EQ(value_of(users, "file-id"), std::string("1200313"));
    const shell::CliForm parse = shell::make_form(*ref::find_command("gw2dat_cli", "parse"), ctx);
    CHECK_EQ(value_of(parse, "template"), ctx.template_path);
    CHECK_EQ(value_of(parse, "index"), std::string());   // an optional entry is left to the user

    // No selection, nothing open: nothing filled, and the form says what is missing.
    shell::CliContext empty;
    const shell::CliForm bare = shell::make_form(*ref::find_command("gw2dat_cli", "lookup"), empty);
    CHECK_EQ(value_of(bare, "dat"), std::string());
    CHECK_EQ(shell::form_error(bare), std::string("--dat is needed."));
    // An optional file id with a default of its own is not replaced by the selection.
    CHECK_EQ(value_of(shell::make_form(*ref::find_command("gw2dat_cli", "text-base"), ctx), "file-id"), std::string());
    // Key flags are never part of a form.
    const shell::CliForm character = shell::make_form(*ref::find_command("gw2dat_cli", "character"), ctx);
    CHECK(field(character, "key") == nullptr);
    CHECK(field(character, "key-stdin") == nullptr);
    CHECK(field(character, "key-name") != nullptr);
}

CM_TEST(shell_cli, output_paths_default_to_a_new_folder) {
    const shell::CliContext ctx = context();
    const std::string root = ctx.output_root + "\\";
    const shell::CliForm extract = shell::make_form(*ref::find_command("gw2dat_cli", "extract"), ctx);
    CHECK_EQ(value_of(extract, "out"), root + "extract-20261218-101500\\extract.bin");
    const shell::CliForm texture = shell::make_form(*ref::find_command("gw2dat_cli", "texture"), ctx);
    CHECK_EQ(value_of(texture, "out"), root + "texture-20261218-101500\\texture.png");
    const shell::CliForm npc = shell::make_form(*ref::find_command("gw2dat_cli", "npc-export"), ctx);
    CHECK_EQ(value_of(npc, "out-dir"), root + "npc-export-20261218-101500");
    // Alternatives: the first of the group (the folder), not both.
    const shell::CliForm world = shell::make_form(*ref::find_command("gw2dat_cli", "world-export"), ctx);
    CHECK_EQ(value_of(world, "out-dir"), root + "world-export-20261218-101500");
    CHECK_EQ(value_of(world, "out"), std::string());
    // The user's own choice of the group takes the filled-in one out (the program
    // refuses both): the reference's own example, typed in the command bar.
    shell::CliForm typed = extract;
    CHECK_EQ(shell::apply_args(typed, {"--base-id", "477426", "--out-dir", "files"}), std::string());
    CHECK_EQ(value_of(typed, "out-dir"), std::string("files"));
    CHECK_EQ(value_of(typed, "out"), std::string());
    CHECK_EQ(value_of(typed, "base-id"), std::string("477426"));
    CHECK_EQ(value_of(typed, "file-id"), std::string());
    CHECK(shell::form_error(typed).empty());
    // A file with a name of its own; an optional output stays empty.
    const shell::CliForm tpl = shell::make_form(*ref::find_command("gw2dat_cli", "gen-template"), ctx);
    CHECK_EQ(value_of(tpl, "out"), root + "gen-template-20261218-101500\\gw2_packfile.json");
    CHECK_EQ(value_of(shell::make_form(*ref::find_command("gw2dat_cli", "parse"), ctx), "out"), std::string());
    CHECK_EQ(value_of(shell::make_form(*ref::find_command("gw2dat_cli", "history backfill"), ctx), "history"),
             root + "history-backfill-20261218-101500\\history.db");
    // gw2index updates the open index; with none open it builds a new one.
    CHECK_EQ(value_of(shell::make_form(*ref::find_command("gw2index", ""), ctx), "out"), ctx.index_db);
    shell::CliContext no_index = ctx;
    no_index.index_db.clear();
    CHECK_EQ(value_of(shell::make_form(*ref::find_command("gw2index", ""), no_index), "out"), root + "gw2index-20261218-101500\\gw2_index.db");

    // The line of a write command quotes each path once, spaces and all.
    CHECK_EQ(shell::form_command_line(extract),
             std::string("gw2dat_cli extract --dat \"G:\\Games\\Guild Wars 2\\Gw2.dat\" --file-id 1200313 --out "
                         "\"C:\\Users\\me\\Documents\\Castlemist\\cli output\\extract-20261218-101500\\extract.bin\" "
                         "--template \"C:\\cm data\\gw2_packfile.json\""));  // extract names the file's type too
    const auto targets = shell::write_targets(extract);
    CHECK_EQ(targets.size(), size_t{1});
    if (!targets.empty()) {
        CHECK_EQ(targets[0].flag, std::string("out"));
        CHECK_FALSE(targets[0].folder);
    }
    CHECK(shell::write_targets(shell::make_form(*ref::find_command("gw2dat_cli", "lookup"), ctx)).empty());
}

CM_TEST(shell_cli, typed_arguments_go_through_the_command_table) {
    const shell::CliContext ctx = context();
    const ref::Command& lookup = *ref::find_command("gw2dat_cli", "lookup");
    {
        shell::CliForm form = shell::make_form(lookup, ctx);
        CHECK(shell::apply_args(form, {"--base-id", "77", "--dat", "D:\\other folder\\Gw2.dat"}).empty());
        CHECK_EQ(value_of(form, "base-id"), std::string("77"));
        CHECK_EQ(value_of(form, "dat"), std::string("D:\\other folder\\Gw2.dat"));
        CHECK_FALSE(field(form, "dat")->prefilled);
        CHECK_EQ(value_of(form, "file-id"), std::string());  // the selection's id gives way to the typed one
        // The argument vector keeps each value whole; nothing is joined into a shell line.
        CHECK_EQ(shell::form_args(form),
                 (std::vector<std::string>{"lookup", "--dat", "D:\\other folder\\Gw2.dat", "--base-id", "77"}));
    }
    {   // Switches, and --help alone.
        shell::CliForm form = shell::make_form(*ref::find_command("gw2dat_cli", "texture"), ctx);
        CHECK(shell::apply_args(form, {"--full"}).empty());
        CHECK(field(form, "full")->on);
        shell::CliForm help = shell::make_form(lookup, shell::CliContext{});
        CHECK(shell::apply_args(help, {"--help"}).empty());
        CHECK(shell::form_error(help).empty());
        CHECK_EQ(shell::form_args(help), (std::vector<std::string>{"lookup", "--help"}));
        CHECK(shell::write_targets(help).empty());
    }
    const auto refused = [&](const ref::Command& c, std::vector<std::string> args) {
        shell::CliForm form = shell::make_form(c, ctx);
        return shell::apply_args(form, args);
    };
    CHECK(refused(lookup, {"--no-such-flag"}).find("has no flag --no-such-flag") != std::string::npos);
    CHECK(refused(lookup, {"--file-id"}).find("needs a value") != std::string::npos);
    CHECK(refused(lookup, {"--file-id", "--base-id", "3"}).find("needs a value") != std::string::npos);
    // What a shell would act on is one more word here, and no flag: refused.
    for (const char* stray : {"&", "|", ">", "out.txt", "&&", ";", "del"})
        CHECK(refused(lookup, {"--file-id", "5", stray}).find("is not a flag") != std::string::npos);
    // A key never rides on a command line.
    const ref::Command& character = *ref::find_command("gw2dat_cli", "character");
    CHECK(refused(character, {"--key", "ABCDEF"}).find("--key-name") != std::string::npos);
    CHECK(refused(character, {"--key-stdin"}).find("--key-name") != std::string::npos);
    CHECK(refused(character, {"--key-name", "main"}).empty());
}

CM_TEST(shell_cli, a_form_says_what_is_missing_or_wrong) {
    const shell::CliContext ctx = context();
    shell::CliForm form = shell::make_form(*ref::find_command("gw2dat_cli", "lookup"), ctx);
    field(form, "file-id")->value.clear();
    CHECK_EQ(shell::form_error(form), std::string("Give one of --file-id, --base-id, --search-file-id, --search-base-id."));
    field(form, "base-id")->value = "12x";
    CHECK_EQ(shell::form_error(form), std::string("--base-id takes a whole number (digits only)."));
    field(form, "base-id")->value = "-1";
    CHECK_FALSE(shell::form_error(form).empty());
    field(form, "base-id")->value = "12";
    CHECK(shell::form_error(form).empty());
    field(form, "dat")->value = "--oops";
    CHECK(shell::form_error(form).find("cannot start with --") != std::string::npos);

    shell::CliForm sky = shell::make_form(*ref::find_command("gw2dat_cli", "skybox"), ctx);
    CHECK(shell::form_error(sky).empty());
    field(sky, "ground")->value = "purple";
    CHECK_EQ(shell::form_error(sky), std::string("--ground is one of black|white|skirt|mirror."));
    field(sky, "ground")->value = "mirror";
    CHECK(shell::form_error(sky).empty());
    field(sky, "out")->value.clear();
    CHECK_EQ(shell::form_error(sky), std::string("--out is needed."));
}

CM_TEST(shell_cli, nothing_is_overwritten_without_a_warning) {
    TempDir tmp;
    shell::CliContext ctx = context();
    ctx.output_root = narrow((tmp.path / "out").wstring());
    shell::CliForm form = shell::make_form(*ref::find_command("gw2dat_cli", "extract"), ctx);
    // A new folder, a new file: nothing to warn about.
    CHECK(shell::overwrite_warnings(form, tmp.path).empty());
    // The file exists.
    const fs::path existing = tmp.path / "a file.bin";
    std::ofstream(existing) << "x";
    field(form, "out")->value = narrow(existing.wstring());
    const auto file = shell::overwrite_warnings(form, tmp.path);
    CHECK_EQ(file.size(), size_t{1});
    if (!file.empty()) CHECK(file[0].find("exists and would be replaced") != std::string::npos);
    // A relative path is read against the run's folder.
    field(form, "out")->value = "a file.bin";
    CHECK_EQ(shell::overwrite_warnings(form, tmp.path).size(), size_t{1});
    CHECK(shell::overwrite_warnings(form, tmp.path / "elsewhere").empty());

    shell::CliForm dir = shell::make_form(*ref::find_command("gw2dat_cli", "npc-export"), ctx);
    const fs::path folder = tmp.path / "export here";
    fs::create_directories(folder);
    field(dir, "out-dir")->value = narrow(folder.wstring());
    CHECK(shell::overwrite_warnings(dir, tmp.path).empty());   // empty: fine
    std::ofstream(folder / "body.glb") << "x";
    const auto full = shell::overwrite_warnings(dir, tmp.path);
    CHECK_EQ(full.size(), size_t{1});
    if (!full.empty()) CHECK(full[0].find("is not empty") != std::string::npos);
    // --help writes nothing.
    dir.help = true;
    CHECK(shell::overwrite_warnings(dir, tmp.path).empty());
}

// --------------------------------------------------------------- output --

CM_TEST(shell_cli, paths_are_told_from_other_text) {
    for (const char* yes : {"C:\\cm\\sv\\manifest.json", "G:/Games/gw2/Gw2.dat", "\\\\server\\share\\a.png", "out\\model.glb",
                            "textures/12.png", "icon.png", "C:\\Users\\me\\My Documents\\a b.bin"})
        CHECK(shell::looks_like_path(yes));
    for (const char* no : {"", "ok", "MODL", "1024 x 1024 BC3", "https://api.guildwars2.com/v2/items", "2026-12-06T00:33:41Z",
                           "3.14", "a sentence. Another one", "what?", "a|b", "v1.2.3.4567"})
        CHECK_FALSE(shell::looks_like_path(no));
}

CM_TEST(shell_cli, json_output_becomes_a_tree_with_collapsible_nodes) {
    shell::JsonTree tree;
    tree.set_path_check([](const std::string& p) { return p == "C:\\out\\model.glb"; });
    tree.set_text("{\"ok\":true,\"fileId\":1200313,\"name\":null,\"out\":\"C:\\\\out\\\\model.glb\",\"other\":\"C:\\\\out\\\\gone.glb\","
                  "\"meshes\":[{\"tris\":12,\"material\":\"skin\"},{\"tris\":7,\"material\":\"hair\"}],\"big\":[0,1,2,3,4,5,6,7,8,9]}\n");
    CHECK(tree.is_json());
    auto rows = tree.rows();
    // The root, its seven members, and the small "meshes" array opened one level.
    CHECK_EQ(rows.size(), size_t{10});
    CHECK(rows[0].container);
    CHECK(rows[0].open);
    CHECK_EQ(rows[0].value, std::string("{7}"));
    CHECK_EQ(rows[1].key, std::string("ok"));   // insertion order, as the program printed it
    CHECK_EQ(rows[1].value, std::string("true"));
    CHECK(rows[1].type == shell::JsonRow::Type::Bool);
    CHECK(rows[2].type == shell::JsonRow::Type::Number);
    CHECK(rows[3].type == shell::JsonRow::Type::Null);
    CHECK_EQ(rows[4].link, std::string("C:\\out\\model.glb"));   // exists: a link
    CHECK(rows[5].link.empty());                                 // does not: plain text
    CHECK_EQ(rows[6].key, std::string("meshes"));
    CHECK(rows[6].open);
    CHECK_EQ(rows[7].key, std::string("[0]"));
    CHECK_EQ(rows[7].depth, 2);
    CHECK_FALSE(rows[7].open);
    CHECK_EQ(rows[9].key, std::string("big"));
    CHECK_FALSE(rows[9].open);                  // ten members: closed until asked
    CHECK_EQ(rows[9].value, std::string("[10]"));

    tree.toggle(rows[9].id);
    rows = tree.rows();
    CHECK_EQ(rows.size(), size_t{20});
    CHECK_EQ(rows[19].key, std::string("[9]"));
    tree.toggle(rows[6].id);                    // close "meshes"
    rows = tree.rows();
    CHECK_EQ(rows.size(), size_t{18});
    tree.set_all_open(true);
    CHECK_EQ(tree.rows().size(), size_t{24});   // 20 + meshes' two objects with two members each
    tree.set_all_open(false);
    CHECK_EQ(tree.rows().size(), size_t{8});
    // A limit keeps a huge document usable.
    tree.set_all_open(true);
    const auto cut = tree.rows(5);
    CHECK_EQ(cut.size(), size_t{6});
    CHECK(cut.back().value.find("more rows") != std::string::npos);
    CHECK(tree.pretty().find("\n  \"fileId\": 1200313") != std::string::npos);
}

CM_TEST(shell_cli, lines_of_json_and_plain_text_are_both_shown) {
    shell::JsonTree lines;
    lines.set_text("{\"a\":1}\r\n{\"a\":2}\n\n{\"a\":3}\n");
    CHECK(lines.is_json());
    CHECK_EQ(lines.rows().size(), size_t{6});   // three roots, one member each

    shell::JsonTree text;
    text.set_path_check([](const std::string&) { return false; });
    text.set_text("gw2index: unknown argument --x\nsecond line\n");
    CHECK_FALSE(text.is_json());
    const auto rows = text.rows();
    CHECK_EQ(rows.size(), size_t{2});
    CHECK_EQ(rows[0].value, std::string("gw2index: unknown argument --x"));
    CHECK(rows[0].type == shell::JsonRow::Type::Text);
    CHECK_EQ(text.pretty(), std::string("gw2index: unknown argument --x\nsecond line"));

    shell::JsonTree empty;
    empty.set_text("  \n");
    CHECK(empty.rows().empty());
    // A scalar document is one row.
    shell::JsonTree scalar;
    scalar.set_text("42");
    CHECK_EQ(scalar.rows().size(), size_t{1});
}

// --------------------------------------------------------------- runner --

CM_TEST(shell_cli, only_the_reference_programs_are_bundled) {
    for (const char* no : {"", "castlemist", "cmd", "cmd.exe", "powershell", "..\\gw2dat_cli", "gw2dat_cli.exe", "C:\\Windows\\System32\\cmd.exe"})
        CHECK(shell::bundled_program(no).empty());
#ifdef CM_HAVE_CLI_TOOLS
    const fs::path cli = shell::bundled_program("gw2dat_cli");
    CHECK(!cli.empty());
    CHECK_EQ(cli.filename().string(), std::string("gw2dat_cli.exe"));
    CHECK(cli.is_absolute());
#endif
}

CM_TEST(shell_cli, a_run_that_cannot_start_says_why) {
    shell::ProcessRun run;
    Collected got;
    std::string error;
    CHECK_FALSE(run.start(fs::temp_directory_path() / "no such program 4711.exe", {"x"}, {}, got.sink(), error));
    CHECK(error.find("not there") != std::string::npos);
    CHECK_FALSE(run.running());
    CHECK_FALSE(got.done.load());
}

CM_TEST(shell_cli, cancel_ends_a_running_program) {
    // Any long-lived console program does for the runner itself; which programs the
    // shell may start is bundled_program's and parse_typed_line's business.
    wchar_t system[MAX_PATH] = L"";
    GetSystemDirectoryW(system, MAX_PATH);
    const fs::path ping = fs::path(system) / "PING.EXE";
    shell::ProcessRun run;
    Collected got;
    std::string error;
    CHECK(run.start(ping, {"-n", "60", "127.0.0.1"}, {}, got.sink(), error));
    CHECK(error.empty());
    CHECK(run.running());
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    const auto before = std::chrono::steady_clock::now();
    run.cancel();
    run.wait();
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - before).count();
    CHECK(got.done.load());
    CHECK(got.cancelled);
    CHECK(took < 10.0);
    CHECK(got.seconds < 30.0);
    CHECK_FALSE(run.running());
    // The same object runs again.
    Collected again;
    CHECK(run.start(ping, {"-n", "1", "127.0.0.1"}, {}, again.sink(), error));
    run.wait();
    CHECK(again.done.load());
    CHECK_FALSE(again.cancelled);
    CHECK_EQ(again.code, 0);
    CHECK(!again.out.empty());
}

#ifdef CM_HAVE_CLI_TOOLS
CM_TEST(shell_cli, the_bundled_cli_runs_from_an_argument_vector) {
    const fs::path cli = shell::bundled_program("gw2dat_cli");
    CHECK(!cli.empty());
    if (cli.empty()) return;
    shell::ProcessRun run;
    std::string error;
    {
        Collected got;
        CHECK(run.start(cli, {"lookup", "--help"}, {}, got.sink(), error));
        run.wait();
        CHECK(got.done.load());
        CHECK_EQ(got.code, 0);
        CHECK(got.error.empty());
        shell::JsonTree tree;
        tree.set_text(got.out);
        CHECK(tree.is_json());
        CHECK(got.out.find("\"usage\":\"gw2dat_cli lookup --dat") != std::string::npos);
    }
    {   // An unknown command: exit code 1 and the program's own error, both reported.
        Collected got;
        CHECK(run.start(cli, {"no-such-command"}, {}, got.sink(), error));
        run.wait();
        CHECK_EQ(got.code, 1);
        CHECK(got.out.find("unknown command: no-such-command") != std::string::npos);
    }
    {   // One argument with spaces, quotes and shell characters arrives as one argument.
        const std::string odd = "C:\\no such dir\\a \"b\" & del x | more > y.dat";
        Collected got;
        CHECK(run.start(cli, {"info", "--dat", odd}, {}, got.sink(), error));
        run.wait();
        CHECK_EQ(got.code, 1);
        shell::JsonTree tree;
        tree.set_text(got.out);
        CHECK(tree.is_json());
        bool echoed = false;
        for (const shell::JsonRow& r : tree.rows()) echoed = echoed || r.value.find(odd) != std::string::npos;
        CHECK(echoed);
    }
    {   // The form's vector, end to end: a form with a path that has spaces.
        shell::CliContext ctx;
        ctx.dat = "C:\\no such dir\\Guild Wars 2\\Gw2.dat";
        const shell::CliForm form = shell::make_form(*ref::find_command("gw2dat_cli", "info"), ctx);
        CHECK(shell::form_error(form).empty());
        Collected got;
        CHECK(run.start(cli, shell::form_args(form), {}, got.sink(), error));
        run.wait();
        CHECK_EQ(got.code, 1);
        CHECK(got.out.find("Guild Wars 2\\\\Gw2.dat") != std::string::npos);
    }
}
#endif
