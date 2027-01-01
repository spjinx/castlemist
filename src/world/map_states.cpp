/// @file
/// @brief What comes and goes on a map (castlemist/world/map_states.h).

#include "castlemist/world/map_states.h"

#include "castlemist/format/content_schema.h"
#include "castlemist/world/dat_read.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>

namespace castlemist::world {

namespace nd = castlemist::cntc;

namespace {

constexpr uint32_t kTagType = 160, kEffectType = 272, kSwitchType = 273, kAreaType = 106;
constexpr uint32_t kMostActs = 4096, kMostStates = 256;
constexpr uint32_t kAreaTags = 0x50;   ///< a sound area's list of tags: pointer, count

using Kind = MapChoice::Kind;
using Link = MapStatePack::Link;

const nd::Ref* ref_at(const nd::Object& o, uint32_t field) {
    const auto it = std::find_if(o.refs.begin(), o.refs.end(), [&](const nd::Ref& r) { return r.field == field; });
    return it == o.refs.end() ? nullptr : &*it;
}

Link link_of(const nd::Ref& r) { return {r.target_file_index, r.target_offset, r.external}; }

/// Where the list named at @p field starts, counted from the object, and how many it has (0: none that reads).
std::pair<uint32_t, uint32_t> list_at(const nd::Pack& p, const nd::Object& o, uint32_t field, uint32_t stride, uint32_t most) {
    const nd::Ref* r = ref_at(o, field);
    const uint32_t n = p.u32(o, field + 8);
    if (!r || r->external || n == 0 || n > most || r->target_offset < o.begin || r->target_offset >= o.end) return {0, 0};
    if (uint64_t(r->target_offset) + uint64_t(n) * stride > o.end) return {0, 0};
    return {r->target_offset - o.begin, n};
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

/// The festivals the switches are known to be (docs/research/gw2-engine-map-drawing.md, chapter 1).
struct Festival { const char* code; const char* name; bool likely; };
constexpr Festival kFestivals[] = {
    {"G2iza.sO5Pp", "Halloween", false},
    {"ZkHqR.tMoC0", "Wintersday", false},
    {"G2iza.AfWL7", "Wintersday", false},
    {"ZkHqR.05Wjn", "Lunar New Year", false},
    {"ZkHqR.BWPaB", "Dragon Bash", true},
    {"ZkHqR.tP5zD", "Birthday", false},
    {"ZkHqR.QC2U/", "Festival of the Four Winds", true},
    {"ZkHqR.YgFnj", "Summer festival", true},
    {"ZkHqR.eEz3I", "Super Adventure Festival", true},
};

const Festival* festival_of(const std::string& code) {
    for (const Festival& f : kFestivals)
        if (code == f.code) return &f;
    return nullptr;
}

/// The guild halls: their buildings start finished, not on their first state.
bool is_guild_hall(uint32_t mapFile) {
    return mapFile == 1255378 || mapFile == 1256064 || mapFile == 1843274 || mapFile == 2648082;
}

std::string clip_name(uint64_t clip) { return castlemist::model::labelName64(clip); }

std::string clip_word(uint64_t clip) {
    const std::string s = clip_name(clip);
    return s == "zeropose" ? "at rest" : s.empty() ? "a clip" : s;
}

std::string capital(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

/// What an effect does on one map, in short.
struct Look {
    std::set<uint32_t> shows, hides;     ///< props
    std::set<uint32_t> lampsOn, lampsOff;
    uint64_t clip = 0;                   ///< the first clip it plays
    bool blends = false, touches = false;
    bool all() const { return (!shows.empty() || !lampsOn.empty()) && hides.empty() && lampsOff.empty(); }
    bool none() const { return (!hides.empty() || !lampsOff.empty()) && shows.empty() && lampsOn.empty(); }
    bool neither() const { return shows.empty() && hides.empty() && lampsOn.empty() && lampsOff.empty(); }
};

class Builder {
public:
    Builder(const WorldScene& scene, MapChoices& out) : scene_(scene), out_(out) {}

    void run() {
        find_tags();
        if (out_.tags.empty()) return;
        std::set<uint32_t> inSwitch, switched;   // effects, and tags on this map that a switch sets
        for (const MapSwitch& s : out_.table->switches) {
            inSwitch.insert(s.effects.begin(), s.effects.end());
            std::optional<MapChoice> row = row_of(s.effects, s.code, s.id);
            if (!row) continue;
            switched.insert(row->tags.begin(), row->tags.end());
            out_.rows.push_back(std::move(*row));
        }
        // Effects without a switch: those with the same tags are the states of one thing.
        std::map<std::vector<uint32_t>, std::vector<uint32_t>> alone;
        for (uint32_t e = 0; e < out_.table->effects.size(); ++e) {
            if (inSwitch.count(e)) continue;
            const std::vector<uint32_t> tags = tags_of(e);
            if (tags.empty() || std::all_of(tags.begin(), tags.end(), [&](uint32_t t) { return switched.count(t) != 0; })) continue;
            std::vector<uint32_t>& list = alone[tags];
            // The same list twice (two steps of a story share it) is one state.
            if (std::none_of(list.begin(), list.end(), [&](uint32_t x) { return effect(x).acts == effect(e).acts; })) list.push_back(e);
        }
        for (auto& [tags, list] : alone) {
            if (list.size() < 2) continue;   // nothing says what undoes it
            std::stable_sort(list.begin(), list.end(), [&](uint32_t a, uint32_t b) { return first_shown(a) < first_shown(b); });
            if (std::optional<MapChoice> row = row_of(list, effect(list[0]).code, 0)) out_.rows.push_back(std::move(*row));
        }
        name_rows();
        add_common_row();
    }

private:
    const WorldScene& scene_;
    MapChoices& out_;
    std::map<MapTag, uint32_t> tagAt_;

    const MapEffect& effect(uint32_t e) const { return out_.table->effects[e]; }

    void find_tags() {
        const auto& layers = scene_.environment.layers;
        std::set<MapTag> used;
        for (const MapEffect& e : out_.table->effects)
            for (const MapAct& a : e.acts) used.insert(a.tag);
        std::map<uint32_t, std::vector<uint32_t>> ofLayer;   // layer number -> places of its tags
        for (const auto& L : layers.layers)
            for (const auto& m : L.meta) {
                if (m == MapTag{} || !used.count(m)) continue;
                const auto [it, added] = tagAt_.try_emplace(m, static_cast<uint32_t>(out_.tags.size()));
                if (added) out_.tags.push_back({m, {}, {}});
                ofLayer[L.id].push_back(it->second);
            }
        if (out_.tags.empty()) return;

        // What each record of the chunk is tagged with; its layerIds are a bit mask, 32 layers a word.
        using Records = std::vector<std::pair<uint64_t, std::vector<uint32_t>>>;
        const auto tags_by_guid = [&](const Records& records) {
            std::unordered_map<uint64_t, std::vector<uint32_t>> got;
            for (const auto& [guid, words] : records) {
                std::vector<uint32_t>& to = got[guid];
                for (const auto& [layer, tags] : ofLayer) {
                    if (layer / 32 >= words.size() || !(words[layer / 32] >> (layer % 32) & 1)) continue;
                    for (const uint32_t t : tags)
                        if (std::find(to.begin(), to.end(), t) == to.end()) to.push_back(t);
                }
            }
            return got;
        };
        const auto ofProp = tags_by_guid(layers.props);
        for (uint32_t i = 0; i < scene_.props.size(); ++i) {
            auto it = ofProp.find(scene_.props[i].own);
            if (it == ofProp.end()) it = ofProp.find(scene_.props[i].guid);
            if (it == ofProp.end()) continue;
            for (const uint32_t t : it->second) out_.tags[t].props.push_back(i);
        }
        const auto ofLamp = tags_by_guid(layers.lights);
        const auto& groups = scene_.environment.lights.groups;
        for (uint32_t i = 0; i < groups.size(); ++i)
            if (const auto it = ofLamp.find(groups[i].guid); it != ofLamp.end())
                for (const uint32_t t : it->second) out_.tags[t].lamps.push_back(i);
    }

    /// What @p t stands on here, null when nothing.
    const MapTagged* tagged(const MapTag& t, uint32_t* at = nullptr) const {
        const auto it = tagAt_.find(t);
        if (it == tagAt_.end()) return nullptr;
        const MapTagged& g = out_.tags[it->second];
        if (g.props.empty() && g.lamps.empty()) return nullptr;
        if (at) *at = it->second;
        return &g;
    }

    std::vector<uint32_t> tags_of(uint32_t e) const {
        std::set<uint32_t> got;
        if (e >= out_.table->effects.size()) return {};
        for (const MapAct& a : effect(e).acts)
            if (uint32_t t = 0; tagged(a.tag, &t)) got.insert(t);
        return {got.begin(), got.end()};
    }

    /// Orders versions without a switch: by the first thing each of them shows.
    std::pair<uint32_t, uint32_t> first_shown(uint32_t e) const {
        uint32_t t = UINT32_MAX;
        for (const MapAct& a : effect(e).acts)
            if (uint32_t at = 0; a.kind == MapAct::Kind::Show && tagged(a.tag, &at)) t = std::min(t, at);
        return {t, effect(e).id};
    }

    Look look(uint32_t e) const {
        Look k;
        if (e >= out_.table->effects.size()) return k;
        for (const MapAct& a : effect(e).acts) {
            const MapTagged* g = tagged(a.tag);
            if (!g) continue;
            if (a.kind == MapAct::Kind::Show || a.kind == MapAct::Kind::Hide) {
                const bool on = a.kind == MapAct::Kind::Show;
                for (const uint32_t p : g->props) {
                    (on ? k.shows : k.hides).insert(p);
                    (on ? k.hides : k.shows).erase(p);
                }
                for (const uint32_t l : g->lamps) {
                    (on ? k.lampsOn : k.lampsOff).insert(l);
                    (on ? k.lampsOff : k.lampsOn).erase(l);
                }
            } else if (std::any_of(g->props.begin(), g->props.end(), [&](uint32_t p) { return out_.animated[p] != 0; })) {
                if (a.kind == MapAct::Kind::Blend) k.blends = true;
                else if (!k.clip) k.clip = a.clip;
            } else {
                continue;   // these props play nothing
            }
            k.touches = true;
        }
        return k;
    }

    /// Counts the props and lamps of the row's tags.
    void count(MapChoice& row, const std::set<uint32_t>& tags) const {
        std::set<uint32_t> props, lamps;
        for (const uint32_t t : tags) {
            props.insert(out_.tags[t].props.begin(), out_.tags[t].props.end());
            lamps.insert(out_.tags[t].lamps.begin(), out_.tags[t].lamps.end());
        }
        row.tags.assign(tags.begin(), tags.end());
        row.props = props.size();
        row.lamps = lamps.size();
    }

    std::optional<MapChoice> row_of(const std::vector<uint32_t>& effects, const std::string& code, uint32_t id) const {
        std::vector<Look> looks;
        for (const uint32_t e : effects) looks.push_back(look(e));
        const auto any = [&](auto&& f) { return std::any_of(looks.begin(), looks.end(), f); };
        if (!any([](const Look& k) { return k.touches; })) return std::nullopt;

        MapChoice row;
        row.code = code;
        row.id = id;
        std::set<uint32_t> tags;
        for (const uint32_t e : effects)
            for (const uint32_t t : tags_of(e)) tags.insert(t);
        count(row, tags);

        const bool plain = !any([](const Look& k) { return !(k.all() || k.none() || k.neither()); });
        const bool hides = any([](const Look& k) { return !k.hides.empty() || !k.lampsOff.empty(); });
        const bool hall = is_guild_hall(scene_.mapFileId);
        const bool built = hall && any([](const Look& k) { return k.clip && clip_name(k.clip) == "rebuild"; });
        if (festival_of(code)) row.kind = Kind::Festival;
        else if (!hides && any([](const Look& k) { return k.clip || k.blends; })) row.kind = Kind::Clip;
        else if (built || !plain) row.kind = Kind::Version;
        else row.kind = row.props == 0 ? Kind::Light : Kind::OnOff;
        row.start = start_of(row.kind, hall, looks);
        name_states(row, built, looks, effects);
        return row;
    }

    /// The state of a normal day.
    static int start_of(Kind kind, bool hall, const std::vector<Look>& looks) {
        const auto first = [&](auto&& f) {
            const auto it = std::find_if(looks.begin(), looks.end(), f);
            return it == looks.end() ? -1 : static_cast<int>(it - looks.begin());
        };
        const auto plays = [&](const char* name) { return first([&](const Look& k) { return k.clip && clip_name(k.clip) == name; }); };
        int start = -1;
        switch (kind) {
        case Kind::Festival: start = first([](const Look& k) { return k.none(); }); break;
        case Kind::Version:
            if (!hall) break;
            start = plays("on");
            if (start < 0) {
                const auto shown = [](const Look& k) { return k.shows.size() + k.lampsOn.size(); };
                start = static_cast<int>(std::max_element(looks.begin(), looks.end(), [&](const Look& a, const Look& b) { return shown(a) < shown(b); }) - looks.begin());
            }
            break;
        case Kind::OnOff:
        case Kind::Light: start = first([](const Look& k) { return k.all(); }); break;
        case Kind::Clip:
            start = plays("on");
            if (start < 0) start = plays("zeropose");
            break;
        }
        return std::max(start, 0);
    }

    static void name_states(MapChoice& row, bool built, const std::vector<Look>& looks, const std::vector<uint32_t>& effects) {
        int demolished = 0;
        for (size_t i = 0; i < looks.size(); ++i) {
            const Look& k = looks[i];
            const std::string clip = k.clip ? clip_name(k.clip) : std::string();
            std::string name;
            if (row.kind == Kind::Version) {
                if (built && clip == "demolish") name = demolished++ ? "Half built" : "Not built";
                else if (built && clip == "rebuild") name = "Being built";
                else if (built && clip == "on") name = "Done";
                else name = "Version " + std::to_string(i + 1);
            } else if (k.none()) name = "Off";
            else if (k.blends) name = "Set by the guild";
            else if (k.clip && (row.kind == Kind::Clip || k.neither())) name = capital(clip_word(k.clip));
            else if (k.all()) name = "On";
            else name = "As it is";
            row.states.push_back({std::move(name), effects[i]});
        }
        // Two states with one name differ in their clip; if not, they get numbers.
        const auto same = [&](size_t i, size_t end) {
            return std::count_if(row.states.begin(), row.states.begin() + static_cast<ptrdiff_t>(end), [&](const auto& s) { return s.name == row.states[i].name; });
        };
        std::vector<std::string> names;
        for (size_t i = 0; i < looks.size(); ++i)
            names.push_back(row.states[i].name + (same(i, looks.size()) > 1 && looks[i].clip ? " (" + clip_word(looks[i].clip) + ")" : std::string()));
        for (size_t i = 0; i < looks.size(); ++i) row.states[i].name = names[i];
        for (size_t i = looks.size(); i-- > 0;)
            if (const auto before = same(i, i); before > 0) row.states[i].name += " " + std::to_string(before + 1);
    }

    static std::string row_word(const MapChoice& r) {
        switch (r.kind) {
        case Kind::Festival: return festival_name(r.code);
        case Kind::Version: return "Building";
        case Kind::OnOff: return "Things";
        case Kind::Light: return "Lights";
        case Kind::Clip: break;
        }
        return "Moving things";
    }

    void name_rows() {
        std::stable_sort(out_.rows.begin(), out_.rows.end(), [](const MapChoice& a, const MapChoice& b) {
            return a.kind != b.kind ? a.kind < b.kind : a.props + a.lamps > b.props + b.lamps;
        });
        std::map<std::string, int> all, at;
        for (const MapChoice& r : out_.rows) ++all[row_word(r)];
        for (MapChoice& r : out_.rows) {
            const std::string word = row_word(r);
            r.name = all[word] > 1 ? word + " " + std::to_string(++at[word]) : word;
            const Festival* f = festival_of(r.code);
            r.hint = (f && f->likely ? word + " (likely). " : std::string()) + "Code " + r.code +
                     (r.id ? ", number " + std::to_string(r.id) : std::string());
        }
    }

    /// The keeps of a World versus World map change together: one row in front of the buildings that sets
    /// all of them that have three versions.
    void add_common_row() {
        const auto building = std::find_if(out_.rows.begin(), out_.rows.end(), [](const MapChoice& r) { return r.kind == Kind::Version; });
        const size_t place = static_cast<size_t>(building - out_.rows.begin());
        MapChoice all;
        std::set<uint32_t> tags;
        for (size_t r = place; r < out_.rows.size(); ++r) {
            const MapChoice& row = out_.rows[r];
            if (row.kind != Kind::Version || row.states.size() != 3 || is_guild_hall(scene_.mapFileId)) continue;
            all.members.push_back(static_cast<uint32_t>(r + 1));   // the new row goes in front of them
            tags.insert(row.tags.begin(), row.tags.end());
        }
        if (all.members.size() < 3) return;
        all.code = "all-buildings";
        all.name = "All buildings";
        all.hint = "Sets the " + std::to_string(all.members.size()) + " buildings with 3 versions at once";
        for (int s = 1; s <= 3; ++s) all.states.push_back({"Version " + std::to_string(s), UINT32_MAX});
        count(all, tags);
        out_.rows.insert(out_.rows.begin() + static_cast<ptrdiff_t>(place), std::move(all));
    }
};

void apply_effect(const MapChoices& c, const MapEffect& e, MapShown& s) {
    for (const MapAct& a : e.acts) {
        const auto it = std::find_if(c.tags.begin(), c.tags.end(), [&](const MapTagged& t) { return t.tag == a.tag; });
        if (it == c.tags.end()) continue;
        if (a.kind == MapAct::Kind::Clip) {
            for (const uint32_t p : it->props)
                if (c.animated[p]) s.clip[p] = a.clip;
        } else if (a.kind != MapAct::Kind::Blend) {
            const uint8_t on = a.kind == MapAct::Kind::Show;
            for (const uint32_t p : it->props) {
                s.prop[p] = on;
                if (!e.keepsCollision) s.solid[p] = on;
            }
            for (const uint32_t l : it->lamps) s.lamp[l] = on;
        }
    }
    for (const auto& [area, on] : e.sounds) s.areas[area] = on;
}

} // namespace

// ---- the content packs -------------------------------------------------------

MapStatePack map_state_part(const nd::Pack& p) {
    MapStatePack out;
    for (const nd::Object& o : p.objects) {
        if (o.type == kTagType) {
            MapTag t{};
            for (uint32_t k = 0; k < 4; ++k) t[k] = p.u32(o, k * 4);
            out.tags[o.begin] = t;
        } else if (o.type == kEffectType) {
            MapStatePack::Effect e;
            e.at = o.begin;
            e.effect.id = p.u32(o, 0x14);
            if (!o.name_from_owner) e.effect.code = o.code_name;
            e.effect.keepsCollision = (p.u32(o, 0x48) & 1) != 0;
            const auto [acts, n] = list_at(p, o, 0x28, 0x18, kMostActs);
            for (uint32_t i = 0; i < n; ++i) {
                const uint32_t at = acts + i * 0x18, kind = p.u32(o, at + 8);
                const nd::Ref* tag = ref_at(o, at + 0x10);
                if (!tag || kind > 3) continue;
                MapAct a;
                a.kind = static_cast<MapAct::Kind>(kind);
                if (const nd::Ref* clip = kind == 2 ? ref_at(o, at) : nullptr;
                    clip && !clip->external && uint64_t(clip->target_offset) + 8 <= p.content.size())
                    std::memcpy(&a.clip, p.content.data() + clip->target_offset, 8);
                e.effect.acts.push_back(a);
                e.tags.push_back(link_of(*tag));
            }
            const auto [sounds, m] = list_at(p, o, 0x38, 0x10, kMostActs);
            for (uint32_t i = 0; i < m; ++i)
                if (const nd::Ref* tag = ref_at(o, sounds + i * 0x10)) {
                    e.effect.sounds.push_back({0, p.u32(o, sounds + i * 0x10 + 8) == 0});
                    e.soundTags.push_back(link_of(*tag));
                }
            out.effects.push_back(std::move(e));
        } else if (o.type == kSwitchType) {
            MapStatePack::Switch s;
            s.row.id = p.u32(o, 0x14);
            if (!o.name_from_owner) s.row.code = o.code_name;
            const auto [list, n] = list_at(p, o, 0x28, 8, kMostStates);
            for (uint32_t i = 0; i < n; ++i)
                if (const nd::Ref* r = ref_at(o, list + i * 8)) s.effects.push_back(link_of(*r));
            out.switches.push_back(std::move(s));
        } else if (o.type == kAreaType && p.u32(o, kAreaTags + 8)) {
            // The list lies in the bytes of the place object behind the area.
            const nd::Ref* r = ref_at(o, kAreaTags);
            const uint32_t n = p.u32(o, kAreaTags + 8);
            if (!r || r->external || n > kMostStates) continue;
            const auto next = std::upper_bound(p.objects.begin(), p.objects.end(), r->target_offset,
                                               [](uint32_t at, const nd::Object& x) { return at < x.begin; });
            if (next == p.objects.begin()) continue;
            const nd::Object& holder = *std::prev(next);
            MapStatePack::Area a;
            a.dataId = p.u32(o, 0x14);
            for (uint32_t i = 0; i < n; ++i)
                if (const nd::Ref* tag = ref_at(holder, r->target_offset - holder.begin + i * 8)) a.tags.push_back(link_of(*tag));
            if (!a.tags.empty()) out.areas.push_back(std::move(a));
        }
    }
    return out;
}

MapStateTable link_map_states(const std::vector<MapStatePack>& parts) {
    MapStateTable out;
    using Place = std::pair<uint32_t, uint32_t>;   // pack, offset
    const auto place = [](uint32_t from, const Link& l) { return Place{l.other ? l.pack : from, l.at}; };

    std::vector<std::pair<Place, const MapStatePack::Effect*>> effects;
    std::map<Place, std::vector<uint32_t>> areasOf;   // by their tag
    for (uint32_t i = 0; i < parts.size(); ++i) {
        for (const auto& e : parts[i].effects) effects.push_back({{i, e.at}, &e});
        for (const auto& a : parts[i].areas)
            for (const Link& l : a.tags) areasOf[place(i, l)].push_back(a.dataId);
    }
    std::stable_sort(effects.begin(), effects.end(), [](const auto& a, const auto& b) { return a.second->effect.id < b.second->effect.id; });

    std::map<Place, uint32_t> effectAt;
    for (const auto& [at, e] : effects) {
        MapEffect to = e->effect;
        to.acts.clear();
        to.sounds.clear();
        for (size_t k = 0; k < e->effect.acts.size(); ++k) {
            const Place t = place(at.first, e->tags[k]);
            if (t.first >= parts.size()) continue;
            const auto it = parts[t.first].tags.find(t.second);
            if (it == parts[t.first].tags.end() || it->second == MapTag{}) continue;
            to.acts.push_back(e->effect.acts[k]);
            to.acts.back().tag = it->second;
        }
        for (size_t k = 0; k < e->effect.sounds.size(); ++k)
            if (const auto it = areasOf.find(place(at.first, e->soundTags[k])); it != areasOf.end())
                for (const uint32_t id : it->second) to.sounds.push_back({id, e->effect.sounds[k].second});
        effectAt[at] = static_cast<uint32_t>(out.effects.size());
        out.effects.push_back(std::move(to));
    }
    for (uint32_t i = 0; i < parts.size(); ++i)
        for (const auto& s : parts[i].switches) {
            MapSwitch to = s.row;
            for (const Link& l : s.effects) {
                const auto it = effectAt.find(place(i, l));
                to.effects.push_back(it == effectAt.end() ? UINT32_MAX : it->second);
            }
            out.switches.push_back(std::move(to));
        }
    std::stable_sort(out.switches.begin(), out.switches.end(), [](const MapSwitch& a, const MapSwitch& b) { return a.id < b.id; });
    return out;
}

std::shared_ptr<const MapStateTable> read_map_states(Gw2Dat& dat, unsigned threads, const std::function<bool()>& stop) {
    // One archive is open at a time; a patched one has another time or size.
    static std::mutex busy;
    static std::string keptFor;
    static std::shared_ptr<const MapStateTable> kept;
    const std::lock_guard<std::mutex> lock(busy);
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(std::filesystem::path(dat.file_info.file_path), ec);
    const std::string key = dat.file_info.file_path + "|" + std::to_string(dat.file_info.file_size) + "|" +
                            std::to_string(ec ? 0 : static_cast<long long>(time.time_since_epoch().count()));
    if (kept && keptFor == key) return kept;

    constexpr size_t kMostPacks = 64;
    std::vector<std::optional<MapStatePack>> got(kMostPacks);
    std::atomic<size_t> next{0}, end{kMostPacks};   // end: the first file id that is no content pack
    std::atomic<bool> gaveUp{false};
    const auto work = [&] {
        for (size_t i; !gaveUp && (i = next++) < end;) {
            if (stop && stop()) {
                gaveUp = true;
                return;
            }
            const uint32_t id = castlemist::cschema::CONTENT_ROOT_FILE_ID + static_cast<uint32_t>(i);
            MapStatePack part;
            bool pack = true;
            try {
                const std::optional<std::vector<uint8_t>> bytes = read_file_bytes(dat, id);
                pack = bytes && bytes->size() >= 12 && std::memcmp(bytes->data() + 8, "cntc", 4) == 0;
                if (pack)
                    if (const auto p = nd::parse_pack(*bytes, 0, id)) part = map_state_part(*p);
            } catch (const std::exception&) {}   // an unreadable pack keeps its place: links count packs
            if (pack) {
                got[i] = std::move(part);
                continue;
            }
            size_t was = end;
            while (i < was && !end.compare_exchange_weak(was, i)) {}
        }
    };
    {
        std::vector<std::thread> pool;
        for (unsigned t = 0; t < std::max(1u, threads); ++t) pool.emplace_back(work);
        for (std::thread& t : pool) t.join();
    }
    if (gaveUp) return nullptr;
    std::vector<MapStatePack> parts;
    for (size_t i = 0; i < end && got[i]; ++i) parts.push_back(std::move(*got[i]));
    kept = std::make_shared<const MapStateTable>(link_map_states(parts));
    keptFor = key;
    return kept;
}

// ---- one map -----------------------------------------------------------------

std::string festival_name(const std::string& code) {
    const Festival* f = festival_of(code);
    return f ? f->name : "";
}

MapChoices map_choices(const WorldScene& scene, std::shared_ptr<const MapStateTable> table) {
    MapChoices out;
    out.table = std::move(table);
    if (!out.table) return out;
    // The game plays no clip on a prop of the big lists of copies.
    for (const PropInstance& p : scene.props) out.animated.push_back(p.group != "propInstanceArray");
    Builder(scene, out).run();
    return out;
}

MapShown show_everything(const WorldScene& scene, const MapChoices& choices) {
    MapShown s;
    s.prop.assign(scene.props.size(), 1);
    s.solid.assign(scene.props.size(), 1);
    s.clip.assign(scene.props.size(), 0);
    s.lamp.assign(scene.environment.lights.groups.size(), 1);
    s.picked.assign(choices.rows.size(), -1);
    return s;
}

MapShown show_normal_day(const WorldScene& scene, const MapChoices& choices) {
    MapShown s = show_everything(scene, choices);
    for (size_t r = choices.rows.size(); r-- > 0;)
        if (choices.rows[r].members.empty()) pick_state(choices, r, choices.rows[r].start, s);
    return s;
}

void pick_state(const MapChoices& c, size_t row, int state, MapShown& s) {
    if (row >= c.rows.size() || state < 0 || static_cast<size_t>(state) >= c.rows[row].states.size()) return;
    const MapChoice& r = c.rows[row];
    if (r.members.empty()) {
        const uint32_t e = r.states[static_cast<size_t>(state)].effect;
        if (e < c.table->effects.size()) apply_effect(c, c.table->effects[e], s);
        s.picked[row] = state;
    }
    for (const uint32_t m : r.members) pick_state(c, m, state, s);
    // A row that sets others says what they have in common.
    for (size_t i = 0; i < c.rows.size(); ++i) {
        const std::vector<uint32_t>& members = c.rows[i].members;
        if (members.empty()) continue;
        const int one = s.picked[members.front()];
        s.picked[i] = std::all_of(members.begin(), members.end(), [&](uint32_t m) { return s.picked[m] == one; }) ? one : -1;
    }
}

int bring_prop(const MapChoices& c, uint32_t prop, MapShown& s) {
    if (s.shows(prop)) return -1;
    for (size_t row = 0; row < c.rows.size(); ++row) {
        const MapChoice& r = c.rows[row];
        if (std::none_of(r.tags.begin(), r.tags.end(), [&](uint32_t t) { return std::ranges::find(c.tags[t].props, prop) != c.tags[t].props.end(); })) continue;
        for (size_t state = 0; state < r.states.size(); ++state) {
            MapShown next = s;
            pick_state(c, row, static_cast<int>(state), next);
            if (!next.shows(prop)) continue;
            s = std::move(next);
            return static_cast<int>(row);
        }
    }
    return -1;
}

bool shown_by_words(const WorldScene& scene, const MapChoices& c, const std::string& words, MapShown& out, std::string& why) {
    out = show_normal_day(scene, c);
    for (size_t from = 0; from <= words.size();) {
        const size_t comma = std::min(words.find(',', from), words.size());
        std::string word = words.substr(from, comma - from);
        from = comma + 1;
        while (!word.empty() && word.front() == ' ') word.erase(word.begin());
        while (!word.empty() && word.back() == ' ') word.pop_back();
        const std::string low = lower(word);
        if (word.empty() || low == "normal") continue;
        if (low == "all" || low == "everything") {
            out = show_everything(scene, c);
            continue;
        }
        const size_t eq = word.rfind('=');
        const std::string name = word.substr(0, eq), state = eq == std::string::npos ? "on" : lower(word.substr(eq + 1));
        bool found = false;
        for (size_t r = 0; r < c.rows.size(); ++r) {
            const MapChoice& row = c.rows[r];
            if (row.code != name && lower(row.name) != lower(name) &&
                !(row.kind == Kind::Festival && lower(festival_name(row.code)) == lower(name)))
                continue;
            found = true;
            size_t pick = 0;
            while (pick < row.states.size() && lower(row.states[pick].name) != state && std::to_string(pick + 1) != state) ++pick;
            if (pick == row.states.size()) {
                why = "\"" + row.name + "\" has no state \"" + state + "\"; it has:";
                for (size_t i = 0; i < row.states.size(); ++i) why += (i ? ", " : " ") + row.states[i].name;
                return false;
            }
            pick_state(c, r, static_cast<int>(pick), out);
        }
        if (!found) {
            why = "nothing on this map is called \"" + name + "\"";
            return false;
        }
    }
    return true;
}

std::string words_of(const MapChoices& c, const MapShown& s) {
    const size_t n = std::min(c.rows.size(), s.picked.size());
    bool all = false;   // from everything on: some row was never set
    for (size_t r = 0; r < n; ++r) all = all || (c.rows[r].members.empty() && s.picked[r] < 0);
    std::string out = all ? "all" : "";
    for (size_t r = 0; r < n; ++r) {
        if (!c.rows[r].members.empty() || s.picked[r] < 0 || (!all && s.picked[r] == c.rows[r].start)) continue;
        out += (out.empty() ? "" : ",") + c.rows[r].code + "=" + std::to_string(s.picked[r] + 1);
    }
    return out.empty() ? "normal" : out;
}

bool choice_place(const WorldScene& scene, const MapChoices& c, size_t row, const MapShown& shown, float middle[3], float& reach) {
    if (row >= c.rows.size()) return false;
    std::vector<uint32_t> rows{static_cast<uint32_t>(row)};
    rows.insert(rows.end(), c.rows[row].members.begin(), c.rows[row].members.end());
    std::vector<std::array<float, 3>> there, all;
    for (const uint32_t r : rows)
        for (const uint32_t t : c.rows[r].tags) {
            for (const uint32_t p : c.tags[t].props) {
                const float* w = scene.props[p].world;
                if (!std::isfinite(w[12]) || !std::isfinite(w[13]) || !std::isfinite(w[14])) continue;
                all.push_back({w[12], w[13], w[14]});
                if (shown.shows(p)) there.push_back(all.back());
            }
            for (const uint32_t g : c.tags[t].lamps)
                for (const auto& l : scene.environment.lights.lights)
                    if (l.groupIndex == static_cast<int>(g)) all.push_back({l.position[0], l.position[1], l.position[2]});
        }
    const std::vector<std::array<float, 3>>& of = there.empty() ? all : there;
    if (of.empty()) return false;
    // A festival stands in many places of a city, and the middle of them all is a roof between: the most crowded place.
    constexpr float kNear = 1500.0f;
    constexpr size_t kTried = 2000;
    const auto off = [](const std::array<float, 3>& p, const std::array<float, 3>& q) { return std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]); };
    const std::array<float, 3>* best = nullptr;
    size_t most = 0;
    double least = 0;
    for (size_t i = 0; i < of.size(); i += 1 + of.size() / kTried) {
        size_t n = 0;
        double sum = 0;
        for (const auto& p : of)
            if (const float d = off(of[i], p); d <= kNear) {
                ++n;
                sum += d;
            }
        if (!n || (best && (n < most || (n == most && sum >= least)))) continue;
        best = &of[i];
        most = n;
        least = sum;
    }
    if (!best) return false;   // no place is a number
    std::vector<float> v;
    for (const auto& p : of)
        if (const float d = off(*best, p); d <= kNear) v.push_back(d);
    std::copy(best->begin(), best->end(), middle);
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
    reach = v[v.size() / 2];
    return true;
}

std::map<uint32_t, std::vector<uint64_t>> state_clips(const WorldScene& scene, const MapChoices& c) {
    std::map<uint32_t, std::vector<uint64_t>> out;
    for (const MapChoice& row : c.rows)
        for (const MapChoice::State& state : row.states) {
            if (state.effect >= c.table->effects.size()) continue;
            for (const MapAct& a : c.table->effects[state.effect].acts) {
                if (a.kind != MapAct::Kind::Clip || !a.clip) continue;
                for (const uint32_t t : row.tags) {
                    if (c.tags[t].tag != a.tag) continue;
                    for (const uint32_t p : c.tags[t].props) {
                        if (!c.animated[p]) continue;
                        std::vector<uint64_t>& clips = out[scene.props[p].model];
                        if (std::find(clips.begin(), clips.end(), a.clip) == clips.end()) clips.push_back(a.clip);
                    }
                }
            }
        }
    return out;
}

// ---- on the scene ------------------------------------------------------------

std::vector<uint8_t> open_collision(const WorldScene& scene, const MapShown& shown) {
    std::vector<uint8_t> out(scene.collision.instances.size(), 0);
    if (std::all_of(shown.solid.begin(), shown.solid.end(), [](uint8_t s) { return s != 0; })) return out;
    std::unordered_map<uint64_t, bool> open;
    for (size_t p = 0; p < scene.props.size(); ++p)
        if (const uint64_t own = scene.props[p].own) {
            // Props that share a number are solid as long as one of them is.
            const auto [it, added] = open.try_emplace(own, !shown.stops(p));
            if (!added && shown.stops(p)) it->second = false;
        }
    for (size_t i = 0; i < out.size(); ++i) {
        const CollisionInstance& c = scene.collision.instances[i];
        if (c.group != "prop" || !c.token) continue;
        if (const auto it = open.find(c.token); it != open.end() && it->second) out[i] = 1;
    }
    return out;
}

void keep_shown(WorldScene& scene, const MapShown& shown) {
    const std::vector<uint8_t> open = open_collision(scene, shown);
    std::vector<uint32_t> now(scene.props.size(), UINT32_MAX);
    std::vector<PropInstance> props;
    for (size_t p = 0; p < scene.props.size(); ++p) {
        if (!shown.shows(p)) continue;
        now[p] = static_cast<uint32_t>(props.size());
        props.push_back(std::move(scene.props[p]));
        if (const uint64_t clip = shown.clip_of(p)) props.back().animSequence = clip;
    }
    for (PropInstance& p : props)
        if (p.on < now.size()) p.on = now[p.on];
    scene.props = std::move(props);
    const auto gone = [&](uint32_t& p) {
        p = p < now.size() ? now[p] : UINT32_MAX;
        return p == UINT32_MAX;
    };
    std::erase_if(scene.motion.animatedProps, gone);
    std::erase_if(scene.extras.decalProps, [&](DecalOnProp& d) { return gone(d.prop); });
    std::vector<CollisionInstance> solid;
    for (size_t i = 0; i < scene.collision.instances.size(); ++i)
        if (!open[i]) solid.push_back(std::move(scene.collision.instances[i]));
    scene.collision.instances = std::move(solid);

    // A dark lamp group keeps its row (others name it by number) and loses its lamps.
    auto& lights = scene.environment.lights;
    std::erase_if(lights.lights, [&](const auto& l) { return l.groupIndex >= 0 && !shown.lit(static_cast<size_t>(l.groupIndex)); });
    for (size_t g = 0; g < lights.groups.size(); ++g)
        if (!shown.lit(g)) lights.groups[g].lights = 0;
}

bool keep_state(WorldScene& scene, Gw2Dat& dat, const std::string& words, std::string& why, unsigned threads,
                const std::function<bool()>& stop) {
    const std::string low = lower(words);
    if (low == "all" || low == "everything") return true;
    if (!scene.environment.layers.present && (low.empty() || low == "normal")) return true;
    const MapChoices choices = map_choices(scene, read_map_states(dat, threads, stop));
    MapShown shown;
    if (!shown_by_words(scene, choices, words, shown, why)) return false;
    keep_shown(scene, shown);
    return true;
}

} // namespace castlemist::world
