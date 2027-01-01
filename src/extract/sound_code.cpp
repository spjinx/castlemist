/// @file
/// @brief Reads the byte code of a sound script's handlers and prints it
///        (castlemist/extract/sound_code.h). Running it: sound_run.cpp.
/// @ingroup extract

#include "castlemist/extract/sound_code.h"

#include "castlemist/extract/audio_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <unordered_set>

namespace castlemist::extract {

namespace {

// The game's own size table: the bytes of each instruction, its opcode counted.
constexpr uint8_t kOpSize[kSoundOpCount] = {1, 2, 2, 6, 10, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 3, 3, 3, 3, 1};

// The functions in the order of the game's table: the place in it is the number a Call holds.
constexpr SoundBuiltin kBuiltins[] = {
    // 0
    {"PlayHandler", 1, 0}, {"PlayMetaSound", 1, 0}, {"SetCue", 2, 0}, {"GetGlobalProperty", 1, 1}, {"GetScriptProperty", 1, 1},
    {"SetGlobalProperty", 2, 0}, {"SetScriptProperty", 2, 0}, {"GetRandom", 3, 1}, {"StopAll", 0, 0}, {"StopMetaSound", 1, 0},
    // 10
    {"SetGlobalCue", 3, 0}, {"GetCategoryChannels", 1, 1}, {"MetaSoundExists", 1, 1}, {"IsMetaSoundPlaying", 1, 1},
    {"PlayMusic", 2, 0}, {"StopMusic", 0, 0}, {"GetDistanceToListener", 0, 1}, {"GetDistanceToTarget", 0, 1},
    {"PlayMetaSoundEx", 5, 0}, {"DebugOut", 2, 0},
    // 20
    {"StopAllMusic", 0, 0}, {"StopScriptCues", 0, 0}, {"IsMetaSoundAudible", 1, 1}, {"CallHandler", 1, 0}, {"PopValue", 0, 1},
    {"PushValue", 1, 0}, {"IsMusicAudible", 0, 1}, {"IsMusicPlaying", 0, 1}, {"GetMusicCue", 0, 1}, {"SetScriptSnapshot", 1, 0},
    // 30
    {"SetScriptVolume", 2, 0}, {"SetScriptPitch", 2, 0}, {"SetScriptHighPass", 2, 0}, {"SetScriptLowPass", 2, 0},
    {"GetModelScale", 0, 1}, {"GetSourceAngle", 0, 1}, {"MuteMusicPriority", 1, 0}, {"UnmuteMusicPriority", 0, 0},
    {"IsFocused", 0, 1}, {"IsTool", 0, 1},
    // 40
    {"ToolOut", 1, 0}, {"GetLanguage", 0, 1}, {"SetParentCue", 2, 0}, {"GetMapId", 0, 1},
    {"SetCategoryDistanceDuckEaseTime", 3, 0}, {"SetCategoryDistanceDuck", 5, 0}, {"ClearCategoryDistanceDuck", 1, 0},
    {"GetVolumeGroupSliderValue", 1, 1}, {"SetCategoryDuckType", 2, 0}, {"DoesGlobalPropertyExist", 1, 1},
    // 50
    {"DoesScriptPropertyExist", 1, 1}, {"PlayInstrument", 3, 0}, {"PlayRandomInstrument", 2, 0},
    {"SetRandomInstrumentSeed", 2, 0}, {"GetNumNotesInInstrument", 1, 1}, {"AddCueToInstrumentSystem", 1, 0},
    {"RemoveCueToInstrumentSystem", 1, 0}, {"SetInstrumentSystemTempo", 3, 0}, {"StartInstrumentSystem", 0, 0},
    {"IsInstrumentSystemRunning", 0, 1},
    // 60
    {"StopInstrumentSystem", 0, 0}, {"GetInstrumentSystemPulse", 0, 1}, {"GetRandObjFloat", 1, 1},
    {"GetRandObjFloatRange", 3, 1}, {"GetRandObjInt", 2, 1}, {"GetRandObjIntRange", 3, 1}, {"SetRandObjSeed", 2, 0},
    {"DebugPrecision", 1, 0}, {"DebugLabeled", 3, 0}, {"DebugInfo", 2, 0},
    // 70
    {"DebugWarning", 2, 0}, {"DebugError", 2, 0}, {"ToolInfo", 2, 0}, {"ToolWarning", 2, 0}, {"ToolError", 2, 0},
    {"Array", 1, 1}, {"GArray", 1, 1}, {"ArrayCopy", 2, 0}, {"ArrayCount", 1, 1}, {"ArrayAdd", 2, 0},
    // 80
    {"ArrayGet", 2, 1}, {"ArraySet", 3, 0}, {"ArrayPop", 1, 1}, {"ArrayClear", 1, 0}, {"Table", 1, 1}, {"GTable", 1, 1},
    {"TableCopy", 2, 0}, {"TableCount", 1, 1}, {"TableSet", 3, 0}, {"TableGet", 2, 1},
    // 90
    {"TableExists", 2, 1}, {"TableClear", 1, 0}, {"TableKey", 2, 1}, {"TableValue", 2, 1}, {"IsArray", 1, 1}, {"IsTable", 1, 1},
    {"IsNumber", 1, 1}, {"IsInt", 1, 1}, {"IsFloat", 1, 1}, {"IsToken", 1, 1},
    // 100
    {"GetTokenLength", 1, 1}, {"GetRandomMax", 0, 1}, {"GetRandomFloat", 0, 1}, {"GetCurrentSnapshot", 0, 1},
    {"PlayMetaSoundIgnoreMute", 1, 0}, {"GetDefaultInstrumentPulse", 0, 1}, {"GetInstrumentBpm", 0, 1},
    {"EnableDspPreset", 2, 0}, {"DisableDspPreset", 1, 0}, {"SetDspPresetParam", 4, 0},
    // 110
    {"SetCategoryPitchScale", 3, 0}, {"GetScriptId", 0, 1}, {"GetTime", 0, 1}, {"CacheMetaSound", 1, 0},
    {"UnCacheMetaSound", 1, 0}, {"SetMetaSoundOptionLoopCue", 3, 0}, {"CancelLoopingMetaSound", 1, 0}, {"PlayAsMusic", 2, 0},
    {"HandlerExists", 1, 1}, {"ClearMemoryPool", 1, 0},
    // 120
    {"RegisterMemoryPool", 2, 0}, {"SetCategoryMemoryPool", 2, 0}, {"ExternalMusicPlaylistExists", 1, 1},
    {"GetActiveMetaSoundCount", 1, 1}, {"SkipMusic", 0, 0}, {"ResetMusicIterate", 0, 0}, {"MathDbToRatio", 1, 1},
    {"MathRatioToDb", 1, 1}, {"MathPitchToRatio", 1, 1}, {"MathRatioToFreq", 1, 1},
    // 130
    {"MathRatioToPitch", 1, 1}, {"MathMax", 2, 1}, {"MathMin", 2, 1}, {"MathClamp", 3, 1}, {"MathEquals", 3, 1},
    {"MathInterp", 3, 1}, {"AuditionMusic", 2, 0}, {"CreateGlobalArray", 0, 1}, {"CreateGlobalTable", 0, 1},
    {"GetGlobalTable", 0, 1},
    // 140
    {"CreateScriptArray", 0, 1}, {"CreateScriptTable", 0, 1}, {"GetScriptTable", 0, 1},
};

constexpr int kDeepest = 48;   ///< nested blocks in the text; deeper code reads as "Go to"

int letters_of(uint64_t word) {
    int n = 0;
    for (int i = 0; i < 12; ++i)
        if ((word >> (5 * i)) & 0x1F) n = i + 1;
    return n;
}

std::string number_text(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.6g", static_cast<double>(v));
    return b;
}

bool is_jump(SoundOp op) { return op == SoundOp::JumpIfNot || op == SoundOp::JumpIf || op == SoundOp::Jump; }

/// The index of the instruction at byte @p at, or -1. The ops are in the order of their bytes.
int op_at(const std::vector<SoundCodeOp>& ops, uint32_t at) {
    auto it = std::lower_bound(ops.begin(), ops.end(), at, [](const SoundCodeOp& o, uint32_t a) { return o.at < a; });
    return it != ops.end() && it->at == at ? static_cast<int>(it - ops.begin()) : -1;
}

} // namespace

const SoundBuiltin* sound_builtin(unsigned id) { return id < std::size(kBuiltins) ? &kBuiltins[id] : nullptr; }
size_t sound_builtin_count() { return std::size(kBuiltins); }

uint64_t join_sound_words(uint64_t a, uint64_t b) {
    uint64_t out = a & 0x0FFFFFFFFFFFFFFFull;
    const int at = letters_of(a), n = letters_of(b);
    for (int i = 0; i < n && at + i < 12; ++i) out |= ((b >> (5 * i)) & 0x1F) << (5 * (at + i));
    return out | (std::min<uint64_t>((a >> 60) + (b >> 60), 15) << 60);
}

uint64_t number_sound_word(uint64_t word, int add) {
    const int n = std::clamp(static_cast<int>(word >> 60) + std::clamp(add, -15, 15), 0, 15);
    return (word & 0x0FFFFFFFFFFFFFFFull) | (static_cast<uint64_t>(n) << 60);
}

SoundCode decode_sound_code(const uint8_t* data, size_t size) {
    SoundCode out;
    char b[96];
    size_t at = 0;
    while (at < size) {
        const uint8_t op = data[at];
        if (op >= kSoundOpCount) {
            std::snprintf(b, sizeof b, "unknown instruction %02X at byte %zu", op, at);
            out.error = b;
            return out;
        }
        if (kOpSize[op] > size - at) {
            std::snprintf(b, sizeof b, "the code ends inside the instruction at byte %zu", at);
            out.error = b;
            return out;
        }
        SoundCodeOp o;
        o.at = static_cast<uint32_t>(at);
        o.op = static_cast<SoundOp>(op);
        const uint8_t* p = data + at + 1;
        switch (kOpSize[op]) {
        case 2: o.arg = p[0]; break;
        case 3: o.arg = static_cast<uint16_t>(p[0] | (p[1] << 8)); break;
        case 6: o.type = p[0]; std::memcpy(&o.number, p + 1, 4); break;
        case 10: o.type = p[0]; std::memcpy(&o.word, p + 1, 8); break;
        default: break;
        }
        // The size goes by the opcode, the meaning by the type byte. They always agree in
        // the archive; a constant where they do not is no constant this file can read.
        if ((o.op == SoundOp::PushNumber && o.type != 1) || (o.op == SoundOp::PushWord && o.type != 2)) {
            std::snprintf(b, sizeof b, "unknown kind of constant %02X at byte %zu", o.type, at);
            out.error = b;
            return out;
        }
        if (o.op == SoundOp::Call && !sound_builtin(o.arg)) {
            std::snprintf(b, sizeof b, "unknown function %u at byte %zu", static_cast<unsigned>(o.arg), at);
            out.error = b;
            return out;
        }
        out.ops.push_back(o);
        at += kOpSize[op];
    }
    for (const SoundCodeOp& o : out.ops)
        if (is_jump(o.op) && op_at(out.ops, o.arg) < 0) {
            std::snprintf(b, sizeof b, "the jump at byte %u goes to no instruction", static_cast<unsigned>(o.at));
            out.error = b;
            return out;
        }
    out.ok = true;
    return out;
}

std::vector<std::string> sound_code_listing(const SoundCode& code) {
    static constexpr const char* kNames[kSoundOpCount] = {"end", "load", "store", "push", "push", "pop", "add", "subtract",
                                                          "multiply", "divide", "less", "equal", "not equal", "and", "or",
                                                          "jump if not", "jump if", "jump", "call", "modulo"};
    std::vector<std::string> out;
    out.reserve(code.ops.size() + 1);
    for (const SoundCodeOp& o : code.ops) {
        char at[16];
        std::snprintf(at, sizeof at, "%04u  ", static_cast<unsigned>(o.at));
        std::string s = std::string(at) + kNames[static_cast<size_t>(o.op)];
        switch (o.op) {
        case SoundOp::Load:
        case SoundOp::Store: s += " value " + std::to_string(o.arg + 1); break;
        case SoundOp::PushNumber: s += " " + number_text(o.number); break;
        case SoundOp::PushWord: s += " \"" + script_token_label(o.word) + "\""; break;
        case SoundOp::JumpIfNot:
        case SoundOp::JumpIf:
        case SoundOp::Jump:
            std::snprintf(at, sizeof at, " to %04u", static_cast<unsigned>(o.arg));
            s += at;
            break;
        case SoundOp::Call: s += std::string(" ") + sound_builtin(o.arg)->name; break;
        default: break;
        }
        out.push_back(std::move(s));
    }
    if (!code.ok && !code.error.empty()) out.push_back("(stopped: " + code.error + ")");
    return out;
}

// -------------------------------------------------------------- plain lines --

namespace {

/// A value on the stack, as text. `rank` is how loosely it binds: 0 a single thing,
/// 1 times, 2 plus, 3 a comparison, 4 and, 5 or.
struct Expr {
    std::string text;
    int rank = 0;
    enum Kind : uint8_t { Other, Number, Word } kind = Other;
    float number = 0.0f;
    uint64_t word = 0;
    std::string no;         ///< the text of its opposite, where it has a good one
    std::string property;   ///< the property it was read from
    bool truth = false;     ///< a local that holds yes or no
    bool effect = false;    ///< it does something, so it is kept when nobody uses it
};

Expr number_expr(float v) {
    Expr e;
    e.kind = Expr::Number;
    e.number = v;
    e.text = number_text(v);
    return e;
}
Expr word_expr(uint64_t w) {
    Expr e;
    e.kind = Expr::Word;
    e.word = w;
    e.text = "\"" + script_token_label(w) + "\"";
    return e;
}
std::string inside(const Expr& e, int rank) { return e.rank > rank ? "(" + e.text + ")" : e.text; }
/// A name to play or run: bare when it is one known word.
std::string name_of(const Expr& e) { return e.kind == Expr::Word ? script_token_label(e.word) : e.text; }

class TextWriter {
public:
    explicit TextWriter(const SoundCode& code) : ops_(code.ops) {
        tail_ = ops_.size();
        while (tail_ > 0 && ops_[tail_ - 1].op == SoundOp::End) --tail_;
    }
    SoundCodeText write() {
        block(0, ops_.size(), 0, -1, -1);
        return std::move(out_);
    }

private:
    void line(int depth, std::string text) { out_.lines.push_back({depth, std::move(text)}); }

