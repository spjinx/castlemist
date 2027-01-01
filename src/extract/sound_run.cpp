/// @file
/// @brief Runs the handlers of a sound script (castlemist/extract/sound_code.h) the way
///        the game's own machine does, with limits.
/// @ingroup extract

#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/sound_code.h"
#include "castlemist/media/sound_deck.h"
#include "castlemist/native/gw2model_types.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <set>

namespace castlemist::extract {

namespace {

// The game's own limits.
constexpr int kStepsMost = 9999;       ///< of one handler
constexpr size_t kStackBytes = 0x200;
constexpr size_t kLocals = 256;        ///< shared by the handlers that run inside each other
constexpr int kNestMost = 20;
// Limits of this file: the game spreads its work over time, a run here is over at once.
constexpr int kAllStepsMost = 200000;
constexpr size_t kPlaysMost = 64, kStartedMost = 1024, kCuesMost = 256, kDucksMost = 512;
constexpr size_t kMusicMost = 64;
constexpr int kScriptsDeep = 16;       ///< scripts that use scripts
constexpr int kLooksMost = 100000;     ///< scripts looked into for a name
constexpr size_t kArraysMost = 64, kArrayMost = 4096;

struct Value {
    enum Kind : uint8_t { None, Number, Word, Array } kind = None;
    float number = 0.0f;
    uint64_t word = 0;
    int from = -1;   ///< the property it was read from: an index into the result's reads
    size_t bytes() const { return kind == None ? 1 : kind == Number ? 5 : 9; }
};
float finite(float v) { return std::isfinite(v) ? v : 0.0f; }
Value num(float v) {
    Value x;
    x.kind = Value::Number;
    x.number = finite(v);
    return x;
}
Value yes_no(bool v) { return num(v ? 1.0f : 0.0f); }
Value word(uint64_t v) {
    Value x;
    x.kind = Value::Word;
    x.word = v;
    return x;
}
/// A float as a whole number, without the undefined cast.
int whole(float v) { return static_cast<int>(std::clamp(finite(v), -1.0e6f, 1.0e6f)); }

class Machine {
public:
    Machine(const SoundRunSet& set, const SoundRunOptions& options)
        : set_(set), options_(options), random_(options.seed ? options.seed : 1u) {
        load(0, 0);
        for (const SoundRunSetting& s : options.properties) properties_[castlemist::model::tokenizeBoneName(s.name)] = value_of(s);
        for (const SoundRunSetting& s : options.globals) globals_[castlemist::model::tokenizeBoneName(s.name)] = value_of(s);
    }

    SoundRunResult cue(uint64_t name) {
        out_.found = fire(options_.script, name, 0);
        if (!out_.found && name) add_once(out_.missing, script_token_label(name));
        return finish();
    }
    SoundRunResult handler(int index) {
        if (set_.scripts.empty() || index < 0 || static_cast<size_t>(index) >= set_.scripts[0].code.size()) return finish();
        out_.found = true;
        run(0, index);
        return finish();
    }
    SoundRunResult start() {
        out_.found = !set_.scripts.empty();
        started_ = true;
        begin(0, 0);
        return finish();
    }

private:
    struct Cue {
        double time;
        int script;
        uint64_t name;
    };

    static Value value_of(const SoundRunSetting& s) {
        return s.word.empty() ? num(s.number) : word(castlemist::model::tokenizeBoneName(s.word));
    }
    static void add_once(std::vector<std::string>& to, const std::string& v) {
        if (to.size() < 64 && std::find(to.begin(), to.end(), v) == to.end()) to.push_back(v);
    }

    /// One table of properties for the script and all it uses; the script's own win.
    void load(size_t script, int deep) {
        if (script >= set_.scripts.size() || deep > kScriptsDeep || !loaded_.insert(script).second) return;
        const SoundRunScript& s = set_.scripts[script];
        for (int c : s.children) load(static_cast<size_t>(c), deep + 1);
        for (const SoundRunScript::Property& p : s.properties) properties_[p.name] = p.word ? word(p.word) : num(p.number);
    }

