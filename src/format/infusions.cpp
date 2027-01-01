/// @file
/// @brief The game's infusions out of the content packs (infusions.h).

#include "castlemist/format/infusions.h"

#include "castlemist/format/content_schema.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <climits>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace castlemist::infusion {
namespace {

// Content types and fields: docs/research/skin-infusions.md.
constexpr uint32_t kItem = 35, kUpgrade = 37, kSkill = 64, kEffect = 183;
constexpr uint32_t kUpgradeComponent = 23, kInfusionFlag = 16;
constexpr uint32_t kSwapBytes = 80, kTintBytes = 48, kPairBytes = 16, kKeyBytes = 24;
constexpr uint32_t kMost = 64;   // a list longer than this is no list of ours

constexpr const char* kRaces[] = {"asura", "charr", "human", "norn", "sylvari"};

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool names_race(std::string_view slot) {
    const std::string s = lower(slot);
    return std::any_of(std::begin(kRaces), std::end(kRaces), [&](const char* r) { return s.find(r) != std::string::npos; });
}

/// Reads one effect object's own bytes. Its lists lie in the same pack, after it.
struct Bytes {
    const cntc::Pack& p;
    const std::vector<uint32_t>& files;
    std::set<uint32_t> pointers;                 // places of local pointers
    std::map<uint32_t, uint32_t> file_slots;     // place -> file id

    Bytes(const cntc::Pack& pack, const cntc::Object& o, const std::vector<uint32_t>& refs) : p(pack), files(refs) {
        take(o);
        // The lists of a big effect can be objects of the index themselves.
        for (const cntc::Ref& r : o.refs)
            if (!r.external)
                if (const cntc::Object* part = pack.object_at(r.target_offset); part && part != &o && part->type == kEffect) take(*part);
    }
    void take(const cntc::Object& o) {
        for (const cntc::Ref& r : o.refs)
            if (!r.external) pointers.insert(o.begin + r.field);
        for (const auto& [field, idx] : o.files) file_slots[o.begin + field] = idx < files.size() ? files[idx] : 0;
    }
    uint32_t u32(uint64_t at) const {
        uint32_t v = 0;
        if (at + 4 <= p.content.size()) std::memcpy(&v, p.content.data() + at, 4);
        return v;
    }
    uint64_t u64(uint64_t at) const { return u32(at) | uint64_t(u32(at + 4)) << 32; }
    /// Where the pointer at @p at leads, 0 when there is none.
    uint32_t follow(uint32_t at) const { return pointers.count(at) ? u32(at) : 0; }
    uint32_t file(uint32_t at) const {
        const auto it = file_slots.find(at);
        return it == file_slots.end() ? 0 : it->second;
    }
    std::vector<uint64_t> tokens(uint32_t at) const {
        std::vector<uint64_t> out;
        const uint32_t list = follow(at), n = u32(at + 8);
        if (list && n <= kMost)
            for (uint32_t i = 0; i < n; ++i) out.push_back(u64(list + 8 * i));
        return out;
    }
    Filter filter(uint32_t at) const { return {tokens(at), tokens(at + 16)}; }
    /// A colour that can move: its keys' last one, or the one it has.
    uint32_t colour(uint32_t at) const {
        const uint32_t curve = follow(at);
        if (!curve) return 0;
        const uint32_t keys = follow(curve), n = u32(curve + 8);
        if (keys && n && n <= kMost)
            if (const uint32_t c = follow(keys + kKeyBytes * (n - 1) + 16)) return u32(c);
        const uint32_t c = follow(curve + 32);
        return c ? u32(c) : 0;
    }
};

void read_material(const Bytes& b, uint32_t o, Effects& out) {
    const int priority = static_cast<int>(b.u32(o + 148));
    const uint32_t op = b.u32(o + 132);
    const uint32_t swaps = b.follow(o + 168), nswaps = b.u32(o + 176);
    if (swaps && nswaps <= kMost)
        for (uint32_t i = 0; i < nswaps; ++i) {
            const uint32_t r = swaps + kSwapBytes * i;
            Swap s;
            s.on = b.filter(r + 8);
            s.amat = b.file(r + 40);
            s.priority = priority;
            if (!s.amat) continue;
            const uint32_t tex = b.follow(r + 48), con = b.follow(r + 64);
            for (uint32_t k = 0; tex && k < std::min(b.u32(r + 56), kMost); ++k)
                s.textures.push_back({b.u64(tex + kPairBytes * k), b.file(tex + kPairBytes * k + 8)});
            for (uint32_t k = 0; con && k < std::min(b.u32(r + 72), kMost); ++k) {
                const uint32_t at = con + kPairBytes * k;
                s.constants.push_back({b.u32(at), b.follow(at + 8) ? b.colour(at + 8) : b.u32(at + 4)});
            }
            out.swaps.push_back(std::move(s));
        }
    const uint32_t tints = b.follow(o + 192), ntints = b.u32(o + 200);
    if (tints && ntints && ntints <= kMost) {
        for (uint32_t i = 0; i < ntints; ++i) {
            const uint32_t r = tints + kTintBytes * i;
            Tint t{b.filter(r), static_cast<Op>(b.u32(r + 40)), b.colour(r + 32), priority};
            if (effect_token(t.op)) out.tints.push_back(std::move(t));
        }
    } else if (effect_token(static_cast<Op>(op))) {   // no list: the effect's own colour, on everything
        out.tints.push_back({{}, static_cast<Op>(op), b.u32(o + 144), priority});
    }
}

struct Walk {
    const cntc::PackSet& s;
    const std::vector<uint32_t>& files = s.shared_file_refs();

