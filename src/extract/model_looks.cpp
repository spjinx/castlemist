/// @file
/// @brief The looks one model file holds (castlemist/extract/model_looks.h).

#include "castlemist/extract/model_looks.h"

#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/gadget_states.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"
#include "internal.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string_view>

namespace castlemist::extract {
namespace {

// ---- names ---------------------------------------------------------------------------------------

enum class Kind {
    Thing,   ///< "Buff"
    State,   ///< "Damaged": a comma before it
    How,     ///< "Half": it belongs to the word after it
    Act,     ///< "Hit": a name that starts so is a passing moment, no look
};
struct Word {
    const char* name;
    const char* words;
    Kind kind = Kind::State;
};
// What the clips and the sets of materials are called in the game's files, by how often they are there. Only
// names that say what they are: a clip "sna" keeps its own name.
constexpr Word kWords[] = {
    {"stowed", "Stowed"}, {"stow", "Stowed"}, {"drawn", "Drawn"}, {"open", "Open"}, {"opn", "Open"},
    {"close", "Closed"}, {"closed", "Closed"}, {"clos", "Closed"}, {"shut", "Closed"}, {"off", "Off"}, {"on", "On"},
    {"damage", "Damaged"}, {"damaged", "Damaged"}, {"dmg", "Damaged"}, {"broken", "Broken"}, {"destroy", "Destroyed"},
    {"destroyed", "Destroyed"}, {"demolish", "Demolished"}, {"demolished", "Demolished"}, {"demo", "Demolished"},
    {"dead", "Dead"}, {"death", "Dead"}, {"burn", "Burning"}, {"burning", "Burning"}, {"torn", "Torn"},
    {"dirty", "Dirty"}, {"clean", "Clean"}, {"empty", "Empty"}, {"loot", "Looted"}, {"loaded", "Loaded"},
    {"rebuild", "Rebuilt"}, {"rebuilt", "Rebuilt"}, {"rbld", "Rebuilt"}, {"repair", "Repaired"}, {"repaired", "Repaired"},
    {"built", "Built"}, {"complete", "Complete"}, {"upgrade", "Upgraded"}, {"up", "Up"}, {"down", "Down"},
    {"alert", "On alert"}, {"warning", "Warning"}, {"danger", "Danger"}, {"unstable", "Unstable"}, {"contested", "Contested"},
    {"disabled", "Disabled"}, {"disable", "Disabled"}, {"enabled", "Enabled"}, {"hidden", "Hidden"}, {"lurk", "Hiding"},
    {"unlurk", "Out of hiding"}, {"ready", "Ready"}, {"retracted", "Pulled in"}, {"transparent", "See-through"},
    {"invuln", "Cannot be hurt"}, {"overflow", "Overflowing"}, {"loading", "Loading"}, {"warmup", "Warming up"},
    {"gliding", "Gliding"}, {"glider", "Gliding"}, {"sad", "Sad"}, {"idle", "Idle"}, {"ethereal", "Ghostly"}, {"ghost", "Ghost"},
    {"nowater", "No water"}, {"noflower", "No flowers"}, {"noegg", "No egg"}, {"overclocked", "Overclocked"},
    {"empowered", "Empowered"}, {"charged", "Charged"}, {"winter", "Winter"}, {"combat", "In combat"},
    {"red", "Red"}, {"green", "Green"}, {"blue", "Blue"}, {"yellow", "Yellow"}, {"orange", "Orange"}, {"purple", "Purple"},
    {"pink", "Pink"}, {"white", "White"}, {"black", "Black"}, {"grey", "Grey"}, {"gray", "Grey"}, {"gold", "Gold"},
    {"silver", "Silver"}, {"bronze", "Bronze"}, {"brown", "Brown"}, {"rainbow", "Rainbow"}, {"teal", "Teal"},
    {"half", "Half", Kind::How}, {"full", "Full", Kind::How}, {"single", "Single", Kind::How}, {"thick", "Thick", Kind::How},
    {"extra", "Extra", Kind::How}, {"evil", "Evil", Kind::How},
    {"small", "Small", Kind::How}, {"medium", "Medium", Kind::How}, {"large", "Large", Kind::How}, {"big", "Big", Kind::How},
    {"left", "Left", Kind::How}, {"right", "Right", Kind::How}, {"both", "Both", Kind::How}, {"mid", "Middle", Kind::How},
    {"top", "Top", Kind::How}, {"high", "High", Kind::How}, {"low", "Low", Kind::How}, {"no", "No", Kind::How},
    {"first", "First", Kind::How}, {"second", "Second", Kind::How}, {"third", "Third", Kind::How},
    {"one", "One", Kind::How}, {"two", "Two", Kind::How}, {"three", "Three", Kind::How}, {"four", "Four", Kind::How},
    {"five", "Five", Kind::How}, {"six", "Six", Kind::How}, {"seven", "Seven", Kind::How}, {"eight", "Eight", Kind::How},
    {"base", "Base", Kind::Thing}, {"projectiles", "Projectiles", Kind::Thing}, {"projectile", "Projectile", Kind::Thing},
    {"proj", "Projectile", Kind::Thing}, {"areas", "Areas", Kind::Thing}, {"area", "Area", Kind::Thing},
    {"impacts", "Impacts", Kind::Thing}, {"impact", "Impact", Kind::Thing}, {"buff", "Buff", Kind::Thing},
    {"buffs", "Buffs", Kind::Thing}, {"bufft", "Buff", Kind::Thing}, {"cast", "Cast", Kind::Thing}, {"casts", "Casts", Kind::Thing},
    {"level", "Level", Kind::Thing}, {"tier", "Tier", Kind::Thing}, {"stage", "Stage", Kind::Thing}, {"grow", "Grow", Kind::Thing},
    {"build", "Build", Kind::Thing}, {"power", "Power", Kind::Thing}, {"flag", "Flag", Kind::Thing}, {"sign", "Sign", Kind::Thing},
    {"shape", "Shape", Kind::Thing}, {"pattern", "Pattern", Kind::Thing}, {"charge", "Charge", Kind::Thing},
    {"skill", "Skill", Kind::Thing}, {"life", "Life", Kind::Thing}, {"portal", "Portal", Kind::Thing}, {"light", "Light", Kind::Thing},
    {"fire", "Fire", Kind::Thing}, {"water", "Water", Kind::Thing}, {"air", "Air", Kind::Thing}, {"earth", "Earth", Kind::Thing},
    {"ice", "Ice", Kind::Thing}, {"frost", "Frost", Kind::Thing}, {"smoke", "Smoke", Kind::Thing}, {"poison", "Poison", Kind::Thing},
    {"metal", "Metal", Kind::Thing}, {"stone", "Stone", Kind::Thing}, {"wood", "Wood", Kind::Thing}, {"glass", "Glass", Kind::Thing},
    {"darkness", "Darkness", Kind::Thing}, {"scarab", "Scarab", Kind::Thing}, {"decal", "Decal", Kind::Thing},
    {"shield", "Shield", Kind::Thing}, {"shields", "Shields", Kind::Thing}, {"sword", "Sword", Kind::Thing},
    {"spear", "Spear", Kind::Thing}, {"bow", "Bow", Kind::Thing}, {"staff", "Staff", Kind::Thing}, {"dagger", "Dagger", Kind::Thing},
    {"trident", "Trident", Kind::Thing}, {"tri", "Trident", Kind::Thing}, {"javelin", "Javelin", Kind::Thing},
    {"jav", "Javelin", Kind::Thing}, {"dual", "Pair", Kind::Thing}, {"pole", "Pole", Kind::Thing},
    {"sheath", "Sheath", Kind::Thing}, {"scabbard", "Scabbard", Kind::Thing}, {"box", "Box", Kind::Thing},
    {"griffon", "Griffon", Kind::Thing}, {"dragon", "Dragon", Kind::Thing}, {"moon", "Moon", Kind::Thing}, {"flash", "Flash", Kind::Thing},
    {"arm", "Arm", Kind::Thing}, {"leg", "Leg", Kind::Thing}, {"back", "Back", Kind::Thing}, {"head", "Head", Kind::Thing},
    {"heads", "Heads", Kind::Thing}, {"feet", "Feet", Kind::Thing}, {"feets", "Feet", Kind::Thing}, {"eyes", "Eyes", Kind::Thing},
    {"spines", "Spines", Kind::Thing}, {"wings", "Wings", Kind::Thing}, {"armor", "Armor", Kind::Thing}, {"hood", "Hood", Kind::Thing},
    {"helmet", "Helmet", Kind::Thing}, {"backpack", "Backpack", Kind::Thing}, {"bracers", "Bracers", Kind::Thing},
    {"cinematic", "Cutscenes", Kind::Thing}, {"cinematics", "Cutscenes", Kind::Thing}, {"holo", "Hologram", Kind::Thing},
    {"hologram", "Hologram", Kind::Thing}, {"china", "China", Kind::Thing}, {"dance", "Dance", Kind::Thing},
    {"sit", "Sit", Kind::Thing}, {"wave", "Wave", Kind::Thing}, {"fly", "Fly", Kind::Thing}, {"default", "Default", Kind::Thing},
    {"psdefault", "Default", Kind::Thing}, {"vis", "Visible"}, {"go", "Go", Kind::Thing}, {"paint", "Paint", Kind::Thing}, {"var", "Variant", Kind::Thing},
    {"hit", "Hit", Kind::Act}, {"launch", "Launch", Kind::Act}, {"reload", "Reload", Kind::Act}, {"attack", "Attack", Kind::Act},
    {"drawing", "Drawing", Kind::Act}, {"stowing", "Putting away", Kind::Act},
};
// Clips for the map tools and the server, and the ones that show nothing on purpose.
constexpr std::string_view kNoLook[] = {"navmesh", "navstate", "collision", "unused", "invis", "invisible", "zeropose", "bindpose"};

/// Splits @p name into known words, the longest first. False: it does not come out even.
bool split(std::string_view name, std::vector<const Word*>& out) {
    while (!name.empty() && name.front() == ' ') name.remove_prefix(1);
    if (name.empty()) return !out.empty();
    std::vector<const Word*> fits;
    for (const Word& w : kWords)
        if (name.starts_with(w.name)) fits.push_back(&w);
    std::stable_sort(fits.begin(), fits.end(),
                     [](const Word* a, const Word* b) { return std::string_view(a->name).size() > std::string_view(b->name).size(); });
    for (const Word* w : fits) {
        out.push_back(w);
        if (split(name.substr(std::string_view(w->name).size()), out)) return true;
        out.pop_back();
    }
    return false;
}

struct Named {
    std::vector<const Word*> words;   ///< empty: not known
    std::string base;                 ///< without the number and the letter
    char letter = 0;
    bool act = false;
};

/// The name without its number: labelName64 writes it as two digits at the end.
std::string without_number(std::string name) {
    while (!name.empty() && std::isdigit(static_cast<unsigned char>(name.back()))) name.pop_back();
    while (!name.empty() && name.back() == ' ') name.pop_back();
    return name;
}

/// Whether clip @p name is one of kNoLook.
bool no_look(const std::string& name) {
    return std::find(std::begin(kNoLook), std::end(kNoLook), without_number(name)) != std::end(kNoLook);
}

Named read_name(const std::string& full) {
    Named n;
    n.base = without_number(full);
    if (n.base.size() > 1) {
        if (!split(n.base, n.words)) {
            std::string_view rest(n.base);
            const char last = rest.back();
            rest.remove_suffix(1);
            while (!rest.empty() && rest.back() == ' ') rest.remove_suffix(1);
            if (split(rest, n.words)) {
                n.letter = last;
                n.base = std::string(rest);
            }
        }
    } else if (!n.base.empty()) {
        n.letter = n.base[0];
        n.base.clear();
    }
    n.act = !n.words.empty() && n.words.front()->kind == Kind::Act;
    return n;
}

std::string say(const std::vector<const Word*>& words) {
    std::string out;
    for (size_t i = 0; i < words.size(); ++i) {
        std::string w = words[i]->words;
        if (i) {
            if (words[i]->kind == Kind::State && words[i - 1]->kind != Kind::How) out += ',';
            out += ' ';
            w[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(w[0])));
        }
        out += w;
    }
    return out;
}

std::string capital(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

/// The file's own name, only tidied: one space for several.
std::string tidy(const std::string& name) {
    std::string out;
    for (char c : without_number(name))
        if (c != ' ' || (!out.empty() && out.back() != ' ')) out += c;
    return out;
}

/// "wwawhirl" says whirl: the clips of skills and of moving start with three letters that say the weapon, the
/// ground and the sort (docs/research/gw2-anim-blend-trees.md). "" for another name.
std::string move_word(const std::string& name) {
    if (name.size() < 6) return {};
    const auto is = [](char c, std::string_view of) { return of.find(c) != of.npos; };
    if (!is(name[0], "uwlgb") || !is(name[1], "gwmd") || !is(name[2], "abcdghimrt")) return {};
    std::string rest = tidy(name.substr(3));
    if (const Named n = read_name(rest); !n.words.empty()) {   // "casta": cast
        rest = say(n.words);
        rest[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(rest[0])));
    }
    if (rest.size() > 2 && rest[rest.size() - 2] == ' ') rest.resize(rest.size() - 2);   // "block o"
    return rest.size() < 3 ? std::string() : rest;
}

/// The word that every one of @p names holds: "vispole01" and "polestow" have "pole". "" when they have none,
/// or one that only the artist's program gave.
std::string common_word(const std::set<std::string>& names) {
    std::string word;
    bool first = true;
    for (std::string n : names) {
        n = tidy(n);
        for (const char* start : {"vis", "mesh"})
            if (n.starts_with(start) && n.size() > std::string_view(start).size() + 2) n.erase(0, std::string_view(start).size());
        if (first) word = n;
        first = false;
        // The longest run of letters both have.
        size_t best = 0, at = 0;
        for (size_t i = 0; i < word.size(); ++i)
            for (size_t len = word.size() - i; len > best; --len)
                if (n.find(word.substr(i, len)) != n.npos) { best = len; at = i; }
        word = word.substr(at, best);
    }
    word = tidy(word);
    while (!word.empty() && word.front() == ' ') word.erase(0, 1);
    if (word.size() < 3) return {};
    for (const char* no : {"polys", "pasted", "pplane", "pcyl", "pcube", "psphere", "geo", "mesh", "group", "volume", "decalv", "decalp", "vis",
                           "perturb", "surf", "extra", "orig"})
        if (word.find(no) != word.npos) return {};
    return word;
}

/// "red" as the list says it.
std::string part_name(const std::string& word) {
    std::vector<const Word*> words;
    return split(word, words) ? say(words) : capital(word);
}

/// What the words of the looks' parts have in common says nothing of one look: "pistolred" and "pistolgreen"
/// are "red" and "green". A last letter that is all the difference goes to @p letters.
void drop_common_start(std::vector<std::string>& words, std::vector<char>& letters) {
    std::vector<std::string*> known;
    for (std::string& w : words)
        if (!w.empty()) known.push_back(&w);
    if (known.size() < 2) return;
    size_t same = known[0]->size(), least = same;
    for (const std::string* w : known) {
        size_t n = 0;
        while (n < std::min(same, w->size()) && (*w)[n] == (*known[0])[n]) ++n;
        same = n;
        least = std::min(least, w->size());
    }
    if (same < 3) return;
    const bool one_letter = std::all_of(known.begin(), known.end(), [&](const std::string* w) { return w->size() == same + 1; });
    if (!one_letter && least < same + 3) return;
    for (size_t i = 0; i < words.size(); ++i) {
        if (words[i].empty()) continue;
        if (one_letter) letters[i] = words[i].back(), words[i].pop_back();
        else words[i].erase(0, same);
    }
}

// ---- parts ---------------------------------------------------------------------------------------

/// A mesh that is drawn and that a clip can hide, as the views see it.
struct Part {
    size_t mesh = 0;
    uint64_t bone = 0;
};
using Shown = std::vector<bool>;   // by Part

std::optional<Shown> shown_all_through(const ClipVisTracks& tracks, const std::vector<Part>& parts, float seconds) {
    Shown s(parts.size(), true);
    for (size_t i = 0; i < parts.size(); ++i)
        for (const auto& [bone, keys] : tracks) {
            if (bone != parts[i].bone) continue;
            s[i] = visible_at(keys, 0);
            for (float k : keys)
                if (k > kVisKeyEps && k < seconds - kVisKeyEps) return std::nullopt;
            break;
        }
    return s;
}

struct SwitchedParts {
    std::vector<Part> parts;
    bool always = false;   ///< something no clip can hide
};
SwitchedParts switched_parts(const ModelPreview& model) {
    SwitchedParts out;
    for (size_t i = 0; i < model.meshes.size(); ++i) {
        const ModelMeshCPU& m = model.meshes[i];
        if (m.indices.empty() || mesh_is_lod_proxy(m) || m.materialIndex >= model.materials.size()) continue;
        if (m.visBone) out.parts.push_back({i, m.visBone});
        else out.always = true;
    }
    return out;
}

/// What the views show with no clip (PartVisibility). Null: no clip says it, or it hides everything, and then
/// they show all.
std::optional<Shown> shown_at_rest(const ModelPreview& model, size_t clips, const std::vector<Part>& parts, bool always) {
    const int r = rest_visibility_clip(clips, [&](size_t i) -> const std::string& { return model.animClips[i].name; });
    if (r < 0) return std::nullopt;
    Shown rest(parts.size());
    for (size_t i = 0; i < parts.size(); ++i) rest[i] = bone_visible_at(model.animClipVis[static_cast<size_t>(r)], parts[i].bone, 0);
    if (!always && std::find(rest.begin(), rest.end(), true) == rest.end()) return std::nullopt;
    return rest;
}

/// "Off", "Off" -> "Off A", "Off B" when the letters tell them apart, else "Off", "Off 2".
void make_names_differ(std::vector<PartLook>& looks, const std::vector<char>& letters) {
    std::map<std::string, std::vector<size_t>> same;
    for (size_t i = 0; i < looks.size(); ++i) same[looks[i].name].push_back(i);
    std::set<std::string> taken;
    for (const auto& [name, at] : same)
        if (at.size() == 1) taken.insert(name);
    for (const auto& [name, at] : same) {
        if (at.size() < 2) continue;
        std::set<char> seen;
        for (size_t i : at)
            if (letters[i]) seen.insert(letters[i]);
        const bool by_letter = seen.size() == at.size();
        int number = 1;
        for (size_t i : at) {
            std::string to;
            if (by_letter) to = name + ' ' + static_cast<char>(std::toupper(static_cast<unsigned char>(letters[i])));
            while (to.empty() || !taken.insert(to).second) to = number == 1 ? (++number, name) : name + ' ' + std::to_string(number++);
            looks[i].name = to;
        }
    }
}

} // namespace