    SoundRunResult finish() {
        // The cues that wait, by time; those of one time in the order they came.
        while (!cues_.empty() && !stopped_) {
            auto next = std::min_element(cues_.begin(), cues_.end(), [](const Cue& a, const Cue& b) { return a.time < b.time; });
            const Cue c = *next;
            cues_.erase(next);
            if (c.time > static_cast<double>(finite(options_.maxSeconds))) {
                out_.cut = true;
                break;
            }
            now_ = c.time;
            if (!fire(c.script, c.name, 0)) add_once(out_.missing, script_token_label(c.name));
        }
        std::stable_sort(out_.plays.begin(), out_.plays.end(), [](const SoundRunPlay& a, const SoundRunPlay& b) { return a.delay < b.delay; });
        return std::move(out_);
    }

    void begin(int script, int deep) {
        const SoundRunScript* s = look(script, deep);
        if (!s || !begun_.insert(script).second) return;
        for (int c : s->children) begin(c, deep + 1);
        for (int h : s->firstHandlers) run(script, h);
        for (int i : s->firstSounds) {
            SoundRunPlay p;
            p.script = script;
            p.sound = i;
            for (const auto& [name, at] : s->sounds)
                if (at == i) p.name = name;
            play(p);
        }
    }
    /// The loops of @p script that were started and not stopped: those of @p name, 0 = all.
    template <class Fn> void loops_of(int script, uint64_t name, Fn&& fn) {
        SoundRunPlay p;
        if (name && !sound_in(script, name, p)) return;
        std::erase_if(out_.plays, [&](const SoundRunPlay& x) { return x.script == (name ? p.script : script) && (!name || x.sound == p.sound) && endless(x) && fn(); });
    }
    bool endless(const SoundRunPlay& p) const {
        const std::vector<bool>& e = set_.scripts[static_cast<size_t>(p.script)].endless;
        return p.sound >= 0 && static_cast<size_t>(p.sound) < e.size() && e[static_cast<size_t>(p.sound)];
    }

    /// The script @p i, or nullptr past the end, too deep, or when the run has looked at
    /// too many (scripts that use each other in circles).
    const SoundRunScript* look(int i, int deep) {
        if (i < 0 || static_cast<size_t>(i) >= set_.scripts.size() || deep > kScriptsDeep) return nullptr;
        if (++looks_ > kLooksMost) {
            out_.cut = stopped_ = true;
            return nullptr;
        }
        return &set_.scripts[static_cast<size_t>(i)];
    }

    /// A cue: the script's handler, its sound, then the same in the scripts it uses.
    bool fire(int script, uint64_t name, int deep) {
        const SoundRunScript* s = name ? look(script, deep) : nullptr;
        if (!s) return false;
        if (auto h = s->handlers.find(name); h != s->handlers.end()) {
            run(script, h->second);
            return true;
        }
        if (auto i = s->sounds.find(name); i != s->sounds.end()) {
            SoundRunPlay p;
            p.script = script;
            p.sound = i->second;
            p.name = name;
            play(p);
            return true;
        }
        return std::any_of(s->children.begin(), s->children.end(), [&](int c) { return fire(c, name, deep + 1); });
    }
    /// The sound @p name of the script or of one it uses.
    bool sound_in(int script, uint64_t name, SoundRunPlay& to, int deep = 0) {
        const SoundRunScript* s = name ? look(script, deep) : nullptr;
        if (!s) return false;
        if (auto i = s->sounds.find(name); i != s->sounds.end()) {
            to.script = script;
            to.sound = i->second;
            to.name = name;
            return true;
        }
        return std::any_of(s->children.begin(), s->children.end(), [&](int c) { return sound_in(c, name, to, deep + 1); });
    }
    bool handler_in(int script, uint64_t name, bool children, int& at, int& index, int deep = 0) {
        const SoundRunScript* s = name ? look(script, deep) : nullptr;
        if (!s) return false;
        if (auto h = s->handlers.find(name); h != s->handlers.end()) {
            at = script;
            index = h->second;
            return true;
        }
        return children && std::any_of(s->children.begin(), s->children.end(),
                                       [&](int c) { return handler_in(c, name, true, at, index, deep + 1); });
    }

    void play(SoundRunPlay p) {
        if (started_ && endless(p) && std::any_of(out_.plays.begin(), out_.plays.end(), [&](const SoundRunPlay& x) { return x.script == p.script && x.sound == p.sound; }))
            return;
        if (out_.plays.size() >= (started_ ? kStartedMost : kPlaysMost)) {
            out_.cut = stopped_ = true;
            return;
        }
        p.delay = static_cast<float>(now_);
        out_.plays.push_back(p);
    }
    void play_named(int script, uint64_t name, SoundRunPlay p = {}) {
        if (failed_ || !name) return;
        if (sound_in(script, name, p)) play(p);
        else add_once(out_.missing, script_token_label(name));
    }
    void queue(int script, uint64_t name, float delay) {
        if (failed_ || !name) return;
        if (cues_.size() >= kCuesMost) {
            out_.cut = true;
            return;
        }
        cues_.push_back({now_ + static_cast<double>(std::max(0.0f, finite(delay))), script, name});
    }

