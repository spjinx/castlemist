/// @file
/// @brief The lists of Tools > Emotes and finishers (castlemist/ui/shell_emotes.h): the names, who has which move,
///        the filters. Pure.

#include "castlemist/ui/shell_emotes.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <map>
#include <set>

#include "castlemist/ripper/animator.h"

#include "detail/app_state.h"

namespace castlemist::ui::shell {

namespace fx = castlemist::skillfx;

namespace {

constexpr uint64_t kName = 0x0FFFFFFFFFFFFFFFull;

bool has(const std::vector<uint64_t>& sorted, uint64_t x) { return std::ranges::binary_search(sorted, x); }

/// The clips of a body that play for an emote.
std::vector<uint64_t> parts_of(uint64_t clip, const std::vector<uint64_t>& names, const std::vector<uint64_t>& body) {
    if (clip >> 60 && has(body, clip)) return {clip};
    std::vector<uint64_t> have;   // only those asked for, so that the search stays short
    for (const uint64_t n : names)
        if (has(body, n)) have.push_back(n);
    std::vector<uint64_t> out;
    for (const int i : stage_find_clips(names, have)) out.push_back(have[static_cast<size_t>(i)]);
    return out;
}

/// What the effects show, as one line: the same for two emotes that look and sound alike.
std::string look_of(const fx::BookEmote& e) {
    std::string out;
    for (const fx::EmoteEffect& x : e.effects) {
        const fx::SkillPart& p = x.part;
        for (const uint64_t v : {uint64_t(p.kind), uint64_t(p.model), uint64_t(p.sound), p.clip, p.bone, uint64_t(p.last_ms), uint64_t(p.picture), uint64_t(x.race), uint64_t(x.sex),
                                 uint64_t(x.held), uint64_t(p.stays), uint64_t(std::bit_cast<uint32_t>(p.scale))})
            out += std::to_string(v) + ",";
        for (const float f : x.from) out += std::to_string(static_cast<int>(f * 10)) + ",";
        for (const auto& [cue, at] : p.cues) out += std::to_string(cue) + ",";
        if (!p.model && !p.sound && !p.picture) out += std::to_string(p.pack) + ":" + std::to_string(p.offset);
        out += ";";
    }
    return out;
}

struct Named {
    std::string name;
    bool by_clip = false;
};
Named name_of(const EmoteContent::Texts& t, uint64_t clip) {
    if (std::string says = fx::emote_text_words(t.says); !says.empty()) return {std::move(says), false};
    const std::string raw = castlemist::model::labelName64(clip & kName);
    if (std::string known = ripper::emote_label(raw); !known.empty()) return {std::move(known), true};
    std::string words = fx::emote_clip_words(raw);
    return {words.empty() ? "Emote" : std::move(words), true};
}

std::string bodies_line(uint16_t bodies, size_t creatures) {
    if (const int n = std::popcount(bodies); n == static_cast<int>(kEmoteBodies)) return "All ten bodies";
    else if (n) return std::to_string(n) + " of the ten bodies";
    return creatures ? "Creatures" : "";
}

} // namespace

const char* emote_body_name(size_t body) {
    static constexpr const char* kNames[kEmoteBodies] = {"Asura male", "Asura female", "Charr male", "Charr female", "Human male",
                                                         "Human female", "Norn male", "Norn female", "Sylvari male", "Sylvari female"};
    return body < kEmoteBodies ? kNames[body] : "";
}
const char* emote_body_race(size_t body) {
    static constexpr const char* kRaces[] = {"Asura", "Charr", "Human", "Norn", "Sylvari"};
    return body < kEmoteBodies ? kRaces[body / 2] : "";
}

CreatureMoves find_creature_moves(const fx::EmoteBook& book, const std::function<std::vector<uint64_t>(uint32_t)>& moves, const std::function<bool()>& stop) {
    CreatureMoves out;
    std::map<uint64_t, std::vector<uint64_t>> wanted;   // by the name without a part's number: the emotes' clips
    for (const fx::BookEmote& e : book.emotes)
        if (auto& w = wanted[e.clip & kName]; e.clip & kName && std::ranges::find(w, e.clip) == w.end()) w.push_back(e.clip);
    std::set<uint32_t> seen;
    for (size_t i = 0; i < book.bodies.size(); ++i) {
        if (stop && stop()) return out;
        if (!seen.insert(book.bodies[i].model).second) continue;
        ++out.models;
        for (const uint64_t token : moves(book.bodies[i].model)) {
            const auto at = wanted.find(token & kName);
            if (at == wanted.end()) continue;
            for (const uint64_t clip : at->second) {
                if (clip >> 60 && clip != token) continue;
                CreatureMoves::Has& h = out.of[clip];
                if (h.bodies.empty() || h.bodies.back() != i) h.bodies.push_back(static_cast<uint32_t>(i));
                const uint64_t part = token >> 60;
                h.parts |= static_cast<uint8_t>(part == 4 ? 2 : part == 8 ? 4 : part == 12 ? 8 : 1);
            }
        }
    }
    return out;
}

EmoteList list_emotes(const EmoteContent& content, const CreatureMoves* who) {
    EmoteList out;
    const auto& book = content.book;
    // The same clip and the same effects: one row.
    std::map<std::pair<uint64_t, std::string>, std::vector<size_t>> alike;
    for (size_t i = 0; i < book.emotes.size(); ++i) alike[{book.emotes[i].clip, look_of(book.emotes[i])}].push_back(i);
    static const EmoteContent::Texts kNoTexts;
    const auto texts = [&](size_t i) -> const EmoteContent::Texts& { return i < content.texts.size() ? content.texts[i] : kNoTexts; };
    std::unordered_map<uint64_t, std::vector<uint64_t>> names;   // by clip: what the body may play for it
    for (const auto& [what, all] : alike) {
        const uint64_t clip = what.first;
        // The one a player has gives the name, then one with a text, then the first.
        const size_t best = *std::ranges::min_element(all, {}, [&](size_t i) {
            const bool says = !fx::emote_text_words(texts(i).says).empty();
            return std::pair(says ? (texts(i).for_players ? 0 : 1) : 2, book.emotes[i].id);
        });
        EmoteEntry e;
        e.at = best;
        e.id = book.emotes[best].id;
        for (const size_t i : all) {
            e.ids.push_back(book.emotes[i].id);
            e.for_players |= texts(i).for_players;
            if (e.command.empty()) e.command = fx::emote_command(texts(i).unlock);
        }
        std::ranges::sort(e.ids);
        const Named named = name_of(texts(best), clip);
        e.name = named.name, e.by_clip = named.by_clip;
        e.effects = !book.emotes[best].effects.empty();
        auto& may = names[clip];
        if (may.empty()) may = stage_clip_names(clip, 'u', content.fallbacks);
        for (size_t b = 0; b < kEmoteBodies; ++b) {
            const std::vector<uint64_t> parts = parts_of(clip, may, content.moves[b]);
            if (parts.empty()) continue;
            e.bodies |= static_cast<uint16_t>(1u << b);
            e.stands_in |= (parts.front() & kName) != (ripper::fill_stance(clip, 'u') & kName);
            for (const uint64_t p : parts) e.goes_on |= p >> 60 == 8;
        }
        const CreatureMoves::Has* owners = nullptr;
        if (who)
            if (const auto at = who->of.find(clip); at != who->of.end()) owners = &at->second;
        if (owners) {
            e.creatures = owners->bodies.size();
            if (!e.bodies) e.goes_on = owners->parts & 4;
        }
        e.goes_on |= has(content.goes_round, clip);
        const std::string raw = castlemist::model::labelName64(clip & kName);
        std::vector<std::string> about;
        if (!e.command.empty()) about.push_back(e.command);
        if (e.by_clip) about.push_back("named after its clip");
        if (const std::string line = bodies_line(e.bodies, e.creatures); !line.empty()) about.push_back(line);
        else if (who) about.push_back("nobody has this move");
        for (const std::string& a : about) e.about += (e.about.empty() ? "" : ", ") + a;
        if (!e.about.empty() && e.about[0] >= 'a' && e.about[0] <= 'z') e.about[0] = static_cast<char>(e.about[0] - 'a' + 'A');
        e.key = e.name + "\n" + e.command + "\n" + raw;
        for (const size_t i : all)   // every way the game says it
            e.key += "\n" + texts(i).says + "\n" + texts(i).says_to;
        e.key = lower_text(e.key);
        out.emotes.push_back(std::move(e));
    }
    for (size_t i = 0; i < book.finishers.size(); ++i) {
        const fx::BookFinisher& f = book.finishers[i];
        EmoteEntry e;
        e.id = f.id, e.ids = {f.id}, e.at = i;
        e.for_players = true, e.effects = !f.effects.empty();
        e.bodies = static_cast<uint16_t>((1u << kEmoteBodies) - 1);
        if (content.finishers)
            for (size_t k = 0; k < content.finishers->list.size(); ++k)
                if (const MountThing& t = content.finishers->list[k]; t.kind == MountKind::Finisher && t.id == f.id) {
                    if (k < content.finishers->names.size()) e.name = content.finishers->names[k].text;
                    e.icon = t.icon;
                }
        if (e.name.empty()) e.name = "Finisher " + std::to_string(f.id);
        size_t models = 0;
        for (const fx::FinisherEffect& x : f.effects) models += x.part.model != 0;
        e.about = models > 1 ? std::to_string(models) + " effects" : models ? "" : "No effect in the files";
        e.key = lower_text(e.name);
        out.finishers.push_back(std::move(e));
    }
    const auto order = [who](const EmoteEntry& e) { return std::tuple(e.by_clip, lower_text(e.name), who && !e.bodies && !e.creatures, e.id); };
    std::ranges::sort(out.emotes, {}, order);
    // The ones without a name last, by number.
    std::ranges::sort(out.finishers, {}, [](const EmoteEntry& e) {
        const bool nameless = e.name == "Finisher " + std::to_string(e.id);
        return std::tuple(nameless, nameless ? std::string() : lower_text(e.name), e.id);
    });
    // Several with one name: the clip tells them apart.
    std::unordered_map<std::string, int> same;
    for (const EmoteEntry& e : out.emotes) ++same[lower_text(e.name)];
    for (EmoteEntry& e : out.emotes)
        if (const uint64_t clip = book.emotes[e.at].clip; same[lower_text(e.name)] > 1 && clip)
            e.about += (e.about.empty() ? "Clip " : ", clip ") + castlemist::model::labelName64(clip & kName);
    return out;
}

const char* emote_filter_name(EmoteFilter filter) {
    static constexpr const char* kNames[kEmoteFilters] = {"All emotes", "A player can do it", "A player's body has it", "Only creatures do it",
                                                          "Nobody has the move", "With effects", "Goes on until you stop it"};
    return kNames[static_cast<size_t>(filter)];
}

bool emote_fits(const EmoteEntry& e, EmoteFilter filter) {
    switch (filter) {
        case EmoteFilter::All: return true;
        case EmoteFilter::Players: return e.for_players && e.bodies;
        case EmoteFilter::Bodies: return e.bodies != 0;
        case EmoteFilter::Creatures: return !e.bodies && e.creatures;
        case EmoteFilter::Nobody: return !e.bodies && !e.creatures;
        case EmoteFilter::Effects: return e.effects;
        case EmoteFilter::GoesOn: return e.goes_on;
    }
    return false;
}

std::vector<uint32_t> find_emotes(const std::vector<EmoteEntry>& all, EmoteFilter filter, const std::string& typed) {
    const std::string text = lower_text(typed);
    std::vector<std::string> words;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find(' ', at), text.size());
        if (end > at) words.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    uint32_t number = 0;
    if (words.size() == 1 && words[0].size() < 9 && words[0].find_first_not_of("0123456789") == std::string::npos) number = static_cast<uint32_t>(std::stoul(words[0]));
    std::vector<uint32_t> out;
    for (size_t i = 0; i < all.size(); ++i) {
        const EmoteEntry& e = all[i];
        if (!emote_fits(e, filter)) continue;
        if (std::ranges::all_of(words, [&](const std::string& w) { return e.key.find(w) != std::string::npos; }) || (number && std::ranges::find(e.ids, number) != e.ids.end()))
            out.push_back(static_cast<uint32_t>(i));
    }
    return out;
}

