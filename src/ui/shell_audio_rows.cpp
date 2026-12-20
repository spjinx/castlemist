/// @file
/// @brief The audio viewers' row builders (castlemist/ui/shell_audio.h): the labels,
///        the bank index's list and filter, a bank's sound table and the lines of a
///        sound script's tabs. Pure: no window, no archive.

#include "castlemist/ui/shell_audio.h"

#include "castlemist/media/audio_tune.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace castlemist::ui::shell {
namespace {

namespace ex = castlemist::extract;

const char kDash[] = "\xE2\x80\x93";    // en dash
const char kArrow[] = "\xE2\x86\x92";   // rightwards arrow
const char kDots[] = "\xE2\x80\xA6";    // ellipsis

std::string number(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.3g", v);
    return b;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimmed(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

/// A filter that matches when any of the texts holds it; an empty one matches all.
struct Needle {
    explicit Needle(const std::string& filter) : text(lower(trimmed(filter))) {}
    bool operator()(std::initializer_list<const std::string*> in) const {
        if (text.empty()) return true;
        for (const std::string* s : in)
            if (lower(*s).find(text) != std::string::npos) return true;
        return false;
    }
    std::string text;
};

std::string named(const std::string& label, const char* what) { return label.empty() ? std::string("(no ") + what + ")" : label; }

std::string plural(size_t n, const char* one, const char* many) {
    return audio_count_label(n) + " " + (n == 1 ? one : many);
}

std::string hex32(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%X", v);
    return b;
}

/// What is known of a sound file, for a File row's second column.
void file_columns(ScriptRow& row, const ScriptFileFacts* facts) {
    if (!facts || !facts->known) {
        row.a = kDots;
        row.playable = true;   // not looked up yet: Play finds out
        return;
    }
    if (!facts->error.empty()) {
        // The archive did not answer: not known to be absent. Play tries it again, and
        // opening the sound again asks again.
        row.a = "lookup failed: " + facts->error;
        row.tip = "The archive lookup failed (" + facts->error + "). Play reads the file again; closing and opening "
                  "the sound looks it up again.";
        row.playable = true;
        return;
    }
    if (!facts->present) {
        row.a = "not in this archive";
        return;
    }
    const ex::SoundFileInfo& info = facts->info;
    if (!info.found) {
        row.a = info.status.empty() ? std::string("no audio") : info.status;
        return;
    }
    row.a = info.codec;
    const std::string len = audio_length_label(info.length);
    if (!len.empty()) row.a += "  " + len;
    if (info.channels) row.a += info.channels == 1 ? "  mono" : info.channels == 2 ? "  stereo" : "  " + std::to_string(info.channels) + " ch";
    row.c = audio_size_label(info.size);
    row.playable = info.playable;
    row.exportable = true;
    if (!info.playable && !info.status.empty()) row.tip = info.status;
}

ScriptRow file_row(const ex::ScriptFile& f, int item, int sub, const ScriptRowOptions& o) {
    ScriptRow r;
    r.kind = ScriptRowKind::File;
    r.depth = 1;
    r.item = item;
    r.sub = sub;
    r.fileId = f.fileId;
    r.name = "file " + std::to_string(f.fileId);
    if (o.file_name) {
        const std::string n = o.file_name(f.fileId);
        if (!n.empty()) r.name += "  " + n;
    }
    r.link = f.fileId != 0;
    file_columns(r, o.facts ? o.facts(f.fileId) : nullptr);
    r.b = "weight " + number(f.weight);
    if (std::fabs(f.volume - 1.0f) > 1e-6f) r.b += "  volume " + number(f.volume);
    if (!f.languageLabel.empty()) r.chip = f.languageLabel;
    if (!f.conditionLabel.empty()) r.chip += (r.chip.empty() ? "" : " / ") + f.conditionLabel;
    return r;
}

void field_rows(std::vector<ScriptRow>& out, const std::vector<ex::ScriptField>& fields, int depth, const Needle* needle) {
    for (const ex::ScriptField& f : fields) {
        if (needle && !(*needle)({&f.name, &f.value})) continue;
        ScriptRow r;
        r.kind = ScriptRowKind::Field;
        r.depth = depth;
        r.name = f.name;
        r.a = f.value;
        r.b = f.kind;
        out.push_back(std::move(r));
    }
}

void heading(std::vector<ScriptRow>& out, std::string text, std::string note = {}) {
    ScriptRow r;
    r.kind = ScriptRowKind::Heading;
    r.name = std::move(text);
    r.a = std::move(note);
    out.push_back(std::move(r));
}

std::string sound_tip(const ex::ScriptSound& s) {
    std::string t = "loop count " + std::to_string(s.loopCount) + ", loop mode " + std::to_string(s.loopMode) +
                    ", playback mode " + std::to_string(s.playbackMode) + ", file order " + std::to_string(s.fileIterateMode) +
                    ", flags " + hex32(s.flags);
    if (s.fadeIn > 0.0f || s.fadeOut > 0.0f) t += ", fade " + number(s.fadeIn) + " s in, " + number(s.fadeOut) + " s out";
    if (s.attenuation) t += ", has an attenuation curve";
    t += ". The modes and flags are shown as stored; what they mean is UNPROVEN.";
    return t;
}

void sound_rows(std::vector<ScriptRow>& out, const ex::SoundScriptView& script, const ScriptRowOptions& o) {
    const Needle needle(o.filter);
    for (size_t i = 0; i < script.sounds.size(); ++i) {
        const ex::ScriptSound& s = script.sounds[i];
        if (!needle({&s.label, &s.categoryLabel})) continue;
        ScriptRow r;
        r.kind = ScriptRowKind::Sound;
        r.item = static_cast<int>(i);
        r.sound = r.item;
        r.key = script_row_key(ScriptRowKind::Sound, r.item);
        r.name = named(s.label, "name");
        r.chip = s.categoryLabel;
        r.a = plural(s.files.size(), "file", "files");
        r.b = script_param_label("volume", s.volume);
        r.c = script_param_label("pitch", s.pitch);
        r.tip = sound_tip(s);
        r.expandable = !s.files.empty() || !s.fields.empty();
        r.expanded = r.expandable && o.expanded.count(r.key) != 0;
        r.playable = !s.files.empty();
        const bool open = r.expanded;
        out.push_back(std::move(r));
        if (!open) continue;
        for (size_t j = 0; j < s.files.size(); ++j) out.push_back(file_row(s.files[j], static_cast<int>(i), static_cast<int>(j), o));
        if (s.fields.empty()) continue;
        ScriptRow f;
        f.kind = ScriptRowKind::Fields;
        f.depth = 1;
        f.item = static_cast<int>(i);
        f.key = script_row_key(ScriptRowKind::Fields, f.item);
        f.name = "Stored fields";
        f.a = plural(s.fields.size(), "field", "fields");
        f.expandable = true;
        f.expanded = o.expanded.count(f.key) != 0;
        const bool fields = f.expanded;
        out.push_back(std::move(f));
        if (fields) field_rows(out, s.fields, 2, nullptr);
    }
}

void trigger_rows(std::vector<ScriptRow>& out, const ex::SoundScriptView& script, const ScriptRowOptions& o) {
    const Needle needle(o.filter);
    for (size_t i = 0; i < script.triggers.size(); ++i) {
        const ex::ScriptTrigger& t = script.triggers[i];
        bool hit = needle({&t.label});
        for (size_t j = 0; !hit && j < t.markers.size(); ++j) hit = needle({&t.markers[j].label});
        if (!hit) continue;
        ScriptRow r;
        r.kind = ScriptRowKind::Trigger;
        r.item = static_cast<int>(i);
        r.key = script_row_key(ScriptRowKind::Trigger, r.item);
        r.name = named(t.label, "name");
        r.a = plural(t.markers.size(), "marker", "markers");
        // The cues, in order, so a closed row already says what it fires.
        for (size_t j = 0; j < t.markers.size() && j < 4; ++j) r.b += (j ? ", " : "") + named(t.markers[j].label, "cue");
        if (t.markers.size() > 4) r.b += std::string(", ") + kDots;
        r.expandable = !t.markers.empty();
        r.expanded = r.expandable && o.expanded.count(r.key) != 0;
        const bool open = r.expanded;
        out.push_back(std::move(r));
        if (!open) continue;
        for (size_t j = 0; j < t.markers.size(); ++j) {
            const ex::ScriptMarker& m = t.markers[j];
            ScriptRow mr;
            mr.kind = ScriptRowKind::Marker;
            mr.depth = 1;
            mr.item = static_cast<int>(i);
            mr.sub = static_cast<int>(j);
            mr.name = named(m.label, "cue");
            mr.a = "at " + number(m.time) + " s";
            mr.c = "type " + std::to_string(m.type);
            if (!m.endLabel.empty()) mr.c += "  end " + m.endLabel;
            // A cue named as a handler of this script, a handler that names sounds: both
            // links are by name only (extract/audio_view.h).
            if (m.handler >= 0 && static_cast<size_t>(m.handler) < script.handlers.size()) {
                const ex::ScriptHandler& h = script.handlers[static_cast<size_t>(m.handler)];
                mr.b = std::string(kArrow) + " handler " + named(h.label, "name");
                if (!h.sounds.empty()) {
                    mr.sound = h.sounds.front();
                    mr.b += std::string("  ") + kArrow + " sound " + named(script.sounds[static_cast<size_t>(mr.sound)].label, "name");
                }
                mr.unproven = true;
            } else if (m.sound >= 0 && static_cast<size_t>(m.sound) < script.sounds.size()) {
                mr.sound = m.sound;
                mr.b = std::string(kArrow) + " sound " + named(script.sounds[static_cast<size_t>(m.sound)].label, "name");
                mr.unproven = true;
            }
            if (mr.unproven)
                mr.tip = "UNPROVEN: linked by name only. The cue has the name of a handler or a sound of this script; "
                         "what the engine does with it was not read from the client.";
            mr.playable = mr.sound >= 0 && !script.sounds[static_cast<size_t>(mr.sound)].files.empty();
            out.push_back(std::move(mr));
        }
    }
}

void handler_rows(std::vector<ScriptRow>& out, const ex::SoundScriptView& script, const ScriptRowOptions& o) {
    const Needle needle(o.filter);
    for (size_t i = 0; i < script.handlers.size(); ++i) {
        const ex::ScriptHandler& h = script.handlers[i];
        std::string sounds;
        for (int s : h.sounds)
            if (s >= 0 && static_cast<size_t>(s) < script.sounds.size())
                sounds += (sounds.empty() ? "" : ", ") + named(script.sounds[static_cast<size_t>(s)].label, "name");
        if (!needle({&h.label, &sounds})) continue;
        ScriptRow r;
        r.kind = ScriptRowKind::Handler;
        r.item = static_cast<int>(i);
        r.key = script_row_key(ScriptRowKind::Handler, r.item);
        r.name = named(h.label, "name");
        r.a = plural(h.code.size(), "byte", "bytes") + " of byte code";
        if (!sounds.empty()) {
            r.b = std::string(kArrow) + " sound " + sounds;
            r.unproven = true;
            r.sound = h.sounds.front();
            r.playable = !script.sounds[static_cast<size_t>(r.sound)].files.empty();
            r.tip = "UNPROVEN: the byte code holds the name of this sound as a token literal (after the bytes 04 02). "
                    "What the code does with it was not read from the client.";
        } else {
            r.tip = "The byte code is not decoded; open the row for its bytes.";
        }
        r.c = "flags " + hex32(h.flags);
        r.expandable = !h.code.empty();
        r.expanded = r.expandable && o.expanded.count(r.key) != 0;
        const bool open = r.expanded;
        out.push_back(std::move(r));
        if (!open) continue;
        for (size_t at = 0; at < h.code.size(); at += 16) {
            ScriptRow c;
            c.kind = ScriptRowKind::Code;
            c.depth = 1;
            c.item = static_cast<int>(i);
            c.sub = static_cast<int>(at / 16);
            char off[16];
            std::snprintf(off, sizeof off, "%04zX", at);
            c.name = off;
            std::string text;
            for (size_t k = at; k < at + 16 && k < h.code.size(); ++k) {
                char b[4];
                std::snprintf(b, sizeof b, "%02X ", h.code[k]);
                c.a += b;
                const unsigned char ch = h.code[k];
                text.push_back(ch >= 0x20 && ch < 0x7F ? static_cast<char>(ch) : '.');
            }
            if (!c.a.empty()) c.a.pop_back();
            c.b = text;
            out.push_back(std::move(c));
        }
    }
}

void reference_rows(std::vector<ScriptRow>& out, const ex::SoundScriptView& script, const ScriptRowOptions& o) {
    const Needle needle(o.filter);
    for (size_t i = 0; i < script.references.size(); ++i) {
        const ex::ScriptReference& ref = script.references[i];
        const std::string file = std::to_string(ref.fileId);
        if (!needle({&ref.label, &file})) continue;
        ScriptRow r;
        r.kind = ScriptRowKind::Reference;
        r.item = static_cast<int>(i);
        r.name = named(ref.label, "name");
        r.a = ref.fileId ? "file " + file : std::string("no file");
        if (ref.fileId && o.file_name) r.b = o.file_name(ref.fileId);
        r.fileId = ref.fileId;
        r.link = ref.fileId != 0;
        if (r.link) r.tip = "Opens the script this one refers to.";
        out.push_back(std::move(r));
    }
}

void property_rows(std::vector<ScriptRow>& out, const ex::SoundScriptView& script, const ScriptRowOptions& o) {
    const Needle needle(o.filter);
    for (size_t i = 0; i < script.properties.size(); ++i) {
        const ex::ScriptProperty& p = script.properties[i];
        if (!needle({&p.label, &p.tokenLabel})) continue;
        ScriptRow r;
        r.kind = ScriptRowKind::Property;
        r.item = static_cast<int>(i);
        r.name = named(p.label, "name");
        r.a = p.tokenValue ? p.tokenLabel : std::string(kDash);
        r.b = number(p.floatValue);
        if (p.tokenValue) {
            char hex[24];
            std::snprintf(hex, sizeof hex, "0x%llX", static_cast<unsigned long long>(p.tokenValue));
            r.c = hex;
        }
        out.push_back(std::move(r));
    }
    // The script's own fields follow its properties: the same kind of fact, stored on
    // the script instead of in the property list.
    std::vector<ScriptRow> fields;
    field_rows(fields, script.fields, 0, &needle);
    if (!fields.empty()) {
        heading(out, "Script fields", script.rootType);
        out.insert(out.end(), fields.begin(), fields.end());
    }
    if (script.audioSettings) {
        std::vector<ScriptRow> settings;
        field_rows(settings, script.settings, 0, &needle);
        if (!settings.empty()) {
            heading(out, "Audio settings", "the game's global audio settings ride on this script");
            out.insert(out.end(), settings.begin(), settings.end());
        }
    }
}

void playlist_rows(std::vector<ScriptRow>& out, const ex::SoundScriptView& script, const ScriptRowOptions& o) {
    const Needle needle(o.filter);
    for (size_t i = 0; i < script.playlists.size(); ++i) {
        const ex::ScriptPlaylist& p = script.playlists[i];
        if (!needle({&p.label, &p.categoryLabel})) continue;
        ScriptRow r;
        r.kind = ScriptRowKind::Playlist;
        r.item = static_cast<int>(i);
        r.key = script_row_key(ScriptRowKind::Playlist, r.item);
        r.name = named(p.label, "name");
        r.chip = p.categoryLabel;
        r.a = plural(p.files.size(), "file", "files");
        r.b = "volume " + number(p.volume);
        r.c = "fade " + number(p.fadeIn) + " / " + number(p.fadeOut) + " s";
        r.tip = "file order " + std::to_string(p.iterateMode) + ", flags " + hex32(p.flags) + " (as stored; UNPROVEN)";
        r.expandable = !p.files.empty();
        r.expanded = r.expandable && o.expanded.count(r.key) != 0;
        const bool open = r.expanded;
        out.push_back(std::move(r));
        if (!open) continue;
        for (size_t j = 0; j < p.files.size(); ++j) out.push_back(file_row(p.files[j], static_cast<int>(i), static_cast<int>(j), o));
    }
}

} // namespace

// ---------------------------------------------------------------- labels --

std::string audio_size_label(uint64_t bytes) {
    char b[40];
    if (bytes < 1024) std::snprintf(b, sizeof b, "%llu B", static_cast<unsigned long long>(bytes));
    else if (bytes < 1024ull * 1024) std::snprintf(b, sizeof b, "%.1f KiB", static_cast<double>(bytes) / 1024.0);
    else std::snprintf(b, sizeof b, "%.2f MiB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return b;
}

std::string audio_length_label(float seconds) {
    if (!(seconds > 0.0f)) return {};
    char b[40];
    std::snprintf(b, sizeof b, "%.2f s", static_cast<double>(seconds));
    return b;
}

std::string audio_time_label(double position, double duration) {
    // Tenths: most sounds of a script last less than a second.
    const auto clock = [](double s) {
        const long tenths = s > 0.0 ? static_cast<long>(s * 10.0) : 0;
        char b[32];
        std::snprintf(b, sizeof b, "%ld:%02ld.%ld", tenths / 600, (tenths / 10) % 60, tenths % 10);
        return std::string(b);
    };
    return clock(position) + " / " + clock(duration);
}

std::string audio_count_label(uint64_t n) {
    std::string digits = std::to_string(n), out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out.push_back(',');
        out.push_back(digits[i]);
    }
    return out;
}

std::string audio_extension(const std::string& codec) {
    if (codec == "MP3") return ".mp3";
    if (codec == "MP2") return ".mp2";
    if (codec == "MP1") return ".mp1";
    if (codec == "Ogg Vorbis") return ".ogg";
    if (codec == "WAV") return ".wav";
    if (codec == "FLAC") return ".flac";
    return ".bin";
}

// ------------------------------------------------------------ bank index --

std::vector<BankLanguageTab> bank_language_tabs(const ex::BankIndexView& view) {
    std::vector<BankLanguageTab> tabs;
    for (size_t i = 0; i < view.languages.size(); ++i) {
        const ex::BankIndexLanguage& l = view.languages[i];
        if (!l.filled) continue;
        BankLanguageTab t;
        t.language = static_cast<int>(i);
        t.label = l.name;
        t.banks = l.filled;
        t.named = l.named;
        tabs.push_back(std::move(t));
    }
    return tabs;
}

std::vector<uint32_t> bank_index_filter(const ex::BankIndexView& view, const std::string& filter) {
    std::string f = trimmed(filter);
    if (f.empty()) return view.used;
    const bool exact = f[0] == '#';
    if (exact) f = trimmed(f.substr(1));
    if (f.empty() || f.size() > 10 || !std::all_of(f.begin(), f.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
        return {};
    const unsigned long long value = std::strtoull(f.c_str(), nullptr, 10);
    std::vector<uint32_t> out;
    if (exact) {
        if (value <= 0xFFFFFFFFull && std::binary_search(view.used.begin(), view.used.end(), static_cast<uint32_t>(value)))
            out.push_back(static_cast<uint32_t>(value));
        return out;
    }
    // Banks whose number starts with the digits (so "12" also finds 120 to 129, the
    // banks of voice ids 1200 to 1299), and the bank some language names that file for.
    for (uint32_t bank : view.used)
        if (std::to_string(bank).compare(0, f.size(), f) == 0) out.push_back(bank);
    if (value && value <= 0xFFFFFFFFull) {
        const uint32_t file = static_cast<uint32_t>(value);
        for (const ex::BankIndexLanguage& l : view.languages)
            for (size_t b = 0; b < l.banks.size(); ++b)
                if (l.banks[b] == file) out.push_back(static_cast<uint32_t>(b));
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
    }
    return out;
}

std::string bank_index_count_label(size_t shown, size_t all) {
    if (shown == all) return plural(all, "bank", "banks");
    return audio_count_label(shown) + " of " + plural(all, "bank", "banks");
}

std::vector<int> bank_presence_dots(const ex::BankIndexView& view, const std::vector<BankLanguageTab>& tabs,
                                    const BankPresence* presence, uint32_t bank) {
    std::vector<int> dots;
    dots.reserve(tabs.size());
    for (const BankLanguageTab& t : tabs) {
        const uint32_t lang = static_cast<uint32_t>(t.language);
        if (!view.bank_file(lang, bank)) {
            dots.push_back(0);
            continue;
        }
        if (!presence) {
            dots.push_back(3);   // not known: neither "there" nor "not there"
            continue;
        }
        bool there = false;
        if (lang < presence->size()) {
            const std::vector<uint8_t>& p = (*presence)[lang];
            there = bank < p.size() && p[bank] != 0;
        }
        dots.push_back(there ? 2 : 1);
    }
    return dots;
}

std::string bank_presence_note(const AudioState& s) {
    if (!s.index || !s.index->ok || s.presence) return {};
    if (!s.presence_error.empty()) return "archive not checked: " + s.presence_error;
    return "checking the archive\xE2\x80\xA6";
}

std::string bank_presence_legend(const AudioState& s) {
    if (s.presence) return "\xE2\x97\x8F in this archive   \xE2\x97\x8B named, not in it";
    if (!s.presence_error.empty()) return "\xE2\x80\xA2 named; the archive lookup failed, so not known whether it is here";
    return "\xE2\x80\xA2 named; not yet checked against the archive";
}

std::vector<BankSoundRow> bank_sound_rows(const ex::BankView& bank, const std::vector<BankLine>& lines, bool hideEncrypted) {
    std::vector<BankSoundRow> rows;
    for (size_t i = 0; i < bank.sounds.size(); ++i) {
        const ex::BankSound& s = bank.sounds[i];
        if (hideEncrypted && s.state == ex::BankSoundState::Encrypted) continue;
        BankSoundRow r;
        r.sound = static_cast<int>(i);
        r.slot = std::to_string(s.slot);
        r.voice = std::to_string(s.voiceId);
        r.state = static_cast<int>(s.state);
        switch (s.state) {
        case ex::BankSoundState::Playable:
        case ex::BankSoundState::ExportOnly: r.format = s.codec; break;
        case ex::BankSoundState::Encrypted: r.format = "encrypted"; break;
        case ex::BankSoundState::Unsupported: r.format = "unsupported"; break;
        default: r.format = "unreadable"; break;
        }
        r.length = audio_length_label(s.length);
        r.size = audio_size_label(s.size);
        r.playable = s.state == ex::BankSoundState::Playable;
        r.exportable = r.playable || s.state == ex::BankSoundState::ExportOnly;
        for (const BankLine& l : lines)
            if (l.voiceId == s.voiceId) {
                r.note = l.text.empty() ? "text id " + std::to_string(l.textId) : l.text;
                break;
            }
        if (!r.playable && !s.status.empty()) r.note = r.note.empty() ? s.status : s.status + "  " + r.note;
        rows.push_back(std::move(r));
    }
    return rows;
}

std::string bank_playable_label(const ex::BankView& bank) {
    std::string s = audio_count_label(bank.playable) + " of " + plural(bank.sounds.size(), "sound", "sounds") + " playable";
    if (bank.encrypted) s += ", " + audio_count_label(bank.encrypted) + " likely encrypted";
    return s;
}

// ---------------------------------------------------------- sound script --

std::vector<ScriptTabInfo> script_tabs(const ex::SoundScriptView& script) {
    std::vector<ScriptTabInfo> tabs = {
        {ScriptTab::Sounds, "Sounds", script.sounds.size()},
        {ScriptTab::Triggers, "Triggers", script.triggers.size()},
        {ScriptTab::Handlers, "Handlers", script.handlers.size()},
        {ScriptTab::References, "Script references", script.references.size()},
        {ScriptTab::Properties, "Properties", script.properties.size()},
    };
    if (!script.playlists.empty()) tabs.push_back({ScriptTab::Playlists, "Playlists", script.playlists.size()});
    return tabs;
}

std::string script_summary(const ex::SoundScriptView& script) {
    std::string s = plural(script.sounds.size(), "sound", "sounds") + ", " + plural(script.fileCount, "file", "files") + ", " +
                    plural(script.triggers.size(), "trigger", "triggers") + ", " +
                    plural(script.handlers.size(), "handler", "handlers");
    if (!script.playlists.empty()) s += ", " + plural(script.playlists.size(), "playlist", "playlists");
    if (script.truncated) s += " (some shared lists left out)";
    return s;
}

std::string script_param_label(const char* what, const ex::ScriptParam& p) {
    std::string s = what;
    if (p.type == 2) s += " envelope";
    s += " " + number(p.lo);
    if (p.type != 0 && std::fabs(p.hi - p.lo) > 1e-6f) s += std::string(" ") + kDash + " " + number(p.hi);
    return s;
}

// ---------------------------------------------------------- volume, pitch --

const char* const kTuneUnitsNote =
    "Units UNPROVEN: volume as a linear gain, pitch as a rate (speed changes too)";

// The slider reaches exactly as far as playback does: no value it shows plays otherwise.
static_assert(kTuneVolumeTop == castlemist::snd::kMaxGain);
static_assert(kTuneVolumeMax == static_cast<int>(kTuneVolumeTop * 100.0f));

int tune_volume_position(float volume) {
    if (!(volume > 0.0f)) return 0;
    return static_cast<int>(std::lround(std::min(volume, kTuneVolumeTop) * 100.0f));
}

float tune_volume_at(int position) { return static_cast<float>(std::clamp(position, 0, kTuneVolumeMax)) / 100.0f; }

int tune_pitch_position(float pitch) {
    if (!(pitch > 0.0f)) return kTunePitchMax / 2;
    const double p = std::log2(static_cast<double>(pitch)) * 100.0 + kTunePitchMax / 2;
    return static_cast<int>(std::lround(std::clamp(p, 0.0, static_cast<double>(kTunePitchMax))));
}

float tune_pitch_at(int position) {
    const int p = std::clamp(position, 0, kTunePitchMax);
    return static_cast<float>(std::exp2((p - kTunePitchMax / 2) / 100.0));
}

std::string tune_volume_label(float volume) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", static_cast<double>(volume));
    return b;
}

std::string tune_pitch_label(float pitch) {
    char b[32];
    std::snprintf(b, sizeof b, "x%.2f", static_cast<double>(pitch));
    return b;
}

TuneStart tune_start(const ex::ScriptParam& p, bool pitch) {
    TuneStart t;
    const bool ranged = p.type != 0 && std::fabs(p.hi - p.lo) > 1e-6f;
    const std::string range = number(p.lo) + (ranged ? std::string(" ") + kDash + " " + number(p.hi) : std::string());
    const char* how = p.type == 1 ? " (random)" : p.type == 2 ? " (envelope)" : "";
    float v = ranged ? (p.lo + p.hi) / 2.0f : p.lo;
    // Out of the sliders' reach: the nearest it can show, said in the note.
    const float lo = pitch ? static_cast<float>(castlemist::snd::kMinPitch) : 0.0f;
    const float hi = pitch ? static_cast<float>(castlemist::snd::kMaxPitch) : kTuneVolumeTop;
    std::string extra;
    if (pitch && !(v > 0.0f)) {
        v = 1.0f;
        extra = ", not a rate: starts at x1";
    } else if (!(v >= lo)) {
        v = lo;
        extra = ", below the slider: starts at its end";
    } else if (v > hi) {
        v = hi;
        extra = std::string(", capped: plays at ") + (pitch ? tune_pitch_label(v) : tune_volume_label(v)) + ", the most it can";
    }
    t.value = v;
    t.note = "script " + range + how;
    if (ranged && extra.empty())
        t.note += std::string(": starts at ") + (pitch ? tune_pitch_label(v) : tune_volume_label(v)) +
                  (p.type == 1 ? ", the middle" : ", the middle (its input is not decoded)");
    t.note += extra;
    return t;
}

AudioTuning sound_tuning(const ex::SoundScriptView& script, int sound) {
    AudioTuning t;
    if (sound < 0 || static_cast<size_t>(sound) >= script.sounds.size()) return t;
    const ex::ScriptSound& s = script.sounds[static_cast<size_t>(sound)];
    t.volume = tune_start(s.volume, false).value;
    t.pitch = tune_start(s.pitch, true).value;
    return t;
}

float tune_file_gain(const ex::SoundScriptView& script, int sound, uint32_t fileId, float volume) {
    float gain = volume;
    if (std::isfinite(script.volume) && script.volume >= 0.0f) gain *= script.volume;
    if (sound >= 0 && static_cast<size_t>(sound) < script.sounds.size())
        for (const ex::ScriptFile& f : script.sounds[static_cast<size_t>(sound)].files)
            if (f.fileId == fileId) {
                if (std::isfinite(f.volume) && f.volume >= 0.0f) gain *= f.volume;
                break;
            }
    return gain;
}

uint64_t script_row_key(ScriptRowKind kind, int item) {
    return ((static_cast<uint64_t>(kind) + 1) << 32) | static_cast<uint32_t>(item);
}

uint64_t script_file_owner(bool playlist, int item) {
    return script_row_key(playlist ? ScriptRowKind::Playlist : ScriptRowKind::Sound, item);
}

bool script_file_on_show(const AudioPlayback& b, uint64_t playingOwner, uint64_t rowOwner, uint32_t fileId) {
    return (b.ready || b.loading) && fileId != 0 && b.fileId == fileId && rowOwner != 0 && playingOwner == rowOwner;
}

std::vector<uint32_t> script_sound_files(const ex::SoundScriptView& script, int sound) {
    std::vector<uint32_t> out;
    if (sound < 0 || static_cast<size_t>(sound) >= script.sounds.size()) return out;
    for (const ex::ScriptFile& f : script.sounds[static_cast<size_t>(sound)].files)
        if (f.fileId) out.push_back(f.fileId);
    return out;
}

std::vector<ScriptRow> script_rows(const ex::SoundScriptView& script, const ScriptRowOptions& options) {
    std::vector<ScriptRow> out;
    if (!script.ok) return out;
    switch (options.tab) {
    case ScriptTab::Sounds: sound_rows(out, script, options); break;
    case ScriptTab::Triggers: trigger_rows(out, script, options); break;
    case ScriptTab::Handlers: handler_rows(out, script, options); break;
    case ScriptTab::References: reference_rows(out, script, options); break;
    case ScriptTab::Properties: property_rows(out, script, options); break;
    case ScriptTab::Playlists: playlist_rows(out, script, options); break;
    }
    return out;
}

} // namespace castlemist::ui::shell