    void fail(const char* what) {
        if (out_.error.empty()) out_.error = what;
        failed_ = true;
    }
    void push(const Value& v) {
        if (failed_) return;
        if (stackBytes_ + v.bytes() > kStackBytes) return fail("it holds too many values at once");
        stackBytes_ += v.bytes();
        stack_.push_back(v);
    }
    Value pop() {
        if (stack_.empty()) {
            fail("it needs a value that another handler gives it");
            return {};
        }
        const Value v = stack_.back();
        stack_.pop_back();
        stackBytes_ -= v.bytes();
        return v;
    }
    float pop_number() {
        const Value v = pop();
        return v.kind == Value::Number ? v.number : 0.0f;
    }
    uint64_t pop_word() {
        const Value v = pop();
        return v.kind == Value::Word ? v.word : 0;
    }

    /// 0 to 1, the same row of numbers for the same seed (xorshift).
    float draw() {
        random_ ^= random_ << 13;
        random_ ^= random_ >> 17;
        random_ ^= random_ << 5;
        return static_cast<float>(static_cast<double>(random_) / 4294967296.0);
    }
    float draw(float lo, float hi, int spread) {
        return sound_draw(lo, hi, spread, [this] { return draw(); });
    }

    /// Notes that the program looked at a property it had not set itself.
    int read_of(uint64_t name, bool global) {
        if (failed_ || !name || (global ? globalsSet_ : propertiesSet_).count(name)) return -1;
        const std::string label = script_token_label(name);
        for (size_t i = 0; i < out_.reads.size(); ++i)
            if (out_.reads[i].name == label && out_.reads[i].global == global) return static_cast<int>(i);
        if (out_.reads.size() >= 64) return -1;
        out_.reads.push_back({label, global, {}, {}});
        return static_cast<int>(out_.reads.size() - 1);
    }
    Value property(uint64_t name, bool global) {
        const auto& table = global ? globals_ : properties_;
        const auto it = table.find(name);
        Value v = it == table.end() ? num(0.0f) : it->second;   // the game's answer for one that is not set
        v.from = read_of(name, global);
        return v;
    }
    void set_property(uint64_t name, Value v, bool global) {
        if (failed_ || !name) return;
        v.from = -1;
        auto& table = global ? globals_ : properties_;
        if (table.size() < 4096 || table.count(name)) table[name] = v;
        (global ? globalsSet_ : propertiesSet_).insert(name);
    }
    /// Notes what a property was compared with.
    void compared(const Value& a, const Value& b) {
        auto note = [&](const Value& read, const Value& with) {
            if (read.from < 0 || with.from >= 0) return;
            SoundRunRead& r = out_.reads[static_cast<size_t>(read.from)];
            if (with.kind == Value::Word && with.word) add_once(r.words, script_token_label(with.word));
            if (with.kind == Value::Number && r.numbers.size() < 32 &&
                std::find(r.numbers.begin(), r.numbers.end(), with.number) == r.numbers.end())
                r.numbers.push_back(with.number);
        };
        note(a, b);
        note(b, a);
    }

    // The game's tests: a value of no kind is "not zero" for a jump and "no" for and / or.
    static bool zero(const Value& v) { return v.kind == Value::Number ? v.number == 0.0f : v.kind == Value::Word && v.word == 0; }
    static bool yes(const Value& v) { return v.kind != Value::None && !zero(v); }
    // A number and a word share their bytes in the game, and it compares those. So a
    // property that is not set (the number 0) equals the empty word, and a word that is
    // set does not equal the number 0.
    static uint64_t bits(const Value& v) { return v.kind == Value::Number ? std::bit_cast<uint32_t>(v.number) : v.word; }
    static float as_number(const Value& v) {
        return v.kind == Value::Number ? v.number : std::bit_cast<float>(static_cast<uint32_t>(v.word));
    }
    /// Equal, as the kind of the right one has it.
    static bool same(const Value& a, const Value& b) {
        if (b.kind == Value::Number) return as_number(a) == b.number;
        return b.kind != Value::None && bits(a) == bits(b);
    }

