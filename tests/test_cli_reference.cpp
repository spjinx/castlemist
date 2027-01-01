/// @file
/// @brief The command-line reference (castlemist/core/cli_reference.h) against
///        the programs it describes.
///
/// The table is the one description of the command lines: `--help` prints it and
/// the shell shows it and builds its argument forms from it. These tests read the
/// programs' sources (no archive, no build of the tools needed) and fail when
///   - gw2dat_cli dispatches a command the table lacks, or the table has one
///     that is not dispatched;
///   - a command's code reads a flag the table lacks for it, or the table lists
///     one the code never reads;
///   - gw2index or castlemist.exe take a flag the table lacks;
///   - a source reads an environment variable the table lacks, or the table
///     lists one nothing reads.
///
/// How a flag is found in tools/gw2dat_cli/main.cpp: every top-level function is
/// cut out by brace depth; a flag is a literal in `has(a, "x")`, `need(a, "x")`,
/// any other `f(a, "x"`, `a.at("x")` / `a.find("x")` / `a.count("x")`,
/// `utf8_arg("--x")`, or the argument of a local lambda that forwards its
/// `const char*` to one of those. A command reads the flags of its handler and
/// of every function its handler reaches.

#include "test_framework.h"

#include "castlemist/core/cli_reference.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace cli = castlemist::cli;
namespace fs = std::filesystem;

namespace {

std::vector<std::string> read_lines(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

fs::path source(const char* relative) { return fs::path(CM_SOURCE_DIR) / relative; }

/// @p line without its // comment; with @p blank_literals, string and character
/// literals are emptied too (for counting braces).
std::string code_of(const std::string& line, bool blank_literals) {
    std::string out;
    char quote = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quote != 0) {
            if (c == '\\' && i + 1 < line.size()) {
                if (!blank_literals) out.append(line, i, 2);
                ++i;
                continue;
            }
            if (c == quote) {
                quote = 0;
                out.push_back(c);
            } else if (!blank_literals) {
                out.push_back(c);
            }
            continue;
        }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
        if (c == '"' || c == '\'') quote = c;
        out.push_back(c);
    }
    return out;
}

bool ident_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

/// The name of the function a top-level line starts, or "".
std::string signature_name(const std::string& line) {
    if (line.empty() || line[0] == ' ' || line[0] == '\t' || line[0] == '#' || line[0] == '}' || line[0] == '/') return {};
    for (const char* word : {"namespace", "struct", "class", "enum", "using", "typedef", "template"})
        if (line.rfind(word, 0) == 0) return {};
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == ';' || c == '=') return {};
        if (c != '(') continue;
        size_t end = i;
        while (end > 0 && line[end - 1] == ' ') --end;
        size_t begin = end;
        while (begin > 0 && ident_char(line[begin - 1])) --begin;
        if (begin < end && std::isdigit(static_cast<unsigned char>(line[begin])) == 0) return line.substr(begin, end - begin);
    }
    return {};
}

struct Function {
    std::string text;              ///< the body, comments removed, literals kept
    std::set<std::string> flags;   ///< the flags it reads itself
    std::set<std::string> calls;   ///< the other functions it names
};

/// Every top-level function of a source, by name (overloads joined).
std::map<std::string, Function> split_functions(const std::vector<std::string>& lines) {
    std::map<std::string, Function> out;
    size_t i = 0;
    while (i < lines.size()) {
        const std::string name = signature_name(code_of(lines[i], true));
        if (name.empty()) {
            ++i;
            continue;
        }
        int depth = 0;
        bool opened = false, done = false, declaration = false;
        size_t j = i;
        for (; j < lines.size(); ++j) {
            const std::string code = code_of(lines[j], true);
            for (const char c : code) {
                if (c == '{') {
                    ++depth;
                    opened = true;
                } else if (c == '}') {
                    if (--depth == 0 && opened) {
                        done = true;
                        break;
                    }
                }
            }
            if (done) break;
            const size_t last = code.find_last_not_of(" \t");
            if (!opened && last != std::string::npos && code[last] == ';') {
                declaration = true;
                break;
            }
        }
        if (!done || declaration) {
            ++i;
            continue;
        }
        Function& f = out[name];
        for (size_t k = i; k <= j; ++k) f.text += code_of(lines[k], false) + "\n";
        i = j + 1;
    }
    return out;
}

void add_matches(std::set<std::string>& into, const std::string& text, const std::regex& re, size_t group = 1) {
    for (std::sregex_iterator it(text.begin(), text.end(), re), end; it != end; ++it) into.insert((*it)[group].str());
}