    size_t index(const cntc::Pack* p) const { return static_cast<size_t>(p - s.packs.data()); }

    void effect(size_t pack, const cntc::Object& o, Effects& out, std::set<const cntc::Object*>& seen) const {
        if (!seen.insert(&o).second) return;
        const cntc::Pack& p = s.packs[pack];
        switch (o.data_id) {
        case 1: case 11:   // a group
            for (const cntc::Ref& r : o.refs)
                if (const auto [tp, to] = s.resolve(pack, r); tp && to && to->type == kEffect) effect(index(tp), *to, out, seen);
            break;
        case 5: read_material(Bytes(p, o, files), o.begin, out); break;
        case 6: {
            const Bytes b(p, o, files);
            if (const uint32_t model = b.file(o.begin + 120))
                out.attached.push_back({b.u64(o.begin + 96), b.u64(o.begin + 136), model});
            break;
        }
        default: break;   // a sound
        }
    }

    /// What the skill @p o does to this race and sex. Its slots with a name can lead to another skill.
    void skill(size_t pack, const cntc::Object& o, int race, bool male, Effects& out, std::set<const cntc::Object*>& seen) const {
        if (!seen.insert(&o).second) return;
        struct Slot { const cntc::Pack* pack; const cntc::Object* to; std::string name; };
        std::vector<Slot> slots;
        bool named = false;
        for (const cntc::Ref& r : o.refs) {
            const auto [tp, to] = s.resolve(pack, r);
            if (!tp || !to || (to->type != kEffect && to->type != kSkill)) continue;
            Slot slot{tp, to, {}};
            for (const auto& [field, text] : o.strings)
                if (field + 24 == r.field) slot.name = text;
            if (to->type == kSkill && slot.name.empty()) continue;   // a skill it only mentions
            named = named || (names_race(slot.name) && slot_fits(slot.name, race, male).value_or(false));
            slots.push_back(std::move(slot));
        }
        for (const Slot& slot : slots) {
            if (!slot.name.empty() && !slot_fits(slot.name, race, male).value_or(!named)) continue;
            if (slot.to->type == kEffect) effect(index(slot.pack), *slot.to, out, seen);
            else skill(index(slot.pack), *slot.to, race, male, out, seen);
        }
    }
};

/// The bytes of one content pack; the slot stays when it does not read: links count packs by it.
cntc::Pack read_pack(const std::string& path, const MftData& e, uint32_t base, uint32_t file) {
    std::optional<cntc::Pack> p;
    try {
        const std::vector<uint8_t> bytes = cntc::decompress_cntc(read_entry_bytes(path, e), e.compression_flag != 0);
        if (!bytes.empty()) p = cntc::parse_pack(bytes, base, file);
    } catch (const std::exception&) {}
    if (p) return std::move(*p);
    cntc::Pack hole;
    hole.base_id = base;
    hole.file_id = file;
    return hole;
}

}  // namespace