    Expr take() {
        if (stack_.empty()) {
            Expr e;
            e.text = "a value given by the caller";
            return e;
        }
        Expr e = std::move(stack_.back());
        stack_.pop_back();
        return e;
    }

    std::string local(unsigned n) const { return names_[n & 0xFF].empty() ? "value " + std::to_string(n + 1) : names_[n & 0xFF]; }

    void binary(SoundOp op) {
        const Expr b = take(), a = take();
        Expr e;
        e.effect = a.effect || b.effect;
        auto put = [&](const char* sign, int rank) {
            e.text = inside(a, rank) + sign + (b.rank == rank && (op == SoundOp::Subtract || op == SoundOp::Divide || op == SoundOp::Modulo) ? "(" + b.text + ")" : inside(b, rank));
            e.rank = rank;
        };
        switch (op) {
        case SoundOp::Add:
            if (a.kind == Expr::Word && b.kind == Expr::Word) { stack_.push_back(word_expr(join_sound_words(a.word, b.word))); return; }
            if (a.kind == Expr::Number && b.kind == Expr::Number) { stack_.push_back(number_expr(a.number + b.number)); return; }
            put(" + ", 2);
            break;
        case SoundOp::Subtract:
            if (a.kind == Expr::Number && b.kind == Expr::Number) { stack_.push_back(number_expr(a.number - b.number)); return; }
            put(" - ", 2);
            break;
        case SoundOp::Multiply: put(" x ", 1); break;
        case SoundOp::Divide: put(" / ", 1); break;
        case SoundOp::Modulo: put(" mod ", 1); break;
        case SoundOp::Less:
            put(" is less than ", 3);
            e.no = inside(a, 3) + " is at least " + inside(b, 3);
            break;
        case SoundOp::Equal:
        case SoundOp::NotEqual: {
            const bool equal = op == SoundOp::Equal;
            const std::string left = inside(a, 2);
            // "X exists is 0" reads badly: a yes / no value against 0 is its opposite.
            if (b.kind == Expr::Number && b.number == 0.0f && !a.no.empty()) {
                e.text = equal ? a.no : a.text;
                e.no = equal ? a.text : a.no;
                e.rank = a.rank;
                break;
            }
            const bool empty = b.kind == Expr::Word && b.word == 0;
            const std::string yes = left + (empty ? " is empty" : " is " + inside(b, 2));
            const std::string no = left + (empty ? " is not empty" : " is not " + inside(b, 2));
            e.text = equal ? yes : no;
            e.no = equal ? no : yes;
            e.rank = 3;
            break;
        }
        case SoundOp::And: put(" and ", 4); break;
        case SoundOp::Or: put(" or ", 5); break;
        default: break;
        }
        stack_.push_back(std::move(e));
    }

