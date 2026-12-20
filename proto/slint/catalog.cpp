#include "catalog.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <unordered_set>

#include "castlemist/db/index_db.h"
#include "castlemist/db/type_names.h"

namespace cmproto {
namespace {

using Clock = std::chrono::steady_clock;
double ms_since(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

// ---- the taxonomy (UI1-browser-redesign-study.md §3.2), as one table ----------
//
// Each leaf names its group. Rows are matched by classify() below from the
// index's own columns: entries.type, entries.container, entries.magic, and
// whether a MODL carries a GEOM chunk. The labels are this prototype's; the
// type labels in the list come from castlemist::db's type_names.cpp.

struct LeafDef {
    const char* group;
    const char* label;
    Tone tone;
};

enum LeafId : uint16_t {
    LMeshes, LClips, LCollision, LBones, LAnimGraph, LEmotes,
    LAtex, LAteu, LAtep, LDds, LCtex, LAnetOther, LPng, LWebp, LJpeg,
    LAsnd, LAbnk, LAmsp, LAbix, LRawAudio,
    LMapc, LMpsd, LPimg, LPrlt, LMmet,
    LAmat,
    LCinp, LBink,
    LStrs, LHtml, LScript, LTextOther, LCntc, LTextPack, LEula,
    LComposite,
    LStar,
    LAfnt, LTtf, LWoff, LEot,
    LCmac,
    LDll, LExe, LPak, LIcu, LV8, LSwf,
    LBinary, LEmpty, LUnknown,
    LCount
};

constexpr LeafDef kLeaves[LCount] = {
    {"Models", "Meshes", kModels},
    {"Models", "Animation clips", kModels},
    {"Models", "Collision (hvkC)", kModels},
    {"Models", "Bone scales", kModels},
    {"Models", "Animation graph (anic)", kModels},
    {"Models", "Emotes (emoc)", kModels},
    {"Textures", "ATEX", kTextures},
    {"Textures", "UI (ATEU)", kTextures},
    {"Textures", "Map (ATEP)", kTextures},
    {"Textures", "DDS", kTextures},
    {"Textures", "CTEX", kTextures},
    {"Textures", "Other ArenaNet", kTextures},
    {"Textures", "PNG", kTextures},
    {"Textures", "WebP", kTextures},
    {"Textures", "JPEG", kTextures},
    {"Audio", "Sounds (ASND)", kAudio},
    {"Audio", "Banks (ABNK)", kAudio},
    {"Audio", "Scripts (AMSP)", kAudio},
    {"Audio", "Bank indexes (ABIX)", kAudio},
    {"Audio", "Raw MP3 / Ogg", kAudio},
    {"Maps", "Maps (mapc)", kMaps},
    {"Maps", "Shadows (mpsd)", kMaps},
    {"Maps", "World map tiles (PIMG)", kMaps},
    {"Maps", "Portal manifests", kMaps},
    {"Maps", "Map metadata", kMaps},
    {"Materials", "AMAT", kMaterials},
    {"Cinematics", "Scenes (CINP)", kCinematics},
    {"Cinematics", "Videos (Bink)", kCinematics},
    {"Text", "String tables", kText},
    {"Text", "Web pages", kText},
    {"Text", "Scripts", kText},
    {"Text", "Other text", kText},
    {"Text", "Game content (cntc)", kText},
    {"Text", "Text packs", kText},
    {"Text", "EULA", kText},
    {"Characters", "Composite", kOther},
    {"Sky", "Star fields", kOther},
    {"Fonts", "Bitmap (AFNT)", kOther},
    {"Fonts", "TrueType", kOther},
    {"Fonts", "WOFF", kOther},
    {"Fonts", "EOT", kOther},
    {"Manifests", "Collision model manifest", kOther},
    {"Program files", "DLL", kOther},
    {"Program files", "EXE", kOther},
    {"Program files", "Chromium pak", kOther},
    {"Program files", "ICU data", kOther},
    {"Program files", "V8 snapshot", kOther},
    {"Program files", "Flash (SWF)", kOther},
    {"Other", "Binary", kOther},
    {"Other", "Empty", kOther},
    {"Other", "Unknown", kOther},
};

bool starts_with_ci(const std::string& s, const char* p) {
    const size_t n = std::strlen(p);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(p[i]))) return false;
    return true;
}

uint16_t classify(const std::string& type, const std::string& container, const std::string& magic, bool geom) {
    if (type == "packfile") {
        static const std::map<std::string, uint16_t> by_container = {
            {"hvkC", LCollision}, {"bone", LBones}, {"anic", LAnimGraph}, {"emoc", LEmotes},
            {"ASND", LAsnd}, {"ABNK", LAbnk}, {"AMSP", LAmsp}, {"ABIX", LAbix},
            {"mapc", LMapc}, {"mpsd", LMpsd}, {"PIMG", LPimg}, {"prlt", LPrlt}, {"mMet", LMmet},
            {"AMAT", LAmat}, {"CINP", LCinp}, {"cntc", LCntc},
            {"txtm", LTextPack}, {"txtv", LTextPack}, {"txtV", LTextPack}, {"txtp", LTextPack},
            {"eula", LEula}, {"cmpc", LComposite}, {"STAR", LStar}, {"AFNT", LAfnt}, {"cmaC", LCmac},
        };
        if (container == "MODL") return geom ? LMeshes : LClips;
        auto it = by_container.find(container);
        return it == by_container.end() ? LUnknown : it->second;
    }
    if (type == "texture") {
        if (magic == "ATEX") return LAtex;
        if (magic == "ATEU") return LAteu;
        if (magic == "ATEP") return LAtep;
        if (magic == "CTEX") return LCtex;
        return LAnetOther;
    }
    if (type == "text") {
        // The stored first four bytes are enough to split the HTML pages from the
        // scripts (UI1 §3.2: "from the stored 4-byte magic").
        if (starts_with_ci(magic, "<!do") || starts_with_ci(magic, "<htm") || starts_with_ci(magic, "..<!")) return LHtml;
        if (starts_with_ci(magic, "yui") || starts_with_ci(magic, "var ") || starts_with_ci(magic, "/*") ||
            starts_with_ci(magic, "!fun") || starts_with_ci(magic, "(fun") || starts_with_ci(magic, "requ") ||
            starts_with_ci(magic, "cons"))
            return LScript;
        return LTextOther;
    }
    static const std::map<std::string, uint16_t> by_type = {
        {"dds", LDds}, {"png", LPng}, {"webp", LWebp}, {"riff", LWebp}, {"jpeg", LJpeg},
        {"strs", LStrs}, {"bink", LBink}, {"asnd", LRawAudio}, {"mp3", LRawAudio}, {"ogg", LRawAudio},
        {"ttf", LTtf}, {"woff", LWoff}, {"eot", LEot},
        {"dll", LDll}, {"exe", LExe}, {"pak", LPak}, {"icu", LIcu}, {"v8", LV8}, {"swf", LSwf},
        {"binary", LBinary}, {"empty", LEmpty},
    };
    auto it = by_type.find(type);
    return it == by_type.end() ? LUnknown : it->second;
}

// Castlemist's own label for an entry's type (db/type_names.cpp), with the
// texture magic or the MODL kind beside it where the coarse name alone is vague.
std::string type_label(const std::string& type, const std::string& container, const std::string& magic, bool geom) {
    const char* name = nullptr;
    if (type == "packfile" && !container.empty()) name = castlemist::db::container_type_name(container);
    if (!name) name = castlemist::db::coarse_type_name(type);
    std::string out = name ? name : (container.empty() ? type : container);
    if (type == "packfile" && container == "MODL" && !geom) out += " (animation)";
    if (type == "texture" && !magic.empty()) out += " (" + magic + ")";
    return out;
}

std::string leaf_of_path(const std::string& path) {
    const size_t cut = path.find_last_of("/\\");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

} // namespace

std::shared_ptr<const Catalog> load_catalog(const std::function<void(const char*, float)>& step) {
    namespace db = castlemist::db;
    auto c = std::make_shared<Catalog>();

    struct Raw {
        uint32_t base;
        uint16_t type, container;
    };
    std::vector<Raw> raw;
    raw.reserve(db::entry_count() + 16);
    std::vector<std::string> strings;            // interned type and container strings
    std::unordered_map<std::string, uint16_t> intern;
    auto id_of = [&](const char* s) -> uint16_t {
        auto [it, fresh] = intern.try_emplace(s ? s : "", static_cast<uint16_t>(strings.size()));
        if (fresh) strings.push_back(it->first);
        return it->second;
    };

    step("Reading entry types", 0.05f);
    auto t = Clock::now();
    db::load_meta_map([&](uint32_t base, const char* type, const char* container) {
        raw.push_back({base, id_of(type), id_of(container)});
    });
    std::sort(raw.begin(), raw.end(), [](const Raw& a, const Raw& b) { return a.base < b.base; });
    c->ms_meta = ms_since(t);

    step("Reading texture and text magics", 0.30f);
    t = Clock::now();
    std::unordered_map<uint32_t, std::string> magic;
    magic.reserve(500000);
    db::load_magics({"texture", "text"}, [&](uint32_t base, const char* m, const char*) { magic.emplace(base, m ? m : ""); });
    c->ms_magics = ms_since(t);

    step("Finding the models with meshes", 0.50f);
    t = Clock::now();
    db::ContentFilter geom_filter;
    geom_filter.require_chunk = "GEOM";
    std::vector<uint32_t> geom = db::query_base_ids("packfile", "MODL", geom_filter, 0, false, false, 4000000);
    std::sort(geom.begin(), geom.end());
    c->ms_geom = ms_since(t);

    step("Reading sizes", 0.65f);
    t = Clock::now();
    std::unordered_map<uint32_t, uint64_t> sizes;
    sizes.reserve(raw.size());
    db::load_size_map([&](uint32_t base, long long s) { sizes.emplace(base, s > 0 ? static_cast<uint64_t>(s) : 0); });
    c->ms_sizes = ms_since(t);

    step("Building categories", 0.80f);
    t = Clock::now();
    const size_t n = raw.size();
    c->base_id.resize(n);
    c->leaf.resize(n);
    c->label.resize(n);
    c->size.resize(n);
    c->row_of_base.reserve(n);
    std::unordered_map<std::string, uint16_t> label_ids;
    static const std::string kNoMagic;
    for (size_t r = 0; r < n; ++r) {
        const Raw& e = raw[r];
        const std::string& type = strings[e.type];
        const std::string& container = strings[e.container];
        auto mi = magic.find(e.base);
        const std::string& m = mi == magic.end() ? kNoMagic : mi->second;
        const bool has_geom = container == "MODL" && std::binary_search(geom.begin(), geom.end(), e.base);
        c->base_id[r] = e.base;
        c->leaf[r] = classify(type, container, m, has_geom);
        std::string lab = type_label(type, container, m, has_geom);
        auto [li, fresh] = label_ids.try_emplace(lab, static_cast<uint16_t>(c->labels.size()));
        if (fresh) c->labels.push_back(lab);
        c->label[r] = li->second;
        auto si = sizes.find(e.base);
        c->size[r] = si == sizes.end() ? 0 : si->second;
        c->row_of_base.emplace(e.base, static_cast<uint32_t>(r));
    }
    // Labels ranked alphabetically, so a Type sort compares one number per row.
    std::vector<uint16_t> by_name(c->labels.size());
    for (size_t i = 0; i < by_name.size(); ++i) by_name[i] = static_cast<uint16_t>(i);
    std::sort(by_name.begin(), by_name.end(), [&](uint16_t a, uint16_t b) { return c->labels[a] < c->labels[b]; });
    c->label_rank.resize(c->labels.size());
    for (size_t i = 0; i < by_name.size(); ++i) c->label_rank[by_name[i]] = static_cast<uint16_t>(i);

    // The tree: All, then each group (in table order) followed by its leaves.
    // Leaves with no rows are left out.
    std::vector<size_t> leaf_count(LCount, 0);
    for (uint16_t l : c->leaf) ++leaf_count[l];
    c->leaf_node.assign(LCount, 0);
    c->leaf_tone.resize(LCount);
    for (int l = 0; l < LCount; ++l) c->leaf_tone[l] = kLeaves[l].tone;
    Node all;
    all.label = "All entries";
    all.count = n;
    for (int l = 0; l < LCount; ++l) all.leaves.push_back(static_cast<uint16_t>(l));
    c->nodes.push_back(std::move(all));
    for (int l = 0; l < LCount;) {
        const char* group = kLeaves[l].group;
        int end = l;
        while (end < LCount && std::strcmp(kLeaves[end].group, group) == 0) ++end;
        size_t total = 0;
        for (int k = l; k < end; ++k) total += leaf_count[k];
        if (total) {
            Node g;
            g.label = group;
            g.tone = kLeaves[l].tone;
            g.count = total;
            const int gi = static_cast<int>(c->nodes.size());
            c->nodes.push_back(g);
            for (int k = l; k < end; ++k) {
                if (!leaf_count[k]) continue;
                c->nodes[gi].leaves.push_back(static_cast<uint16_t>(k));
                Node lf;
                lf.label = kLeaves[k].label;
                lf.depth = 1;
                lf.parent = gi;
                lf.tone = kLeaves[k].tone;
                lf.count = leaf_count[k];
                lf.leaves.push_back(static_cast<uint16_t>(k));
                c->leaf_node[k] = static_cast<uint16_t>(c->nodes.size());
                c->nodes.push_back(std::move(lf));
            }
        }
        l = end;
    }
    c->mesh_leaf = LMeshes;
    c->ms_build = ms_since(t);

    step("Reading asset paths", 0.92f);
    t = Clock::now();
    db::load_model_asset_paths([&](uint32_t base, const char* path) {
        auto it = c->row_of_base.find(base);
        if (it == c->row_of_base.end() || !path || !*path) return;
        if (c->asset_names.count(it->second)) return;  // the first path is the display path
        Name nm;
        nm.path = path;
        nm.text = leaf_of_path(nm.path);
        c->asset_names.emplace(it->second, std::move(nm));
    });
    c->ms_paths = ms_since(t);
    step("Ready", 1.0f);
    return c;
}

std::vector<uint32_t> sort_rows(const Catalog& c, SortColumn col, bool ascending,
                                const std::unordered_map<uint32_t, Name>& names) {
    const size_t n = c.rows();
    std::vector<uint32_t> out(n);
    switch (col) {
    case SortColumn::BaseId:
        for (size_t r = 0; r < n; ++r) out[r] = static_cast<uint32_t>(r);
        break;
    case SortColumn::Type: {
        // One packed key per row: label rank, then row (= base id order).
        std::vector<uint64_t> keys(n);
        for (size_t r = 0; r < n; ++r) keys[r] = (uint64_t(c.label_rank[c.label[r]]) << 32) | r;
        std::sort(keys.begin(), keys.end());
        for (size_t r = 0; r < n; ++r) out[r] = static_cast<uint32_t>(keys[r] & 0xffffffffu);
        break;
    }
    case SortColumn::Size: {
        std::vector<std::pair<uint64_t, uint32_t>> keys(n);
        for (size_t r = 0; r < n; ++r) keys[r] = {c.size[r], static_cast<uint32_t>(r)};
        std::sort(keys.begin(), keys.end());
        for (size_t r = 0; r < n; ++r) out[r] = keys[r].second;
        break;
    }
    case SortColumn::Name: {
        // Named rows first, by their lower-cased name; then the unnamed in base id order.
        std::vector<std::pair<std::string, uint32_t>> named;
        named.reserve(names.size());
        std::vector<uint8_t> has(n, 0);
        for (const auto& [row, nm] : names) {
            if (nm.text.empty() || row >= n) continue;
            std::string k = nm.text;
            for (char& ch : k) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            named.emplace_back(std::move(k), row);
            has[row] = 1;
        }
        std::sort(named.begin(), named.end());
        size_t o = 0;
        for (const auto& [k, row] : named) out[o++] = row;
        for (size_t r = 0; r < n; ++r)
            if (!has[r]) out[o++] = static_cast<uint32_t>(r);
        break;
    }
    }
    if (!ascending) std::reverse(out.begin(), out.end());
    return out;
}

std::vector<uint32_t> filter_rows(const Catalog& c, const std::vector<uint32_t>& order, int node,
                                  const std::string& query, uint32_t file_id_base,
                                  const std::unordered_map<uint32_t, Name>& names) {
    std::vector<uint8_t> leaf_on(LCount, 0);
    if (node >= 0 && node < static_cast<int>(c.nodes.size()))
        for (uint16_t l : c.nodes[node].leaves) leaf_on[l] = 1;

    std::string q;
    for (char ch : query)
        if (ch != ' ' || !q.empty()) q += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    while (!q.empty() && q.back() == ' ') q.pop_back();

    std::vector<uint32_t> out;
    out.reserve(order.size());
    if (q.empty()) {
        for (uint32_t r : order)
            if (leaf_on[c.leaf[r]]) out.push_back(r);
        return out;
    }

    const bool numeric = q.size() <= 10 && std::all_of(q.begin(), q.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
    if (numeric) {
        // A base id whose decimal digits start with q: q * 10^k .. (q + 1) * 10^k - 1.
        const uint64_t v = std::stoull(q);
        std::vector<std::pair<uint64_t, uint64_t>> ranges;
        for (uint64_t p = 1; v * p <= 0xffffffffull && ranges.size() < 11; p *= 10) ranges.push_back({v * p, (v + 1) * p - 1});
        for (uint32_t r : order) {
            if (!leaf_on[c.leaf[r]]) continue;
            const uint64_t id = c.base_id[r];
            bool hit = file_id_base != 0 && id == file_id_base;
            for (const auto& [lo, hi] : ranges)
                if (id >= lo && id <= hi) { hit = true; break; }
            if (hit) out.push_back(r);
        }
        return out;
    }

    std::vector<uint8_t> hit(c.rows(), 0);
    for (const auto& [row, nm] : names) {
        if (row >= hit.size()) continue;
        auto contains = [&](const std::string& s) {
            if (s.size() < q.size()) return false;
            auto it = std::search(s.begin(), s.end(), q.begin(), q.end(), [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) == b;
            });
            return it != s.end();
        };
        if (contains(nm.text) || contains(nm.path)) hit[row] = 1;
    }
    for (uint32_t r : order)
        if (hit[r] && leaf_on[c.leaf[r]]) out.push_back(r);
    return out;
}

std::string format_size(uint64_t b) {
    char buf[32];
    if (b < 1024) std::snprintf(buf, sizeof buf, "%llu B", static_cast<unsigned long long>(b));
    else if (b < 1024 * 1024) std::snprintf(buf, sizeof buf, "%.1f KB", b / 1024.0);
    else if (b < 1024ull * 1024 * 1024) std::snprintf(buf, sizeof buf, "%.1f MB", b / (1024.0 * 1024));
    else std::snprintf(buf, sizeof buf, "%.2f GB", b / (1024.0 * 1024 * 1024));
    return buf;
}

std::string format_count(size_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

} // namespace cmproto