bool Filter::takes(uint64_t material) const {
    if (std::find(skip.begin(), skip.end(), material) != skip.end()) return false;
    return only.empty() || std::find(only.begin(), only.end(), material) != only.end();
}

uint64_t effect_token(Op op) {
    switch (op) {
    case Op::Add: return 0x1081;                      // "add"
    case Op::Blend: return 0x471582;                  // "blend"
    case Op::Mod2x: return 0x18011ED;                 // "mod x": a digit has no code
    case Op::Rim: return 0xA20E963532;                // "rimlight"
    case Op::Transparent: return 0x51C59061370654;    // "transparent"
    }
    return 0;
}

std::array<float, 4> fxclr(Op op, uint32_t argb) {
    const std::array<float, 4> c = {float((argb >> 16) & 255) / 255, float((argb >> 8) & 255) / 255, float(argb & 255) / 255,
                                    float(argb >> 24) / 255};
    if (op != Op::Rim) return c;
    return {c[0] * 4 - 2, c[1] * 4 - 2, c[2] * 4 - 2, c[3] * 4 - 2};
}

Applied applied_to(const Effects& e, uint64_t token) {
    Applied a;
    for (const Swap& s : e.swaps)
        if (s.on.takes(token) && (!a.swap || s.priority >= a.swap->priority)) a.swap = &s;
    for (const Tint& t : e.tints)
        if (t.on.takes(token) && (!a.tint || t.priority >= a.tint->priority)) a.tint = &t;
    return a;
}

namespace {
/// The token32 of a short name (model::decodeToken23 the other way round).
uint32_t token23(std::string_view name) {
    constexpr std::string_view kAlpha = "abcdefghiklmnopvrstuwxy";
    uint32_t v = 0, unit = 1;
    for (const char c : name) {
        v += static_cast<uint32_t>(kAlpha.find(c)) * unit;
        unit *= 23;
    }
    return v + 0x30000000u;
}

void set_constant(castlemist::model::Material& m, uint32_t name, const std::array<float, 4>& value) {
    auto it = std::find_if(m.constants.begin(), m.constants.end(), [&](const auto& c) { return c.name == name; });
    if (it == m.constants.end()) it = m.constants.insert(it, castlemist::model::MatConstant{name, {}});
    std::copy(value.begin(), value.end(), it->value);
}
}  // namespace

uint64_t apply(castlemist::model::Material& m, const Applied& a) {
    if (a.swap) {
        m.materialFile = a.swap->amat;
        m.textures.clear();
        for (const Swap::Texture& t : a.swap->textures) {
            castlemist::model::MatTexture tex;
            tex.token = t.role;
            tex.fileId = t.file;
            m.textures.push_back(tex);
        }
        m.constants.clear();
        m.constLinks.clear();
        m.texTransforms.clear();
        for (const Swap::Constant& c : a.swap->constants) set_constant(m, c.name, fxclr(Op::Blend, c.argb));
    }
    if (!a.tint) return 0;
    static const uint32_t kFxclr = token23("fxclr");
    set_constant(m, kFxclr, fxclr(a.tint->op, a.tint->argb));
    return effect_token(a.tint->op);
}

const Effects& Infusion::effects(int race, bool male) const {
    static const Effects kNone;
    if (race < 0 || race > 4) return kNone;
    const size_t v = variant[static_cast<size_t>(race) * 2 + (male ? 1 : 0)];
    return v < variants.size() ? variants[v] : kNone;
}

std::optional<uint32_t> Infusion::colour() const {
    static const uint64_t kEye = castlemist::model::tokenizeBoneName("eye");
    const uint32_t* eyes = nullptr;
    for (const Effects& e : variants)
        for (const Tint& t : e.tints) {
            if (t.on.only != std::vector<uint64_t>{kEye}) return t.argb & 0xFFFFFFu;
            if (!eyes) eyes = &t.argb;
        }
    // A swap's own colours are the shader's business: only its eyes say one.
    return eyes ? std::optional<uint32_t>(*eyes & 0xFFFFFFu) : std::nullopt;
}

int race_index(std::string_view race) {
    const std::string r = lower(race);
    for (int i = 0; i < 5; ++i)
        if (r == kRaces[i]) return i;
    return -1;
}

