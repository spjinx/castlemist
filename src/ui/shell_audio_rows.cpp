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
#include <iterator>
#include <utility>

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

ScriptRow file_row(const ex::ScriptFile& f, int item, int sub, const ScriptRowOptions& o, int depth = 1) {
    ScriptRow r;
    r.kind = ScriptRowKind::File;
    r.depth = depth;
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

std::string range_text(const ex::ScriptRange& r, const char* unit) {
    std::string t = number(r.lo);
    if (std::fabs(r.hi - r.lo) > 1e-6f) t += std::string(" ") + kDash + " " + number(r.hi);
    t += unit;
    if (r.bias) t += " (bias " + std::to_string(r.bias) + ")";
    return t;
}

/// "5 – 12 s" of a range, without its bias (that stays with the stored fields).
std::string span_text(ex::ScriptRange r, const char* unit) {
    r.bias = 0;
    return range_text(r, unit);
}

/// The sound's stored fields as the opened row lists them: every plain field as it is
/// (with its name beside a mode's number, a guess marked), then the ranges, with their
/// bias, and the curves that hold something.
std::vector<ex::ScriptField> stored_fields(const ex::ScriptSound& s) {
    std::vector<ex::ScriptField> out = s.fields;
    for (ex::ScriptField& f : out) {
        if (f.name == "loopMode") f.kind = script_enum_label(ex::script_loop_mode(s.loopMode));
        else if (f.name == "positionMode") f.kind = script_enum_label(ex::script_position_mode(s.positionMode));
        else if (f.name == "channelPriority") f.kind = script_enum_label(ex::script_channel_priority(s.channelPriority));
    }
    const auto add = [&out](const char* name, std::string value, const char* kind) {
        ex::ScriptField f;
        f.name = name;
        f.value = std::move(value);
        f.kind = kind;
        out.push_back(std::move(f));
    };
    for (const auto& [name, r] : {std::pair<const char*, const ex::ScriptRange*>{"startTimeOffset", &s.startOffset},
                                  {"repeatTime", &s.repeatTime}, {"repeatCount", &s.repeatCount}, {"playLength", &s.playLength},
                                  {"initialDelay", &s.initialDelay}, {"replayDelay", &s.replayDelay},
                                  {"positionRange", &s.positionRange}, {"positionOffsetAngle", &s.positionAngle}})
        if (r->set()) add(name, range_text(*r, ""), "range");
    for (const ex::ScriptCurve& c : s.curves)
        if (c.param.type != 0 || c.param.value != 0.0f) add(c.name.c_str(), script_param_label("", c.param), "distance curve");
    return out;
}

/// A fade up to this long only takes the click off a sound's edge: the row leaves it out.
constexpr float kRowFade = 0.05f;

std::string loop_words(const ex::ScriptSound& s) {
    if (s.loopMode == 0) return {};
    if (!ex::script_loop_mode(s.loopMode).named) return "Loop mode " + std::to_string(s.loopMode) + " (meaning unknown)";
    return s.loopCount > 1 ? "Loops " + std::to_string(s.loopCount) + " times (guess)" : std::string("Loops");
}

std::string limit_words(const ex::ScriptSound& s) {
    if (s.channelMax == 1) return "One at a time";
    return s.channelMax ? "At most " + std::to_string(s.channelMax) + " at once" : std::string("Any number at once (guess)");
}

/// The fades longer than @p over seconds.
std::string fade_words(const ex::ScriptSound& s, float over) {
    const bool in = s.fadeIn > over, out = s.fadeOut > over;
    if (in && out) return "Fades in over " + number(s.fadeIn) + " s, out over " + number(s.fadeOut) + " s";
    if (in) return "Fades in over " + number(s.fadeIn) + " s";
    if (out) return "Fades out over " + number(s.fadeOut) + " s";
    return {};
}

/// What a click on the row says: the whole of it in words, the normal things too.
std::string sound_tip(const ex::ScriptSound& s) {
    std::string t = s.loopMode == 0 ? std::string("Does not loop (guess)") : loop_words(s);
    if (s.repeatTime.set()) t += ". Plays again after " + span_text(s.repeatTime, " s") + " (guess)";
    t += ". " + script_enum_label(ex::script_channel_priority(s.channelPriority)) + ". " + limit_words(s) + ".";
    if (s.bone) t += " On bone " + s.boneLabel + ".";
    if (s.positionMode != 0) t += " " + script_enum_label(ex::script_position_mode(s.positionMode)) + ".";
    if (s.positionRange.set()) t += " Offset range " + span_text(s.positionRange, "") + ".";
    if (s.positionAngle.set()) t += " Offset angle " + span_text(s.positionAngle, "\xC2\xB0") + ".";
    if (s.startOffset.set()) t += " Starts " + span_text(s.startOffset, " s") + " into the file.";
    if (s.initialDelay.set()) t += " Waits " + span_text(s.initialDelay, " s") + " before it starts (guess).";
    if (s.playLength.set()) t += " Stops after " + span_text(s.playLength, " s") + " (guess).";
    if (const std::string fades = fade_words(s, 0.0f); !fades.empty()) t += " " + fades + ".";
    if (s.channelFadeIn > 0.0f || s.channelFadeOut > 0.0f)
        t += " Channel fade " + number(s.channelFadeIn) + " s in, " + number(s.channelFadeOut) + " s out.";
    if (s.volume.time.set()) t += " New volume every " + span_text(s.volume.time, " s") + ".";
    if (s.pitch.time.set()) t += " New pitch every " + span_text(s.pitch.time, " s") + ".";
    if (std::any_of(s.curves.begin(), s.curves.end(), [](const ex::ScriptCurve& c) { return c.param.type != 0 || c.param.value != 0.0f; })) t += " Changes with distance.";
    return t;
}

/// The sounds of @p script. A shared script's have the number @p firstId + their index
/// and sit one level in; @p own is then the script that uses it.
void sound_rows(std::vector<ScriptRow>& out, const ex::SoundScriptView& script, const ScriptRowOptions& o, int firstId = 0,
                const ex::SoundScriptView* own = nullptr) {
    const int depth = own ? 1 : 0;
    const Needle needle(o.filter);
    // A chosen ground keeps only its step sounds.
    std::vector<char> onGround;
    if (!o.ground.empty()) {
        onGround.assign(script.sounds.size(), 0);
        for (const ex::ScriptStep& st : script.footsteps.steps)
            if (st.ground == o.ground && st.sound >= 0 && static_cast<size_t>(st.sound) < onGround.size()) onGround[static_cast<size_t>(st.sound)] = 1;
    }
    for (size_t i = 0; i < script.sounds.size(); ++i) {
        const ex::ScriptSound& s = script.sounds[i];
        if (!onGround.empty() && !onGround[i]) continue;
        if (!needle({&s.label, &s.categoryLabel, &s.boneLabel})) continue;
        ScriptRow r;
        r.kind = ScriptRowKind::Sound;
        r.depth = depth;
        r.item = firstId + static_cast<int>(i);
        r.sound = r.item;
        r.key = script_row_key(ScriptRowKind::Sound, r.item);
        r.name = named(s.label, "name");
        r.chip = s.categoryLabel;
        r.a = plural(s.files.size(), "file", "files");
        if (s.bone) r.a += "  on " + s.boneLabel;   // the bone the sound sits on
        r.b = script_sound_words(s);
        r.tip = sound_tip(s);
        if (const std::string step = script_step_label(script, static_cast<int>(i)); !step.empty()) r.tip = step + ". " + r.tip;
        if (own && std::any_of(own->sounds.begin(), own->sounds.end(), [&](const ex::ScriptSound& x) { return x.name == s.name; }))
            r.tip += " This script has a sound of the same name; that one likely plays instead (guess).";
        r.expandable = !s.files.empty() || !s.fields.empty();
        r.expanded = r.expandable && o.expanded.count(r.key) != 0;
        r.playable = !s.files.empty();
        const bool open = r.expanded;
        out.push_back(std::move(r));
        if (!open) continue;
        for (const auto& [what, param] : {std::pair<const char*, const ex::ScriptParam*>{"volume", &s.volume}, {"pitch", &s.pitch}}) {
            ScriptRow p;
            p.kind = ScriptRowKind::Field;
            p.depth = depth + 1;
            p.item = firstId + static_cast<int>(i);
            p.name = what;
            p.a = script_param_label("", *param);
            out.push_back(std::move(p));
        }
        for (size_t j = 0; j < s.files.size(); ++j) out.push_back(file_row(s.files[j], firstId + static_cast<int>(i), static_cast<int>(j), o, depth + 1));
        const std::vector<ex::ScriptField> stored = stored_fields(s);
        if (stored.empty()) continue;
        ScriptRow f;
        f.kind = ScriptRowKind::Fields;
        f.depth = depth + 1;
        f.item = firstId + static_cast<int>(i);
        f.key = script_row_key(ScriptRowKind::Fields, f.item);
        f.name = "Stored fields";
        f.a = plural(stored.size(), "field", "fields");
        f.expandable = true;
        f.expanded = o.expanded.count(f.key) != 0;
        const bool fields = f.expanded;
        out.push_back(std::move(f));
        if (!fields) continue;
        field_rows(out, stored, depth + 2, nullptr);
    }
}

/// Each shared script as a group: a row that opens the file, its sounds below.
void shared_rows(std::vector<ScriptRow>& out, const ex::SoundScriptView& script, const ScriptRowOptions& o) {
    if (!o.ground.empty()) return;   // a ground lists the script's own steps
    for (size_t g = 0; g < o.shared.size(); ++g) {
        const SharedScript& sh = o.shared[g];
        if (!sh.view) continue;
        std::vector<ScriptRow> sounds;
        sound_rows(sounds, *sh.view, o, shared_sound_id(g, 0), &script);
        if (sounds.empty() && !trimmed(o.filter).empty()) continue;
        ScriptRow r;
        r.kind = ScriptRowKind::SharedScript;
        r.item = static_cast<int>(g);
        r.key = script_row_key(ScriptRowKind::SharedScript, r.item);
        r.name = named(sh.name, "name");
        r.chip = "shared script";
        r.a = plural(sh.view->sounds.size(), "sound", "sounds");
        r.b = "file " + std::to_string(sh.fileId);
        r.tip = "A shared sound script. This script points to it by the name \"" + sh.name + "\".";
        r.fileId = sh.fileId;
        r.link = sh.fileId != 0;
        r.expandable = !sounds.empty();
        r.expanded = r.expandable && o.expanded.count(r.key) != 0;
        const bool open = r.expanded;
        out.push_back(std::move(r));
        if (open) out.insert(out.end(), std::make_move_iterator(sounds.begin()), std::make_move_iterator(sounds.end()));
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
    if (s.presence) return "\xE2\x97\x8F in this archive   \xE2\x97\x8B\xC2\xA0named, not in it";
    if (!s.presence_error.empty()) return "\xE2\x80\xA2 named; the archive lookup failed, so not known whether it is here";
    return "\xE2\x80\xA2 named; not yet checked against the archive";
}

std::vector<BankSoundRow> bank_sound_rows(const ex::BankView& bank, const std::vector<BankLine>& lines,
                                          bool hideEncrypted, BankColumn column, bool descending) {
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
        if (r.length.empty()) r.length = "unknown";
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
    // Keep sound as the original slot lookup even after filtering and sorting.
    std::stable_sort(rows.begin(), rows.end(), [&](const BankSoundRow& a, const BankSoundRow& b) {
        const auto& x = bank.sounds[static_cast<size_t>(a.sound)];
        const auto& y = bank.sounds[static_cast<size_t>(b.sound)];
        auto less = [descending](const auto& l, const auto& r) { return descending ? r < l : l < r; };
        switch (column) {
        case BankColumn::Voice: return less(x.voiceId, y.voiceId);
        case BankColumn::Format: return less(a.format, b.format);
        case BankColumn::Length:
            if ((x.length > 0) != (y.length > 0)) return x.length > 0;
            return less(x.length, y.length);
        case BankColumn::Size: return less(x.size, y.size);
        default: return less(x.slot, y.slot);
        }
    });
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
    if (p.type == 2) s += s.empty() ? "envelope" : " envelope";
    s += (s.empty() ? "" : " ") + number(p.lo);
    if (p.type != 0 && std::fabs(p.hi - p.lo) > 1e-6f) s += std::string(" ") + kDash + " " + number(p.hi);
    return s;
}

std::string script_sound_words(const ex::ScriptSound& s) {
    std::string t;
    const auto add = [&t](const std::string& w) {
        if (!w.empty()) t += (t.empty() ? "" : "  \xC2\xB7  ") + w;
    };
    add(loop_words(s));
    if (s.repeatTime.set()) add("Repeats after " + span_text(s.repeatTime, " s") + " (guess)");
    if (s.channelPriority != 2) add(script_enum_label(ex::script_channel_priority(s.channelPriority)));
    if (s.channelMax != 1) add(limit_words(s));
    add(fade_words(s, kRowFade));
    return t;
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
    if (std::isfinite(s.fadeIn) && s.fadeIn > 0.0f) t.fadeIn = s.fadeIn;
    if (s.loopMode != 0) {
        t.plays = s.loopCount > 1 ? static_cast<int>(std::min<uint32_t>(s.loopCount, kPreviewLoopsMax)) : kPreviewLoops;
        if (std::isfinite(s.fadeOut) && s.fadeOut > 0.0f) t.fadeOut = s.fadeOut;
    }
    return t;
}

float sound_start_offset(const ex::SoundScriptView& script, int sound, float draw) {
    if (sound < 0 || static_cast<size_t>(sound) >= script.sounds.size()) return 0.0f;
    const ex::ScriptRange& r = script.sounds[static_cast<size_t>(sound)].startOffset;
    if (!std::isfinite(r.lo) || !std::isfinite(r.hi)) return 0.0f;
    const float lo = std::max(0.0f, std::min(r.lo, r.hi)), hi = std::max(0.0f, std::max(r.lo, r.hi));
    return lo + (hi - lo) * std::clamp(std::isfinite(draw) ? draw : 0.0f, 0.0f, 1.0f);
}

std::string script_enum_label(const ex::ScriptEnum& e) {
    if (!e.named) return "mode " + e.text + " (no name known)";
    return e.guess ? e.text + " (guess)" : e.text;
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

std::vector<ScriptGroundChoice> script_ground_choices(const ex::SoundScriptView& script) {
    std::vector<ScriptGroundChoice> out;
    const ex::ScriptFootsteps& f = script.footsteps;
    if (f.empty()) return out;
    out.push_back({std::string(), "All", script.sounds.size()});
    for (const std::string& g : f.grounds) {
        ScriptGroundChoice c;
        c.word = g;
        c.label = ex::script_ground(g).name;
        for (const ex::ScriptStep& st : f.steps)
            if (st.ground == g) ++c.count;
        out.push_back(std::move(c));
    }
    return out;
}

int script_ground_sound(const ex::SoundScriptView& script, const std::string& ground) {
    const int step = ex::script_step_for(script.footsteps, ground);
    return step < 0 ? -1 : script.footsteps.steps[static_cast<size_t>(step)].sound;
}

std::string script_step_label(const ex::SoundScriptView& script, int sound) {
    for (const ex::ScriptStep& st : script.footsteps.steps) {
        if (st.sound != sound) continue;
        std::string t = "Step on " + ex::script_ground(st.ground).name;
        auto lower = [](std::string v) {
            if (!v.empty() && v[0] >= 'A' && v[0] <= 'Z') v[0] = static_cast<char>(v[0] - 'A' + 'a');
            return v;
        };
        if (!st.size.empty()) t += ", " + lower(ex::script_step_size(st.size).name);
        if (!st.part.empty()) t += ", part \"" + st.part + "\"";   // front / rear is a guess: as the name has it
        if (!st.action.empty()) t += ", " + lower(ex::script_step_action(st.action).name);
        if (!st.foot.empty()) t += ", foot type " + st.foot;
        if (st.who == 'l') t += ", your own character";
        if (st.who == 'n') t += ", other characters";
        return t;
    }
    return std::string();
}

int shared_sound_id(size_t group, int index) { return (static_cast<int>(group) + 1) * kSharedSoundStep + index; }

ScriptSoundAt script_sound_at(const ex::SoundScriptView* own, const std::vector<SharedScript>& shared, int sound) {
    ScriptSoundAt at;
    if (sound < 0) return at;
    const size_t group = static_cast<size_t>(sound / kSharedSoundStep), index = static_cast<size_t>(sound % kSharedSoundStep);
    const ex::SoundScriptView* script = group == 0 ? own : group <= shared.size() ? shared[group - 1].view.get() : nullptr;
    if (!script || index >= script->sounds.size()) return at;
    at.script = script;
    at.index = static_cast<int>(index);
    if (group) at.shared = &shared[group - 1];
    return at;
}

std::string shared_script_label(const SharedScript& shared) {
    return "Also uses the shared script " + shared.name + "  \xC2\xB7  " + plural(shared.view ? shared.view->sounds.size() : 0, "sound", "sounds");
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
    case ScriptTab::Sounds:
        sound_rows(out, script, options);
        shared_rows(out, script, options);
        break;
    case ScriptTab::Triggers: trigger_rows(out, script, options); break;
    case ScriptTab::Handlers: handler_rows(out, script, options); break;
    case ScriptTab::References: reference_rows(out, script, options); break;
    case ScriptTab::Properties: property_rows(out, script, options); break;
    case ScriptTab::Playlists: playlist_rows(out, script, options); break;
    }
    return out;
}

} // namespace castlemist::ui::shell