    void call(unsigned id, int depth) {
        const SoundBuiltin& f = *sound_builtin(id);
        std::vector<Expr> a;
        for (int i = 0; i < f.args; ++i) a.push_back(take());   // the first argument is on top
        std::string plain = std::string(f.name) + "(";
        for (size_t i = 0; i < a.size(); ++i) plain += (i ? ", " : "") + a[i].text;
        plain += ")";
        const std::string n = a.empty() ? std::string() : name_of(a[0]);
        if (f.results == 0) {
            auto after = [&](const Expr& d) { return d.kind == Expr::Number && d.number <= 0.0f ? std::string() : " after " + d.text + " s"; };
            switch (id) {
            case 0: line(depth, "Run " + n); break;
            case 1:
            case 104: line(depth, "Play " + n); break;
            case 2: line(depth, "Start " + n + after(a[1])); break;
            case 5: line(depth, "Set the game's " + n + " to " + a[1].text); break;
            case 6: line(depth, "Set " + n + " to " + a[1].text); break;
            case 8: line(depth, "Stop all its sounds"); break;
            case 9: line(depth, "Stop " + n); break;
            case 18: {
                std::string s = "Play " + n;
                auto more = [&](size_t i, const char* before, const char* unit) {
                    if (a[i].kind != Expr::Number || a[i].number != 0.0f) s += before + a[i].text + unit;
                };
                more(1, ", volume ", " dB");
                more(2, ", pitch ", " semitones");
                more(3, ", low-pass ", "");
                more(4, ", from ", " s");
                line(depth, s);
                break;
            }
            case 21: line(depth, "Drop what is waiting to start"); break;
            case 23: line(depth, "Run " + n + " here or in a script it uses"); break;
            case 25: line(depth, "Hand over " + a[0].text); break;
            case 42: line(depth, "Start " + n + " in the main script" + after(a[1])); break;
            default: line(depth, plain); break;
            }
            return;
        }
        Expr e;
        e.text = plain;
        auto yes_no = [&](const std::string& what, const char* yes, const char* no) {
            e.text = what + yes;
            e.no = what + no;
            e.rank = 3;
        };
        switch (id) {
        case 3: e.text = "the game's " + n; break;
        case 4: e.text = n; e.property = a[0].kind == Expr::Word ? n : std::string(); break;
        case 7: {
            static constexpr const char* kSpread[] = {"", ", mostly low", ", mostly near the middle", ", mostly high", ", mostly near the ends"};
            e.text = "random " + inside(a[0], 0) + " to " + inside(a[1], 0);
            if (a[2].kind != Expr::Number) e.text += ", spread " + inside(a[2], 0);
            else if (a[2].number >= 1.0f && a[2].number < 5.0f) e.text += kSpread[static_cast<int>(a[2].number)];
            e.rank = 2;
            break;
        }
        case 12: yes_no("sound " + inside(a[0], 2), " exists", " does not exist"); break;
        case 13: yes_no(inside(a[0], 2), " is playing", " is not playing"); break;
        case 22: yes_no(inside(a[0], 2), " can be heard", " cannot be heard"); break;
        case 24: e.text = "the value handed over"; e.effect = true; break;
        case 34: e.text = "the model's size"; break;
        case 39: yes_no("this", " is the sound tool", " is not the sound tool"); break;
        case 43: e.text = "the map's number"; break;
        case 49: yes_no("the game's " + inside(a[0], 2), " is set", " is not set"); break;
        case 50: yes_no(inside(a[0], 2), " is set", " is not set"); break;
        case 82: e.effect = true; break;
        case 102: e.text = "random 0 to 1"; e.rank = 2; break;
        case 118: yes_no("handler " + inside(a[0], 2), " exists", " does not exist"); break;
        default: break;
        }
        stack_.push_back(std::move(e));
    }

