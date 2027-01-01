/// @file
/// @brief castlemist/addon/manifest.h.

#include "castlemist/addon/manifest.h"

#include "castlemist/db/sniff.h"
#include "json_in.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <set>

namespace castlemist::addon {
namespace {

using nlohmann::json;

constexpr std::array<std::string_view, 23> kTypes = {
    "packfile", "texture", "dds", "strs", "riff", "webp", "png", "jpeg", "exe", "dll", "asnd", "bink",
    "ogg", "mp3", "woff", "ttf", "eot", "swf", "pak", "icu", "v8", "text", "binary"};

/// How many characters @p s has, or -1 when it holds one that a line of a window must not:
/// a control character, or one that turns the direction of what follows (a name could then
/// read as another).
int line_length(std::string_view s) {
    int n = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c < 0x20 || c == 0x7F) return -1;
        if ((c & 0xC0) != 0x80) ++n;
        if (c == 0xC2 && i + 1 < s.size() && static_cast<unsigned char>(s[i + 1]) < 0xA0) return -1;
        if (c == 0xE2 && i + 2 < s.size()) {
            const auto a = static_cast<unsigned char>(s[i + 1]), b = static_cast<unsigned char>(s[i + 2]);
            if (a == 0x80 && ((b >= 0x8E && b <= 0x8F) || (b >= 0xA8 && b <= 0xAE))) return -1;
            if (a == 0x81 && b >= 0xA6 && b <= 0xA9) return -1;
        }
    }
    return n;
}

struct Reader {
    const json& j;
    std::string& error;
    std::set<std::string> known{"addon"};

    bool fail(std::string why) {
        if (error.empty()) error = std::move(why);
        return false;
    }
    const json* field(const char* name) {
        known.insert(name);
        const auto it = j.find(name);
        return it == j.end() ? nullptr : &*it;
    }
    bool line(const char* name, int most, bool needed, std::string& out) {
        const json* v = field(name);
        if (!v) return !needed || fail("\"" + std::string(name) + "\" is missing.");
        if (!v->is_string()) return fail("\"" + std::string(name) + "\" must be a text in quotes.");
        out = v->get<std::string>();
        const int n = line_length(out);
        if (n < 0) return fail("\"" + std::string(name) + "\" has a character that cannot be shown.");
        if (n == 0 && needed) return fail("\"" + std::string(name) + "\" is empty.");
        if (n > most) return fail("\"" + std::string(name) + "\" is too long: " + std::to_string(most) + " characters at most.");
        return true;
    }
    bool list(const char* name, size_t most, bool needed, std::vector<std::string>& out) {
        const json* v = field(name);
        if (!v) return !needed || fail("\"" + std::string(name) + "\" is missing.");
        if (!v->is_array()) return fail("\"" + std::string(name) + "\" must be a list of texts.");
        if (v->empty() && needed) return fail("\"" + std::string(name) + "\" is empty.");
        if (v->size() > most) return fail("\"" + std::string(name) + "\" has too many entries: " + std::to_string(most) + " at most.");
        for (const json& one : *v) {
            if (!one.is_string()) return fail("\"" + std::string(name) + "\" must be a list of texts.");
            out.push_back(one.get<std::string>());
        }
        return true;
    }
};

bool ends_with(std::string_view s, std::string_view end) {
    return s.size() >= end.size() && std::equal(end.begin(), end.end(), s.end() - static_cast<std::ptrdiff_t>(end.size()), [](char a, char b) {
        return a == std::tolower(static_cast<unsigned char>(b));
    });
}

bool four_letters(std::string_view s) {
    return s.size() == 4 && std::all_of(s.begin(), s.end(), [](char c) { return c >= 0x20 && c < 0x7F; });
}

} // namespace

FileFacts facts_of(std::span<const uint8_t> bytes) {
    const db::Sniff s = db::sniff_payload(bytes);
    return {s.type, s.type == "packfile" ? s.container : db::payload_magic(bytes)};
}

