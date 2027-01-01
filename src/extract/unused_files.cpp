/// @file
/// @brief Files nothing uses (castlemist/extract/unused_files.h).

#include "castlemist/extract/unused_files.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <unordered_map>

#include <nlohmann/json.hpp>

#include "castlemist/core/bytes.h"
#include "castlemist/native/gw2model.hpp"

namespace castlemist::extract {

// ------------------------------------------------------ the game's program --

namespace {

struct Section {
    uint64_t address = 0, memory = 0;   // where it is once loaded
    size_t at = 0, size = 0;            // in the file
    bool constants = false;             // data, not code
};

// The sections of a 64-bit Windows program; empty when it is none.
std::vector<Section> sections_of(const core::Bytes& b) {
    std::vector<Section> out;
    const size_t pe = b.u32(0x3c);
    if (!b.match(0, "MZ", 2) || !b.match(pe, "PE\0\0", 4) || b.u16(pe + 24) != 0x20b) return out;
    const uint64_t image = b.u64(pe + 24 + 24);
    const size_t table = pe + 24 + b.u16(pe + 20);
    for (size_t i = 0; i < b.u16(pe + 6); ++i) {
        const size_t s = table + 40 * i;
        if (!b.has(s, 40)) break;
        Section x{image + b.u32(s + 12), std::max(b.u32(s + 8), b.u32(s + 16)), b.u32(s + 20), b.u32(s + 16), false};
        if (x.at > b.size()) continue;
        x.size = std::min(x.size, b.size() - x.at);
        const uint32_t flags = b.u32(s + 36);
        x.constants = (flags & 0x40) && !(flags & 0x20000000);   // initialized data that does not run
        out.push_back(x);
    }
    return out;
}

// Whether the text at @p at is a path as the web pages' table has them: "web/launcher/app.js".
bool is_path(const core::Bytes& b, size_t at) {
    bool slash = false, dot = false;
    for (size_t i = 0; i < 400; ++i) {
        if (!b.has(at + 2 * i, 2)) return false;
        const uint16_t c = b.u16(at + 2 * i);
        if (!c) return i >= 5 && slash && dot;
        if (c < 0x20 || c > 0x7e) return false;
        slash |= c == '/';
        dot |= c == '.';
    }
    return false;
}

} // namespace

ProgramFiles read_program_files(std::span<const uint8_t> exe, const FileTable& table) {
    ProgramFiles out;
    const core::Bytes b(exe.data(), exe.size());
    const std::vector<Section> sections = sections_of(b);
    out.read = !sections.empty();
    const auto place = [&](uint64_t address) -> size_t {
        for (const Section& s : sections)
            if (s.constants && address >= s.address && address - s.address < s.size) return s.at + static_cast<size_t>(address - s.address);
        return 0;
    };
    std::vector<uint32_t> references, paths;
    for (const Section& s : sections) {
        if (!s.constants) continue;
        for (size_t at = (s.at + 3) & ~size_t{3}; at + 8 <= s.at + s.size; at += 4) {
            const uint32_t low = b.u32(at), high = b.u32(at + 4);
            if (!high && low)
                if (const uint32_t file = core::decode_fileref(low & 0xffff, low >> 16); file && table.base(file)) references.push_back(file);
            // { pointer to a path, file id, 0 }
            if (at % 8 == 0 && high && at + 16 <= s.at + s.size && !b.u32(at + 12) && table.base(b.u32(at + 8)))
                if (const size_t text = place(b.u64(at)); text && is_path(b, text)) paths.push_back(b.u32(at + 8));
        }
    }
    const auto once = [](std::vector<uint32_t>& v) {
        std::ranges::sort(v);
        v.erase(std::ranges::unique(v).begin(), v.end());
    };
    once(references);
    once(paths);
    out.by_reference = references.size();
    out.by_path = paths.size();
    std::ranges::set_union(references, paths, std::back_inserter(out.files));
    return out;
}

ProgramFiles read_program_files(const std::filesystem::path& exe, const FileTable& table) {
    std::ifstream in(exe, std::ios::binary | std::ios::ate);
    if (!in) return {};
    const std::streamoff size = in.tellg();
    if (size <= 0 || size > (std::streamoff{1} << 30)) return {};
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), size)) return {};
    return read_program_files(std::span<const uint8_t>(bytes), table);
}

