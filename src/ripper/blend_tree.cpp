/// @file
/// @brief The proposed blend tree (castlemist/ripper/blend_tree.h).

#include "castlemist/ripper/blend_tree.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <initializer_list>
#include <map>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>

#include "castlemist/ripper/animator.h"

namespace castlemist::ripper {
namespace {

struct Step {
    int order = 0;
    std::string name;
    std::string rule;
};
/// Where a clip goes: the groups from the top, and what it is in the last one.
struct Place {
    std::vector<Step> path;
    std::string part;
    int order = 0;
    char direction = 0;  // the way it goes, as the name has it
};

// The groups inside a stance, in the order they show.
enum Group : int {
    Standing = 1, Moving, Turning, StartMoving, StopMoving, ChangeDirection, JumpAndFall, Glide, Dodge, DrawAway,
    Water, Mount, Hits, Death, Attacks, Casts, Ranged, Use, Emotes, MoreMoves,
};
Step group(Group g) {
    switch (g) {
    case Standing: return {g, "Standing", ""};
    case Moving: return {g, "Moving", "by speed"};
    case Turning: return {g, "Turning on the spot", "by direction"};
    case StartMoving: return {g, "Start moving", ""};
    case StopMoving: return {g, "Stop moving", ""};
    case ChangeDirection: return {g, "Change direction or speed", ""};
    case JumpAndFall: return {g, "Jump and fall", "in this order"};
    case Glide: return {g, "Glide", ""};
    case Dodge: return {g, "Dodge and slide", "by direction"};
    case DrawAway: return {g, "Draw and put away", ""};
    case Water: return {g, "In water", ""};
    case Mount: return {g, "On a mount", ""};
    case Hits: return {g, "Hits", ""};
    case Death: return {g, "Down and death", ""};
    case Attacks: return {g, "Attacks", ""};
    case Casts: return {g, "Casts", ""};
    case Ranged: return {g, "Ranged attacks", ""};
    case Use: return {g, "Pick up and use", ""};
    case Emotes: return {g, "Emotes", ""};
    case MoreMoves: return {g, "More moves", ""};
    }
    return {};
}

// The ways between two, kept apart from the letters a name can hold.
constexpr char kForwardLeft = 'Q', kForwardRight = 'E', kBackLeft = 'Z', kBackRight = 'C';

int direction_order(char d) {
    const size_t at = std::string_view("fblrQEZC").find(d);
    return at == std::string_view::npos ? 9 : static_cast<int>(at) + 1;
}
const char* direction_name(char d) {
    switch (d) {
    case 'f': return "Forward";
    case 'b': return "Backward";
    case 'l': return "Left";
    case 'r': return "Right";
    case kForwardLeft: return "Forward left";
    case kForwardRight: return "Forward right";
    case kBackLeft: return "Backward left";
    case kBackRight: return "Backward right";
    default: return "";
    }
}
bool is_direction(char d) { return *direction_name(d) != '\0'; }
/// A swim clip's letter: q, e, z and c are the ways between, as they lie round the s key.
/// PROVEN: the body in "uwmswim   q" heads half-way between the forward and the left clip's,
/// and so on for the other three (bone:COG of 17382, 16841 and 1458649).
char swim_direction(char d) {
    switch (d) {
    case 'q': return kForwardLeft;
    case 'e': return kForwardRight;
    case 'z': return kBackLeft;
    case 'c': return kBackRight;
    default: return d;
    }
}

std::string lower_first(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[0])));
    return s;
}
void also(std::string& s, const std::string& more) {
    if (more.empty()) return;
    if (!s.empty()) s += ", ";
    s += s.empty() ? more : lower_first(more);
}
bool starts(const std::string& s, std::string_view head) { return s.compare(0, head.size(), head) == 0; }

