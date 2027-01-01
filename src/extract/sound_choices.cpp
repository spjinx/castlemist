/// @file
/// @brief Which properties change what a handler plays (castlemist/extract/sound_code.h):
///        found by running it once for each value it knows.
/// @ingroup extract

#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/character_sound.h"
#include "castlemist/extract/sound_code.h"

#include <algorithm>

namespace castlemist::extract {

namespace {

/// The properties with a plain name, in the order they are offered, and the words the game
/// itself gives them. A word without a sure meaning is shown as it is.
struct Known {
    const char* property;
    const char* label;
    std::vector<std::pair<const char*, const char*>> words;
};
const std::vector<Known>& known_properties() {
    static const std::vector<Known> k = {
        {"terraintype",
         "Ground",
         {{"drt", ""}, {"grs", ""}, {"mud", ""}, {"snd", ""}, {"snw", ""}, {"rck", ""}, {"stn", ""}, {"wds", ""}, {"wdh", ""},
          {"mts", ""}, {"mth", ""}, {"lvs", ""}, {"wtr", ""}, {"wad", ""}, {"ice", ""}, {"con", ""},
          {"pud", ""}, {"crm", ""}, {"lav", ""}, {"jad", ""}, {"cla", ""}}},
        {"foottype", "Feet", {{"hd", ""}, {"pw", ""}, {"br", ""}, {"sf", ""}}},
        {"sizetype", "Size", {{"s", "Small"}, {"m", "Medium"}, {"l", "Large"}, {"h", ""}}},
        {"chartype", "Who", {{"localplayer", "You"}, {"player", "Another player"}, {"monster", "NPC"}}},
        {"race", "Race", {{"asura", ""}, {"charr", ""}, {"human", ""}, {"norn", ""}, {"sylvari", ""}}},
        {"sex", "Body", {{"male", ""}, {"female", ""}}},
        {"underwater", "Underwater", {}},
    };
    return k;
}

constexpr size_t kValuesMost = 40;   ///< of one property
constexpr int kRunsMost = 240;       ///< of one call

std::string upper_first(std::string v) {
    if (!v.empty() && v[0] >= 'a' && v[0] <= 'z') v[0] = static_cast<char>(v[0] - 'a' + 'A');
    return v;
}

std::string value_label(const SoundRunSetting& s, const Known* known) {
    if (s.word.empty()) {
        if (s.number == 0.0f) return known && known->words.empty() ? "No" : "Not set";
        if (s.number == 1.0f && known) return "Yes";
        std::string t = std::to_string(s.number);
        while (t.back() == '0') t.pop_back();
        if (t.back() == '.') t.pop_back();
        return t;
    }
    if (known)
        for (const auto& w : known->words)
            if (s.word == w.first && *w.second) return w.second;
    if (s.name == "terraintype") return upper_first(ground_name(s.word));
    if (s.name == "foottype" && *foot_name(s.word)) return foot_name(s.word);
    return upper_first(s.word);
}

/// The value the scripts store for a property, the first script's own first.
bool stored_value(const SoundRunSet& set, const std::string& name, SoundRunSetting& to) {
    for (const SoundRunScript& s : set.scripts)
        for (const SoundRunScript::Property& p : s.properties)
            if (script_token_label(p.name) == name) {
                to.word = script_token_label(p.word);
                to.number = p.word ? 0.0f : p.number;
                return true;
            }
    return false;
}

} // namespace

std::vector<SoundRunSetting> merge_sound_settings(std::vector<SoundRunSetting> base, const std::vector<SoundRunSetting>& over) {
    for (const SoundRunSetting& s : over) {
        auto it = std::find_if(base.begin(), base.end(), [&](const SoundRunSetting& b) { return b.name == s.name; });
        if (it == base.end()) base.push_back(s);
        else *it = s;
    }
    return base;
}

std::vector<SoundRunSetting> sound_run_defaults(const SoundRunSet& set) {
    std::vector<SoundRunSetting> out = {{"terraintype", "drt", 0.0f}, {"chartype", "localplayer", 0.0f}};
    SoundRunSetting any;
    std::erase_if(out, [&](const SoundRunSetting& d) { return stored_value(set, d.name, any); });
    return out;
}

std::vector<SoundRunSetting> sound_run_piece(const SoundRunSet& set, float scale) {
    SoundRunSetting small, large;
    if (!stored_value(set, "sizesm", small) || !stored_value(set, "sizelg", large)) return {};
    if (!(scale > 0)) scale = 1;
    const char* const size = scale > large.number ? "l" : scale < small.number ? "s" : "m";
    return {{"modelscale", "", scale}, {"size", size, 0.0f}, {"location", "outdoors", 0.0f}};
}

std::vector<SoundChoice> sound_choices(const SoundRunSet& set, int handler, const std::vector<SoundRunSetting>& picked, size_t most) {
    std::vector<SoundChoice> out;
    SoundRunOptions base;
    base.properties = merge_sound_settings(sound_run_defaults(set), picked);
    const SoundRunResult first = run_sound_handler(set, handler, base);

    std::vector<std::pair<const SoundRunRead*, const Known*>> reads;   // the known ones first
    for (const Known& k : known_properties())
        for (const SoundRunRead& r : first.reads)
            if (!r.global && r.name == k.property) reads.emplace_back(&r, &k);
    // Of the rest only those the code compares with words: a property that is a number is a
    // knob of the sound's designer (a pause, a loudness), not something to choose by.
    for (const SoundRunRead& r : first.reads)
        if (!r.global && !r.words.empty() && std::none_of(reads.begin(), reads.end(), [&](const auto& have) { return have.first == &r; }))
            reads.emplace_back(&r, nullptr);

    int runs = 0;
    for (const auto& [read, known] : reads) {
        if (out.size() >= most || runs >= kRunsMost) break;
        SoundChoice c;
        c.name = read->name;
        c.label = known ? known->label : read->name;
        std::vector<SoundRunSetting> values;
        auto offer = [&](std::string word, float number) {
            const bool have = std::any_of(values.begin(), values.end(), [&](const SoundRunSetting& v) { return v.word == word && v.number == number; });
            if (!have && values.size() < kValuesMost) values.push_back({read->name, std::move(word), number});
        };
        // The value it has now comes first, so of two that sound the same this one stays.
        SoundRunSetting now{read->name, {}, 0.0f};
        stored_value(set, read->name, now);
        for (const SoundRunSetting& s : base.properties)
            if (s.name == read->name) now = s;
        offer(now.word, now.number);
        if (known)
            for (const auto& w : known->words) offer(w.first, 0.0f);
        for (const std::string& w : read->words) offer(w, 0.0f);
        if (read->words.empty() && (!known || known->words.empty())) {
            offer({}, 0.0f);
            offer({}, 1.0f);
            for (float n : read->numbers) offer({}, n);
        }
        std::vector<std::string> outcomes;
        for (const SoundRunSetting& v : values) {
            if (++runs > kRunsMost) break;
            SoundRunOptions o = base;
            o.properties = merge_sound_settings(o.properties, {v});
            const SoundRunResult r = run_sound_handler(set, handler, o);
            if (r.plays.empty() && !outcomes.empty()) continue;   // a value that gives no sound is no choice
            std::string what;
            for (const SoundRunPlay& p : r.plays) what += std::to_string(p.script) + ":" + std::to_string(p.sound) + " ";
            if (std::find(outcomes.begin(), outcomes.end(), what) != outcomes.end()) continue;
            outcomes.push_back(std::move(what));
            c.values.push_back({v, value_label(v, known)});
        }
        if (c.values.size() < 2) continue;
        // In the order of the known words, not with the present one in front.
        const SoundRunSetting present = c.values.front().set;
        auto place = [&](const SoundChoice::Value& v) {
            size_t i = 0;
            if (known)
                for (; i < known->words.size(); ++i)
                    if (v.set.word == known->words[i].first) break;
            return i;
        };
        std::stable_sort(c.values.begin(), c.values.end(), [&](const auto& a, const auto& b) { return place(a) < place(b); });
        for (size_t i = 0; i < c.values.size(); ++i)
            if (c.values[i].set.word == present.word && c.values[i].set.number == present.number) c.picked = static_cast<int>(i);
        out.push_back(std::move(c));
    }
    return out;
}

} // namespace castlemist::extract