std::vector<uint32_t> read_web_windows(const std::function<std::vector<uint8_t>(uint32_t file)>& read, uint32_t first) {
    std::set<uint32_t> seen;
    std::vector<uint32_t> out, next = {first};
    const auto name = [&](const nlohmann::json& id) {
        if (id.is_number_unsigned() && id.get<uint64_t>() <= UINT32_MAX) next.push_back(id.get<uint32_t>());
    };
    const auto name_in = [&](const nlohmann::json& of, const char* key) {
        if (const auto it = of.is_object() ? of.find(key) : of.end(); it != of.end()) name(*it);
    };
    const auto each_in = [](const nlohmann::json& of, const char* key, const auto& use) {
        if (const auto it = of.is_object() ? of.find(key) : of.end(); it != of.end() && it->is_structured())
            for (const nlohmann::json& one : *it) use(one);
    };
    while (!next.empty()) {
        const uint32_t file = next.back();
        next.pop_back();
        if (!file || !seen.insert(file).second) continue;
        const std::vector<uint8_t> bytes = read(file);
        if (bytes.empty()) continue;
        out.push_back(file);
        const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        if (text.front() == '{') {
            const nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
            each_in(j, "addons", name);
            each_in(j, "views", [&](const nlohmann::json& view) {
                for (const char* key : {"main", "background", "icon", "maskBottom", "maskRight"}) name_in(view, key);
                each_in(view, "tabs", [&](const nlohmann::json& tab) { name_in(tab, "icon"); });
            });
        }
        constexpr std::string_view kLink = "coui://file/";
        for (size_t at = text.find(kLink); at != text.npos; at = text.find(kLink, at)) {
            at += kLink.size();
            uint32_t id = 0;
            if (std::from_chars(text.data() + at, text.data() + text.size(), id).ec == std::errc{}) next.push_back(id);
        }
    }
    std::ranges::sort(out);
    return out;
}

bool asked_for_by_kind(db::Kind k) {
    using enum db::Kind;
    switch (k) {
        case GameContent: case TextPackManifest: case TextPackPasswords: case TextPackVariants: case TextPackVoices:
        case Composite: case AnimSequences: case CollisionManifest: case Emotes: case MapMetadata: case FontTable:
        case Eula: case Icu: case Pak: case V8:
            return true;
        default:
            return false;
    }
}

// ---------------------------------------------------------- larger pictures --

std::vector<std::pair<uint32_t, uint32_t>> larger_pictures(const LoadLists& lists, const FileTable& table) {
    std::vector<std::pair<uint32_t, uint32_t>> out;
    std::unordered_map<uint32_t, uint32_t> base_of;   // by asset id: the two ends are in one list
    for (const LoadGroup& g : lists.groups) {
        if (g.streams.empty()) continue;
        base_of.clear();
        for (const format::ManifestFile& f : g.files)
            if (const uint32_t base = table.base(f.file_id)) base_of.emplace(f.asset_id, base);
        for (const format::ManifestStream& s : g.streams) {
            const auto small = base_of.find(s.parent), large = base_of.find(s.stream);
            if (small != base_of.end() && large != base_of.end() && small->second != large->second)
                out.emplace_back(small->second, large->second);
        }
    }
    std::ranges::sort(out);
    out.erase(std::ranges::unique(out).begin(), out.end());
    return out;
}

std::vector<std::pair<uint32_t, uint32_t>> larger_pictures(std::span<const MftFileIdData> ids, std::span<const db::CatalogInput> rows) {
    std::unordered_map<uint32_t, const db::CatalogInput*> picture;
    for (const db::CatalogInput& r : rows)
        if (r.width && r.height && (r.type == "texture" || r.type == "dds")) picture.emplace(r.base_id, &r);
    std::vector<std::pair<uint32_t, uint32_t>> out;
    for (size_t i = 0; i + 1 < ids.size(); ++i) {
        if (ids[i + 1].file_id != ids[i].file_id + 1 || ids[i].base_id == ids[i + 1].base_id) continue;
        const auto a = picture.find(ids[i].base_id), b = picture.find(ids[i + 1].base_id);
        if (a == picture.end() || b == picture.end()) continue;
        const db::CatalogInput &x = *a->second, &y = *b->second;
        if (x.type == y.type && uint64_t{x.width} * 2 == y.width && uint64_t{x.height} * 2 == y.height)
            out.emplace_back(ids[i].base_id, ids[i + 1].base_id);
    }
    std::ranges::sort(out);
    out.erase(std::ranges::unique(out).begin(), out.end());
    return out;
}