std::vector<BodyClip> act_body_clips(const fx::ActShow& act) {
    std::vector<BodyClip> out;
    double at = 0;
    for (const fx::ActClip& c : act.clips) {
        if (c.kind == fx::ActClip::Lies) {
            at += fx::kLiesBefore;   // breathing: nothing to hear before it starts
            continue;
        }
        const int times = act.loops && c.kind == fx::ActClip::Round ? act.rounds : 1;
        for (int n = 0; n < times; ++n) out.push_back({at, c.name, c.seconds}), at += c.seconds;
    }
    const std::vector<BodyClip> effects = effect_body_clips(act.effect_clips);
    out.insert(out.end(), effects.begin(), effects.end());
    return out;
}

EmoteShown how_much_shown(const EmoteContent& content, const EmoteEntry& e, bool finisher) {
    const auto draws = [](const fx::SkillPart& p) { return p.model || p.sound || !p.cues.empty() || p.picture || fx::glows(p) || p.shake; };
    if (finisher) {
        const auto& all = content.book.finishers[e.at].effects;
        if (all.empty()) return EmoteShown::Nothing;
        return std::ranges::all_of(all, [&](const fx::FinisherEffect& x) { return draws(x.part); }) ? EmoteShown::Whole : EmoteShown::NotAll;
    }
    if (!e.bodies && !e.creatures) return EmoteShown::NoBody;
    return std::ranges::all_of(content.book.emotes[e.at].effects, [&](const fx::EmoteEffect& x) { return draws(x.part); }) ? EmoteShown::Whole : EmoteShown::NotAll;
}

} // namespace castlemist::ui::shell