std::string look_words(const std::string& name, char* letter) {
    const Named n = read_name(name);
    if (letter) *letter = n.letter;
    return say(n.words);
}

PartLooks part_looks(const ModelPreview& model) {
    PartLooks out;
    const auto [parts, always] = switched_parts(model);
    const size_t clips = std::min({model.animClips.size(), model.animClipTokens.size(), model.animClipVis.size()});
    if (parts.empty() || !clips) return out;

    std::vector<std::string> names(clips);
    for (size_t i = 0; i < clips; ++i) names[i] = castlemist::model::labelName64(model.animClipTokens[i]);

    const Shown none(parts.size(), false);
    const Shown rest = shown_at_rest(model, clips, parts, always).value_or(Shown(parts.size(), true));

    struct Found {
        Shown shown;
        std::vector<int> clips, stays;   // all of them; the ones the game can stay in
    };
    std::vector<Found> found;
    std::map<Shown, size_t> where;
    for (size_t i = 0; i < clips; ++i) {
        if (i < model.animClipBank.size() && model.animClipBank[i] != 0) continue;   // a shared file's clips do not know our parts
        const std::optional<Shown> s = shown_all_through(model.animClipVis[i], parts, model.animClips[i].duration);
        if (!s || (*s == none && !always)) continue;
        if (*s == rest) {
            out.rest.push_back(static_cast<int>(i));
            continue;
        }
        const auto [at, fresh] = where.try_emplace(*s, found.size());
        if (fresh) found.push_back({*s, {}, {}});
        Found& f = found[at->second];
        f.clips.push_back(static_cast<int>(i));
        // The number's top two bits: 4 a start, 8 a loop, 12 an end (gadget_states.cpp).
        const uint64_t part = (model.animClipTokens[i] >> 60) & 12;
        const Named n = read_name(names[i]);
        if (n.act || no_look(names[i])) continue;
        if (part == 8 || (part == 0 && clip_ends_as_it_began(model, i))) f.stays.push_back(static_cast<int>(i));
    }

    // The parts a look adds to what is there at rest, by the names of their bones and their own.
    const auto part_word = [&](const Shown& s) {
        std::set<std::string> bones, labels;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (!s[i] || rest[i]) continue;
            bones.insert(without_number(castlemist::model::labelName64(parts[i].bone)));
            labels.insert(model.meshes[parts[i].mesh].meshLabel);
        }
        if (bones.empty()) return std::string();
        const std::string w = common_word(bones);
        return w.empty() ? common_word(labels) : w;
    };

    std::erase_if(found, [](const Found& f) { return f.stays.empty(); });
    std::vector<char> letters(found.size(), 0);
    std::vector<std::string> words(found.size());
    std::vector<bool> own(found.size(), false);   // named by the file, in no word we know
    for (size_t k = 0; k < found.size(); ++k) {
        PartLook look;
        look.clips = found[k].clips;
        // The clip that says most: known words, then a name of its own, then a move's.
        int rank = 9;
        bool stowed = false, drawn = false;
        for (int c : found[k].stays) {
            const std::string& name = names[static_cast<size_t>(c)];
            const Named n = read_name(name);
            for (const Word* w : n.words) {
                stowed = stowed || std::string_view(w->words) == "Stowed";
                drawn = drawn || std::string_view(w->words) == "Drawn";
            }
            const int r = !n.words.empty() ? (std::string_view(n.words.front()->words) == "Drawn" ? 0 : 1) : !move_word(name).empty() ? 3 : 2;
            if (r < rank) rank = r, look.clip = c;
        }
        look.detail = names[static_cast<size_t>(look.clip)];
        const Named n = read_name(look.detail);
        letters[k] = n.letter;
        // Put away and in the hand it looks the same: that is a colour or a shape, not where it is.
        const bool both = stowed && drawn;
        if (both || rank == 3) words[k] = part_word(found[k].shown);
        if (both) look.name = "Look";
        else if (rank < 2) look.name = say(n.words);
        else if (rank == 3) look.name = "In a move: " + move_word(look.detail);
        else look.name = n.base.empty() ? "Look" : capital(tidy(look.detail)), own[k] = !n.base.empty();
        out.looks.push_back(std::move(look));
    }
    drop_common_start(words, letters);
    for (size_t k = 0; k < words.size(); ++k)
        if (!words[k].empty()) out.looks[k].name = part_name(words[k]);
    // "Strokea" and "Strokeb" are one word and a letter.
    std::map<std::string, int> stems;
    const auto stem = [&](size_t k) { return out.looks[k].name.substr(0, out.looks[k].name.size() - 1); };
    for (size_t k = 0; k < found.size(); ++k)
        if (own[k] && out.looks[k].name.size() > 3) ++stems[stem(k)];
    for (size_t k = 0; k < found.size(); ++k)
        if (own[k] && out.looks[k].name.size() > 3 && stems[stem(k)] > 1) letters[k] = out.looks[k].name.back(), out.looks[k].name.pop_back();
    make_names_differ(out.looks, letters);
    // "Look" alone says nothing.
    for (size_t k = 0; k < out.looks.size(); ++k)
        if (out.looks[k].name == "Look") {
            out.looks[k].name += ' ';
            out.looks[k].name += letters[k] ? static_cast<char>(std::toupper(static_cast<unsigned char>(letters[k]))) : '1';
        }
    return out;
}