    void binary(SoundOp op) {
        const Value b = pop(), a = pop();
        if (failed_) return;
        const float x = a.kind == Value::Number ? a.number : 0.0f, y = b.kind == Value::Number ? b.number : 0.0f;
        switch (op) {
        case SoundOp::Add:
            if (a.kind == Value::Word && b.kind == Value::Word) push(word(join_sound_words(a.word, b.word)));
            else if (a.kind == Value::Word && b.kind == Value::Number) push(word(number_sound_word(a.word, whole(y))));
            else push(num(x + y));
            break;
        case SoundOp::Subtract:
            if (a.kind == Value::Word && b.kind == Value::Number) push(word(number_sound_word(a.word, -whole(y))));
            else push(num(x - y));
            break;
        case SoundOp::Multiply: push(num(x * y)); break;
        case SoundOp::Divide: push(num(y == 0.0f ? x : x / y)); break;
        case SoundOp::Modulo: push(num(whole(y) == 0 ? x : static_cast<float>(whole(x) % whole(y)))); break;
        case SoundOp::Less:
            compared(a, b);
            push(yes_no(a.kind == Value::Number && x < as_number(b)));
            break;
        case SoundOp::Equal:
            compared(a, b);
            push(yes_no(same(a, b)));
            break;
        case SoundOp::NotEqual:
            compared(a, b);
            push(yes_no(b.kind != Value::None && !same(a, b)));
            break;
        case SoundOp::And: push(yes_no(yes(a) && yes(b))); break;
        case SoundOp::Or: push(yes_no(yes(a) || yes(b))); break;
        default: break;
        }
    }

    std::vector<Value>* array_of(const Value& v) {
        return v.kind == Value::Array && v.word < arrays_.size() ? &arrays_[static_cast<size_t>(v.word)].values : nullptr;
    }
    /// The array of that name, made when it is first asked for: one table for the script,
    /// one for the whole game (@p script -1).
    Value named_array(uint64_t name, int script) {
        size_t i = 0;
        while (i < arrays_.size() && (arrays_[i].name != name || arrays_[i].script != script)) ++i;
        if (i == arrays_.size()) {
            if (arrays_.size() >= kArraysMost) return num(0.0f);
            arrays_.push_back({name, script, {}});
        }
        Value v;
        v.kind = Value::Array;
        v.word = i;
        return v;
    }