/// What follows a move's word: an optional version letter right behind it, blanks, then the
/// direction in place 10 and a mark in place 11. A letter alone behind one blank
/// ("ummdash b") is read as a version too. Nothing when there is anything else.
struct Tail {
    char version = 0, direction = 0, mark = 0;
    bool apart = false;  // the version letter stands behind a blank
};
std::optional<Tail> tail_of(const std::string& name, size_t from) {  // `name` is padded to 12 places
    Tail t;
    size_t at = from;
    if (at < 9 && name[at] == ' ' && name[at + 1] != ' ') t.apart = true, ++at;
    if (at < 10 && name[at] != ' ' && (at + 1 >= 10 || name[at + 1] == ' ')) t.version = name[at++];
    for (; at < 10; ++at)
        if (name[at] != ' ') return std::nullopt;
    if (from <= 10 && name[10] != ' ') t.direction = name[10];
    if (from <= 11 && name[11] != ' ') t.mark = name[11];
    if (!t.direction && is_direction(t.mark)) std::swap(t.direction, t.mark);
    return t;
}
/// The same behind a gait or a turn, where a letter apart is the way: "ummwalk f".
std::optional<Tail> way_tail_of(const std::string& name, size_t from) {
    auto t = tail_of(name, from);
    if (t && t->apart && !t->direction && is_direction(t->version)) std::swap(t->direction, t->version);
    return t;
}
std::string tail_part(const Tail& t) {
    std::string s = direction_name(t.direction);
    const auto version = [&](char c) { also(s, std::string("version ") + c); };
    if (t.version) version(t.version);
    if (t.direction && !is_direction(t.direction)) version(t.direction);
    if (t.mark) version(t.mark);
    return s;
}

/// The gaits, slowest first.
struct Gait {
    const char* word;
    int order;
    const char* name;
};
constexpr Gait kGaits[] = {{"limp", 1, "Limp"},     {"walk", 2, "Walk"},     {"wlk", 2, "Walk"}, {"wak", 2, "Walk"}, {"run", 3, "Run"},
                           {"sprint", 4, "Sprint"}, {"spr", 4, "Sprint"}, {"swm", 5, "Swim"}, {"swim", 5, "Swim"}};
/// The gait whose word @p s starts with; eat_gait() takes the word away too.
const Gait* gait_at(const std::string& s) {
    const Gait* best = nullptr;
    size_t most = 0;
    for (const Gait& g : kGaits)
        if (const std::string_view w = g.word; w.size() > most && starts(s, w)) best = &g, most = w.size();
    return best;
}
const Gait* eat_gait(std::string& s) {
    const Gait* best = gait_at(s);
    if (best) s.erase(0, std::string_view(best->word).size());
    return best;
}
/// Eats "idle", "alrt" and their short forms.
const char* eat_rest(std::string& s) {
    static constexpr std::pair<std::string_view, const char*> words[] = {
        {"alert", "Ready"}, {"alrt", "Ready"}, {"alt", "Ready"}, {"idle", "Idle"}, {"idl", "Idle"}};
    for (const auto& [w, name] : words)
        if (starts(s, w)) {
            s.erase(0, w.size());
            return name;
        }
    return nullptr;
}
char eat_direction(std::string& s) {
    if (s.empty() || !is_direction(s[0]) || gait_at(s)) return 0;  // the r of "runrun" starts a word
    const char d = s[0];
    s.erase(0, 1);
    return d;
}

/// The step from one move to another (`?gt`, `?wt`, `umt`): "idlerunf", "runfidl", "runlrunr".
bool transition(std::string s, std::vector<Step> at, Place& out) {
    while (!s.empty() && s.back() == ' ') s.pop_back();
    const std::string whole = s;
    const auto put = [&](Group g, std::string part, int order, char way = 0) {
        at.push_back(group(g));
        std::string mark;
        for (char c : s)
            if (c != ' ') mark += c;
        if (!mark.empty()) part += ", version " + mark;
        out = {std::move(at), std::move(part), order, way};
        return true;
    };
    if (const char* rest = eat_rest(s)) {
        std::string t = s;
        if (const char* other = eat_rest(t); other && t.empty()) {
            s.clear();
            return put(Standing, std::string(rest) + " to " + lower_first(other), 8);
        }
        const Gait* g = eat_gait(s);
        if (!g) return false;
        const char d = eat_direction(s);
        return put(StartMoving, std::string(g->name) + (d ? " " + lower_first(direction_name(d)) : "") + ", from " + lower_first(rest),
                   g->order * 10 + direction_order(d), d);
    }
    const Gait* g = eat_gait(s);
    if (!g) return false;
    const char d = eat_direction(s);
    std::string from = std::string(g->name) + (d ? " " + lower_first(direction_name(d)) : "");
    if (const char* rest = eat_rest(s))
        return put(StopMoving, from + " to " + lower_first(rest), g->order * 10 + direction_order(d), d);
    if (starts(s, "ssw")) {  // "swmsswmf"
        s.erase(0, 1);
        from += " at the surface";
    }
    if (const Gait* to = eat_gait(s)) {
        char e = eat_direction(s);
        if (!e && s.size() == 3 && s[0] == ' ' && is_direction(s[1])) {  // "ugtrunrun fx": places 10 and 11
            e = s[1];
            s.erase(0, 2);
        }
        return put(ChangeDirection, from + " to " + lower_first(to->name) + (e ? " " + lower_first(direction_name(e)) : ""),
                   g->order * 10 + direction_order(d), e ? e : d);
    }
    return false;
}

