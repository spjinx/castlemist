/// @file
/// @brief The game's music and its maps (castlemist/extract/music.h).

#include "castlemist/extract/music.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

#include <nlohmann/json.hpp>

#include "castlemist/extract/audio_view.h"
#include "castlemist/format/content_names.h"
#include "castlemist/format/content_objects.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"

namespace castlemist::music {
namespace {

namespace cs = castlemist::cschema;
namespace cm = castlemist::model;

constexpr uint32_t kSettingsScript = 184774;   // the global audio settings: every playlist
constexpr uint32_t kGlobalScript = 105242;     // its musicScriptFileName: starts lists for every map
// Content types (docs/research/gw2-map-audio.md).
constexpr uint32_t kMapObject = 45, kSoundPlace = 106, kSoundPart = 257, kScriptObject = 204;
constexpr uint32_t kMostPacks = 256;
/// Files of one game update have ids close together: how far a map and its music may be apart
/// when only one word of the name speaks for them.
constexpr uint32_t kSameUpdate = 130000;

struct Known { const char* codename; const char* region; const char* zone; };
/// Maps whose folder is called otherwise than the map. Found by the props that lie in both.
constexpr Known kFolders[] = {
    {"CanthaKaineng", "Jade", "City"},       {"CanthaShingJea", "Jade", "Isles"},
    {"CanthaDeepQR2", "Jade", "Deep"},       {"CanthaEchovald", "Jade", "Forest"},
    {"CanthaJadeSea", "Jade", "Sea"},        {"DesertArchipelagoLargeMap", "Desert", "Archipelago"},
    {"Dream3", "Sky", "Dream"},              {"BjoraMarchesCombined", "Alpine", "Marches"},
};

constexpr uint64_t token(std::string_view word) {
    uint64_t v = 0;
    for (size_t i = 0; i < word.size(); ++i) v |= static_cast<uint64_t>(word[i] - 'a' + 1) << (5 * i);
    return v;
}
constexpr uint64_t kDayMusic = token("daymusic"), kNightMusic = token("nightmusic"), kMusic = token("music");

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool drop_end(std::string& s, std::string_view end) {
    if (!s.ends_with(end)) return false;
    s.resize(s.size() - end.size());
    return true;
}

std::string without_number(std::string s) {
    while (!s.empty() && s.back() >= '0' && s.back() <= '9') s.pop_back();
    return s;
}

/// The name without what says when it plays; that goes to @p when.
std::string stem_of(const std::string& name, uint8_t& when) {
    std::string s = without_number(name);
    drop_end(s, "qst");
    when = AnyTime;
    if (drop_end(s, "day")) when = Day;
    else if (drop_end(s, "night") || drop_end(s, "nigh") || drop_end(s, "ngt")) when = Night;
    return s;
}

const Known* known_folder(std::string_view codename) {
    for (const Known& k : kFolders)
        if (codename == k.codename) return &k;
    return nullptr;
}

/// The words a playlist's name can stand for.
std::vector<std::string> name_words(const std::string& codename) {
    if (const Known* k = known_folder(codename)) return {k->region, k->zone};
    std::vector<std::string> out;
    for (std::string& w : codename_words(std::string_view(codename).substr(0, codename.find_first_of("_0123456789"))))
        if (w.size() > 1) out.push_back(std::move(w));
    return out;
}

/// Runs @p job(0..count-1) on a few quiet threads; a job that returns false ends it all.
void on_threads(size_t count, const std::function<bool()>& stop, const std::function<bool(size_t)>& job) {
    std::atomic<size_t> next{0};
    std::atomic<bool> end{false};
    const auto work = [&] {
        for (size_t i; !end && (i = next++) < count;)
            if ((stop && stop()) || !job(i)) end = true;
    };
    std::vector<std::thread> pool;
    const unsigned threads = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 6u);
    for (unsigned t = 1; t < threads; ++t)
        pool.emplace_back([&] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            work();
        });
    work();
    for (std::thread& t : pool) t.join();
}

void add_file(std::vector<uint32_t>& files, uint32_t file) {
    if (file && std::ranges::find(files, file) == files.end()) files.push_back(file);
}