// ----------------------------------------------------------------- the files --

const char* unused_group_name(UnusedGroup g) {
    static constexpr const char* names[kUnusedGroups] = {"Models", "Effects", "Pictures", "Sounds", "Animations", "Movies", "Maps", "Texts", "Other"};
    return g < UnusedGroup::Count ? names[static_cast<size_t>(g)] : "";
}

UnusedGroup unused_group(db::Kind k) {
    using enum db::Kind;
    if (k == AnimSequences || k == AnimSets || k == Animations || k == BoneScales || k == Emotes || k == Skeletons) return UnusedGroup::Animations;
    if (k == Eula) return UnusedGroup::Texts;
    if (k == StarField || k == GameContent) return UnusedGroup::Other;
    switch (db::kind_def(k).tone) {
        case db::kModels: return UnusedGroup::Models;
        case db::kTextures: return UnusedGroup::Pictures;
        case db::kAudio: return UnusedGroup::Sounds;
        case db::kMaps: return UnusedGroup::Maps;
        case db::kCinematics: return UnusedGroup::Movies;
        case db::kText: return UnusedGroup::Texts;
        default: return UnusedGroup::Other;
    }
}

UnusedFiles find_unused(const UnusedInput& in) {
    UnusedFiles out;
    const LinkGraph& g = *in.links;
    const size_t n = std::min({g.entries(), in.file_ids.size(), in.kinds.size()});
    const auto kind = [&](uint32_t base) { return in.kinds[base - 1]; };
    const auto file_id = [&](uint32_t base) { return in.file_ids[base - 1]; };
    // A small and a larger picture are one picture: a use of either is a use of both.
    std::vector<std::pair<uint32_t, uint32_t>> twins;
    for (const auto& [a, b] : in.larger)
        if (a && b && a <= n && b <= n) twins.emplace_back(a, b), twins.emplace_back(b, a);
    std::ranges::sort(twins);
    const auto each_link = [&](uint32_t base, auto&& fn) {
        if (kind(base) != db::Kind::PortalManifest)   // a map's start points only say what to load
            for (uint32_t to : g.links(base))
                if (to <= n) fn(to);
        for (auto t = std::ranges::lower_bound(twins, std::pair<uint32_t, uint32_t>{base, 0}); t != twins.end() && t->first == base; ++t) fn(t->second);
    };

    // Used: what a chain of links reaches from the files the game asks for.
    std::vector<uint8_t> used(n + 1, 0);
    std::vector<uint32_t> todo;
    const auto reach = [&](uint32_t base) {
        if (used[base]) return;
        used[base] = 1;
        todo.push_back(base);
    };
    for (uint32_t base : in.asked)
        if (base && base <= n) reach(base);
    for (uint32_t base = 1; base <= n; ++base)
        if (asked_for_by_kind(kind(base))) reach(base);
    while (!todo.empty()) {
        const uint32_t base = todo.back();
        todo.pop_back();
        each_link(base, reach);
    }

    // The rest: files that use each other become one knot (Tarjan), and a knot nothing else
    // uses is a top.
    std::vector<uint32_t> left;
    for (uint32_t base = 1; base <= n; ++base) {
        if (used[base]) ++out.used;
        else if (file_id(base) && kind(base) != db::Kind::Empty) left.push_back(base);
    }
    std::ranges::sort(left, {}, [&](uint32_t b) { return std::pair(file_id(b), b); });
    out.files = left.size();
    constexpr uint32_t none = UINT32_MAX;
    std::vector<uint32_t> place(n + 1, none);
    for (size_t i = 0; i < left.size(); ++i) place[left[i]] = static_cast<uint32_t>(i);
    std::vector<uint32_t> start(left.size() + 1, 0), next;
    for (size_t i = 0; i < left.size(); ++i) {
        each_link(left[i], [&](uint32_t to) {
            if (place[to] != none && place[to] != i) next.push_back(place[to]);
        });
        start[i + 1] = static_cast<uint32_t>(next.size());
    }
    std::vector<uint32_t> knot(left.size(), none), seen(left.size(), 0), low(left.size(), 0), stack;
    uint32_t clock = 0, knots = 0;
    struct Step {
        uint32_t at, link;
    };
    std::vector<Step> path;
    for (uint32_t root = 0; root < left.size(); ++root) {
        if (seen[root]) continue;
        path.push_back({root, start[root]});
        while (!path.empty()) {
            const uint32_t at = path.back().at;
            if (!seen[at]) {
                seen[at] = low[at] = ++clock;
                stack.push_back(at);
            }
            if (path.back().link < start[at + 1]) {
                const uint32_t to = next[path.back().link++];
                if (!seen[to]) path.push_back({to, start[to]});
                else if (knot[to] == none) low[at] = std::min(low[at], seen[to]);
                continue;
            }
            path.pop_back();
            if (!path.empty()) low[path.back().at] = std::min(low[path.back().at], low[at]);
            if (low[at] != seen[at]) continue;
            for (uint32_t x = none; x != at;) {
                x = stack.back();
                stack.pop_back();
                knot[x] = knots;
            }
            ++knots;
        }
    }
    std::vector<uint8_t> inside(knots, 0);   // another knot uses it
    std::vector<uint32_t> size(knots, 0);
    for (uint32_t i = 0; i < left.size(); ++i) {
        ++size[knot[i]];
        for (uint32_t l = start[i]; l < start[i + 1]; ++l)
            if (knot[next[l]] != knot[i]) inside[knot[next[l]]] = 1;
    }

    // By file id, each top takes what it reaches and no top before it took.
    std::vector<uint32_t> taken(left.size(), none), visit(left.size(), none), reached;
    for (uint32_t i = 0; i < left.size(); ++i) {
        if (inside[knot[i]] || taken[i] != none) continue;
        const auto top_at = static_cast<uint32_t>(out.tops.size());
        UnusedFiles::Top top;
        top.base = left[i];
        reached.assign(1, i);
        visit[i] = top_at;
        taken[i] = top_at;
        for (size_t r = 0; r < reached.size(); ++r) {
            const uint32_t at = reached[r];
            for (uint32_t l = start[at]; l < start[at + 1]; ++l) {
                const uint32_t to = next[l];
                if (visit[to] == top_at) continue;
                visit[to] = top_at;
                reached.push_back(to);
                if (taken[to] == none) {
                    taken[to] = top_at;
                    top.members.push_back(left[to]);
                } else {
                    ++top.shared;
                }
            }
        }
        std::ranges::sort(top.members, {}, [&](uint32_t b) { return place[b]; });
        // A picture and its larger version are no ring to speak of.
        const bool pair = size[knot[i]] == 2 && std::ranges::any_of(top.members, [&](uint32_t b) {
            return std::ranges::binary_search(twins, std::pair(top.base, b));
        });
        top.ring = size[knot[i]] > 1 && !pair ? size[knot[i]] : 0;
        out.tops.push_back(std::move(top));
    }

    for (uint32_t base = 1; base <= n; ++base)
        if (kind(base) == db::Kind::PortalManifest)
            for (uint32_t to : g.links(base))
                if (to <= n && !used[to]) out.start_lists.push_back(to);
    std::ranges::sort(out.start_lists);
    out.start_lists.erase(std::ranges::unique(out.start_lists).begin(), out.start_lists.end());
    return out;
}