std::optional<bool> slot_fits(std::string_view slot, int race, bool male) {
    const std::string s = lower(slot);
    if (s.find("normal") != std::string::npos || s.find("default") != std::string::npos) return std::nullopt;
    const bool turned = s.rfind("non", 0) == 0;
    bool any = false, mine = false;
    for (int i = 0; i < 5; ++i)
        if (s.find(kRaces[i]) != std::string::npos) any = true, mine = mine || i == race;
    if (!any) return true;   // "MyEffect": everybody
    if (turned) return !mine;
    if (s.ends_with(" f") || s.ends_with(" m")) return mine && s.ends_with(" m") == male;
    return mine;
}

const Infusion* Table::find(uint32_t id) const {
    for (const Infusion& i : list)
        if (std::binary_search(i.items.begin(), i.items.end(), id)) return &i;
    return nullptr;
}

const Infusion* Table::shown(const std::vector<uint32_t>& worn, int race, bool male) const {
    const Infusion* best = nullptr;
    const Infusion* around = nullptr;
    int highest = INT_MIN;
    for (const uint32_t id : worn) {
        const Infusion* i = find(id);
        if (!i) continue;
        const Effects& e = i->effects(race, male);
        if (!around && !e.attached.empty()) around = i;
        int priority = INT_MIN;
        for (const Tint& t : e.tints) priority = std::max(priority, t.priority);
        for (const Swap& s : e.swaps) priority = std::max(priority, s.priority);
        if (e.on_surface() && priority >= highest) best = i, highest = priority;
    }
    return best ? best : around;
}

std::vector<Swap::Texture> in_shader_order(const std::vector<Swap::Texture>& listed, const std::vector<uint64_t>& roles) {
    std::vector<Swap::Texture> out;
    for (const uint64_t role : roles) {
        const auto at = std::find_if(listed.begin(), listed.end(), [&](const Swap::Texture& t) { return t.role == role; });
        out.push_back(at == listed.end() ? Swap::Texture{role, 0} : *at);
    }
    return out;
}

Table read_table(const cntc::PackSet& s) {
    const Walk walk{s};
    const std::vector<uint32_t>& files = s.shared_file_refs();
    Table out;
    for (size_t pi = 0; pi < s.packs.size(); ++pi) {
        const cntc::Pack& p = s.packs[pi];
        for (const cntc::Object& o : p.objects) {
            if (o.type != kItem || p.u32(o, 44) != kUpgradeComponent || p.u32(o, 216) != kInfusionFlag) continue;
            const auto link = [&](size_t from, const cntc::Object& x, uint32_t field, uint32_t type) {
                for (const cntc::Ref& r : x.refs)
                    if (r.field == field)
                        if (const auto to = s.resolve(from, r); to.second && to.second->type == type) return to;
                return std::pair<const cntc::Pack*, const cntc::Object*>{};
            };
            const auto up = link(pi, o, 192, kUpgrade);
            if (!up.second) continue;
            const auto skill = link(walk.index(up.first), *up.second, 80, kSkill);
            if (!skill.second) continue;

            Infusion i;
            i.item = o.data_id;
            i.items = {o.data_id};
            bool any = false;
            for (int race = 0; race < 5; ++race)
                for (int male = 0; male < 2; ++male) {
                    Effects e;
                    std::set<const cntc::Object*> seen;
                    walk.skill(walk.index(skill.first), *skill.second, race, male != 0, e, seen);
                    any = any || !e.empty();
                    const auto at = std::find(i.variants.begin(), i.variants.end(), e);
                    i.variant[size_t(race) * 2 + size_t(male)] = static_cast<uint8_t>(at - i.variants.begin());
                    if (at == i.variants.end()) i.variants.push_back(std::move(e));
                }
            if (!any) continue;   // most infusions show nothing
            for (const auto& [field, idx] : o.files)
                if (field == 64 && idx < files.size()) i.icon = files[idx];
            const auto same = std::find_if(out.list.begin(), out.list.end(), [&](const Infusion& x) {
                return x.variant == i.variant && x.variants == i.variants;
            });
            if (same == out.list.end()) out.list.push_back(std::move(i));
            else same->items.push_back(i.item);
        }
    }
    for (Infusion& i : out.list) {
        std::sort(i.items.begin(), i.items.end());
        i.items.erase(std::unique(i.items.begin(), i.items.end()), i.items.end());
        i.item = i.items.front();
    }
    std::sort(out.list.begin(), out.list.end(), [](const Infusion& a, const Infusion& b) { return a.item < b.item; });
    return out;
}