/// What is done in the air: @p name's word starts at place @p from.
bool air(const std::string& name, size_t from, std::vector<Step> at, bool mounted, Place& out) {
    const std::string s = name.substr(from);
    const auto put = [&](Group g, Step step, std::string part, int order, char way = 0) {
        at.push_back(group(g));
        at.push_back(std::move(step));
        out = {std::move(at), std::move(part), order, way};
        return true;
    };
    const Step jump{2, "Jump", "the start"}, fall{3, "Fall", "the loop"}, land{4, "Land", "the end"};
    if (starts(s, "landwlk")) return put(JumpAndFall, land, "Into a walk", 30);
    if (starts(s, "tumble")) return put(JumpAndFall, fall, "Tumble", 30);
    for (const auto& [word, step] : {std::pair<const char*, Step>{"jump", jump}, {"fall", fall}}) {
        if (!starts(s, word)) continue;
        const auto t = tail_of(name, from + 4);
        if (!t) return false;
        return put(JumpAndFall, step, t->direction || t->version || t->mark ? tail_part(*t) : "Straight", direction_order(t->direction) % 9,
                   t->direction);
    }
    if (starts(s, "land")) {
        const auto t = tail_of(name, from + 4);
        if (!t) return false;
        // The machine's own words: with an s "Land", without "Land Hard", with only an l "Splat".
        if (t->direction == 'l' && !t->mark && name[10] == ' ') return put(JumpAndFall, land, "Splat", 40);
        Tail u = *t;
        const bool soft = u.mark == 's' || u.direction == 's';
        if (u.mark == 's') u.mark = 0;
        if (u.direction == 's') u.direction = 0;
        std::string part = soft ? "Soft" : "Hard";
        also(part, tail_part(u));
        return put(JumpAndFall, land, part, (soft ? 10 : 20) + direction_order(u.direction) % 9, u.direction);
    }
    const auto glide = [&](const char* word, const char* what, int order) -> std::optional<bool> {
        if (!starts(s, word)) return std::nullopt;
        const auto t = tail_of(name, from + std::char_traits<char>::length(word));
        std::string part = what;
        if (t) {
            Tail u = *t;
            if (u.mark == 's') u.mark = 0;
            if (u.direction == 's') u.direction = 0;
            also(part, tail_part(u));
        }
        at.push_back(group(Glide));
        out = {std::move(at), std::move(part), order * 10 + (t ? direction_order(t->direction) % 9 : 0),
               t ? t->direction : '\0'};
        return true;
    };
    for (const auto& [word, what, order] : {std::tuple<const char*, const char*, int>{"gfall", "Glide", 1}, {"gboost", "Boost", 2},
                                            {"gland", "Land", 4}, {"ggrap", "Grapple", 3}})
        if (const auto r = glide(word, what, order)) return *r;
    if (mounted)
        for (const auto& [word, what, order] : {std::tuple<const char*, const char*, int>{"glide", "Glide", 1}, {"gdive", "Dive", 5},
                                                {"gflap", "Flap", 6}, {"gldroll", "Roll", 7}, {"gpullup", "Pull up", 8}})
            if (const auto r = glide(word, what, order)) return *r;
    return false;
}