/// The flags @p text reads directly.
std::set<std::string> flags_in(const std::string& text) {
    static const std::regex call(R"re(\b[A-Za-z_]\w*\(\s*a\s*,\s*"([a-z0-9][a-z0-9-]*)")re");
    static const std::regex member(R"re(\ba\.(?:at|find|count|contains)\(\s*"([a-z0-9][a-z0-9-]*)")re");
    static const std::regex utf8(R"re(\butf8_arg\(\s*"--([a-z0-9][a-z0-9-]*)")re");
    // auto intFlag = [&](const char* k, int def) { ... has(a, k) ... }: its callers name the flag.
    static const std::regex lambda(R"re(auto\s+(\w+)\s*=\s*\[[^\]]*\]\s*\(\s*const char\*\s*(\w+))re");
    std::set<std::string> out;
    add_matches(out, text, call);
    add_matches(out, text, member);
    add_matches(out, text, utf8);
    for (std::sregex_iterator it(text.begin(), text.end(), lambda), end; it != end; ++it) {
        const std::string name = (*it)[1].str(), param = (*it)[2].str();
        const std::string body = text.substr(static_cast<size_t>(it->position()), 600);
        if (!std::regex_search(body, std::regex("\\(\\s*a\\s*,\\s*" + param + "\\s*[,)]"))) continue;
        add_matches(out, text, std::regex("\\b" + name + "\\(\\s*\"([a-z0-9][a-z0-9-]*)\""));
    }
    return out;
}

struct Scan {
    std::map<std::string, std::set<std::string>> commands;  ///< dispatch word -> flags read
};

void reach(const std::map<std::string, Function>& fns, const std::string& name, std::set<std::string>& seen,
           std::set<std::string>& flags) {
    if (!seen.insert(name).second) return;
    const auto it = fns.find(name);
    if (it == fns.end()) return;
    flags.insert(it->second.flags.begin(), it->second.flags.end());
    for (const std::string& callee : it->second.calls) reach(fns, callee, seen, flags);
}

Scan scan_gw2dat_cli() {
    std::map<std::string, Function> fns = split_functions(read_lines(source("tools/gw2dat_cli/main.cpp")));
    static const std::regex ident(R"re(\b([A-Za-z_]\w*)\s*\()re");
    for (auto& [name, f] : fns) {
        f.flags = flags_in(f.text);
        std::set<std::string> named;
        add_matches(named, f.text, ident);
        for (const std::string& n : named)
            if (n != name && fns.count(n) != 0) f.calls.insert(n);
    }
    Scan scan;
    const auto main_fn = fns.find("main");
    if (main_fn == fns.end()) return scan;
    static const std::regex dispatch(R"re(cmd == "([a-z0-9-]+)"\)([^\n]*))re");
    static const std::regex handler(R"re(\b(cmd_[a-z0-9_]+)\()re");
    const std::string& text = main_fn->second.text;
    for (std::sregex_iterator it(text.begin(), text.end(), dispatch), end; it != end; ++it) {
        const std::string rest = (*it)[2].str();
        std::set<std::string>& flags = scan.commands[(*it)[1].str()];
        const std::set<std::string> here = flags_in(rest);   // fx-census picks its handler by --what
        flags.insert(here.begin(), here.end());
        std::set<std::string> handlers, seen;
        add_matches(handlers, rest, handler);
        for (const std::string& h : handlers) reach(fns, h, seen, flags);
    }
    return scan;
}

std::string first_word(const char* name) {
    const std::string s = name;
    return s.substr(0, s.find(' '));
}

std::string join(const std::vector<std::string>& lines) {
    std::string out;
    for (const std::string& l : lines) out += l + "\n";
    return out;
}

/// Every source file of the programs the reference covers.
std::vector<fs::path> program_sources() {
    std::vector<fs::path> out;
    for (const char* root : {"src", "include", "tools/gw2dat_cli", "tools/gw2index"}) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(source(root), ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file()) continue;
            const std::string ext = it->path().extension().string();
            if (ext != ".cpp" && ext != ".h" && ext != ".hpp") continue;
            if (it->path().filename().string().rfind("cli_reference", 0) == 0) continue;  // the table itself
            out.push_back(it->path());
        }
    }
    return out;
}

} // namespace

