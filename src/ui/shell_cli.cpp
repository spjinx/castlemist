/// @file
/// @brief The shell's command bar, argument forms and output tree
///        (castlemist/ui/shell_cli.h). The process runner is shell_cli_run.cpp.

#include "castlemist/ui/shell_cli.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <system_error>
#include <unordered_map>
#include <unordered_set>

namespace castlemist::ui::shell {
namespace {

namespace ref = castlemist::cli;
using ref::Value;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

std::string trim(std::string_view s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return std::string(s.substr(b, e - b));
}

std::vector<std::string> words_of(std::string_view s) {
    std::vector<std::string> out;
    std::string cur;
    for (const char ch : s) {
        if (ch == ' ' || ch == '\t') {
            if (!cur.empty()) out.push_back(cur), cur.clear();
        } else {
            cur.push_back(ch);
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool starts_with(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

bool ends_with(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

std::filesystem::path path_of(std::string_view utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

bool is_entry(Value v) { return v == Value::FileId || v == Value::BaseId || v == Value::MftRow; }

bool digits_only(std::string_view s) {
    return !s.empty() && s.size() <= 10 && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

/// The command's own words: "history record" -> {"history", "record"}; none for gw2index.
std::vector<std::string> command_words(const ref::Command& c) { return words_of(c.name); }

/// "gw2dat_cli", "gw2index", "castlemist" for a first word naming one ("" otherwise).
std::string program_named(std::string_view token) {
    std::string t = lower(token);
    if (ends_with(t, ".exe")) t.resize(t.size() - 4);
    for (const char* p : {"gw2dat_cli", "gw2index", "castlemist"})
        if (t == p) return p;
    return {};
}

} // namespace

// ------------------------------------------------------------- the > bar --

BarInput parse_bar(std::string_view text) {
    BarInput in;
    size_t b = 0;
    while (b < text.size() && (text[b] == ' ' || text[b] == '\t')) ++b;
    if (b < text.size() && text[b] == '>') {
        in.commands = true;
        ++b;
    }
    in.query = trim(text.substr(b));
    return in;
}

int fuzzy_score(std::string_view query, std::string_view text) {
    if (query.empty()) return 1;
    const std::string q = lower(query), t = lower(text);
    if (q.size() > t.size()) return -1;
    const auto word_start = [&t](size_t i) { return i == 0 || std::isalnum(static_cast<unsigned char>(t[i - 1])) == 0; };

    size_t pos = t.find(q);
    for (size_t p = pos; p != std::string::npos; p = t.find(q, p + 1)) {
        if (word_start(p)) {
            pos = p;
            break;
        }
    }
    if (pos != std::string::npos) {
        int s = 1000;
        if (pos == 0) s += 400;
        else if (word_start(pos)) s += 200;
        if (q.size() == t.size()) s += 300;
        s -= static_cast<int>(std::min<size_t>(100, pos));
        s -= static_cast<int>(std::min<size_t>(100, t.size() - q.size()));
        return s;
    }
    // The letters in order, each as early as it comes.
    int s = 0;
    size_t at = 0;
    for (const char c : q) {
        const size_t found = t.find(c, at);
        if (found == std::string::npos) return -1;
        s += 10;
        if (found == at && at != 0) s += 15;
        if (word_start(found)) s += 25;
        s -= static_cast<int>(std::min<size_t>(10, found - at));
        at = found + 1;
    }
    return std::clamp(s, 1, 900);
}

std::vector<BarMatch> bar_matches(std::string_view query) {
    const std::vector<std::string> words = words_of(query);
    std::vector<BarMatch> out;
    // Every word must match somewhere; the row's score is the sum of each word's best.
    const auto total = [&words](const std::function<int(const std::string&)>& best) {
        int sum = 0;
        for (const std::string& w : words) {
            const int s = best(w);
            if (s < 0) return -1;
            sum += s;
        }
        return words.empty() ? 1 : sum;
    };
    for (const Command& c : commands()) {
        BarMatch m;
        m.shell = &c;
        m.title = c.title;
        m.detail = c.shortcut;
        m.group = c.menu;
        m.score = total([&c](const std::string& w) { return std::max(fuzzy_score(w, c.title), fuzzy_score(w, c.id) - 50); });
        if (m.score >= 0) out.push_back(std::move(m));
    }
    for (const ref::Command& c : ref::commands()) {
        BarMatch m;
        m.cli = &c;
        m.title = ref::title(c);
        m.detail = ref::brief_synopsis(c);
        if (c.name[0] != '\0' && starts_with(m.detail, c.name)) m.detail = trim(std::string_view(m.detail).substr(std::string_view(c.name).size()));
        m.group = c.group;
        m.runnable = std::string_view(c.program) != "castlemist";
        const std::string summary = lower(c.summary), group = lower(c.group);
        m.score = total([&](const std::string& w) {
            // A command's own name counts most: "lookup" is that command before anything holding "look".
            int s = c.name[0] != '\0' ? fuzzy_score(w, c.name) : -1;
            if (s >= 0) s += 100;
            s = std::max(s, fuzzy_score(w, m.title));
            const std::string lw = lower(w);
            if (lw.size() >= 3 && group.find(lw) != std::string::npos) s = std::max(s, 150);
            if (lw.size() >= 3 && summary.find(lw) != std::string::npos) s = std::max(s, 100);
            return s;
        });
        if (m.score >= 0) out.push_back(std::move(m));
    }
    std::stable_sort(out.begin(), out.end(), [](const BarMatch& a, const BarMatch& b) { return a.score > b.score; });
    return out;
}

// ------------------------------------------------------- command lines --

std::vector<std::string> split_command_line(std::string_view line) {
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false, have = false;
    size_t i = 0;
    while (i < line.size()) {
        const char c = line[i];
        if (c == '\\') {
            size_t n = 0;
            while (i < line.size() && line[i] == '\\') ++n, ++i;
            if (i < line.size() && line[i] == '"') {
                cur.append(n / 2, '\\');
                if (n % 2 == 1) cur.push_back('"');   // an escaped quote
                else quoted = !quoted;
                have = true;
                ++i;
            } else {
                cur.append(n, '\\');
                have = true;
            }
            continue;
        }
        if (c == '"') {
            quoted = !quoted;
            have = true;
        } else if ((c == ' ' || c == '\t') && !quoted) {
            if (have) out.push_back(cur);
            cur.clear();
            have = false;
        } else {
            cur.push_back(c);
            have = true;
        }
        ++i;
    }
    if (have) out.push_back(cur);
    return out;
}

std::string quote_argument(std::string_view arg) {
    if (!arg.empty() && arg.find_first_of(" \t\n\v\"") == std::string_view::npos) return std::string(arg);
    std::string out = "\"";
    size_t i = 0;
    while (i < arg.size()) {
        size_t n = 0;
        while (i < arg.size() && arg[i] == '\\') ++n, ++i;
        if (i == arg.size()) {
            out.append(n * 2, '\\');   // before the closing quote: doubled
        } else if (arg[i] == '"') {
            out.append(n * 2 + 1, '\\');
            out.push_back('"');
            ++i;
        } else {
            out.append(n, '\\');
            out.push_back(arg[i]);
            ++i;
        }
    }
    out.push_back('"');
    return out;
}

std::string join_command_line(const std::vector<std::string>& argv) {
    std::string out;
    for (const std::string& a : argv) {
        if (!out.empty()) out.push_back(' ');
        out += quote_argument(a);
    }
    return out;
}

TypedLine parse_typed_line(std::string_view query) {
    TypedLine line;
    const std::vector<std::string> tokens = split_command_line(query);
    if (tokens.empty()) return line;

    // gw2dat_cli's command at tokens[i], and what follows it.
    const auto resolve = [&](size_t i) {
        const std::string& word = tokens[i];
        if (!ref::has_dispatch_word("gw2dat_cli", word)) {
            line.error = "gw2dat_cli has no command \"" + word + "\". Help > Command-line reference lists them.";
            return;
        }
        if (const ref::Command* exact = ref::find_command("gw2dat_cli", word)) {
            line.command = exact;
            line.args.assign(tokens.begin() + static_cast<std::ptrdiff_t>(i) + 1, tokens.end());
            return;
        }
        // A command of two words ("history record").
        if (i + 1 < tokens.size()) {
            if (const ref::Command* two = ref::find_command("gw2dat_cli", word + " " + tokens[i + 1])) {
                line.command = two;
                line.args.assign(tokens.begin() + static_cast<std::ptrdiff_t>(i) + 2, tokens.end());
                return;
            }
        }
        std::string subs;
        for (const ref::Command& c : ref::commands()) {
            const std::string_view name = c.name;
            if (std::string_view(c.program) != "gw2dat_cli" || !starts_with(name, word + " ")) continue;
            if (!subs.empty()) subs += ", ";
            subs += name.substr(word.size() + 1);
        }
        line.error = word + " needs one of: " + subs + ".";
    };

    const std::string program = program_named(tokens[0]);
    if (program == "castlemist") {
        line.is_line = true;
        line.error = "castlemist.exe is listed in the reference, not run from here: it would open a second window.";
    } else if (program == "gw2index") {
        line.is_line = true;
        line.command = ref::find_command("gw2index", "");
        line.args.assign(tokens.begin() + 1, tokens.end());
    } else if (program == "gw2dat_cli") {
        line.is_line = true;
        if (tokens.size() == 1) line.error = "gw2dat_cli needs a command: type its name after it.";
        else resolve(1);
    } else if (tokens.size() > 1 && ref::has_dispatch_word("gw2dat_cli", tokens[0]) &&
               (starts_with(tokens[1], "--") || ref::find_command("gw2dat_cli", tokens[0] + " " + tokens[1]) != nullptr)) {
        // The program left out: "lookup --file-id 12".
        line.is_line = true;
        resolve(0);
    } else {
        // Another program's command line is refused, not searched for: a path, an
        // executable's name, or options after a word that is no command.
        const std::string first = lower(tokens[0]);
        bool other = first.find_first_of("\\/:") != std::string::npos;
        for (const char* ext : {".exe", ".bat", ".cmd", ".com", ".ps1", ".msi", ".vbs", ".lnk"}) other = other || ends_with(first, ext);
        for (size_t i = 1; i < tokens.size() && !other; ++i)
            other = starts_with(tokens[i], "-") || starts_with(tokens[i], "/");
        if (other) {
            line.is_line = true;
            line.error = "Only gw2dat_cli and gw2index run from here; \"" + tokens[0] + "\" is not one of their commands.";
        }
    }
    return line;
}

// -------------------------------------------------------- argument form --

std::string default_output_path(const ref::Command& c, const ref::Flag& f, const CliContext& ctx) {
    std::string name = c.name[0] != '\0' ? c.name : c.program;
    std::replace(name.begin(), name.end(), ' ', '-');
    std::string folder = ctx.output_root;
    if (!folder.empty() && folder.back() != '\\' && folder.back() != '/') folder.push_back('\\');
    folder += name;
    if (!ctx.stamp.empty()) folder += "-" + ctx.stamp;
    if (f.value == Value::OutDir) return folder;
    // The file's name from the hint: "<png>" -> lookup.png, "<file.glb>" -> name.glb,
    // "<gw2_index.db>" -> gw2_index.db, "<stem>" -> name.
    std::string hint;
    for (const char ch : std::string_view(f.hint))
        if (ch != '<' && ch != '>') hint.push_back(ch);
    std::string file;
    const size_t dot = hint.rfind('.');
    if (dot != std::string::npos) file = hint.substr(0, dot) == "file" ? name + hint.substr(dot) : hint;
    else if (hint == "stem") file = name;
    else if (hint == "file" || hint.empty()) file = name + ".bin";
    else file = name + "." + hint;
    return folder + "\\" + file;
}

CliForm make_form(const ref::Command& c, const CliContext& ctx) {
    CliForm form;
    form.command = &c;
    const auto group_required = [&c](int group) {
        return std::any_of(c.flags.begin(), c.flags.end(), [group](const ref::Flag& f) { return f.one_of == group && f.required; });
    };
    std::unordered_set<int> out_given;  // one-of groups that already got an output path
    for (const ref::Flag& f : c.flags) {
        if (f.value == Value::Secret) continue;
        CliField field;
        field.flag = &f;
        const bool needed = f.one_of == 0 ? f.required : group_required(f.one_of);
        switch (f.value) {
        case Value::Dat: field.value = ctx.dat; break;
        case Value::IndexDb: field.value = ctx.index_db; break;
        case Value::Template: field.value = ctx.template_path; break;
        case Value::OutFile:
        case Value::OutDir:
            if (!needed) break;
            if (f.one_of != 0 && !out_given.insert(f.one_of).second) break;  // the group's first only
            // gw2index updates the open index in place (the runner asks first, and closes it).
            if (std::string_view(c.program) == "gw2index" && !ctx.index_db.empty()) field.value = ctx.index_db;
            else if (!ctx.output_root.empty()) field.value = default_output_path(c, f, ctx);
            break;
        default: break;
        }
        field.prefilled = !field.value.empty();
        form.fields.push_back(std::move(field));
    }
    if (!ctx.has_selection) return form;
    // The selection, where the command needs an entry: its file id when it has one,
    // else its base id; one flag of a group of alternatives.
    const auto entry_text = [&ctx](Value v) -> std::string {
        if (v == Value::FileId) return ctx.file_ids.empty() ? std::string() : std::to_string(ctx.file_ids.front());
        if (v == Value::BaseId) return ctx.base_id != 0 ? std::to_string(ctx.base_id) : std::string();
        return ctx.base_id != 0 ? std::to_string(ctx.base_id - 1) : std::string();
    };
    std::unordered_set<int> entry_given;
    for (const Value want : {Value::FileId, Value::BaseId, Value::MftRow}) {
        for (CliField& field : form.fields) {
            const ref::Flag& f = *field.flag;
            if (f.value != want || !is_entry(f.value)) continue;
            if (f.one_of == 0 ? !f.required : !group_required(f.one_of)) continue;
            if (f.one_of != 0 && entry_given.count(f.one_of) != 0) continue;
            const std::string text = entry_text(want);
            if (text.empty()) continue;
            field.value = text;
            field.prefilled = true;
            if (f.one_of != 0) entry_given.insert(f.one_of);
        }
    }
    return form;
}

void set_field(CliForm& form, CliField& field, std::string value) {
    field.value = std::move(value);
    field.prefilled = false;
    if (field.flag->one_of == 0 || field.value.empty()) return;
    for (CliField& other : form.fields) {
        if (&other == &field || other.flag->one_of != field.flag->one_of || !other.prefilled) continue;
        other.value.clear();
        other.prefilled = false;
    }
}

std::string apply_args(CliForm& form, const std::vector<std::string>& args) {
    if (form.command == nullptr) return "no command";
    const ref::Command& c = *form.command;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (!starts_with(a, "--") || a.size() == 2)
            return "\"" + a + "\" is not a flag of " + ref::title(c) + ": every argument is --name, or --name and its value.";
        const std::string name = a.substr(2);
        if (name == "help") {
            form.help = true;
            continue;
        }
        const ref::Flag* f = ref::find_flag(c, name);
        if (f == nullptr) return ref::title(c) + " has no flag " + a + ".";
        if (f->value == Value::Secret) return a + " is not taken here: a key on a command line can be read by other programs. Use --key-name.";
        const auto field = std::find_if(form.fields.begin(), form.fields.end(), [f](const CliField& x) { return x.flag == f; });
        if (field == form.fields.end()) return ref::title(c) + " has no flag " + a + ".";
        if (!ref::takes_value(*f)) {
            field->on = true;
            continue;
        }
        if (i + 1 >= args.size() || starts_with(args[i + 1], "--")) return a + " needs a value (" + f->hint + ").";
        set_field(form, *field, args[++i]);
    }
    return {};
}

std::vector<std::string> form_args(const CliForm& form) {
    std::vector<std::string> out;
    if (form.command == nullptr) return out;
    out = command_words(*form.command);
    if (form.help) {
        out.emplace_back("--help");
        return out;
    }
    for (const CliField& field : form.fields) {
        const ref::Flag& f = *field.flag;
        if (!ref::takes_value(f)) {
            if (field.on) out.push_back(std::string("--") + f.name);
        } else if (!field.value.empty()) {
            out.push_back(std::string("--") + f.name);
            out.push_back(field.value);
        }
    }
    return out;
}

std::string form_error(const CliForm& form) {
    if (form.command == nullptr) return "no command";
    if (form.help) return {};
    const ref::Command& c = *form.command;
    const auto given = [](const CliField& x) { return ref::takes_value(*x.flag) ? !x.value.empty() : x.on; };
    for (const CliField& field : form.fields) {
        const ref::Flag& f = *field.flag;
        const std::string flag = std::string("--") + f.name;
        if (!ref::takes_value(f) || field.value.empty()) continue;
        if (starts_with(field.value, "--")) return flag + ": a value cannot start with -- (the program would read it as another flag).";
        if (is_entry(f.value) && !digits_only(field.value)) return flag + " takes a whole number (digits only).";
        if (f.value == Value::Choice) {
            const std::string choices = std::string("|") + f.choices + "|";
            if (choices.find("|" + field.value + "|") == std::string::npos) return flag + " is one of " + f.choices + ".";
        }
    }
    std::unordered_set<int> checked;
    for (const CliField& field : form.fields) {
        const ref::Flag& f = *field.flag;
        if (f.one_of == 0) {
            if (f.required && !given(field)) return std::string("--") + f.name + " is needed.";
            continue;
        }
        if (!checked.insert(f.one_of).second) continue;
        bool required = false, any = false;
        std::string names;
        for (const CliField& other : form.fields) {
            if (other.flag->one_of != f.one_of) continue;
            required = required || other.flag->required;
            any = any || given(other);
            names += (names.empty() ? "--" : ", --") + std::string(other.flag->name);
        }
        if (required && !any) return "Give one of " + names + ".";
    }
    (void)c;
    return {};
}

std::string form_command_line(const CliForm& form) {
    if (form.command == nullptr) return {};
    const std::string args = join_command_line(form_args(form));
    return args.empty() ? std::string(form.command->program) : std::string(form.command->program) + " " + args;
}

std::vector<WriteTarget> write_targets(const CliForm& form) {
    std::vector<WriteTarget> out;
    if (form.help) return out;
    for (const CliField& field : form.fields) {
        if (!ref::writes_path(*field.flag) || field.value.empty()) continue;
        out.push_back({field.flag->name, field.value, field.flag->value == Value::OutDir});
    }
    return out;
}

std::vector<std::string> overwrite_warnings(const CliForm& form, const std::filesystem::path& cwd) {
    std::vector<std::string> out;
    for (const WriteTarget& t : write_targets(form)) {
        std::filesystem::path p = path_of(t.path);
        if (p.is_relative() && !cwd.empty()) p = cwd / p;
        std::error_code ec;
        const std::filesystem::file_status st = std::filesystem::status(p, ec);
        if (ec || !std::filesystem::exists(st)) continue;
        if (std::filesystem::is_directory(st)) {
            if (!std::filesystem::is_empty(p, ec) && !ec) out.push_back(t.path + " is not empty: files in it may be replaced.");
        } else {
            out.push_back(t.path + " exists and would be replaced or changed.");
        }
    }
    return out;
}

// --------------------------------------------------------------- output --

bool looks_like_path(std::string_view text) {
    if (text.size() < 3 || text.size() > 1000) return false;
    for (const char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == '<' || c == '>' || c == '|' || c == '?' || c == '*' || c == '"') return false;
    }
    if (text.find("://") != std::string_view::npos) return false;
    const bool drive = std::isalpha(static_cast<unsigned char>(text[0])) != 0 && text[1] == ':' && (text[2] == '\\' || text[2] == '/');
    if (drive || starts_with(text, "\\\\")) return true;
    if (text.find(':') != std::string_view::npos) return false;
    if (text.find_first_of("\\/") != std::string_view::npos) return text.find(' ') == std::string_view::npos || text.find('\\') != std::string_view::npos;
    // A bare file name: no spaces, an extension of one to five letters or digits.
    if (text.find(' ') != std::string_view::npos) return false;
    const size_t dot = text.rfind('.');
    if (dot == std::string_view::npos || dot == 0) return false;
    const std::string_view ext = text.substr(dot + 1);
    if (ext.empty() || ext.size() > 5) return false;
    return std::all_of(ext.begin(), ext.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }) &&
           std::any_of(ext.begin(), ext.end(), [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; });
}

struct JsonTree::Impl {
    using Json = nlohmann::ordered_json;
    std::vector<Json> roots;
    std::vector<std::string> lines;  ///< the text, when it is not JSON
    bool json = false;
    std::unordered_set<const Json*> open;
    std::vector<const Json*> ids;    ///< of the last rows()
    std::function<bool(const std::string&)> exists;
    std::unordered_map<std::string, bool> checked;

    bool path_exists(const std::string& text) {
        const auto it = checked.find(text);
        if (it != checked.end()) return it->second;
        bool found = false;
        if (exists) {
            found = exists(text);
        } else {
            std::error_code ec;
            found = std::filesystem::exists(path_of(text), ec) && !ec;
        }
        checked.emplace(text, found);
        return found;
    }

    void open_defaults() {
        open.clear();
        for (const Json& root : roots) {
            if (!root.is_structured()) continue;
            open.insert(&root);
            // One level more where it is small enough to read at a glance.
            for (const Json& child : root)
                if (child.is_structured() && child.size() <= 8 && root.size() <= 40) open.insert(&child);
        }
    }
};

JsonTree::JsonTree() : d(std::make_unique<Impl>()) {}
JsonTree::~JsonTree() = default;
JsonTree::JsonTree(JsonTree&&) noexcept = default;
JsonTree& JsonTree::operator=(JsonTree&&) noexcept = default;

void JsonTree::set_text(std::string_view text) {
    using Json = Impl::Json;
    d->roots.clear();
    d->lines.clear();
    d->ids.clear();
    d->open.clear();
    d->json = false;
    const std::string all = trim(text);
    if (all.empty()) return;
    Json doc = Json::parse(all, nullptr, /*allow_exceptions=*/false);
    if (!doc.is_discarded()) {
        d->roots.push_back(std::move(doc));
        d->json = true;
    } else {
        // One document per line (the audits and censuses print lines).
        std::vector<Json> docs;
        bool ok = true;
        size_t start = 0;
        while (start <= all.size()) {
            size_t end = all.find('\n', start);
            if (end == std::string::npos) end = all.size();
            const std::string line = trim(std::string_view(all).substr(start, end - start));
            d->lines.push_back(line);
            if (ok && !line.empty()) {
                Json one = Json::parse(line, nullptr, false);
                if (one.is_discarded()) ok = false;
                else docs.push_back(std::move(one));
            }
            start = end + 1;
        }
        if (ok && !docs.empty()) {
            d->roots = std::move(docs);
            d->lines.clear();
            d->json = true;
        }
    }
    d->open_defaults();
}

bool JsonTree::is_json() const { return d->json; }

void JsonTree::set_path_check(std::function<bool(const std::string&)> exists) {
    d->exists = std::move(exists);
    d->checked.clear();
}

std::vector<JsonRow> JsonTree::rows(size_t limit) {
    using Json = Impl::Json;
    std::vector<JsonRow> out;
    d->ids.clear();
    if (!d->json) {
        for (const std::string& line : d->lines) {
            if (out.size() >= limit) break;
            JsonRow r;
            r.value = line;
            if (looks_like_path(line) && d->path_exists(line)) r.link = line;
            out.push_back(std::move(r));
        }
        if (d->lines.size() > out.size()) {
            JsonRow more;
            more.value = "... " + std::to_string(d->lines.size() - out.size()) + " more lines (Copy output takes all of them)";
            out.push_back(std::move(more));
        }
        return out;
    }
    struct Item {
        const Json* node;
        int depth;
        std::string key;
    };
    std::vector<Item> stack;
    for (auto it = d->roots.rbegin(); it != d->roots.rend(); ++it) stack.push_back({&*it, 0, std::string()});
    bool cut = false;
    while (!stack.empty()) {
        if (out.size() >= limit) {
            cut = true;
            break;
        }
        Item item = std::move(stack.back());
        stack.pop_back();
        const Json& n = *item.node;
        JsonRow r;
        r.depth = item.depth;
        r.key = std::move(item.key);
        r.id = d->ids.size();
        d->ids.push_back(&n);
        if (n.is_structured()) {
            r.container = true;
            r.type = n.is_object() ? JsonRow::Type::Object : JsonRow::Type::Array;
            r.open = d->open.count(&n) != 0;
            r.value = (n.is_object() ? "{" : "[") + std::to_string(n.size()) + (n.is_object() ? "}" : "]");
            if (r.open) {
                // Children in order: pushed in reverse.
                std::vector<Item> children;
                children.reserve(n.size());
                if (n.is_object()) {
                    for (auto it = n.begin(); it != n.end(); ++it) children.push_back({&it.value(), item.depth + 1, it.key()});
                } else {
                    size_t i = 0;
                    for (const Json& child : n) children.push_back({&child, item.depth + 1, "[" + std::to_string(i++) + "]"});
                }
                for (auto it = children.rbegin(); it != children.rend(); ++it) stack.push_back(std::move(*it));
            }
        } else if (n.is_string()) {
            r.type = JsonRow::Type::String;
            r.value = n.get<std::string>();
            if (looks_like_path(r.value) && d->path_exists(r.value)) r.link = r.value;
            if (r.value.size() > 2000) r.value = r.value.substr(0, 2000) + "...";
        } else {
            r.type = n.is_null() ? JsonRow::Type::Null : n.is_boolean() ? JsonRow::Type::Bool : JsonRow::Type::Number;
            r.value = n.dump();
        }
        out.push_back(std::move(r));
    }
    if (cut) {
        JsonRow more;
        more.value = "... more rows than fit here: close a node, or Copy output for all of it";
        out.push_back(std::move(more));
    }
    return out;
}

void JsonTree::toggle(size_t id) {
    if (id >= d->ids.size()) return;
    const Impl::Json* n = d->ids[id];
    if (!n->is_structured()) return;
    if (d->open.erase(n) == 0) d->open.insert(n);
}

void JsonTree::set_all_open(bool open) {
    using Json = Impl::Json;
    if (!open) {
        d->open.clear();
        for (const Json& root : d->roots)
            if (root.is_structured()) d->open.insert(&root);
        return;
    }
    std::vector<const Json*> stack;
    for (const Json& root : d->roots) stack.push_back(&root);
    while (!stack.empty() && d->open.size() < 200000) {
        const Json* n = stack.back();
        stack.pop_back();
        if (!n->is_structured()) continue;
        d->open.insert(n);
        for (const Json& child : *n) stack.push_back(&child);
    }
}

std::string JsonTree::pretty() const {
    std::string out;
    if (d->json) {
        for (const Impl::Json& root : d->roots) {
            if (!out.empty()) out.push_back('\n');
            out += root.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
        }
    } else {
        for (const std::string& line : d->lines) {
            if (!out.empty()) out.push_back('\n');
            out += line;
        }
    }
    return out;
}

} // namespace castlemist::ui::shell