    static std::string condition(const Expr& e, bool yes) {
        if (e.truth) return e.text + (yes ? " is true" : " is false");
        if (yes) return e.rank >= 3 ? e.text : e.text + " is not 0";
        if (!e.no.empty()) return e.no;
        return e.rank >= 3 ? "not (" + e.text + ")" : e.text + " is 0";
    }

    /// The text of the instructions [from, to). @p loopTop and @p loopEnd: where the loop
    /// around it starts and what follows it, -1 = no loop.
    void block(size_t from, size_t to, int depth, int loopTop, int loopEnd) {
        size_t start = from;   // where the statement being read began
        for (size_t i = from; i < to; ++i) {
            const SoundCodeOp& o = ops_[i];
            if (stack_.empty()) start = i;
            switch (o.op) {
            case SoundOp::End:
                stack_.clear();
                if (i + 1 < tail_) {
                    const bool leaves = ops_[i + 1].op == SoundOp::Jump && op_at(ops_, ops_[i + 1].arg) >= static_cast<int>(tail_);
                    if (!leaves) line(depth, "Stop here");
                }
                break;
            case SoundOp::Load: {
                Expr e;
                e.text = local(o.arg);
                e.truth = truth_[o.arg & 0xFF];
                stack_.push_back(std::move(e));
                break;
            }
            case SoundOp::Store: {
                Expr e = take();
                std::string& name = names_[o.arg & 0xFF];
                if (!e.property.empty()) {
                    name = e.property;
                    line(depth, "Look up " + e.property);
                } else {
                    line(depth, local(o.arg) + " = " + e.text);
                }
                truth_[o.arg & 0xFF] = e.rank >= 3 || e.truth;
                Expr v;
                v.text = local(o.arg);
                if (e.kind != Expr::Other) v = e;   // a constant stays one
                stack_.push_back(std::move(v));
                break;
            }
            case SoundOp::PushNumber: stack_.push_back(number_expr(o.number)); break;
            case SoundOp::PushWord: stack_.push_back(word_expr(o.word)); break;
            case SoundOp::Pop: {
                const Expr e = take();
                if (e.effect) line(depth, e.text);
                break;
            }
            case SoundOp::Call: call(o.arg, depth); break;
            case SoundOp::Jump: {
                const int t = op_at(ops_, o.arg);
                if (t < 0 || t == static_cast<int>(i) + 1 || t == static_cast<int>(to)) break;
                if (t == loopEnd) line(depth, "Leave the loop");
                else if (t == loopTop) line(depth, "Back to the top of the loop");
                else if (t >= static_cast<int>(tail_)) line(depth, "Stop here");
                else go_to(depth, "", o.arg);
                break;
            }
            case SoundOp::JumpIfNot:
            case SoundOp::JumpIf: {
                const Expr c = take();
                const bool yes = o.op == SoundOp::JumpIfNot;   // the code that follows runs when the condition holds
                const int t = op_at(ops_, o.arg);
                if (t <= static_cast<int>(i) || t > static_cast<int>(to) || depth >= kDeepest) {
                    if (t == loopEnd && t > 0) {
                        line(depth, "If " + condition(c, !yes) + ":");
                        line(depth + 1, "Leave the loop");
                    } else {
                        go_to(depth, "If " + condition(c, !yes) + ": ", o.arg);
                    }
                    break;
                }
                const size_t then = i + 1, target = static_cast<size_t>(t);
                const SoundCodeOp& last = ops_[target - 1];
                const int back = target > then && last.op == SoundOp::Jump ? op_at(ops_, last.arg) : -1;
                if (back >= 0 && back == static_cast<int>(start)) {
                    line(depth, "Repeat while " + condition(c, yes) + ":");
                    block(then, target - 1, depth + 1, static_cast<int>(start), t);
                    i = target - 1;
                    break;
                }
                size_t thenEnd = target, elseEnd = target;
                if (back >= t && back <= static_cast<int>(to)) {
                    thenEnd = target - 1;
                    elseEnd = static_cast<size_t>(back);
                }
                line(depth, "If " + condition(c, yes) + ":");
                const size_t body = out_.lines.size();
                block(then, thenEnd, depth + 1, loopTop, loopEnd);
                if (out_.lines.size() == body) line(depth + 1, "Do nothing");
                if (elseEnd > target) otherwise(target, elseEnd, depth, loopTop, loopEnd);
                i = std::max(target, elseEnd) - 1;
                break;
            }
            default: binary(o.op); break;
            }
        }
    }