std::vector<ClipShows> what_clips_show(const ModelPreview& model) {
    const auto [parts, always] = switched_parts(model);
    const size_t clips = std::min({model.animClips.size(), model.animClipTokens.size(), model.animClipVis.size()});
    if (parts.empty() || !clips) return {};
    const std::optional<Shown> rest = shown_at_rest(model, clips, parts, always);
    std::vector<ClipShows> out(model.animClips.size(), ClipShows::Whole);
    for (size_t c = 0; c < clips; ++c) {
        const std::string name = castlemist::model::labelName64(model.animClipTokens[c]);
        if (read_name(name).act || no_look(name)) out[c] = ClipShows::Some;
        const ClipVisTracks& tracks = model.animClipVis[c];
        std::vector<float> times{0.0f};   // when something can change
        for (const auto& track : tracks)
            for (float k : track.second)
                if (k > kVisKeyEps && k < model.animClips[c].duration - kVisKeyEps) times.push_back(k);
        for (float t : times) {
            bool some = always;
            for (size_t i = 0; i < parts.size(); ++i) {
                const bool on = bone_visible_at(tracks, parts[i].bone, t);
                some = some || on;
                if (rest && (*rest)[i] && !on) out[c] = std::min(out[c], ClipShows::Some);
            }
            if (!some) out[c] = ClipShows::Nothing;
        }
    }
    return out;
}