/// What the content packs say of sound scripts.
struct Places {
    std::vector<std::pair<uint32_t, uint32_t>> of_map;      ///< (map file, script)
    std::vector<std::pair<uint32_t, uint32_t>> in_folder;   ///< (folder row, script)
    std::set<uint32_t> scripts;                             ///< every one to look into
};

void take_pack(std::span<const uint8_t> bytes, std::span<const uint32_t> refs, const std::set<uint32_t>& map_files, Places& out) {
    const auto rows = cs::read_content_objects_untyped(bytes);
    if (!rows) return;
    const auto files = cs::read_content_object_files(bytes, refs);
    if (!files) return;
    for (size_t i = 0; i < files->size();) {
        const uint32_t row = (*files)[i].row;
        size_t end = i;
        while (end < files->size() && (*files)[end].row == row) ++end;
        const auto each = [&](auto&& fn) {
            for (size_t k = i; k < end; ++k)
                if (const uint32_t f = (*files)[k].file_id) fn(f);
        };
        const cs::ContentObjectRow& o = (*rows)[row];
        if (o.type == kMapObject) {
            uint32_t map = 0;
            each([&](uint32_t f) { if (!map && map_files.contains(f)) map = f; });
            if (map)
                each([&](uint32_t f) {
                    if (map_files.contains(f)) return;
                    out.of_map.emplace_back(map, f);
                    out.scripts.insert(f);
                });
        } else if (o.type == kSoundPart && o.root_index && *o.root_index < rows->size() && (*rows)[*o.root_index].type == kSoundPlace) {
            const uint32_t folder = (*rows)[*o.root_index].namespace_index;
            each([&](uint32_t f) {
                out.in_folder.emplace_back(folder, f);
                out.scripts.insert(f);
            });
        } else if (o.type == kScriptObject) {
            each([&](uint32_t f) { out.scripts.insert(f); });
        }
        i = end;
    }
}

/// The music of one sound script.
struct ScriptMusic {
    std::vector<Play> plays;
    std::vector<List> sounds;
};

ScriptMusic music_of(uint32_t script, const std::vector<uint8_t>& bytes, const nlohmann::json& tpl,
                     const std::function<bool(uint64_t)>& is_list) {
    ScriptMusic out;
    if (bytes.size() < 12 || std::memcmp(bytes.data() + 8, "AMSP", 4) != 0) return out;
    // Few scripts have any: the bytes say so before the slow read by struct.
    uint8_t category[8];
    std::memcpy(category, &kMusic, 8);
    const bool has_category = std::search(bytes.begin(), bytes.end(), std::begin(category), std::end(category)) != bytes.end();
    try {
        if (!plays_in(bytes, is_list).empty())
            for (const auto& handler : cm::Extractor(bytes, tpl).parseScriptLinks().handlerCode)
                for (const Play& p : plays_in(handler.second, is_list))
                    if (std::ranges::find(out.plays, p) == out.plays.end()) out.plays.push_back(p);
        if (has_category)
            for (const cm::MetaSound& s : cm::Extractor(bytes, tpl).parseSoundScript().sounds) {
                if (s.category != kMusic) continue;
                List l;
                l.name = cm::labelName64(s.name);
                l.kind = Kind::Scripted;
                l.script = script;
                for (const cm::SoundFile& f : s.files) add_file(l.files, f.fileId);
                if (!l.files.empty()) out.sounds.push_back(std::move(l));
            }
    } catch (const std::exception&) {}   // a script of another layout has no music here
    return out;
}

} // namespace

// ---------------------------------------------------------------- the rules --

const char* kind_label(Kind k) {
    static constexpr const char* names[kKinds] = {"Exploring", "Night", "City", "Vista", "Battle", "Boss", "Underwater", "Victory",
                                                  "Defeated", "Crafting", "Main menu", "Super Adventure Box", "Jukebox", "Scripted", "Other"};
    return static_cast<size_t>(k) < kKinds ? names[static_cast<size_t>(k)] : "Other";
}

Kind kind_of(std::string_view primary, std::string_view secondary) {
    static constexpr std::pair<std::string_view, Kind> words[] = {
        {"ambient", Kind::Exploring},   {"nighttime", Kind::Night},     {"city", Kind::City},       {"vista", Kind::Vista},
        {"battle", Kind::Battle},       {"bossbattle", Kind::Boss},     {"underwater", Kind::Underwater}, {"victory", Kind::Victory},
        {"defeated", Kind::Defeated},   {"crafting", Kind::Crafting},   {"mainmenu", Kind::MainMenu}, {"sab", Kind::Festival},
        {"jukebox", Kind::Jukebox}};
    for (const std::string_view w : {primary, secondary})   // a single city's own word has "city" behind it
        for (const auto& [word, kind] : words)
            if (w == word) return kind;
    return Kind::Other;
}