CM_TEST(cli_reference, the_table_is_well_formed) {
    std::vector<std::string> problems;
    std::set<std::string> seen;
    const auto& groups = cli::groups();
    size_t group_at = 0;
    for (const cli::Command& c : cli::commands()) {
        const std::string title = cli::title(c);
        const auto bad = [&](const std::string& what) { problems.push_back(title + ": " + what); };
        if (!seen.insert(title).second) bad("listed twice");
        const auto g = std::find_if(groups.begin(), groups.end(), [&](const char* x) { return std::string(x) == c.group; });
        if (g == groups.end()) bad("its group is not one of groups()");
        else {
            // Grouped, in groups() order: the reference shows them as one run per group.
            const size_t at = static_cast<size_t>(g - groups.begin());
            if (at < group_at) bad("is not with the rest of its group");
            group_at = std::max(group_at, at);
        }
        if (std::string(c.summary).empty()) bad("has no summary");
        const std::string example = c.example;
        if (example.rfind(title, 0) != 0) bad("its example does not start with the command");
        // Every --flag of the example is one of the command's.
        std::istringstream words(example);
        for (std::string w; words >> w;)
            if (w.rfind("--", 0) == 0 && cli::find_flag(c, w.substr(2)) == nullptr) bad("its example uses " + w + ", which it does not list");
        std::set<std::string> names;
        bool writes_path = false;
        std::map<int, int> group_size;
        for (const cli::Flag& f : c.flags) {
            const std::string flag = std::string("--") + f.name;
            if (!names.insert(f.name).second) bad(flag + " listed twice");
            if (std::string(f.help).empty()) bad(flag + " has no help");
            if (cli::takes_value(f) && std::string(f.hint).empty() && f.value != cli::Value::Secret) bad(flag + " has no value hint");
            if (f.value == cli::Value::Choice && std::string(f.choices).find('|') == std::string::npos) bad(flag + " has no choices");
            if (f.value == cli::Value::Secret && title != "gw2dat_cli character") bad(flag + " is a secret outside character");
            if (f.one_of != 0) ++group_size[f.one_of];
            writes_path = writes_path || cli::writes_path(f);
        }
        for (const auto& [group, n] : group_size)
            if (n < 2) bad("one-of group " + std::to_string(group) + " has a single flag");
        if (writes_path && !c.writes) bad("names an output path but is not marked as writing");
        // The synopsis names every flag once.
        const std::string synopsis = cli::synopsis(c);
        for (const cli::Flag& f : c.flags)
            if (synopsis.find(std::string("--") + f.name) == std::string::npos) bad(std::string("--") + f.name + " is missing from the synopsis");
        if (cli::brief_synopsis(c).size() > synopsis.size()) bad("its brief synopsis is longer than the full one");
    }
    CHECK_EQ(join(problems), std::string());
    CHECK(cli::find_command("gw2dat_cli", "lookup") != nullptr);
    CHECK(cli::find_command("gw2index", "") != nullptr);
    CHECK(cli::find_command("castlemist", "") != nullptr);
    CHECK(cli::find_command("gw2dat_cli", "no-such-command") == nullptr);
    CHECK(cli::find_command("cmd", "lookup") == nullptr);
    CHECK(cli::has_dispatch_word("gw2dat_cli", "history"));
    CHECK_FALSE(cli::has_dispatch_word("gw2dat_cli", "hist"));
    CHECK_FALSE(cli::has_dispatch_word("gw2dat_cli", ""));
    CHECK_FALSE(cli::has_dispatch_word("gw2index", "lookup"));
}

CM_TEST(cli_reference, synopsis_shows_required_alternatives_and_options) {
    const cli::Command* lookup = cli::find_command("gw2dat_cli", "lookup");
    CHECK(lookup != nullptr);
    if (lookup == nullptr) return;
    CHECK_EQ(cli::synopsis(*lookup),
             std::string("lookup --dat <Gw2.dat> (--file-id N | --base-id N | --search-file-id N | --search-base-id N)"));
    CHECK_EQ(cli::title(*lookup), std::string("gw2dat_cli lookup"));
    const cli::Command* list = cli::find_command("gw2dat_cli", "list");
    CHECK(list != nullptr);
    if (list == nullptr) return;
    CHECK_EQ(cli::synopsis(*list), std::string("list --dat <Gw2.dat> [--offset K] [--limit N] [--filter FACTS] [--sort FACT] [--lowest-first] [--index <gw2_index.db>]"));
    CHECK_EQ(cli::brief_synopsis(*list), std::string("list --dat <Gw2.dat> [options]"));
    const cli::Command* app = cli::find_command("castlemist", "");
    CHECK(app != nullptr);
    if (app == nullptr) return;
    CHECK_EQ(cli::synopsis(*app), std::string("[Gw2.dat] [baseId] [--classic]"));
    CHECK_EQ(cli::title(*app), std::string("castlemist"));
}