    // The functions by their number in the game's table. The first argument is on top.
    void call(unsigned id, int script) {
        const SoundBuiltin& f = *sound_builtin(id);
        int at = 0, index = 0;
        SoundRunPlay p;
        switch (id) {
        case 0:      // PlayHandler: this script's own
        case 23: {   // CallHandler: also those of the scripts it uses
            const uint64_t name = pop_word();
            if (failed_) return;
            if (handler_in(script, name, id == 23, at, index)) run(at, index);
            else add_once(out_.missing, script_token_label(name));
            return;
        }
        case 1:     // PlayMetaSound
        case 104:   // PlayMetaSoundIgnoreMute
            play_named(script, pop_word());
            return;
        case 2:      // SetCue
        case 42: {   // SetParentCue: at the script on top
            const uint64_t name = pop_word();
            const float delay = pop_number();
            queue(id == 42 ? 0 : script, name, delay);
            return;
        }
        case 3: push(property(pop_word(), true)); return;    // GetGlobalProperty
        case 4: push(property(pop_word(), false)); return;   // GetScriptProperty
        case 5:      // SetGlobalProperty
        case 6: {    // SetScriptProperty
            const uint64_t name = pop_word();
            set_property(name, pop(), id == 5);
            return;
        }
        case 7: {   // GetRandom
            const float lo = pop_number(), hi = pop_number();
            const int spread = whole(pop_number());
            push(num(draw(lo, hi, spread >= 0 && spread < 5 ? spread : 0)));
            return;
        }
        case 8:                  // StopAll. A cue's run lists what starts, not what ends
            if (started_ && !failed_) loops_of(script, 0, [] { return true; });
            return;
        case 9: {                // StopMetaSound
            const uint64_t name = pop_word();
            if (started_ && !failed_ && name) loops_of(script, name, [] { return true; });
            return;
        }
        case 12: push(yes_no(sound_in(script, pop_word(), p))); return;   // MetaSoundExists
        case 13: {               // IsMetaSoundPlaying: nothing sounds yet, but a loop of a started script
            const uint64_t name = pop_word();
            bool playing = false;
            if (started_ && !failed_ && name) loops_of(script, name, [&] { playing = true; return false; });
            push(yes_no(playing));
            return;
        }
        case 22:                 // IsMetaSoundAudible
            pop();
            push(num(0.0f));
            return;
        case 14: {   // PlayMusic
            const uint64_t list = pop_word();
            const float rank = pop_number();
            if (!failed_ && list && out_.music.size() < kMusicMost)
                out_.music.push_back({list, static_cast<int>(std::clamp(rank, 0.0f, 4.0f)), false, static_cast<float>(now_)});
            return;
        }
        case 15:     // StopMusic, StopAllMusic
        case 20:
            if (out_.music.size() < kMusicMost) out_.music.push_back({0, 0, id == 20, static_cast<float>(now_)});
            return;
        case 18: {   // PlayMetaSoundEx
            const uint64_t name = pop_word();
            p.volumeDb = pop_number();
            p.pitch = pop_number();
            p.lowPass = std::clamp(pop_number(), 0.0f, 1.0f);
            p.start = std::max(0.0f, pop_number());
            play_named(script, name, p);
            return;
        }
        case 21:   // StopScriptCues
            std::erase_if(cues_, [&](const Cue& c) { return c.script == script; });
            return;
        // PopValue, PushValue and four more are empty in the game: the value a handler
        // hands over simply stays on the stack.
        case 24: case 25: case 36: case 37: case 58: case 60: return;
        case 34: push(num(options_.modelScale)); return;   // GetModelScale
        case 39: push(num(0.0f)); return;                  // IsTool: always no in the game
        case 43:                                           // GetMapId: some map, none has the number 0
            needs(f);
            push(num(1.0f));
            return;
        case 44: {   // SetCategoryDistanceDuckEaseTime
            SoundRunEase e;
            e.kind = pop_word();
            e.in = pop_number();
            e.out = pop_number();
            if (!failed_ && e.kind && out_.eases.size() < kDucksMost) out_.eases.push_back(e);
            return;
        }
        case 45: {   // SetCategoryDistanceDuck
            SoundRunDuck d;
            d.kind = pop_word();
            d.near_m = pop_number();
            d.far_m = pop_number();
            d.near_db = pop_number();
            d.far_db = pop_number();
            if (!failed_ && d.kind && out_.ducks.size() < kDucksMost) out_.ducks.push_back(d);
            return;
        }
        case 49: push(yes_no(globals_.count(pop_word()) != 0)); return;   // DoesGlobalPropertyExist
        case 50: {                                                        // DoesScriptPropertyExist
            const uint64_t name = pop_word();
            read_of(name, false);
            push(yes_no(properties_.count(name) != 0));
            return;
        }
        case 75: push(named_array(pop_word(), script)); return;   // Array
        case 76: push(named_array(pop_word(), -1)); return;       // GArray
        case 78: {                                                // ArrayCount
            const std::vector<Value>* a = array_of(pop());
            push(num(a ? static_cast<float>(a->size()) : 0.0f));
            return;
        }
        case 79: {   // ArrayAdd
            std::vector<Value>* a = array_of(pop());
            Value v = pop();
            v.from = -1;
            if (a && !failed_ && a->size() < kArrayMost) a->push_back(v);
            return;
        }
        case 80:     // ArrayGet
        case 81: {   // ArraySet
            std::vector<Value>* a = array_of(pop());
            const float place = pop_number();
            const bool in = a && place >= 0.0f && place < static_cast<float>(a->size());
            if (id == 80) {
                push(in ? (*a)[static_cast<size_t>(place)] : num(0.0f));
                return;
            }
            Value v = pop();
            v.from = -1;
            if (in && !failed_ && place == std::floor(place)) (*a)[static_cast<size_t>(place)] = v;
            return;
        }
        case 82: {   // ArrayPop
            std::vector<Value>* a = array_of(pop());
            Value v = num(0.0f);
            if (a && !a->empty()) {
                v = a->back();
                a->pop_back();
            }
            push(v);
            return;
        }
        case 83:   // ArrayClear
            if (std::vector<Value>* a = array_of(pop())) a->clear();
            return;
        case 94: push(yes_no(pop().kind == Value::Array)); return;    // IsArray
        case 96: push(yes_no(pop().kind == Value::Number)); return;   // IsNumber
        case 99: push(yes_no(pop().kind == Value::Word)); return;     // IsToken
        case 102: push(num(draw())); return;                          // GetRandomFloat
        case 112: push(num(static_cast<float>(now_))); return;        // GetTime
        case 118: push(yes_no(handler_in(script, pop_word(), true, at, index))); return;   // HandlerExists
        case 131:
        case 132: {   // MathMax, MathMin
            const float a = pop_number(), b = pop_number();
            push(num(id == 131 ? std::max(a, b) : std::min(a, b)));
            return;
        }
        case 133: {   // MathClamp: as the game does it, which keeps only the upper end
            const float a = pop_number(), b = pop_number(), c = pop_number();
            push(num(std::min(a, std::max(b, c))));
            return;
        }
        default: break;
        }
        // Tool output, music, volume groups and the like start no sound of a script. One
        // that answers something is noted, for its answer here is only 0.
        for (int i = 0; i < f.args; ++i) pop();
        if (f.results) {
            needs(f);
            push(num(0.0f));
        }
    }
    void needs(const SoundBuiltin& f) { add_once(out_.needsGame, f.name); }