const char* when_label(uint8_t when) {
    switch (when & (Day | Night)) {
    case Day: return "Day";
    case Night: return "Night";
    case Day | Night: return "Day and night";
    default: return "";
    }
}

std::vector<Play> plays_in(std::span<const uint8_t> code, const std::function<bool(uint64_t)>& is_list) {
    std::vector<Play> out;
    const auto token_at = [&](size_t at) {
        uint64_t v;
        std::memcpy(&v, code.data() + at, 8);
        return v;
    };
    for (size_t i = 0; i + 12 <= code.size(); ++i) {
        if (code[i] != 0x04 || code[i + 1] != 0x02) continue;
        const uint64_t list = token_at(i + 2);
        const size_t next = i + 10;
        std::optional<uint8_t> when;
        if (code[next] == 0x12 && code[next + 1] == 0x0E) {
            when = AnyTime;
        } else if (code[next] == 0x04 && code[next + 1] == 0x02 && next + 12 <= code.size() && code[next + 10] == 0x12 && code[next + 11] == 0x06) {
            const uint64_t into = token_at(next + 2);
            if (into == kDayMusic) when = Day;
            if (into == kNightMusic) when = Night;
        }
        if (!when || !is_list(list)) continue;
        const Play p{list, *when};
        if (std::ranges::find(out, p) == out.end()) out.push_back(p);
    }
    return out;
}

std::vector<std::string> codename_words(std::string_view s) {
    std::vector<std::string> out;
    const auto up = [](char c) { return c >= 'A' && c <= 'Z'; };
    const auto low = [](char c) { return c >= 'a' && c <= 'z'; };
    const auto num = [](char c) { return c >= '0' && c <= '9'; };
    for (size_t i = 0; i < s.size();) {
        const size_t from = i;
        if (up(s[i])) {
            while (i < s.size() && up(s[i])) ++i;
            if (i < s.size() && low(s[i])) {
                if (i - from > 1) --i;   // "WvWMap": the last capital begins the next word
                else while (i < s.size() && low(s[i])) ++i;
            }
        } else if (low(s[i])) {
            while (i < s.size() && low(s[i])) ++i;
        } else if (num(s[i])) {
            while (i < s.size() && num(s[i])) ++i;
        } else {
            ++i;
            continue;
        }
        out.emplace_back(s.substr(from, i - from));
    }
    return out;
}

bool stands_for(std::string_view stem, std::span<const std::string> words) {
    if (words.empty()) return stem.empty();
    const auto fits = [&](const std::string& word) {
        if (stem.empty() || word.empty() || stem[0] != word[0]) return false;
        size_t at = 0;
        for (size_t n = 1; n <= stem.size(); ++n) {
            while (at < word.size() && word[at] != stem[n - 1]) ++at;
            if (at++ >= word.size()) return false;
            if (n >= 2 && stands_for(stem.substr(n), words.subspan(1))) return true;
        }
        return false;
    };
    const std::string word = lower(words[0]);
    return fits(word) || (word == "island" && fits("isle"));
}