CM_TEST(cli_reference, json_carries_every_command_and_escapes_text) {
    const std::string all = cli::commands_json("");
    const std::string one = cli::commands_json("gw2index");
    CHECK(all.size() > one.size());
    CHECK(one.find("\"program\":\"gw2index\"") != std::string::npos);
    CHECK(one.find("\"program\":\"gw2dat_cli\"") == std::string::npos);
    size_t count = 0;
    for (size_t at = all.find("\"program\":"); at != std::string::npos; at = all.find("\"program\":", at + 1)) ++count;
    CHECK_EQ(count, cli::commands().size());
    // A path in an example keeps its backslashes, escaped.
    CHECK(all.find("C:\\\\cm\\\\sv") != std::string::npos);
    // Balanced outside strings: the document closes what it opens.
    for (const std::string& doc : {all, one, cli::env_hooks_json()}) {
        int depth = 0;
        bool in_string = false, ok = true;
        for (size_t i = 0; i < doc.size(); ++i) {
            const char c = doc[i];
            if (in_string) {
                if (c == '\\') ++i;
                else if (c == '"') in_string = false;
                else if (static_cast<unsigned char>(c) < 0x20) ok = false;
                continue;
            }
            if (c == '"') in_string = true;
            else if (c == '{' || c == '[') ++depth;
            else if (c == '}' || c == ']') ok = ok && --depth >= 0;
        }
        CHECK(ok);
        CHECK_EQ(depth, 0);
        CHECK_FALSE(in_string);
    }
}

CM_TEST(cli_reference, gw2dat_cli_dispatches_exactly_the_table) {
    const Scan scan = scan_gw2dat_cli();
    CHECK(scan.commands.size() > 50);  // the scan found the dispatch at all
    std::set<std::string> table;
    for (const cli::Command& c : cli::commands())
        if (std::string(c.program) == "gw2dat_cli") table.insert(first_word(c.name));
    std::vector<std::string> problems;
    for (const auto& [word, flags] : scan.commands)
        if (table.count(word) == 0) problems.push_back(word + " is dispatched by gw2dat_cli but missing from the command table");
    for (const std::string& word : table)
        if (scan.commands.count(word) == 0) problems.push_back(word + " is in the command table but gw2dat_cli does not dispatch it");
    CHECK_EQ(join(problems), std::string());
}

CM_TEST(cli_reference, every_flag_a_gw2dat_cli_command_reads_is_in_the_table) {
    const Scan scan = scan_gw2dat_cli();
    // Flags of the table per dispatch word ("history" joins its four sub-commands).
    std::map<std::string, std::set<std::string>> table;
    for (const cli::Command& c : cli::commands()) {
        if (std::string(c.program) != "gw2dat_cli") continue;
        std::set<std::string>& flags = table[first_word(c.name)];
        for (const cli::Flag& f : c.flags) flags.insert(f.name);
    }
    // Read by the code, deliberately not in the table: main() answers --help before any
    // command runs, so the handlers' own `has(a, "help")` never sees it.
    const std::set<std::string> not_listed = {"help"};
    // In the table, read outside main.cpp: character's key flags are taken out of argv by
    // character::take_key_flags (src/character/key_source.cpp) before the flags are parsed.
    const std::map<std::string, std::set<std::string>> read_elsewhere = {{"character", {"key", "key-stdin", "key-name"}}};
    // Read by code a command shares with others, and not a flag of this command:
    //  - audio-extract hands extract_bytes its arguments with --file-id set from --file-ids;
    //  - skybox names its map by --file-id and reads the entry through extract_bytes;
    //  - evtc-pairs shares skillfx_prepare, which applies these only for skillfx-export
    //    (and refuses --pairings-file for evtc-pairs).
    const std::map<std::string, std::set<std::string>> shared_code = {
        {"audio-extract", {"file-id", "base-id", "index"}},
        {"skybox", {"base-id", "index"}},
        {"evtc-pairs", {"pairings", "pairings-file", "dry-run"}},
    };

    std::vector<std::string> problems;
    for (const auto& [word, flags] : scan.commands) {
        const auto t = table.find(word);
        if (t == table.end()) continue;  // reported by the dispatch test
        const auto shared = shared_code.find(word);
        for (const std::string& f : flags) {
            if (t->second.count(f) != 0 || not_listed.count(f) != 0) continue;
            if (shared != shared_code.end() && shared->second.count(f) != 0) continue;
            problems.push_back(word + " reads --" + f + ", which the command table does not list for it");
        }
        const auto elsewhere = read_elsewhere.find(word);
        for (const std::string& f : t->second) {
            if (flags.count(f) != 0) continue;
            if (elsewhere != read_elsewhere.end() && elsewhere->second.count(f) != 0) continue;
            problems.push_back("the command table lists --" + f + " for " + word + ", which its code never reads");
        }
    }
    CHECK_EQ(join(problems), std::string());

    // The key flags named above are real: the key source reads them.
    const std::string keys = join(read_lines(source("src/character/key_source.cpp")));
    for (const char* flag : {"\"--key\"", "\"--key-stdin\"", "\"--key-name\""}) CHECK(keys.find(flag) != std::string::npos);
}