/// A move (`?gm`, `?wm`, `umm`): the word starts at place 3.
/// @p ways: the model has this clip's forward, backward, left and right too (has_ways()).
Place move(const std::string& name, std::vector<Step> at, bool mounted, bool ways) {
    const std::string s = name.substr(3);
    Place out;
    const auto put = [&](Group g, std::string part, int order, char way = 0) {
        at.push_back(group(g));
        out = {std::move(at), std::move(part), order, way};
        return out;
    };
    for (const auto& [word, what, order] : {std::tuple<const char*, const char*, int>{"idle", "Idle", 1}, {"alert", "Ready", 2},
                                            {"kalert", "Kneel, ready", 3}, {"fidget", "Fidget", 4}}) {
        if (!starts(s, word)) continue;
        std::string more;  // "ummidleb", "ummidlelong"
        for (char c : s.substr(std::char_traits<char>::length(word)))
            if (c != ' ') more += c;
        std::string part = what;
        if (more == "s" && name[1] == 'w') more = "at the surface";  // as the swim clips have it
        if (more.size() == 1) more.insert(0, "version ");
        also(part, more);
        return put(Standing, std::move(part), order);
    }
    for (const auto& [word, gait] : {std::pair<const char*, int>{"limp", 0}, {"walk", 1}, {"run", 4}, {"sprint", 5}, {"swim", 8}}) {
        if (!starts(s, word)) continue;
        auto t = way_tail_of(name, 3 + std::char_traits<char>::length(word));
        if (!t) break;
        // PROVEN for the swim clips; ASSUMED on land, where the clip speeds of 382434 agree.
        if (gait == 8 || ways) t->direction = swim_direction(t->direction);
        const Gait& g = kGaits[static_cast<size_t>(gait)];
        std::string part;
        if (gait == 8 && t->direction == 's') {
            t->direction = 0;
            part = "At the surface";
        }
        also(part, tail_part(*t));
        at.push_back(group(Moving));
        at.push_back({g.order, g.name, "by direction"});
        return {std::move(at), std::move(part), direction_order(t->direction), t->direction};
    }
    if (starts(s, "turn"))
        if (const auto t = way_tail_of(name, 7); t && is_direction(t->direction)) return put(Turning, tail_part(*t), direction_order(t->direction), t->direction);
    for (const auto& [word, what, order] : {std::tuple<const char*, const char*, int>{"evade", "Evade", 1}, {"dodge", "Dodge", 2},
                                            {"slide", "Slide", 3}, {"bigjump", "Big jump", 4},
                                            // "Ground Evade Custom Dash / Flip / Spin" play these
                                            {"dash", "Dash", 5}, {"bound", "Flip", 6}, {"lotus", "Spin", 7}}) {
        if (!starts(s, word)) continue;
        auto t = tail_of(name, 3 + std::char_traits<char>::length(word));
        if (!t) break;
        if ((t->direction == 'f' || t->direction == 'b') && (t->mark == 'l' || t->mark == 'r')) {  // "ugmevade  fl"
            const bool left = t->mark == 'l';
            t->direction = t->direction == 'f' ? (left ? kForwardLeft : kForwardRight) : (left ? kBackLeft : kBackRight);
            t->mark = 0;
        }
        std::string part = what;
        also(part, tail_part(*t));
        return put(Dodge, std::move(part), order * 10 + direction_order(t->direction), t->direction);
    }
    if (starts(s, "draw") || starts(s, "kdraw")) return put(DrawAway, "Draw", 1);
    if (starts(s, "stow") || starts(s, "kstow")) return put(DrawAway, "Put away", 2);
    if (mounted && air(name, 3, at, true, out)) return out;
    return put(MoreMoves, "", 0);
}

Place hit(const std::string& name, std::vector<Step> at) {
    const std::string s = name.substr(3);
    at.push_back(group(Hits));
    const char d = is_direction(name[10]) ? name[10] : 0;
    const auto put = [&](std::string part, int order, char dir) {
        also(part, direction_name(dir));
        return Place{at, std::move(part), order * 10 + direction_order(dir), dir};
    };
    if (starts(s, "hitdown")) return put("Knocked down", 3, name[10] == ' ' ? '\0' : name[10]);
    if (starts(s, "hit")) return put(name[11] == 'l' ? "Large hit" : "Hit", name[11] == 'l' ? 2 : 1, d);
    if (starts(s, "push")) return put("Knocked back", 4, d);
    if (starts(s, "blowout")) return put("Blown away", 5, 0);
    if (starts(s, "getup")) return put("Get up", 6, d);
    if (starts(s, "stunned")) return put("Stunned", 7, 0);
    return put("", 8, 0);
}

Place death(const std::string& name, std::vector<Step> at) {
    at.push_back(group(Death));
    const std::string s = name.substr(3);
    for (const auto& [word, what, order] : {std::tuple<const char*, const char*, int>{"death", "Death", 5}, {"burn", "Death by fire", 6},
                                            {"freeze", "Death by ice", 7}, {"zap", "Death by lightning", 8}, {"choke", "Death by choking", 9}})
        if (starts(s, word)) return {std::move(at), what, order};
    return {std::move(at), "", 10};
}