std::vector<std::pair<uint32_t, uint32_t>> lists_by_name(const std::vector<List>& lists, std::span<const uint32_t> which,
                                                         const std::vector<MapFile>& maps) {
    struct Named { uint32_t file; std::vector<std::string> words; };
    std::vector<Named> named;
    std::map<std::string, std::set<std::vector<std::string>>> first;   // first word -> the names that begin with it
    for (const MapFile& m : maps)
        for (const std::string& c : m.codenames)
            if (std::vector<std::string> w = name_words(c); !w.empty()) {
                first[w[0]].insert(w);
                named.push_back({m.file, std::move(w)});
            }
    const auto away_of = [](const List& l, uint32_t map) {
        uint32_t away = UINT32_MAX;
        for (const uint32_t f : l.files) away = std::min(away, f > map ? f - map : map - f);
        return away;
    };
    std::vector<std::pair<uint32_t, uint32_t>> out;
    std::map<std::string, std::vector<uint32_t>> stems;            // the stems that stand for maps
    std::vector<std::pair<uint32_t, std::string>> rest;
    for (const uint32_t at : which) {
        const List& l = lists[at];
        if (l.kind != Kind::Exploring && l.kind != Kind::Night && l.kind != Kind::Vista) continue;
        uint8_t when;
        std::string stem = stem_of(l.name, when);
        if (l.kind == Kind::Vista && stem.starts_with("vista")) stem.erase(0, 5);
        if (stem.size() < 4 || l.files.empty()) continue;
        const Named* best = nullptr;
        uint32_t best_away = UINT32_MAX;
        for (const Named& m : named) {
            const uint32_t away = away_of(l, m.file);
            if (away >= best_away) continue;
            const std::span<const std::string> words(m.words);
            const bool fits =
                (stands_for(stem, words) && (words.size() > 1 || away <= kSameUpdate)) ||
                (words.size() > 1 && stands_for(stem, words.subspan(1)) && (words.size() > 2 || away <= kSameUpdate)) ||
                (words.size() > 1 && away <= kSameUpdate && first[words[0]].size() == 1 && stands_for(stem, words.first(1)));
            if (fits) best = &m, best_away = away;
        }
        if (!best) {
            rest.emplace_back(at, stem);
            continue;
        }
        for (const Named& m : named)
            if (m.words == best->words && std::ranges::find(out, std::pair(at, m.file)) == out.end()) {
                out.emplace_back(at, m.file);
                if (stem.size() >= 5) add_file(stems[stem], m.file);
            }
    }
    // A part of a map: "jdcitydock" beside "jdcityday01".
    for (const auto& [at, stem] : rest)
        for (const auto& [area, files] : stems)
            if (stem.starts_with(area))
                for (const uint32_t map : files)
                    if (away_of(lists[at], map) <= kSameUpdate && std::ranges::find(out, std::pair(at, map)) == out.end()) out.emplace_back(at, map);
    return out;
}

std::unordered_map<uint32_t, std::vector<uint32_t>> map_folders(std::span<const cs::ContentNamespace> folders,
                                                                const std::vector<MapFile>& maps) {
    std::unordered_map<uint32_t, std::vector<uint32_t>> out;
    constexpr uint32_t kTop = UINT32_MAX;
    std::multimap<std::pair<uint32_t, std::u16string>, uint32_t> child;
    for (uint32_t i = 0; i < folders.size(); ++i) child.emplace(std::pair(folders[i].parent_index.value_or(kTop), folders[i].name_code), i);
    const auto inside = [&](const std::vector<uint32_t>& parents, const std::string& path) {
        std::vector<uint32_t> rows;
        const std::u16string code = cs::mangle_name(std::u16string(path.begin(), path.end()));
        for (const uint32_t p : parents)
            for (auto [it, end] = child.equal_range({p, code}); it != end; ++it) rows.push_back(it->second);
        return rows;
    };
    const std::vector<uint32_t> world = inside(inside({kTop}, "Gw2"), "Gw2.World");
    const std::pair<std::string, std::vector<uint32_t>> areas[] = {{"Gw2.World.Tyria", inside(world, "Gw2.World.Tyria")},
                                                                   {"Gw2.World.Mists", inside(world, "Gw2.World.Mists")}};
    const auto join = [](std::span<const std::string> words, const char* gap) {
        std::string s;
        for (const std::string& w : words) s += (s.empty() ? "" : gap) + w;
        return s;
    };
    for (const MapFile& m : maps) {
        std::set<std::pair<std::string, std::string>> names;   // region, zone
        for (const std::string& c : m.codenames) {
            if (const Known* k = known_folder(c)) names.emplace(k->region, k->zone);
            const std::vector<std::string> w = codename_words(c);
            for (size_t k = 1; k < w.size(); ++k)
                for (const char* a : {"", " "})
                    for (const char* b : {"", " "}) names.emplace(join(std::span(w).first(k), a), join(std::span(w).subspan(k), b));
        }
        for (const auto& [region, zone] : names)
            for (const auto& [path, rows] : areas)
                if (const auto regions = inside(rows, path + "." + region); !regions.empty())
                    for (const uint32_t row : inside(regions, path + "." + region + "." + zone)) add_file(out[row], m.file);
    }
    return out;
}