std::shared_ptr<const Table> read_table(Gw2Dat& dat, const std::function<bool()>& stop) {
    struct Job { uint32_t base, file; };
    std::vector<Job> jobs;
    for (uint32_t file = cschema::CONTENT_ROOT_FILE_ID; jobs.size() < 256; ++file) {
        const uint32_t base = get_by_base_id(dat, file);
        if (!base || base - 1 >= dat.mft_data_list.size()) break;
        jobs.push_back({base, file});
    }
    cntc::PackSet set;
    set.packs.resize(jobs.size());
    std::atomic<size_t> next{0};
    std::atomic<bool> end{false};
    const auto work = [&] {
        for (size_t i; (i = next++) < jobs.size() && !end;) {
            if (stop && stop()) { end = true; return; }
            const MftData& e = dat.mft_data_list[jobs[i].base - 1];
            set.packs[i] = read_pack(dat.file_info.file_path, e, jobs[i].base, jobs[i].file);
        }
    };
    {
        std::vector<std::thread> pool;
        for (unsigned t = 1; t < std::clamp(std::thread::hardware_concurrency() / 2, 1u, 6u); ++t)
            pool.emplace_back([&] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                work();
            });
        work();
        for (std::thread& t : pool) t.join();
    }
    if (end) return nullptr;
    set.finish();
    Table out = read_table(set);
    if (const auto tpl = castlemist::tpl::get_or_auto_load()) {   // without it no shader is read either
        std::map<uint32_t, std::vector<uint64_t>> roles;
        const auto of = [&](uint32_t amat) -> const std::vector<uint64_t>& {
            const auto [it, fresh] = roles.try_emplace(amat);
            const uint32_t base = fresh ? get_by_base_id(dat, amat) : 0;
            if (!base || base - 1 >= dat.mft_data_list.size()) return it->second;
            const MftData& e = dat.mft_data_list[base - 1];
            try {
                const std::vector<uint8_t> file = cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
                it->second = castlemist::model::Extractor(file, *tpl).extractAmatHeader().texTokens;
            } catch (const std::exception&) {}
            return it->second;
        };
        for (Infusion& i : out.list)
            for (Effects& e : i.variants)
                for (Swap& w : e.swaps)
                    if (const std::vector<uint64_t>& r = of(w.amat); !r.empty()) w.textures = in_shader_order(w.textures, r);
    }
    return std::make_shared<const Table>(std::move(out));
}

std::shared_ptr<const Table> table_of(Gw2Dat& dat, const std::function<bool()>& stop) {
    static std::mutex lock;
    static std::string held_key;
    static std::shared_ptr<const Table> held;
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path file(std::u8string(dat.file_info.file_path.begin(), dat.file_info.file_path.end()));
    const std::string key = dat.file_info.file_path + '|' + std::to_string(fs::file_size(file, ec)) + '|' +
                            std::to_string(fs::last_write_time(file, ec).time_since_epoch().count());
    const std::lock_guard<std::mutex> guard(lock);   // a second one waits for the first one's
    if (held && held_key == key) return held;
    std::shared_ptr<const Table> t = read_table(dat, stop);
    if (!t) return nullptr;
    held = t;
    held_key = key;
    return t;
}

std::string shared_name(const Infusion& i, const std::function<std::string(uint32_t)>& name) {
    std::string out;
    for (const uint32_t id : i.items) {
        const std::string n = name(id);
        if (n.empty()) continue;
        if (out.empty()) {
            out = n;
            continue;
        }
        size_t k = 0;
        while (k < out.size() && k < n.size() && out[k] == n[k]) ++k;
        if (k == out.size() && (k == n.size() || n[k] == ' ')) continue;
        while (k && out[k - 1] != ' ') --k;   // whole words
        while (k && out[k - 1] == ' ') --k;
        if (k) out.resize(k);
        // else: two names with nothing in common: the first item's
    }
    for (const std::string_view tail : {" of", " of the", " ("})
        if (out.size() > tail.size() && out.ends_with(tail)) out.resize(out.size() - tail.size());
    return out;
}

}  // namespace castlemist::infusion