/// Whether @p names holds the clip @p name for all of f, b, l and r in place of its last letter:
/// then a q, e, z or c there is a way between two, not a version.
bool has_ways(const std::vector<std::string>& names, std::string name) {
    while (!name.empty() && name.back() == ' ') name.pop_back();
    if (name.size() < 5 || name[name.size() - 2] != ' ' || std::string_view("qezc").find(name.back()) == std::string_view::npos) return false;
    for (char d : {'f', 'b', 'l', 'r'}) {
        name.back() = d;
        if (std::find(names.begin(), names.end(), name) == names.end()) return false;
    }
    return true;
}

/// The place of the clip named @p name (12 places, blanks for the empty ones), or nothing.
std::optional<Place> place_of(std::string name, const std::array<bool, 26>& stances, const std::string& label,
                              const std::vector<std::string>& names) {
    const bool ways = has_ways(names, name);
    name.resize(12, ' ');
    const char s = name[0], where = name[1], what = name[2];
    if (s < 'a' || s > 'z' || !stances[static_cast<size_t>(s - 'a')]) return std::nullopt;
    std::vector<Step> at = {{s == 'u' ? 0 : s, stance_label(s), ""}};
    Place out;
    const auto in = [&](Group g, std::string part = {}) {
        at.push_back(group(g));
        return Place{at, std::move(part), 0};
    };
    if (where == 'w') {
        // A word of its own may start like this: "awalk" beside the clips of stance a, "swarm".
        // The clips that a stance other than u and w has in water are its moves and attacks.
        if (s != 'u' && s != 'w' && (starts(name.substr(1), "walk") || (what != 'm' && what != 't' && what != 'a') || name[6] == ' '))
            return std::nullopt;
        if (name.find_first_not_of(' ', 3) == std::string::npos) return std::nullopt;
        if (what == 't' && starts(name.substr(3), "drown")) return in(Death, "Drown");
        at.push_back(group(Water));
        switch (what) {
        case 'm': return move(name, at, false, ways);
        case 't':
            if (transition(name.substr(3), at, out)) return out;
            return std::nullopt;
        case 'h': return hit(name, at);
        case 'd': return death(name, at);
        case 'a': return in(Attacks);
        case 'c': return in(Casts);
        case 'r': return in(Ranged);
        case 'i':
        case 'u': return in(Use);
        default: return std::nullopt;
        }
    }
    if (where == 'g') {
        switch (what) {
        case 'm': return move(name, at, false, ways);
        case 't':
            if (transition(name.substr(3), at, out)) return out;
            return in(MoreMoves);
        case 'h': return hit(name, at);
        case 'd': return death(name, at);
        case 'a': return in(Attacks);
        case 'c': return in(Casts);
        case 'r': return in(Ranged);
        case 'i':
        case 'u': return in(Use);
        case 'e': return in(Emotes, emote_label(label));
        default: return std::nullopt;
        }
    }
    if (where == 'a') {
        if (what == 'm' && air(name, 3, at, false, out)) return out;
        const std::string rest = name.substr(3);
        if (what == 't' && (starts(rest, "gidljmp") || starts(rest, "grunjmp"))) {
            const auto dir = is_direction(name[10]) ? name[10] : '\0';
            at.push_back(group(JumpAndFall));
            at.push_back({1, "Get ready to jump", ""});
            std::string part = rest[1] == 'i' ? "From idle" : "From a run";
            also(part, direction_name(dir));
            return Place{std::move(at), std::move(part), direction_order(dir) % 9, dir};
        }
        if (what == 't' && starts(rest, "tumgfal")) return in(Glide, "From a tumble");
        return std::nullopt;  // "damage", "campfire"
    }
    if (s != 'u') return std::nullopt;
    if (where == 'd') {  // on the ground, beaten
        Place p;
        const std::string rest = name.substr(3);
        switch (what) {
        case 'm': return in(Death, starts(rest, "alert") ? "Downed, ready" : "Downed");
        case 't':
            p = in(Death, starts(rest, "alive") ? "Get up again" : starts(rest, "dead") ? "Die" : starts(rest, "ended") ? "Finished off" : "");
            p.order = 2;
            return p;
        case 'a':
        case 'c':
        case 'r':
            p = in(Death, "Downed skill");
            p.order = 3;
            return p;
        default: return std::nullopt;
        }
    }
    if (where == 'm') {
        if (what == 't' && starts(name.substr(3), "down ")) return in(Death, "Go down");  // "Ground Downed" plays it
        at.push_back(group(Mount));
        switch (what) {
        case 'm': return move(name, at, true, ways);
        case 't':
            if (transition(name.substr(3), at, out)) return out;
            return in(MoreMoves);
        case 'a': return in(Attacks);
        case 'r': return in(Ranged);
        case 'e': return in(Emotes);
        default: return std::nullopt;
        }
    }
    return std::nullopt;
}