float length_in_head(std::span<const uint8_t> d) {
    if (d.size() < 32 || d[0] != 'P' || d[1] != 'F' || std::memcmp(d.data() + 8, "ASND", 4) != 0) return 0;
    const size_t chunk = d[6] | d[7] << 8;
    if (chunk + 24 > d.size() || std::memcmp(d.data() + chunk, "ASND", 4) != 0) return 0;
    const int version = d[chunk + 8] | d[chunk + 9] << 8;
    if (version != 1 && version != 2) return 0;   // both begin with the length and the offset
    float length, offset;
    std::memcpy(&length, d.data() + chunk + 16, 4);
    std::memcpy(&offset, d.data() + chunk + 20, 4);
    const float s = length - offset;
    return s > 0 && s < 36000 ? s : 0;
}

// -------------------------------------------------------------- the library --

void Library::finish() {
    all_.clear(), elsewhere_.clear(), by_file_.clear(), map_counts_.clear();
    std::set<uint32_t> on_map;
    std::vector<bool> used(lists.size());
    for (const MapMusic& m : maps) {
        for (const Use& u : m.uses) {
            on_map.insert(lists[u.list].files.begin(), lists[u.list].files.end());
            used[u.list] = true;
        }
        map_counts_[m.map_file] = of_map(m.map_file).size();
    }
    // A piece in many lists goes by one that a map plays: "valleyday", not "ebonhawke".
    std::unordered_map<uint32_t, Piece> best;
    for (const bool on : {true, false})
        for (uint32_t l = 0; l < lists.size(); ++l)
            for (uint32_t i = 0; used[l] == on && i < lists[l].files.size(); ++i)
                best.try_emplace(lists[l].files[i], Piece{lists[l].files[i], l, i, lists[l].when, Proof::Script});
    for (const auto& [file, piece] : best) all_.push_back(piece);
    std::ranges::sort(all_, {}, [](const Piece& p) { return std::pair(p.list, p.place); });
    for (size_t i = 0; i < all_.size(); ++i) by_file_.emplace(all_[i].file, i);
    for (const Piece& p : all_)
        if (!on_map.contains(p.file)) elsewhere_.push_back(p);
}

std::vector<Piece> Library::of_map(uint32_t map_file) const {
    std::vector<Piece> out;
    const auto m = std::ranges::lower_bound(maps, map_file, {}, &MapMusic::map_file);
    if (m == maps.end() || m->map_file != map_file) return out;
    std::unordered_map<uint32_t, size_t> seen;
    for (const Use& u : m->uses) {
        const List& l = lists[u.list];
        const uint8_t when = u.when ? u.when : l.when;
        for (uint32_t i = 0; i < l.files.size(); ++i) {
            const auto [it, fresh] = seen.emplace(l.files[i], out.size());
            if (fresh) {
                out.push_back({l.files[i], u.list, i, when, u.proof});
                continue;
            }
            Piece& p = out[it->second];
            if (p.when && when && lists[p.list].kind == l.kind) p.when |= when;
            p.proof = std::min(p.proof, u.proof);
        }
    }
    return out;
}

size_t Library::map_count(uint32_t map_file) const {
    const auto it = map_counts_.find(map_file);
    return it == map_counts_.end() ? 0 : it->second;
}

QuietNight Library::quiet_night(uint32_t map_file) const {
    const auto m = std::ranges::lower_bound(maps, map_file, {}, &MapMusic::map_file);
    return m != maps.end() && m->map_file == map_file ? m->quiet_night : QuietNight::No;
}

const Piece* Library::find(uint32_t file) const {
    const auto it = by_file_.find(file);
    return it == by_file_.end() ? nullptr : &all_[it->second];
}

// ------------------------------------------------------------------ reading --

Source dat_source(Gw2Dat& dat) {
    Source s;
    s.read = [&dat](uint32_t file, size_t max_bytes) -> std::vector<uint8_t> {
        const uint32_t base = get_by_base_id(dat, file);
        if (!base || base - 1 >= dat.mft_data_list.size()) return {};
        try {
            return read_entry(dat.file_info.file_path, dat.mft_data_list[base - 1], max_bytes);
        } catch (const std::exception&) {
            return {};
        }
    };
    return s;
}

