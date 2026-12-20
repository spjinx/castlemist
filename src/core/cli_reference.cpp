/// @file
/// @brief Lookups, synopses and JSON of castlemist/core/cli_reference.h.

#include "castlemist/core/cli_reference.h"

#include "cli_reference_detail.h"

#include <cstdio>
#include <cstring>

namespace castlemist::cli {
namespace {

void json_string(std::string& out, std::string_view s) {
    out.push_back('"');
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(ch);
            }
        }
    }
    out.push_back('"');
}

void json_field(std::string& out, const char* key, std::string_view value, bool comma = true) {
    json_string(out, key);
    out.push_back(':');
    json_string(out, value);
    if (comma) out.push_back(',');
}

void json_bool(std::string& out, const char* key, bool value, bool comma = true) {
    json_string(out, key);
    out += value ? ":true" : ":false";
    if (comma) out.push_back(',');
}

/// The flags of @p c's one-of group @p group, joined with " | ".
std::string alternatives(const Command& c, int group) {
    std::string s;
    for (const Flag& f : c.flags) {
        if (f.one_of != group) continue;
        if (!s.empty()) s += " | ";
        s += flag_usage(f);
    }
    return s;
}

bool group_required(const Command& c, int group) {
    for (const Flag& f : c.flags)
        if (f.one_of == group && f.required) return true;
    return false;
}

/// True for the first flag of its one-of group (the place the group is written).
bool first_of_group(const Command& c, const Flag& f) {
    for (const Flag& g : c.flags)
        if (g.one_of == f.one_of) return &g == &f;
    return true;
}

std::string build_synopsis(const Command& c, bool brief) {
    std::string s = c.name;
    const auto add = [&s](const std::string& part) {
        if (part.empty()) return;
        if (!s.empty()) s.push_back(' ');
        s += part;
    };
    add(c.positional);
    // Required first, in table order; a one-of group is written where its first flag is.
    for (const Flag& f : c.flags) {
        if (f.one_of == 0) {
            if (f.required) add(flag_usage(f));
        } else if (first_of_group(c, f) && group_required(c, f.one_of)) {
            add("(" + alternatives(c, f.one_of) + ")");
        }
    }
    bool optional = false;
    for (const Flag& f : c.flags) {
        if (f.one_of == 0) {
            if (f.required) continue;
            optional = true;
            if (!brief) add("[" + flag_usage(f) + "]");
        } else if (first_of_group(c, f) && !group_required(c, f.one_of)) {
            optional = true;
            if (!brief) add("[" + alternatives(c, f.one_of) + "]");
        }
    }
    if (brief && optional) add("[options]");
    return s;
}

} // namespace

const std::vector<const char*>& groups() {
    static const std::vector<const char*> g = detail::build_groups();
    return g;
}

const std::vector<Command>& commands() {
    static const std::vector<Command> t = detail::build_commands();
    return t;
}

const Command* find_command(std::string_view program, std::string_view name) {
    for (const Command& c : commands())
        if (program == c.program && name == c.name) return &c;
    return nullptr;
}

const Flag* find_flag(const Command& c, std::string_view name) {
    for (const Flag& f : c.flags)
        if (name == f.name) return &f;
    return nullptr;
}

bool has_dispatch_word(std::string_view program, std::string_view word) {
    if (word.empty()) return false;
    for (const Command& c : commands()) {
        if (program != c.program) continue;
        const std::string_view name = c.name;
        if (name == word) return true;
        if (name.size() > word.size() && name.substr(0, word.size()) == word && name[word.size()] == ' ') return true;
    }
    return false;
}

std::string flag_usage(const Flag& f) {
    std::string s = "--";
    s += f.name;
    if (f.value != Value::None && f.hint[0] != '\0') {
        s.push_back(' ');
        s += f.hint;
    }
    return s;
}

std::string synopsis(const Command& c) { return build_synopsis(c, false); }
std::string brief_synopsis(const Command& c) { return build_synopsis(c, true); }

std::string title(const Command& c) {
    std::string s = c.program;
    if (c.name[0] != '\0') {
        s.push_back(' ');
        s += c.name;
    }
    return s;
}

bool takes_value(const Flag& f) { return f.value != Value::None; }

bool writes_path(const Flag& f) { return f.value == Value::OutFile || f.value == Value::OutDir; }

const char* value_name(Value v) {
    switch (v) {
    case Value::None: return "switch";
    case Value::Text: return "text";
    case Value::Number: return "number";
    case Value::Choice: return "choice";
    case Value::Dat: return "dat";
    case Value::IndexDb: return "index-db";
    case Value::Template: return "template";
    case Value::FileId: return "file-id";
    case Value::BaseId: return "base-id";
    case Value::MftRow: return "mft-row";
    case Value::Id: return "id";
    case Value::InFile: return "in-file";
    case Value::InDir: return "in-dir";
    case Value::OutFile: return "out-file";
    case Value::OutDir: return "out-dir";
    case Value::Secret: return "secret";
    }
    return "text";
}

const std::vector<const char*>& hook_areas() {
    static const std::vector<const char*> a = detail::build_hook_areas();
    return a;
}

const std::vector<EnvHook>& env_hooks() {
    static const std::vector<EnvHook> h = detail::build_env_hooks();
    return h;
}

const EnvHook* find_env_hook(std::string_view name) {
    for (const EnvHook& h : env_hooks())
        if (name == h.name) return &h;
    return nullptr;
}

std::string command_json(const Command& c) {
    std::string out = "{";
    json_field(out, "program", c.program);
    json_field(out, "command", c.name);
    json_field(out, "group", c.group);
    json_field(out, "summary", c.summary);
    json_field(out, "usage", std::string(c.program) + " " + synopsis(c));
    json_field(out, "example", c.example);
    json_bool(out, "writes", c.writes);
    json_bool(out, "online", c.online);
    if (c.notes[0] != '\0') json_field(out, "notes", c.notes);
    json_string(out, "flags");
    out += ":[";
    bool first = true;
    for (const Flag& f : c.flags) {
        if (!first) out.push_back(',');
        first = false;
        out.push_back('{');
        json_field(out, "name", std::string("--") + f.name);
        json_field(out, "value", value_name(f.value));
        if (f.value != Value::None) json_field(out, "hint", f.hint);
        json_field(out, "help", f.help);
        if (f.fallback[0] != '\0') json_field(out, "default", f.fallback);
        if (f.one_of != 0) {
            json_string(out, "oneOf");
            out += ":" + std::to_string(f.one_of) + ",";
        }
        json_bool(out, "required", f.required, false);
        out.push_back('}');
    }
    out += "]}";
    return out;
}

std::string commands_json(std::string_view program) {
    std::string out = "[";
    bool first = true;
    for (const Command& c : commands()) {
        if (!program.empty() && program != c.program) continue;
        if (!first) out.push_back(',');
        first = false;
        out += command_json(c);
    }
    out.push_back(']');
    return out;
}

std::string env_hooks_json() {
    std::string out = "[";
    bool first = true;
    for (const EnvHook& h : env_hooks()) {
        if (!first) out.push_back(',');
        first = false;
        out.push_back('{');
        json_field(out, "name", h.name);
        json_field(out, "area", h.area);
        json_field(out, "value", h.value);
        json_field(out, "help", h.help, false);
        out.push_back('}');
    }
    out.push_back(']');
    return out;
}

} // namespace castlemist::cli