    void run(int script, int index) {
        const SoundRunScript* s = look(script, 0);
        if (!s || index < 0 || static_cast<size_t>(index) >= s->code.size() || failed_ || stopped_) return;
        const SoundCode& code = s->code[static_cast<size_t>(index)];
        if (nest_ >= kNestMost) return fail("handlers run each other without end");
        const std::vector<SoundCodeOp>& ops = code.ops;
        size_t used = 0;
        for (const SoundCodeOp& o : ops)
            if (o.op == SoundOp::Load || o.op == SoundOp::Store) used = std::max<size_t>(used, o.arg + size_t{1});
        const size_t base = localsUsed_;
        ++nest_;
        if (!code.ok) fail("its code is damaged");
        else if (base + used > kLocals) fail("it holds too many values at once");
        else {
            localsUsed_ += used;
            std::fill(locals_.begin() + static_cast<std::ptrdiff_t>(base), locals_.begin() + static_cast<std::ptrdiff_t>(base + used), Value{});
            steps(ops, base, script);
        }
        --nest_;
        localsUsed_ = base;
        if (nest_ == 0) {   // the next cue starts afresh
            stack_.clear();
            stackBytes_ = 0;
            failed_ = false;
        }
    }

    void steps(const std::vector<SoundCodeOp>& ops, size_t base, int script) {
        size_t at = 0;
        for (int step = 0; at < ops.size() && !failed_ && !stopped_; ++step) {
            if (step >= kStepsMost) return fail("it runs without end");
            if (++allSteps_ > kAllStepsMost) {
                out_.cut = stopped_ = true;
                return;
            }
            const SoundCodeOp& o = ops[at++];
            switch (o.op) {
            case SoundOp::End: return;
            case SoundOp::Load: push(locals_[base + o.arg]); break;
            case SoundOp::Store:
                if (stack_.empty()) return fail("it needs a value that another handler gives it");
                locals_[base + o.arg] = stack_.back();
                break;
            case SoundOp::PushNumber: push(num(o.number)); break;
            case SoundOp::PushWord: push(word(o.word)); break;
            case SoundOp::Pop: pop(); break;
            case SoundOp::JumpIfNot:
            case SoundOp::JumpIf:
            case SoundOp::Jump:
                if (o.op == SoundOp::Jump || zero(pop()) == (o.op == SoundOp::JumpIfNot)) {
                    const auto to = std::lower_bound(ops.begin(), ops.end(), uint32_t{o.arg},
                                                     [](const SoundCodeOp& a, uint32_t byte) { return a.at < byte; });
                    at = static_cast<size_t>(to - ops.begin());
                }
                break;
            case SoundOp::Call: call(o.arg, script); break;
            default: binary(o.op); break;
            }
        }
    }

    struct NamedArray {
        uint64_t name;
        int script;
        std::vector<Value> values;
    };