/// The part a plain name ends in ("castLoop"): its place in start, loop, end; 0 = none.
int plain_part(const std::string& name, std::string& base) {
    static constexpr std::pair<std::string_view, int> ends[] = {{"start", 1}, {"intro", 1}, {"begin", 1}, {"loop", 2}, {"end", 3}, {"outro", 3}};
    std::string s = name;
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const auto& [w, part] : ends)
        if (s.size() > w.size() && s.compare(s.size() - w.size(), w.size(), w) == 0) {
            base = s.substr(0, s.size() - w.size());
            while (!base.empty() && (base.back() == ' ' || base.back() == '_' || base.back() == '-')) base.pop_back();
            if (!base.empty()) return part;
        }
    base = s;
    return 0;
}

constexpr uint64_t kNameBits = 0x0FFFFFFFFFFFFFFFull;
constexpr int kOtherOrder = 1000;  // "Other" comes last

BlendNode& child(BlendNode& parent, const Step& s) {
    for (BlendNode& c : parent.children)
        if (c.clip < 0 && c.name == s.name && c.order == s.order) return c;
    BlendNode n;
    n.name = s.name;
    n.rule = s.rule;
    n.order = s.order;
    parent.children.push_back(std::move(n));
    return parent.children.back();
}

void sort_tree(BlendNode& n) {
    for (BlendNode& c : n.children) sort_tree(c);
    std::stable_sort(n.children.begin(), n.children.end(), [](const BlendNode& a, const BlendNode& b) {
        return a.order != b.order ? a.order < b.order : a.name < b.name;
    });
}

/// The clips' names without the part number, blanks kept; "" for a clip without a token.
std::vector<std::string> clip_names(const std::vector<BlendClip>& clips) {
    std::vector<std::string> names(clips.size());
    for (size_t i = 0; i < clips.size(); ++i)
        if (clips[i].token) names[i] = model::labelName64(clips[i].token & kNameBits);
    return names;
}

/// A letter is a stance when the model stands, moves or falls in it: "egifarm" is a clip
/// of stance e only beside "egmidle", and else a name of its own.
std::array<bool, 26> stances_of(const std::vector<std::string>& names) {
    std::array<bool, 26> stances{};
    stances['u' - 'a'] = true;
    for (const std::string& n : names) {
        if (n.size() < 6 || n[0] < 'a' || n[0] > 'z' || n[2] != 'm') continue;
        const auto has = [&](std::initializer_list<const char*> words) {
            return std::any_of(words.begin(), words.end(), [&](const char* w) { return n.compare(3, std::char_traits<char>::length(w), w) == 0; });
        };
        if ((n[1] == 'g' && has({"idle", "alert", "run", "walk", "sprint", "fidget", "draw", "stow", "turn", "limp", "evade"})) ||
            (n[1] == 'w' && has({"idle", "alert", "swim"})) || (n[1] == 'a' && has({"jump", "fall", "land"})))
            stances[static_cast<size_t>(n[0] - 'a')] = true;
    }
    return stances;
}

bool find_path(const BlendNode& n, int clip, std::vector<std::string>& path) {
    for (const BlendNode& c : n.children) {
        if (c.clip == clip && clip >= 0) return true;
        if (c.clip >= 0) continue;
        path.push_back(c.name);
        if (find_path(c, clip, path)) return true;
        path.pop_back();
    }
    return false;
}

} // namespace

std::string stance_label(char stance) {
    switch (stance) {
    case 'u': return "Unarmed";
    case 'w': return "One-handed";
    case 'g': return "Greatsword";
    case 'h': return "Hammer";
    case 's': return "Staff";
    default: return std::string("Stance ") + stance;
    }
}