ReadCount count_reads(const LinkGraph& g) {
    ReadCount c;
    for (LinkRead r : g.state) {
        switch (r) {
            case LinkRead::NotOpened: ++c.not_opened; break;
            case LinkRead::NoPackfile: ++c.no_packfile; break;
            case LinkRead::Read: ++c.read; break;
            case LinkRead::Damaged: ++c.damaged; break;
            case LinkRead::Unreadable: ++c.unreadable; break;
        }
    }
    return c;
}

std::vector<std::string> load_list_names(const LoadLists& lists, const FileTable& table, std::span<const uint32_t> bases) {
    std::vector<std::string> out(bases.size());
    std::vector<const LoadGroup*> by_size;
    for (const LoadGroup& g : lists.groups) by_size.push_back(&g);
    std::ranges::stable_sort(by_size, {}, [](const LoadGroup* g) { return g->files.size(); });
    for (const LoadGroup* g : by_size) {
        for (const format::ManifestFile& f : g->files) {
            const uint32_t base = table.base(f.file_id);
            const auto at = std::ranges::lower_bound(bases, base);
            if (!base || at == bases.end() || *at != base) continue;
            std::string& names = out[static_cast<size_t>(at - bases.begin())];
            const std::string& name = g->head.name;
            if (names == name || names.ends_with(", " + name)) continue;   // a list that has it twice
            names += (names.empty() ? "" : ", ") + name;
        }
    }
    return out;
}