CM_TEST(cli_reference, gw2index_and_castlemist_flags_are_in_the_table) {
    std::vector<std::string> problems;
    const auto compare = [&](const char* program, std::set<std::string> read, const std::set<std::string>& not_listed) {
        const cli::Command* c = cli::find_command(program, "");
        if (c == nullptr) {
            problems.push_back(std::string(program) + " is missing from the command table");
            return;
        }
        for (const std::string& f : not_listed) read.erase(f);
        for (const std::string& f : read)
            if (cli::find_flag(*c, f) == nullptr) problems.push_back(std::string(program) + " takes --" + f + ", which the table does not list");
        for (const cli::Flag& f : c->flags)
            if (read.count(f.name) == 0) problems.push_back(std::string("the table lists --") + f.name + " for " + program + ", which it does not take");
    };
    std::set<std::string> index_flags;
    add_matches(index_flags, join(read_lines(source("tools/gw2index/gw2index.cpp"))), std::regex(R"re(\ba == "--([a-z0-9-]+)")re"));
    CHECK(index_flags.size() >= 6);
    compare("gw2index", index_flags, {"help"});

    std::set<std::string> app_flags;
    for (const fs::path& p : program_sources()) {
        const std::string name = p.generic_string();
        if (name.find("/src/") == std::string::npos) continue;
        add_matches(app_flags, join(read_lines(p)), std::regex(R"re(command_line_has\(\s*L"--([a-z0-9-]+)")re"));
    }
    CHECK(app_flags.count("classic") == 1);
    compare("castlemist", app_flags, {});
    CHECK_EQ(join(problems), std::string());
}

CM_TEST(cli_reference, every_environment_variable_read_is_in_the_table) {
    // A variable is a "GW2_..." or "CASTLEMIST_..." literal anywhere in the programs' sources,
    // or any literal handed to something that reads the environment.
    static const std::regex prefixed(R"re("((?:GW2|CASTLEMIST)_[A-Z0-9_]+)")re");
    static const std::regex read(
        R"re((?:getenv|GetEnvironmentVariable[AW]?|env_w|env::[a-z_]+|take_env_secret)\(\s*L?"([A-Za-z0-9_]+)")re");
    // Windows' own variables: not hooks.
    const std::set<std::string> system = {"APPDATA", "LOCALAPPDATA", "USERPROFILE", "TEMP", "TMP", "PATH", "ProgramFiles", "SystemRoot"};
    std::map<std::string, std::string> found;  // name -> first file
    for (const fs::path& p : program_sources()) {
        for (const std::string& raw : read_lines(p)) {
            if (raw.find("GW2_") == std::string::npos && raw.find("CASTLEMIST_") == std::string::npos &&
                raw.find("getenv") == std::string::npos && raw.find("GetEnvironmentVariable") == std::string::npos &&
                raw.find("env::") == std::string::npos && raw.find("env_w") == std::string::npos)
                continue;
            const std::string line = code_of(raw, false);
            std::set<std::string> names;
            add_matches(names, line, prefixed);
            add_matches(names, line, read);
            for (const std::string& n : names)
                if (system.count(n) == 0) found.emplace(n, p.filename().string());
        }
    }
    CHECK(found.size() > 40);  // the walk found the sources at all
    std::vector<std::string> problems;
    for (const auto& [name, file] : found)
        if (cli::find_env_hook(name) == nullptr) problems.push_back(name + " is read in " + file + " but missing from the environment table");
    std::set<std::string> seen;
    const auto& areas = cli::hook_areas();
    for (const cli::EnvHook& h : cli::env_hooks()) {
        if (!seen.insert(h.name).second) problems.push_back(std::string(h.name) + " is listed twice");
        if (found.count(h.name) == 0) problems.push_back(std::string(h.name) + " is in the environment table but nothing reads it");
        if (std::string(h.help).empty() || std::string(h.value).empty()) problems.push_back(std::string(h.name) + " has no value or help");
        if (std::none_of(areas.begin(), areas.end(), [&](const char* a) { return std::string(a) == h.area; }))
            problems.push_back(std::string(h.name) + " is in an area hook_areas() does not have");
    }
    CHECK_EQ(join(problems), std::string());
}