bool stays_inside(std::string_view path) {
    if (path.empty() || path.size() > 200) return false;
    size_t at = 0;
    while (at <= path.size()) {
        const size_t end = std::min(path.find_first_of("/\\", at), path.size());
        const std::string_view part = path.substr(at, end - at);
        if (part.empty() || part.back() == '.' || part.back() == ' ') return false;   // "..", "", "a."
        if (part.find_first_of(":*?\"<>|") != std::string_view::npos) return false;   // a drive, a second stream
        if (std::any_of(part.begin(), part.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; })) return false;
        std::string stem(part.substr(0, part.find('.')));
        std::transform(stem.begin(), stem.end(), stem.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        while (!stem.empty() && stem.back() == ' ') stem.pop_back();
        static const std::set<std::string, std::less<>> devices = {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"};
        if (devices.contains(stem)) return false;
        if (stem.size() >= 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
            (stem.size() == 4 ? std::isdigit(static_cast<unsigned char>(stem[3])) != 0 : static_cast<unsigned char>(stem[3]) >= 0x80))
            return false;
        at = end + 1;
    }
    return true;
}

std::optional<Manifest> read_manifest(std::string_view text, std::string& error) {
    error.clear();
    if (text.size() > kManifestLimit) {
        error = "addon.json is too large: " + std::to_string(kManifestLimit / 1024) + " KB at most.";
        return std::nullopt;
    }
    std::string why;
    const std::optional<json> j = read_json(text, why);
    if (!j || !j->is_object()) {
        error = "addon.json cannot be read: " + (j ? "it must be one { ... } object" : why) + ".";
        return std::nullopt;
    }
    const auto version = j->find("addon");
    if (version == j->end() || !version->is_number_integer() || version->get<int64_t>() < 1) {
        error = "addon.json must say \"addon\": " + std::to_string(kContract) + ".";
        return std::nullopt;
    }
    if (version->get<int64_t>() > kContract) {
        error = "It is made for a newer Castlemist.";
        return std::nullopt;
    }

    Manifest m;
    Reader r{*j, error};
    if (!r.line("name", 60, true, m.name) || !r.line("version", 20, false, m.version) || !r.line("author", 60, false, m.author) ||
        !r.line("about", 300, false, m.about) || !r.list("for", 64, true, m.files) || !r.line("run", 200, true, m.program) ||
        !r.line("with", 20, false, m.with) || !r.list("args", 32, false, m.args))
        return std::nullopt;

    for (const std::string& f : m.files)
        if (f != "*" && !four_letters(f) && std::find(kTypes.begin(), kTypes.end(), f) == kTypes.end()) {
            error = line_length(f) < 0 || f.size() > 40 ? "\"for\" has an entry that is no kind of file."
                                                        : "\"for\" has \"" + f + "\": that is no four-letter code and no file type.";
            return std::nullopt;
        }
    if (!stays_inside(m.program)) {
        error = "\"run\" must name a file in the add-on's own folder.";
        return std::nullopt;
    }
    std::replace(m.program.begin(), m.program.end(), '\\', '/');
    const bool exe = ends_with(m.program, ".exe");
    if (exe && !m.with.empty()) {
        error = "\"with\" is not for an .exe: take it out.";
        return std::nullopt;
    }
    if (!exe && m.with != "python" && m.with != "node" && m.with != "java" && m.with != "dotnet") {
        error = m.with.empty() ? "\"with\" is missing: \"run\" is no .exe, so say what runs it (python, node, java or dotnet)."
                               : "\"with\" must be python, node, java or dotnet.";
        return std::nullopt;
    }
    for (const std::string& a : m.args)
        if (a.size() > 1000 || a.find('\0') != std::string::npos) {
            error = "\"args\" has an entry that is too long or cannot be passed on.";
            return std::nullopt;
        }
    if (const json* s = r.field("seconds")) {
        if (!s->is_number_integer() || s->get<int64_t>() < 1 || s->get<int64_t>() > kSecondsMost) {
            error = "\"seconds\" must be a whole number from 1 to " + std::to_string(kSecondsMost) + ".";
            return std::nullopt;
        }
        m.seconds = static_cast<int>(s->get<int64_t>());
    }
    for (const auto& [name, value] : j->items())
        if (!r.known.contains(name)) m.unknown.push_back(line_length(name) < 0 || name.size() > 40 ? "?" : name);
    return m;
}

bool fits(const Manifest& m, const FileFacts& file) {
    return std::any_of(m.files.begin(), m.files.end(), [&](const std::string& f) {
        return f == "*" || (!f.empty() && (f == file.type || f == file.code));
    });
}

std::string files_text(const Manifest& m) {
    std::string out;
    for (const std::string& f : m.files) {
        if (f == "*") return "every file";
        out += (out.empty() ? "" : ", ") + f;
    }
    return out;
}

} // namespace castlemist::addon