std::shared_ptr<const Library> read_library(const Source& src, const std::vector<MapFile>& maps, std::string* error) {
    const auto fail = [&](const char* why) {
        if (error) *error = why;
        return nullptr;
    };
    const auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) return fail("The file layouts (gw2_packfile.json) are missing.");
    auto lib = std::make_shared<Library>();
    std::map<std::string, uint64_t> tokens;
    std::unordered_map<uint64_t, uint32_t> list_of;   // token -> its place in lists
    try {
        const std::vector<uint8_t> bytes = src.read(kSettingsScript, SIZE_MAX);
        if (!bytes.empty())
            for (const cm::Extractor::AudioSettings::Playlist& p : cm::Extractor(bytes, *tpl).parseAudioSettings().playlists) {
                List l;
                l.name = cm::labelName64(p.name);
                l.kind = kind_of(cm::labelName64(p.primary), cm::labelName64(p.secondary));
                stem_of(l.name, l.when);
                if (l.kind == Kind::Night && !l.when) l.when = Night;
                for (const auto& f : p.files) add_file(l.files, f.fileId);
                l.order = p.iterateMode;
                const auto held = [](float v, float most, float otherwise) { return std::isfinite(v) ? std::clamp(v, 0.0f, most) : otherwise; };
                l.volume = held(p.volume, 1, 1);
                l.fade_in = held(p.fadeIn, 60, 0);
                l.fade_out = held(p.fadeOut, 60, 0);
                for (int k = 0; k < 2; ++k) {
                    l.first_silence[k] = held(p.initialSilence[k], 600, 0);
                    l.silence[k] = held(p.intervalSilence[k], 600, 0);
                }
                if (l.files.empty() || !tokens.emplace(l.name, p.name).second) continue;
                lib->lists.push_back(std::move(l));
            }
    } catch (const std::exception&) {}
    if (lib->lists.empty()) return fail("This archive's list of music did not read.");
    // "wilddeltaday01" with no list for its night plays at any time, as far as the files say.
    std::set<std::string> nights;
    uint8_t when;
    for (const List& l : lib->lists)
        if (const std::string stem = stem_of(l.name, when); when == Night) nights.insert(stem);
    for (List& l : lib->lists)
        if (l.when == Day && !nights.contains(stem_of(l.name, when))) {
            l.when = AnyTime;
            l.day_alone = l.kind == Kind::Exploring;
        }
    std::ranges::sort(lib->lists, {}, &List::name);
    for (uint32_t i = 0; i < lib->lists.size(); ++i) list_of[tokens[lib->lists[i].name]] = i;
    const auto playlists = static_cast<uint32_t>(lib->lists.size());
    if (src.lists_ready) {
        auto first = std::make_shared<Library>(*lib);
        first->finish();
        src.lists_ready(std::move(first));
    }
    const auto stopped = [&] { return src.stop && src.stop(); };

    // Which script is where.
    std::set<uint32_t> map_files;
    for (const MapFile& m : maps) map_files.insert(m.file);
    Places places;
    std::vector<cs::ContentNamespace> folders;
    std::vector<uint32_t> refs;
    if (const std::vector<uint8_t> root = src.read(cs::CONTENT_ROOT_FILE_ID, SIZE_MAX); !root.empty()) {
        refs = cs::read_content_file_refs(root);
        if (auto meta = cs::parse_content_metadata(root); meta && meta->namespaces) folders = std::move(*meta->namespaces);
        take_pack(root, refs, map_files, places);
    }
    std::mutex m;
    on_threads(refs.empty() ? 0 : kMostPacks - 1, src.stop, [&](size_t i) {
        const std::vector<uint8_t> bytes = src.read(cs::CONTENT_ROOT_FILE_ID + 1 + static_cast<uint32_t>(i), SIZE_MAX);
        if (bytes.empty()) return false;   // past the last one
        Places own;
        take_pack(bytes, refs, map_files, own);
        std::lock_guard lock(m);
        places.of_map.insert(places.of_map.end(), own.of_map.begin(), own.of_map.end());
        places.in_folder.insert(places.in_folder.end(), own.in_folder.begin(), own.in_folder.end());
        places.scripts.merge(own.scripts);
        return true;
    });
    if (stopped()) return fail("Stopped.");

    // What each script plays.
    places.scripts.erase(kGlobalScript);
    places.scripts.erase(kSettingsScript);
    const std::vector<uint32_t> scripts(places.scripts.begin(), places.scripts.end());
    const auto is_list = [&](uint64_t t) { return list_of.contains(t); };
    std::map<uint32_t, ScriptMusic> found;   // by id, so that the order is always the same
    on_threads(scripts.size(), src.stop, [&](size_t i) {
        ScriptMusic music = music_of(scripts[i], src.read(scripts[i], SIZE_MAX), *tpl, is_list);
        if (music.plays.empty() && music.sounds.empty()) return true;
        std::lock_guard lock(m);
        found.emplace(scripts[i], std::move(music));
        return true;
    });
    if (stopped()) return fail("Stopped.");
    std::map<uint32_t, std::vector<Use>> uses_of;   // script -> what it plays
    for (auto& [script, music] : found) {
        for (const Play& p : music.plays) uses_of[script].push_back({list_of[p.list], p.when, Proof::Script});
        for (List& l : music.sounds) {
            uses_of[script].push_back({static_cast<uint32_t>(lib->lists.size()), AnyTime, Proof::Script});
            lib->lists.push_back(std::move(l));
        }
    }

    // The maps.
    std::map<uint32_t, std::map<uint32_t, Use>> by_map;   // map file -> list -> use
    std::set<uint32_t> tied;
    const auto tie = [&](uint32_t map, Use u, Proof proof) {
        u.proof = proof;
        tied.insert(u.list);
        const auto [it, fresh] = by_map[map].emplace(u.list, u);
        if (fresh) return;
        Use& was = it->second;
        was.when = was.when && u.when ? was.when | u.when : AnyTime;   // played at any time once: at any time
        was.proof = std::min(was.proof, proof);
    };
    std::map<uint32_t, uint8_t> sets;   // map file -> the times of day its own scripts give a list for
    for (const auto& [map, script] : places.of_map)
        if (const auto it = uses_of.find(script); it != uses_of.end())
            for (const Use& u : it->second) {
                tie(map, u, Proof::Script);
                sets[map] |= u.when;
            }
    const auto folder_maps = map_folders(folders, maps);
    for (const auto& [folder, script] : places.in_folder) {
        const auto it = uses_of.find(script);
        if (it == uses_of.end()) continue;
        uint32_t at = folder;
        for (int depth = 0; depth < 64 && at < folders.size(); ++depth) {
            if (const auto of = folder_maps.find(at); of != folder_maps.end()) {
                for (const uint32_t map : of->second)
                    for (const Use& u : it->second) tie(map, u, Proof::Place);
                break;
            }
            at = folders[at].parent_index.value_or(UINT32_MAX);
        }
    }
    std::vector<uint32_t> rest;
    for (uint32_t i = 0; i < playlists; ++i)
        if (!tied.contains(i)) rest.push_back(i);
    for (const auto& [list, map] : lists_by_name(lib->lists, rest, maps)) tie(map, {list, AnyTime, Proof::Name}, Proof::Name);
    for (auto& [map, uses] : by_map) {
        MapMusic music;
        music.map_file = map;
        bool day_alone = false, night = false;
        for (const auto& [list, use] : uses) {
            music.uses.push_back(use);
            day_alone = day_alone || lib->lists[list].day_alone;
            night = night || ((use.when | lib->lists[list].when) & Night) != 0;
        }
        music.quiet_night = sets[map] == Day ? QuietNight::Yes : day_alone && !night ? QuietNight::Likely : QuietNight::No;
        std::ranges::stable_sort(music.uses, {}, [&](const Use& u) { return lib->lists[u.list].kind; });
        lib->maps.push_back(std::move(music));
    }
    lib->tied = true;
    lib->finish();
    return lib;
}

float read_length(const Source& src, uint32_t file) {
    if (const float s = length_in_head(src.read(file, 256)); s > 0) return s;
    const std::vector<uint8_t> bytes = src.read(file, SIZE_MAX);
    std::vector<uint8_t> audio;
    const auto info = extract::read_sound_file(bytes.data(), bytes.size(), &audio);
    if (info.length > 0 || !info.playable) return info.length;
    return static_cast<float>(snd::probe(audio.data(), audio.size()).seconds);
}

} // namespace castlemist::music
