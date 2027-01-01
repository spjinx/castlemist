/// @file
/// @brief Tools > Mounts and more, the part without a window: the list and its search, and what a
///        model's clips are called (castlemist/ui/shell_mounts.h).

#include "castlemist/ui/shell_mounts.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <span>

#include "detail/app_state.h"

#include "castlemist/ripper/blend_tree.h"
#include "castlemist/ui/shell_move.h"

namespace castlemist::ui::shell {

namespace {

struct KindWords {
    const char *many, *one, *favorite;
};
const KindWords& words(MountKind kind) {
    static constexpr KindWords k[kMountKinds] = {
        {"Raptor", "Raptor skin", "mount-skin"},
        {"Springer", "Springer skin", "mount-skin"},
        {"Skimmer", "Skimmer skin", "mount-skin"},
        {"Jackal", "Jackal skin", "mount-skin"},
        {"Griffon", "Griffon skin", "mount-skin"},
        {"Roller Beetle", "Roller Beetle skin", "mount-skin"},
        {"Skyscale", "Skyscale skin", "mount-skin"},
        {"Warclaw", "Warclaw skin", "mount-skin"},
        {"Siege Turtle", "Siege Turtle skin", "mount-skin"},
        {"Skiff", "Skiff skin", "mount-skin"},
        {"Chairs and others", "Chair or other seat", "mount-skin"},
        {"Gliders", "Glider", "glider"},
        {"Jade bots", "Jade bot skin", "jade-bot"},
        {"Mail carriers", "Mail carrier", "mail-carrier"},
        {"Magic doors", "Magic door", "magic-door"},
        {"Fishing rods", "Fishing rod", "fishing-rod"},
        {"Gathering tools", "Gathering tool", "gathering-tool"},
        {"Finishers", "Finisher", "finisher"},
    };
    return k[static_cast<size_t>(kind)];
}

MountKind kind_of(collect::MoreKind kind) {
    static_assert(static_cast<size_t>(MountKind::JadeBot) + collect::kMoreKinds == kMountKinds);
    return static_cast<MountKind>(static_cast<size_t>(MountKind::JadeBot) + static_cast<size_t>(kind));
}

/// A chair and another seat are one kind here.
MountKind kind_of(collect::Mount mount) {
    static_assert(static_cast<size_t>(collect::Mount::Skiff) == static_cast<size_t>(MountKind::Skiff));
    return mount > collect::Mount::Skiff ? MountKind::Other : static_cast<MountKind>(mount);
}

bool is_mine(const collect::Collectible& c) { return c.kind == collect::Kind::Mount || c.kind == collect::Kind::Glider; }

// ------------------------------------------------------------------ moves --

using Names = std::vector<const char*>;   // the first that the model has
struct Wanted {
    const char* label;
    std::vector<Names> steps;   // one that is missing is left out, but not the first
    bool all_over = false;
};

const std::vector<Wanted>& mount_wants(MountKind kind) {
    static const std::vector<std::vector<Wanted>> all = [] {
        std::vector<std::vector<Wanted>> out(static_cast<size_t>(MountKind::Glider));
        const std::vector<Wanted> own[] = {
            {{"Leap", {{"umaleap"}}}},
            {{"High jump", {{"ummability04"}, {"ummability08"}}}},
            {{"Rise", {{"ummability04"}, {"ummability08"}}}},
            {{"Dash", {{"ummdash"}}}},
            {{"Glide", {{"ummglide f"}}}, {"Dive", {{"ummgdive f"}}}, {"Flap", {{"ummgflap f"}}}},
            {{"Special skill", {{"ummability04"}, {"ummability08"}}}},
            {{"Fly", {{"ummglide f"}}}, {"Hover", {{"ummhover"}}}, {"Breath", {{"umabreath04"}, {"umabreath08"}, {"umabreath12"}}, true}},
            {{"Dodge", {{"ummevade f"}}}},
            {{"Slam", {{"ummslam"}}}, {"Hover", {{"ugmhover", "ummhover"}}}},
        };
        for (size_t k = 0; k < out.size(); ++k) {
            out[k] = {{"Stand", {{"ummidle", "ummidleb"}}},
                      {"Walk", {{"ummwalk f"}}},
                      {"Run", {{"ummrun f"}}},
                      {"Sprint", {{"ummsprint f"}}},
                      {"Jump", {{"ummjump", "ummjumpb", "ummjump f"}, {"ummfall04", "ummfallb04", "ummfall", "ummfall f04", "ummfall f"}, {"ummland s", "ummlandb s", "ummland fs"}}, true}};
            if (k < std::size(own)) out[k].insert(out[k].end(), own[k].begin(), own[k].end());
            out[k].push_back({"Attack", {{"ummengage", "umaengage", "umaengage04"}}});
            out[k].push_back({"Get on", {{"ummmount"}}});
            out[k].push_back({"Get off", {{"ummunmount"}}});
        }
        return out;
    }();
    return all[static_cast<size_t>(kind)];
}

const std::vector<Wanted>& wants(MountKind kind) {
    if (kind < MountKind::Glider) return mount_wants(kind);
    // The number behind a name is a part: 04 the start, 08 what goes on, 12 the end.
    static const std::vector<Wanted> glider = {
        {"Glide", {{"glider08", "glider", "gliderback08", "gliderback"}}},
        {"Open", {{"glider04", "gliderback04"}, {"glider08", "gliderback08"}}},
        {"Close", {{"glider12", "gliderback12", "stowinga"}, {"stoweda"}}},
        {"On the back", {{"stoweda"}}},
    };
    static const std::vector<Wanted> bot = {
        {"Stand", {{"ugmidle"}}},
        {"Walk", {{"ugmwalk f"}}},
        {"Run", {{"ugmrun f"}}},
        {"Wake up", {{"ugmunlurk"}, {"ugmidle"}}},
        {"Go to sleep", {{"ugmlurk"}}},
        {"Work", {{"ugiwork04"}, {"ugiwork08"}, {"ugiwork12"}}, true},
        {"Harvest", {{"ugiharvest04"}, {"ugiharvest08"}, {"ugiharvest12"}}, true},
        {"Power up", {{"ugipower04"}, {"ugipower08"}, {"ugipower12"}}, true},
        {"Waypoint", {{"ugiwayp"}}},
        {"Rescue", {{"ugirescue"}}},
        {"Glide", {{"ugiglide"}}},
    };
    static const std::vector<Wanted> mail = {
        {"Get mail", {{"getmail", "eventgetmail"}}},
        {"Send mail", {{"sendmail", "eventsendmail"}}},
        {"Delivery", {{"launch", "launch01", "castc"}}},
    };
    static const std::vector<Wanted> door = {
        {"Open", {{"open04"}, {"open08"}}},
        {"Close", {{"open12", "close04"}, {"close08", "close"}}},
        {"Closed", {{"close08", "close"}}},
    };
    static const std::vector<Wanted> rod = {
        {"Hold", {{"pgmidle", "drawna"}}},
        {"Cast", {{"pgmcasta"}}},
        {"Reel left", {{"pgmreell"}}},
        {"Reel right", {{"pgmreelr"}}},
        {"Catch", {{"pgmcatch"}}},
        {"Lose it", {{"pgmfail"}}},
    };
    static const std::vector<Wanted> tool = {
        {"Hold", {{"drawna08", "drawna"}}},
        {"Draw", {{"drawinga", "drawna04"}, {"drawna08", "drawna"}}},
    };
    static const std::vector<Wanted> finisher = {
        {"Finish", {{"launch", "launch01"}}},
        {"Gold", {{"launchgold"}}},
        {"Silver", {{"launhsilver", "launchsilver"}}},
        {"Bronze", {{"launchbronze"}}},
    };
    switch (kind) {
    case MountKind::Glider: return glider;
    case MountKind::JadeBot: return bot;
    case MountKind::MailCarrier: return mail;
    case MountKind::Door: return door;
    case MountKind::FishingRod: return rod;
    case MountKind::Tool: return tool;
    default: return finisher;
    }
}

const ripper::BlendNode* leaf_of(const ripper::BlendNode& node, int clip) {
    if (node.clip == clip) return &node;
    for (const ripper::BlendNode& c : node.children)
        if (const auto* found = leaf_of(c, clip)) return found;
    return nullptr;
}

} // namespace

const char* mount_kind_name(MountKind kind) { return words(kind).many; }
const char* mount_kind_word(MountKind kind) { return words(kind).one; }
bool mount_rideable(MountKind kind) { return kind <= MountKind::Glider; }
const char* mount_favorite_kind(MountKind kind) { return words(kind).favorite; }

std::optional<MountKind> mount_kind_of_favorite(const std::string& word) {
    for (size_t k = 0; k < kMountKinds; ++k)
        if (word == words(static_cast<MountKind>(k)).favorite) return static_cast<MountKind>(k);
    return std::nullopt;
}

// ------------------------------------------------------------------- list --

std::shared_ptr<const MountList> make_mount_list(const MountContent& content, MountNames names) {
    auto out = std::make_shared<MountList>();
    struct Numbered {
        MountThing thing;
        size_t name;
    };
    std::vector<Numbered> all;
    for (const collect::Collectible& c : content.mounts.list) {
        if (!is_mine(c)) continue;
        MountThing t;
        t.kind = c.kind == collect::Kind::Glider ? MountKind::Glider : kind_of(c.mount());
        t.id = c.id, t.about_text = c.about_text, t.item = c.item, t.icon = c.icon;
        t.models = c.models, t.dyes = c.dyes;
        if (c.sound) t.sounds.assign(c.models.size(), c.sound);
        if (c.models.empty()) t.no_model = collect::no_model_text(c.no_model);
        if (t.kind == MountKind::Glider)
            for (const uint32_t m : t.models) {
                const auto held = content.more.gliders.find(m);
                t.clips.push_back(held == content.more.gliders.end() ? 0 : held->second.clip);
                t.sounds.push_back(held == content.more.gliders.end() ? 0 : held->second.sound);
            }
        all.push_back({std::move(t), all.size()});
    }
    for (const collect::MoreSkin& s : content.more.list) {
        MountThing t;
        t.kind = kind_of(s.kind);
        if (s.kind == collect::MoreKind::Tool) t.use = collect::tool_word(s.use);
        t.id = s.id, t.about_text = s.about_text, t.item = s.item, t.icon = s.icon;
        t.models = s.models, t.clips = s.clips, t.sounds = s.sounds, t.dyes = s.dyes;
        if (s.models.empty()) t.no_model = "The game's data names no model for it.";
        all.push_back({std::move(t), all.size()});
    }
    names.resize(all.size());
    std::ranges::stable_sort(all, {}, [](const Numbered& n) { return std::pair{n.thing.kind, n.thing.id}; });
    for (Numbered& n : all) {
        collect::Name& name = names[n.name];
        out->keys.push_back(lower_text(name.text + "\n" + mount_kind_word(n.thing.kind) + "\n" + mount_kind_name(n.thing.kind) + "\n" + n.thing.use));
        out->names.push_back(std::move(name));
        out->list.push_back(std::move(n.thing));
    }
    out->gliders = content.more.gliders;
    return out;
}

MountNames name_mounts(const MountContent& content, const cmap::TextSource& texts, const std::function<std::string(uint32_t, uint32_t)>& known,
                       const std::function<bool()>& stop) {
    std::vector<collect::Collectible> list;
    for (const collect::Collectible& c : content.mounts.list)
        if (is_mine(c)) list.push_back(c);
    MountNames out = collect::name_collectibles(list, texts, known, stop);
    // The others by the same rules: the name known already, the own text, the item's.
    std::vector<collect::Collectible> more;
    for (const collect::MoreSkin& s : content.more.list) {
        collect::Collectible c;
        c.kind = collect::Kind::Glider;
        c.id = s.id, c.name_text = s.name_text, c.item = s.item, c.item_text = s.item_text;
        more.push_back(std::move(c));
    }
    MountNames theirs = collect::name_collectibles(more, texts, {}, stop);
    if (out.size() != list.size() || theirs.size() != more.size()) return {};   // stopped
    for (size_t i = 0; known && i < theirs.size(); ++i) {
        const collect::MoreSkin& s = content.more.list[i];
        std::string name = known(collect::content_type(s.kind), s.id);
        if (name.empty() && s.item && !s.name_text) name = known(35, s.item);
        if (!name.empty()) theirs[i] = {std::move(name), collect::Name::From::Known, 0};
    }
    std::ranges::move(theirs, std::back_inserter(out));
    return out;
}

size_t MountView::count(int kind) const {
    if (kind >= 0) return kinds[static_cast<size_t>(kind)];
    size_t n = 0;
    for (size_t k = 0; k < (kind == kAllMounts ? static_cast<size_t>(MountKind::Other) : kMountKinds); ++k) n += kinds[k];
    return n;
}
size_t MountView::with_model(int kind) const {
    if (kind >= 0) return models[static_cast<size_t>(kind)];
    size_t n = 0;
    for (size_t k = 0; k < (kind == kAllMounts ? static_cast<size_t>(MountKind::Other) : kMountKinds); ++k) n += models[k];
    return n;
}

MountView view_mounts(const MountList& all, const MountQuery& q) {
    using By = LinkSearch::By;
    MountView out;
    if (q.search.by == By::OtherLink) return out;
    const auto found = [&](size_t i) {
        const MountThing& t = all.list[i];
        if (q.search.by == By::Link) return q.search.kind == chat::kItemLinks && t.item && t.item == q.search.id;
        if (q.search.by == By::Id && t.id == q.search.id) return true;
        return std::ranges::all_of(q.search.words, [&](const std::string& w) { return all.keys[i].find(w) != std::string::npos; });
    };
    for (size_t i = 0; i < all.list.size(); ++i) {
        if (!found(i)) continue;
        const MountThing& t = all.list[i];
        const auto kind = static_cast<size_t>(t.kind);
        ++out.kinds[kind], out.models[kind] += !t.models.empty();
        const bool here = q.kind == kEveryMountKind || (q.kind == kAllMounts ? t.kind < MountKind::Other : q.kind == static_cast<int>(kind));
        // A pasted link shows what it is of, whatever is picked at the left.
        if (here || q.search.by == By::Link) out.rows.push_back(static_cast<uint32_t>(i));
    }
    if (q.search.by == By::Id)
        std::ranges::stable_partition(out.rows, [&](uint32_t i) { return all.list[i].id == q.search.id; });
    return out;
}

// ------------------------------------------------------------------ moves --

MountHearing mount_hearing(const MountMove& move, const std::vector<MoveClip>& clips, uint32_t script, double seconds) {
    MountHearing out;
    double at = 0, before = 0, round = 0;   // before what is played over and over, and that
    const size_t n = move.clips.size(), first = move.all_over || !n ? 0 : n - 1;
    const auto length = [&](size_t i) { return static_cast<double>(clips[static_cast<size_t>(move.clips[i])].seconds); };
    for (size_t i = 0; i < n; ++i) (i < first ? before : round) += length(i);
    if (!script) return out;
    out.what.cues = {{.script = script, .held = true}};
    out.what.total = std::max(seconds, before + round);
    if (before + round < kStillClip) return out;
    const auto play = [&](size_t i) {
        out.what.clips.push_back({.at = at, .clip = clips[static_cast<size_t>(move.clips[i])].token, .seconds = length(i), .script = script});
        at += length(i);
    };
    for (size_t i = 0; i < first; ++i) play(i);
    const int rounds = round < kStillClip ? 1 : static_cast<int>(std::ceil(seconds / round));   // a door that is open stays so
    for (int r = 0; r < rounds; ++r)
        for (size_t i = first; i < n; ++i) play(i);
    if (round >= kStillClip) out.what.total = at;
    out.again = before;
    return out;
}

std::vector<MountMove> mount_moves(MountKind kind, const std::vector<MoveClip>& clips, uint64_t own) {
    std::vector<std::string> names;   // as they are asked for
    for (const MoveClip& c : clips) names.push_back(lower_text(move_clip_label(c.name)));
    std::vector<char> used(clips.size());
    std::vector<MountMove> out;
    const auto find = [&](std::span<const char* const> any) {
        for (const char* want : any)
            for (size_t i = 0; i < names.size(); ++i)
                if (names[i] == want) return static_cast<int>(i);
        return -1;
    };
    const auto add = [&](std::string label, std::vector<int> steps, bool all_over) {
        MountMove m;
        m.label = std::move(label), m.clips = std::move(steps), m.all_over = all_over;
        for (const int c : m.clips) {
            const auto i = static_cast<size_t>(c);
            used[i] = 1;
            m.clip += (m.clip.empty() ? "" : ", ") + move_clip_label(clips[i].name);
            m.seconds += clips[i].seconds;
        }
        out.push_back(std::move(m));
    };
    for (const Wanted& w : wants(kind)) {
        std::vector<int> steps;
        for (const Names& step : w.steps) {
            const int at = find(std::span(step.begin(), step.size()));
            if (at < 0 && steps.empty()) break;
            if (at >= 0) steps.push_back(at);
        }
        if (!steps.empty()) add(w.label, std::move(steps), w.all_over);
    }
    // What the game's effect plays, when it is none of these.
    for (size_t i = 0; own && i < clips.size(); ++i)
        if (clips[i].token == own && !used[i] && clips[i].seconds >= kStillClip) {
            add("As in the game", {static_cast<int>(i)}, false);
            std::ranges::rotate(out, out.end() - 1);
            break;
        }
    // The rest pose moves by itself on models without any other clip.
    const auto rest_pose = [&](size_t i) { return names[i].starts_with("zeropose"); };
    if (out.empty() || std::ranges::all_of(out, [](const MountMove& m) { return m.seconds < kStillClip; }))
        for (size_t i = clips.size(); i-- > 0;)
            if (rest_pose(i) && clips[i].seconds >= kStillClip && !used[i]) {
                add("Move", {static_cast<int>(i)}, false);
                std::ranges::rotate(out, out.end() - 1);
                break;
            }

    // Every other one, in words where its name follows the game's rules.
    std::vector<ripper::BlendClip> all;
    for (const MoveClip& c : clips) all.push_back({c.token, c.name, c.seconds, 0});
    const ripper::BlendNode tree = ripper::propose_blend_tree(all);
    std::vector<std::pair<int, MountMove>> rest;
    for (size_t i = 0; i < clips.size(); ++i) {
        if (used[i] || rest_pose(i) || clips[i].seconds < kStillClip) continue;
        MountMove m;
        m.clips = {static_cast<int>(i)};
        m.seconds = clips[i].seconds;
        m.clip = move_clip_label(clips[i].name);
        const std::vector<std::string> path = ripper::blend_path(tree, static_cast<int>(i));
        const ripper::BlendNode* leaf = leaf_of(tree, static_cast<int>(i));
        if (path.empty() || path.back() == ripper::kBlendOther) {
            m.label = m.clip, m.group = "Other";
        } else {
            m.label = move_clip_label(path.back());
            if (leaf && !leaf->part.empty() && leaf->part != m.label) m.label += ", " + lower_text(leaf->part);
            m.group = path.size() > 1 ? path[path.size() - 2] : path.back();
        }
        rest.emplace_back(m.group == "Other", std::move(m));
    }
    // Words that say the same of two clips say too little: the clip's own name then.
    std::map<std::pair<std::string, std::string>, int> same;
    for (const auto& [other, m] : rest) ++same[{m.group, m.label}];
    for (auto& [other, m] : rest)
        if (same[{m.group, m.label}] > 1) m.label = m.clip;
    std::ranges::stable_sort(rest, {}, &std::pair<int, MountMove>::first);
    // Those of a group together, in the order the groups came.
    std::vector<std::string> groups;
    for (const auto& [other, m] : rest)
        if (std::ranges::find(groups, m.group) == groups.end()) groups.push_back(m.group);
    for (const std::string& g : groups)
        for (auto& [other, m] : rest)
            if (m.group == g && !m.clips.empty()) out.push_back(std::move(m)), m.clips.clear();
    return out;
}

} // namespace castlemist::ui::shell
