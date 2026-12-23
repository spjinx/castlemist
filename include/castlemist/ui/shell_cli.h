/// @file
/// @brief The shell's command bar and command runner: everything about running a
///        command-line program from the browser shell that needs no window.
/// @ingroup ui
///
/// The search bar turns into a command bar with a leading `>` (parse_bar). It
/// then lists the shell's own commands (castlemist/ui/shell_commands.h) and
/// every command of the command-line reference (castlemist/core/cli_reference.h),
/// fuzzy-matched (bar_matches), or reads a whole command line (parse_typed_line).
/// A command-line command gets an argument form (CliForm) whose result is an
/// argument vector, and ProcessRun starts the program beside castlemist.exe with
/// that vector: never through a shell, so nothing typed is ever interpreted by
/// cmd.exe. Only the reference's own programs and commands run; anything else is
/// refused.
///
/// Pure and tested headless (tests/test_ui_shell_cli.cpp).

#pragma once

#include "castlemist/core/cli_reference.h"
#include "castlemist/ui/shell_commands.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::ui::shell {

// ------------------------------------------------------------- the > bar --

/// What the search bar holds.
struct BarInput {
    bool commands = false;  ///< a leading '>': the rest is a command query
    std::string query;      ///< the text searched for (after the '>', trimmed)
};
BarInput parse_bar(std::string_view text);

/// How well @p text matches @p query, case ignored: higher is better, below 0 is
/// no match. A substring beats letters in order ("wexp" in "world-export"); a
/// match at the start or at a word start beats one inside a word.
int fuzzy_score(std::string_view query, std::string_view text);

/// One row of the command bar.
struct BarMatch {
    const Command* shell = nullptr;                 ///< a shell command, or
    const castlemist::cli::Command* cli = nullptr;  ///< a command-line command
    std::string title;    ///< "Open .dat..." / "gw2dat_cli lookup"
    std::string detail;   ///< the shortcut, or the brief synopsis
    std::string group;    ///< "File" / "Inspect"
    bool runnable = true; ///< false for castlemist.exe itself: listed, not run
    int score = 0;
};
/// The rows for @p query, best first: every word of the query must match the
/// row's title (or id, name or summary). All rows, the shell's first, for "".
std::vector<BarMatch> bar_matches(std::string_view query);

// ------------------------------------------------------- command lines --

/// Splits a command line into arguments by the rules Windows programs use
/// (CommandLineToArgvW): spaces separate, "..." keeps spaces, a backslash is
/// literal except before a quote.
std::vector<std::string> split_command_line(std::string_view line);
/// @p arg as it must be written so those rules give it back unchanged.
std::string quote_argument(std::string_view arg);
/// The arguments quoted and joined with spaces.
std::string join_command_line(const std::vector<std::string>& argv);

/// A query that is a whole command line ("gw2dat_cli lookup --index 12").
struct TypedLine {
    bool is_line = false;   ///< it names a program, or a command with flags
    const castlemist::cli::Command* command = nullptr;
    std::vector<std::string> args;  ///< what follows the command's own words
    std::string error;      ///< why it is refused ("" when command is set)
};
TypedLine parse_typed_line(std::string_view query);

// -------------------------------------------------------- argument form --

/// What the shell fills a form in from.
struct CliContext {
    std::string dat;            ///< the open archive (UTF-8 path), or ""
    std::string index_db;       ///< the open index
    std::string template_path;  ///< the loaded struct template
    bool has_selection = false;
    uint32_t base_id = 0;       ///< the selected entry
    std::vector<uint32_t> file_ids;
    std::string output_root;    ///< the folder new output folders are made in
    std::string stamp;          ///< "20261218-153012": makes a new folder's name
};

struct CliField {
    const castlemist::cli::Flag* flag = nullptr;
    std::string value;       ///< a valued flag's text ("" = not given)
    bool on = false;         ///< a switch: given
    bool prefilled = false;  ///< the value came from the context
};

struct CliForm {
    const castlemist::cli::Command* command = nullptr;
    std::vector<CliField> fields;  ///< one per flag, in table order; secrets left out
    bool help = false;             ///< run with --help alone
};