    void otherwise(size_t from, size_t to, int depth, int loopTop, int loopEnd) {
        const size_t head = out_.lines.size();
        line(depth, "Otherwise:");
        block(from, to, depth + 1, loopTop, loopEnd);
        std::vector<SoundCodeLine>& l = out_.lines;
        if (l.size() == head + 1) {   // nothing in it
            l.pop_back();
            return;
        }
        // One "If" alone in it reads as "Otherwise, if" on the same level.
        if (l[head + 1].text.compare(0, 3, "If ") != 0) return;
        for (size_t k = head + 2; k < l.size(); ++k)
            if (l[k].depth == depth + 1 && l[k].text.compare(0, 9, "Otherwise") != 0) return;
        l.erase(l.begin() + static_cast<std::ptrdiff_t>(head));
        for (size_t k = head; k < l.size(); ++k) --l[k].depth;
        l[head].text = "Otherwise, if " + l[head].text.substr(3);
    }

    void go_to(int depth, const std::string& before, uint32_t at) {
        out_.structured = false;
        line(depth, before + (before.empty() ? "Go to byte " : "go to byte ") + std::to_string(at));
    }

    const std::vector<SoundCodeOp>& ops_;
    size_t tail_ = 0;   ///< from here on there are only "end" instructions
    std::vector<Expr> stack_;
    std::string names_[256];
    bool truth_[256] = {};
    SoundCodeText out_;
};

} // namespace

SoundCodeText sound_code_text(const SoundCode& code) {
    SoundCodeText out;
    if (!code.ops.empty()) out = TextWriter(code).write();
    if (!code.ok && !code.error.empty()) out.lines.push_back({0, "(The rest could not be read: " + code.error + ")"});
    return out;
}

// --------------------------------------------------------------- the words ----

namespace {

/// The values one place can hold. A number that is not known counts as every number a
/// word can carry, 0 to 15.
struct Held {
    std::vector<uint64_t> words;
    bool number = false;   ///< it can be a number that is not known
    std::vector<int> numbers;
};
constexpr size_t kHeldMost = 256;    ///< of one place
constexpr size_t kWordsMost = 8192;   ///< of a whole program

template <class T>
bool add_value(std::vector<T>& to, T v) {
    if (to.size() >= kHeldMost) return false;
    auto it = std::lower_bound(to.begin(), to.end(), v);
    if (it != to.end() && *it == v) return false;
    to.insert(it, v);
    return true;
}

} // namespace

std::vector<uint64_t> sound_code_words(const SoundCode& code) {
    std::vector<uint64_t> out;
    std::unordered_set<uint64_t> have;
    const auto found = [&](uint64_t w) {
        if (w && out.size() < kWordsMost && have.insert(w).second) out.push_back(w);
    };
    Held locals[256];
    // The order of the instructions stands in for the order they run in: a value is only
    // ever on the stack inside one statement, and the locals gather all they were given.
    // The passes repeat until no local gains a value.
    for (int pass = 0; pass < 6; ++pass) {
        bool grew = false;
        std::vector<Held> stack;
        auto take = [&] {
            if (stack.empty()) return Held{};
            Held h = std::move(stack.back());
            stack.pop_back();
            return h;
        };
        for (const SoundCodeOp& o : code.ops) {
            switch (o.op) {
            case SoundOp::PushWord: {
                Held h;
                h.words.push_back(o.word);
                found(o.word);
                stack.push_back(std::move(h));
                break;
            }
            case SoundOp::PushNumber: {
                Held h;
                if (std::isfinite(o.number) && std::fabs(o.number) <= 15.0f) h.numbers.push_back(static_cast<int>(o.number));
                else h.number = true;
                stack.push_back(std::move(h));
                break;
            }
            case SoundOp::Load: stack.push_back(locals[o.arg & 0xFF]); break;
            case SoundOp::Store: {
                if (stack.empty()) break;
                Held& l = locals[o.arg & 0xFF];
                for (uint64_t w : stack.back().words) grew |= add_value(l.words, w);
                for (int n : stack.back().numbers) grew |= add_value(l.numbers, n);
                if (stack.back().number && !l.number) l.number = grew = true;
                break;
            }
            case SoundOp::Pop: take(); break;
            case SoundOp::Add: {
                const Held b = take(), a = take();
                Held h;
                for (uint64_t x : a.words) {
                    for (uint64_t y : b.words) {
                        const uint64_t j = join_sound_words(x, y);
                        add_value(h.words, j);
                        found(j);
                    }
                    auto numbered = [&](int n) {
                        const uint64_t j = number_sound_word(x, n);
                        add_value(h.words, j);
                        found(j);
                    };
                    for (int n : b.numbers) numbered(n);
                    if (b.number)
                        for (int n = 0; n < 16; ++n) numbered(n);
                }
                h.number = a.number || b.number || !a.numbers.empty() || !b.numbers.empty();
                stack.push_back(std::move(h));
                break;
            }
            case SoundOp::Subtract:
            case SoundOp::Multiply:
            case SoundOp::Divide:
            case SoundOp::Modulo:
            case SoundOp::Less:
            case SoundOp::Equal:
            case SoundOp::NotEqual:
            case SoundOp::And:
            case SoundOp::Or: {
                take();
                take();
                Held h;
                h.number = true;
                stack.push_back(std::move(h));
                break;
            }
            case SoundOp::Call: {
                const SoundBuiltin& f = *sound_builtin(o.arg);
                for (int i = 0; i < f.args; ++i) take();
                if (f.results) {
                    Held h;
                    h.number = true;
                    stack.push_back(std::move(h));
                }
                break;
            }
            case SoundOp::JumpIfNot:
            case SoundOp::JumpIf: take(); break;
            case SoundOp::End:
            case SoundOp::Jump: stack.clear(); break;
            }
        }
        if (!grew) break;
    }
    return out;
}

} // namespace castlemist::extract