// ------------------------------------------------------------- all together --

std::vector<uint8_t> closed_entries(size_t entries, std::span<const db::CatalogInput> rows) {
    std::vector<uint8_t> out(entries, 0);
    for (const db::CatalogInput& r : rows)
        if (r.base_id && r.base_id <= entries) out[r.base_id - 1] = kind_holds_no_links(r.type, r.container);
    return out;
}

namespace {

// A model file without meshes that lets particles, light or lightning off.
bool is_effect(const std::string& dat, const MftData& entry, const nlohmann::json& tpl) {
    try {
        const std::vector<uint8_t> bytes = read_entry(dat, entry);
        const model::Model m = model::Extractor(bytes, tpl).extractEffects();
        const auto& fx = m.effects;
        return !fx.clouds.empty() || !fx.lights.empty() || !fx.streaks.empty() || !fx.lightningBolts.empty();
    } catch (const std::exception&) {   // it stays what its parts say
        return false;
    }
}

} // namespace

UnusedReport make_unused_report(UnusedSources in, const std::atomic<bool>* stop) {
    const auto stopped = [&] { return stop && stop->load(); };
    UnusedReport out;
    const size_t n = in.links->entries();
    out.seconds = in.links->seconds;
    out.reads = count_reads(*in.links);
    const FileTable table(in.ids, in.entries.size());
    std::vector<uint32_t> file_ids(n, 0);
    for (const MftFileIdData& id : in.ids)   // sorted, so the first one is the lowest
        if (id.base_id && id.base_id <= n && !file_ids[id.base_id - 1]) file_ids[id.base_id - 1] = id.file_id;

    const std::vector<db::Kind> of_row = db::classify_rows(in.rows);
    std::vector<db::Kind> kinds(n, db::Kind::Unknown);
    std::vector<uint32_t> row_of(n, UINT32_MAX);
    for (size_t i = 0; i < in.rows.size(); ++i) {
        const uint32_t base = in.rows[i].base_id;
        if (!base || base > n) continue;
        kinds[base - 1] = of_row[i];
        row_of[base - 1] = static_cast<uint32_t>(i);
    }
    if (stopped()) return {};

    const ProgramFiles program = read_program_files(in.program, table);
    out.program = program.read;
    out.program_files = program.files.size();
    std::vector<uint32_t> asked;
    for (uint32_t file : program.files) asked.push_back(table.base(file));
    const std::vector<uint32_t> windows = read_web_windows([&](uint32_t file) -> std::vector<uint8_t> {
        const uint32_t base = table.base(file);
        if (!base || base > in.entries.size() || stopped()) return {};
        try {
            return read_entry(in.dat_path, in.entries[base - 1]);
        } catch (const std::exception&) {   // the file counts as before
            return {};
        }
    });
    for (uint32_t file : windows) asked.push_back(table.base(file));
    const LoadLists lists = in.local_dat.empty() ? LoadLists{} : read_load_lists(in.local_dat, stop);
    out.lists = lists.status;
    out.build = lists.build;
    if (stopped()) return {};

    const auto larger = lists.status == LoadListsStatus::Ok ? larger_pictures(lists, table) : larger_pictures(in.ids, in.rows);
    const UnusedFiles found = find_unused({in.links, file_ids, kinds, asked, larger});
    out.used = found.used;
    std::unordered_map<std::string, uint32_t> label_at;
    const auto add = [&](uint32_t base) {
        UnusedReport::Item item;
        item.base = base;
        item.file_id = file_ids[base - 1];
        item.kind = kinds[base - 1];
        item.group = unused_group(item.kind);
        std::string label = "Unknown";
        if (const uint32_t row = row_of[base - 1]; row != UINT32_MAX) {
            item.size = in.rows[row].size;
            label = db::type_label(in.rows[row], item.kind);
        }
        const auto [at, fresh] = label_at.try_emplace(label, static_cast<uint32_t>(out.labels.size()));
        if (fresh) out.labels.push_back(label);
        item.label = at->second;
        item.start_list = std::ranges::binary_search(found.start_lists, base);
        out.items.push_back(std::move(item));
    };
    out.items.reserve(found.files);
    for (const UnusedFiles::Top& t : found.tops) {
        UnusedReport::Top top{static_cast<uint32_t>(out.items.size()), static_cast<uint32_t>(1 + t.members.size()), t.shared, t.ring, 0};
        add(t.base);
        for (uint32_t base : t.members) add(base);
        for (uint32_t i = top.first; i < top.first + top.count; ++i) top.bytes += out.items[i].size;
        out.tops.push_back(top);
    }
    if (in.struct_template)
        for (UnusedReport::Item& item : out.items) {
            if (stopped()) return {};
            const uint32_t row = row_of[item.base - 1];
            if (row != UINT32_MAX && in.rows[row].container == "MODL" && in.rows[row].geom && !db::is_mesh_kind(item.kind) &&
                is_effect(in.dat_path, in.entries[item.base - 1], *in.struct_template))
                item.group = UnusedGroup::Effects;
        }
    if (lists.status == LoadListsStatus::Ok) {
        std::vector<uint32_t> bases;
        for (const UnusedReport::Item& item : out.items) bases.push_back(item.base);
        std::ranges::sort(bases);
        std::vector<std::string> names = load_list_names(lists, table, bases);
        for (UnusedReport::Item& item : out.items)
            item.lists = std::move(names[static_cast<size_t>(std::ranges::lower_bound(bases, item.base) - bases.begin())]);
    }
    return out;
}