/// A form for @p c: the archive, index and template filled in, the selection's
/// file id (or base id) where the command needs an entry, and a new folder under
/// CliContext::output_root for every output path it needs.
CliForm make_form(const castlemist::cli::Command& c, const CliContext& ctx);
/// The path make_form gives output flag @p f.
std::string default_output_path(const castlemist::cli::Command& c, const castlemist::cli::Flag& f, const CliContext& ctx);
/// Gives @p field of @p form a value of the user's own. The paths and ids make_form
/// filled in for the field's alternatives (a one-of group) are taken out: the program
/// refuses two of them.
void set_field(CliForm& form, CliField& field, std::string value);
/// Puts typed arguments into @p form (each replaces the prefilled value). "" when
/// every one is a flag of the command with the value it needs; otherwise why not
/// (an unknown flag, a missing value, a key flag, a stray word).
std::string apply_args(CliForm& form, const std::vector<std::string>& args);
/// The program's arguments: the command's own words, then every flag given.
std::vector<std::string> form_args(const CliForm& form);
/// "" when the form can run; otherwise the first thing missing or wrong.
std::string form_error(const CliForm& form);
/// The exact command line, as it would be typed: "gw2dat_cli lookup --dat ...".
std::string form_command_line(const CliForm& form);

/// A file or folder the form's command would write.
struct WriteTarget {
    std::string flag;   ///< "out-dir"
    std::string path;
    bool folder = false;
};
std::vector<WriteTarget> write_targets(const CliForm& form);
/// What running the form would overwrite: one sentence per file that exists and
/// per folder that is not empty. Empty when nothing would be replaced. Reads the
/// filesystem (relative paths against @p cwd).
std::vector<std::string> overwrite_warnings(const CliForm& form, const std::filesystem::path& cwd);

// --------------------------------------------------------------- output --

/// True when @p text reads as a file path ("C:\x\y.png", "out\a.glb", "\\\\host\\share\\f").
bool looks_like_path(std::string_view text);

/// One visible row of an output tree.
struct JsonRow {
    enum class Type { Object, Array, String, Number, Bool, Null, Text };
    int depth = 0;
    std::string key;     ///< "name", "[3]", or "" for a root
    std::string value;   ///< a scalar's text; "{4}" / "[120]" for a container
    Type type = Type::Text;
    bool container = false;
    bool open = false;
    size_t id = 0;       ///< for JsonTree::toggle, valid until the next rows()
    std::string link;    ///< the existing path the value names, or ""
};

/// A program's standard output as a tree with collapsible nodes: one JSON
/// document, or one per line; anything else stays lines of text.
class JsonTree {
public:
    JsonTree();
    ~JsonTree();
    JsonTree(JsonTree&&) noexcept;
    JsonTree& operator=(JsonTree&&) noexcept;

    void set_text(std::string_view text);
    bool is_json() const;
    /// Asked whether a path-like string value exists (the default looks on disk).
    void set_path_check(std::function<bool(const std::string&)> exists);
    /// The rows on show, at most @p limit (a last Text row says how many more).
    std::vector<JsonRow> rows(size_t limit = 4000);
    void toggle(size_t id);
    void set_all_open(bool open);
    /// The document again, indented (what Copy puts on the clipboard).
    std::string pretty() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

// --------------------------------------------------------------- runner --

/// The program @p program of the reference, beside the running executable:
/// "gw2dat_cli" and "gw2index" only. Empty for anything else, or when the file
/// is not there.
std::filesystem::path bundled_program(std::string_view program);

/// Where a run reports to. Both are called from worker threads.
struct RunSink {
    std::function<void(bool is_stderr, std::string bytes)> output;
    /// @p error is set when the run could not be followed to its end.
    std::function<void(int exit_code, bool cancelled, double seconds, std::string error)> done;
};

/// One child process: started from an executable path and an argument vector
/// (no shell, no window), its output streamed, ended on cancel together with
/// every process it started.
class ProcessRun {
public:
    ProcessRun();
    ~ProcessRun();  ///< cancels a run still going and waits for it
    ProcessRun(const ProcessRun&) = delete;
    ProcessRun& operator=(const ProcessRun&) = delete;

    /// False with @p error when the program could not be started. @p cwd empty:
    /// the current directory.
    bool start(const std::filesystem::path& exe, const std::vector<std::string>& args, const std::filesystem::path& cwd,
               RunSink sink, std::string& error);
    void cancel();
    bool running() const;
    void wait();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace castlemist::ui::shell