BlendNode propose_blend_tree(const std::vector<BlendClip>& clips) {
    const std::vector<std::string> names = clip_names(clips);
    const std::array<bool, 26> stances = stances_of(names);

    BlendNode root;
    struct Family {
        std::vector<size_t> clips;
        Place place;
    };
    std::map<std::string, Family> families;  // by name without its part
    for (size_t i = 0; i < clips.size(); ++i) {
        std::string key;
        std::optional<Place> p;
        if (clips[i].token) p = place_of(names[i], stances, names[i], names);
        if (p) {
            key = "t" + names[i];
        } else {
            p = Place{{{kOtherOrder, kBlendOther, ""}}, "", 0};
            std::string base;
            plain_part(clips[i].token ? names[i] : clips[i].name, base);
            key = "p" + base;
        }
        Family& f = families[key];
        if (f.clips.empty()) f.place = std::move(*p);
        f.clips.push_back(i);
    }

    for (auto& [key, f] : families) {
        struct Member {
            size_t clip;
            int part;   // 0 whole, 1 start, 2 loop, 3 end, 4 a version
            unsigned number;
        };
        std::vector<Member> members;
        bool parts[4] = {};
        for (size_t i : f.clips) {
            const unsigned v = static_cast<unsigned>(clips[i].token >> 60);
            std::string base;
            int part = v == 4 ? 1 : v == 8 ? 2 : v == 12 ? 3 : v ? 4 : 0;
            if (key[0] == 'p' && !part) part = plain_part(clips[i].token ? names[i] : clips[i].name, base);
            if (part < 4) parts[part] = true;
            members.push_back({i, part, v});
        }
        BlendNode* at = &root;
        for (const Step& s : f.place.path) at = &child(*at, s);
        const bool branch = members.size() > 1 && int(parts[1]) + int(parts[2]) + int(parts[3]) >= 1 &&
                            int(parts[0]) + int(parts[1]) + int(parts[2]) + int(parts[3]) >= 2;
        if (branch) {
            BlendNode n;
            // The family is named as its clips are, without the part.
            n.name = key[0] == 't' ? names[f.clips.front()] : key.substr(1);
            n.part = f.place.part;
            n.rule = "start, loop, end";
            n.order = f.place.order;
            at->children.push_back(std::move(n));
            at = &at->children.back();
        }
        static const char* const kParts[4] = {"Whole", "Start", "Loop", "End"};
        for (const Member& m : members) {
            BlendNode n;
            n.clip = static_cast<int>(m.clip);
            n.name = clips[m.clip].name;
            if (n.name.empty()) n.name = names[m.clip].empty() ? "clip " + std::to_string(m.clip + 1) : names[m.clip];
            if (branch) {
                n.part = m.part < 4 ? kParts[m.part] : "Version " + std::to_string(m.number);
                n.order = m.part;
            } else {
                n.part = f.place.part;
                if (m.part >= 1 && m.part <= 3) also(n.part, kParts[m.part]);
                if (m.part == 4) also(n.part, "Version " + std::to_string(m.number));
                n.order = f.place.order;
            }
            at->children.push_back(std::move(n));
        }
    }
    sort_tree(root);
    // One stance needs no level of its own.
    size_t groups = 0;
    for (const BlendNode& c : root.children) groups += c.order != kOtherOrder;
    if (groups == 1 && root.children.front().order != kOtherOrder) {
        BlendNode only = std::move(root.children.front());
        root.children.erase(root.children.begin());
        root.children.insert(root.children.begin(), std::make_move_iterator(only.children.begin()), std::make_move_iterator(only.children.end()));
    }
    return root;
}

std::vector<BlendTag> blend_tags(const std::vector<BlendClip>& clips) {
    const std::vector<std::string> names = clip_names(clips);
    const std::array<bool, 26> stances = stances_of(names);
    std::vector<BlendTag> tags(clips.size());
    for (size_t i = 0; i < clips.size(); ++i) {
        std::optional<Place> p;
        if (clips[i].token) p = place_of(names[i], stances, names[i], names);
        if (p && !p->path.empty()) tags[i] = {p->path.front().name, p->path.front().order, direction_name(p->direction)};
        else tags[i] = {kBlendOther, kOtherOrder, ""};
    }
    return tags;
}

std::vector<std::string> blend_path(const BlendNode& root, int clip) {
    std::vector<std::string> path;
    if (!find_path(root, clip, path)) path.clear();
    return path;
}

} // namespace castlemist::ripper