// ---- materials -----------------------------------------------------------------------------------

namespace {

/// What a set gives the material slots @p used, in words that can be compared: their textures and values. Not
/// the material file: 273 "cinematic" sets have only a costlier shader, and nobody can see that.
std::string set_text(const castlemist::model::Model& set, const std::set<uint32_t>& used) {
    std::string s;
    const auto put = [&](const auto& v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); };
    for (const auto& m : set.materials) {
        if (!used.count(m.index)) continue;
        put(m.index);
        for (const auto& t : m.textures) put(t.fileId);
        for (const auto& c : m.constants) {
            put(c.name);
            put(c.value);
        }
    }
    return s;
}

} // namespace

bool mesh_without_material(const ModelPreview& model, const ModelMeshCPU& mesh) {
    const auto bare = [&](const ModelMeshCPU& m) { return m.materialIndex >= model.materials.size(); };
    return bare(mesh) && !std::all_of(model.meshes.begin(), model.meshes.end(), bare);
}

std::vector<MaterialSet> material_sets(const std::vector<uint8_t>& modl, const nlohmann::json& tpl) {
    std::vector<MaterialSet> out;
    try {
        castlemist::model::Extractor ex(modl, tpl);
        const castlemist::model::Model first = ex.extractMaterials(0);
        if (first.permutations.size() < 2) return out;
        const castlemist::model::Model whole = ex.extract();
        std::set<uint32_t> used;   // the slots of what is drawn
        for (const auto& m : whole.meshes)
            if (!m.indices.empty() && !mesh_flags_lod_proxy(m.flags)) used.insert(m.materialIndex);
        for (const auto& c : whole.clothPieces) used.insert(c.materialIndex);
        const std::set<uint32_t> of_parts = used;
        for (const auto& c : whole.effects.clouds) used.insert(c.materialIndex);   // fire, smoke
        for (const auto& s : whole.effects.streaks) used.insert(s.materialIndex);
        const auto drawn = [&](const castlemist::model::Model& set) {
            std::set<uint32_t> have;
            for (const auto& m : set.materials)
                if (of_parts.count(m.index)) have.insert(m.index);
            return have;
        };
        const std::set<uint32_t> at_first = drawn(first);
        std::set<std::string> known{set_text(first, used)};
        std::map<std::string, int> names;
        for (size_t i = 1; i < first.permutations.size(); ++i) {
            const uint64_t token = first.permutations[i];
            if (!token) continue;
            const castlemist::model::Model set = ex.extractMaterials(token);
            const std::set<uint32_t> have = drawn(set);
            if (have.empty() || !known.insert(set_text(set, used)).second) continue;
            MaterialSet s;
            s.token = token;
            s.detail = castlemist::model::labelName64(token);
            char letter = 0;
            s.name = look_words(s.detail, &letter);
            if (s.name.empty()) s.name = capital(tidy(s.detail));
            else if (letter) s.name += std::string(" ") + static_cast<char>(std::toupper(static_cast<unsigned char>(letter)));
            // "var01" to "var05" say which one they are.
            if (const std::string number = s.detail.substr(without_number(s.detail).size()); number.size() == 2 && number > "00")
                s.name += ' ' + std::to_string(std::stoi(number));
            if (const int n = ++names[s.name]; n > 1) s.name += " (" + std::to_string(n) + ")";
            s.other_parts = have != at_first;
            out.push_back(std::move(s));
        }
    } catch (const std::exception&) {
        // a file that cannot be read has no list
    }
    return out;
}

std::shared_ptr<ModelPreview> load_with_materials(const std::vector<uint8_t>& modl, const std::string& dat_path, uint64_t token,
                                                  const std::function<bool()>& stop) {
    const auto tpl = castlemist::tpl::get();
    if (!tpl) return nullptr;
    return build_model_preview(modl, dat_path, *tpl, true, stop, token);
}

} // namespace castlemist::extract