std::vector<UnusedRow> unused_rows(const UnusedReport& r, const std::function<std::string(uint32_t)>& name,
                                   const std::vector<uint32_t>* tops) {
    std::vector<UnusedRow> out;
    const size_t count = tops ? tops->size() : r.tops.size();
    for (size_t at = 0; at < count; ++at) {
        const UnusedReport::Top& t = r.tops[tops ? (*tops)[at] : at];
        for (uint32_t i = t.first; i < t.first + t.count; ++i) {
            const UnusedReport::Item& f = r.items[i];
            out.push_back({f.file_id, r.items[t.first].file_id, f.base, unused_group_name(f.group), r.labels[f.label],
                           name ? name(f.base) : std::string(), f.size, f.lists});
        }
    }
    return out;
}

// ------------------------------------------------------------ the saved list --

std::string unused_list_text(std::span<const UnusedRow> rows, bool csv, std::string_view about) {
    std::string out = "\xEF\xBB\xBF";
    const auto field = [](std::string s) {
        // A cell that starts like a formula would be one for a spreadsheet.
        if (!s.empty() && std::string_view("=+-@").find(s[0]) != std::string_view::npos) s.insert(0, 1, '\'');
        if (s.find_first_of(",\"\r\n") == std::string::npos) return s;
        std::string q = "\"";
        for (char c : s) q += c == '"' ? std::string("\"\"") : std::string(1, c);
        return q + "\"";
    };
    if (csv) out += "File ID,Under file ID,Base ID,Group,Type,Name,Bytes,Manifests\r\n";
    else out.append(about).append("\r\n\r\n");
    for (const UnusedRow& r : rows) {
        const bool member = r.file_id != r.top_file_id;
        if (csv) {
            out += std::to_string(r.file_id) + "," + (member ? std::to_string(r.top_file_id) : "") + "," + std::to_string(r.base_id) + "," +
                   field(r.group) + "," + field(r.type) + "," + field(r.name) + "," + std::to_string(r.size) + "," + field(r.lists) + "\r\n";
        } else {
            out += std::string(member ? "    " : "") + std::to_string(r.file_id) + "  " + r.type + (r.name.empty() ? "" : "  " + r.name) + "  " +
                   std::to_string(r.size) + " bytes\r\n";
        }
    }
    return out;
}

} // namespace castlemist::extract