    const SoundRunSet& set_;
    const SoundRunOptions& options_;
    uint32_t random_;
    std::unordered_map<uint64_t, Value> properties_, globals_;
    std::set<uint64_t> propertiesSet_, globalsSet_;   ///< what the programs wrote themselves
    std::set<size_t> loaded_;
    std::vector<Value> stack_;
    size_t stackBytes_ = 0;
    std::vector<Value> locals_ = std::vector<Value>(kLocals);
    size_t localsUsed_ = 0;
    std::vector<NamedArray> arrays_;
    std::vector<Cue> cues_;
    double now_ = 0.0;
    int nest_ = 0, allSteps_ = 0, looks_ = 0;
    bool failed_ = false, stopped_ = false;
    bool started_ = false;       ///< a whole script was started (run_sound_script)
    std::set<int> begun_;
    SoundRunResult out_;
};

SoundRunScript run_script(const SoundScriptView& view, uint32_t fileId) {
    SoundRunScript s;
    s.fileId = fileId;
    for (size_t i = 0; i < view.sounds.size(); ++i) {
        s.endless.push_back(view.sounds[i].loopMode == 1);
        s.music.push_back(view.sounds[i].categoryLabel == "music");
        if (view.sounds[i].flags & 1) s.firstSounds.push_back(static_cast<int>(i));
    }
    for (size_t i = 0; i < view.handlers.size(); ++i)
        if (view.handlers[i].flags & 1) s.firstHandlers.push_back(static_cast<int>(i));
    for (size_t i = 0; i < view.sounds.size(); ++i)
        if (view.sounds[i].name) s.sounds.emplace(view.sounds[i].name, static_cast<int>(i));
    s.code.reserve(view.handlers.size());
    for (size_t i = 0; i < view.handlers.size(); ++i) {
        s.code.push_back(decode_sound_code(view.handlers[i].code));
        if (view.handlers[i].name) s.handlers.emplace(view.handlers[i].name, static_cast<int>(i));
    }
    for (const ScriptProperty& p : view.properties) s.properties.push_back({p.name, p.tokenValue, p.floatValue});
    return s;
}

} // namespace

float sound_draw(float lo, float hi, int spread, const std::function<float()>& next) { return castlemist::snd::draw_between(lo, hi, spread, next); }

SoundRunSet sound_run_set(const SoundScriptView& own, const std::vector<std::pair<uint32_t, const SoundScriptView*>>& others) {
    SoundRunSet set;
    std::vector<const SoundScriptView*> views = {&own};
    set.scripts.push_back(run_script(own, 0));
    for (const auto& [id, view] : others) {
        if (!view) continue;
        views.push_back(view);
        set.scripts.push_back(run_script(*view, id));
    }
    for (size_t i = 0; i < views.size(); ++i)
        for (const ScriptReference& r : views[i]->references) {
            if (!r.fileId) continue;
            for (size_t k = 1; k < set.scripts.size(); ++k) {
                if (k == i || set.scripts[k].fileId != r.fileId) continue;
                set.scripts[i].children.push_back(static_cast<int>(k));
                if (set.scripts[k].name.empty()) set.scripts[k].name = r.label;
                break;
            }
        }
    return set;
}

SoundRunResult run_sound_cue(const SoundRunSet& set, uint64_t cue, const SoundRunOptions& options) { return Machine(set, options).cue(cue); }

SoundRunResult run_sound_cue(const SoundRunSet& set, const std::string& cue, const SoundRunOptions& options) {
    return run_sound_cue(set, castlemist::model::tokenizeBoneName(cue), options);
}

SoundRunResult run_sound_script(const SoundRunSet& set, const SoundRunOptions& options) { return Machine(set, options).start(); }

std::vector<SoundRunSetting> sound_run_hour(float hour) {
    const float h = std::isfinite(hour) ? std::clamp(hour, 0.0f, 24.0f) : 12.0f;
    auto is = [&](const char* name, bool v) { return SoundRunSetting{name, "", v ? 1.0f : 0.0f}; };
    const bool night = h >= 21 || h < 5, dawn = h >= 5 && h < 6, dusk = h >= 20 && h < 21;
    return {{"timeofday", "", h},
            {"periodofday", night ? "ngt" : dawn ? "dwn" : dusk ? "dsk" : h < 12 ? "mrn" : "aft", 0.0f},
            is("isdaylight", h >= 5.5f && h < 20.5f), is("isnight", night), is("isdawn", dawn), is("isdusk", dusk),
            is("isday", h >= 6 && h < 20)};
}

SoundRunResult run_sound_handler(const SoundRunSet& set, int handler, const SoundRunOptions& options) {
    return Machine(set, options).handler(handler);
}

} // namespace castlemist::extract
