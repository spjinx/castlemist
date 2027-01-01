/// @file
/// @brief The NPC facts' scan and cache (castlemist/ui/shell_npc_facts.h).

#include "castlemist/ui/shell_npc_facts.h"

#include "castlemist/core/packfile.h"
#include "castlemist/core/write_atomic.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/format/content_text_names.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

namespace castlemist::ui::shell {
namespace {

constexpr uint32_t kCreature = 67;
constexpr uint32_t kIdField = 40, kAboutField = 400, kNameField = 404;
constexpr char kMagic[] = "CMNPCF01";
constexpr size_t kMagicSize = 8;

void put(std::string& out, uint32_t v) {
    for (int k = 0; k < 4; ++k) out += static_cast<char>(v >> (8 * k));
}
void put(std::string& out, const std::vector<uint32_t>& list) {
    put(out, static_cast<uint32_t>(list.size()));
    for (uint32_t v : list) put(out, v);
}

struct Reader {
    const std::string& in;
    size_t at = 0;
    bool ok = true;
    uint32_t u32() {
        if (in.size() - at < 4) {
            ok = false;
            return 0;
        }
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k) v |= static_cast<uint32_t>(static_cast<uint8_t>(in[at + static_cast<size_t>(k)])) << (8 * k);
        at += 4;
        return v;
    }
    std::vector<uint32_t> list() {
        const uint32_t n = u32();
        if (!ok || n > (in.size() - at) / 4) {
            ok = false;
            return {};
        }
        std::vector<uint32_t> out(n);
        for (uint32_t& v : out) v = u32();
        return out;
    }
};

} // namespace

const NpcFact* NpcFacts::find(uint32_t id) const {
    const auto it = std::lower_bound(npcs.begin(), npcs.end(), id, [](const NpcFact& f, uint32_t v) { return f.id < v; });
    return it != npcs.end() && it->id == id ? &*it : nullptr;
}

void NpcFactScan::add_pack(uint32_t ordinal, const cntc::Pack& pack) {
    speakers_.add(ordinal, pack);
    for (const cntc::Object& o : pack.objects) {
        if (o.type != kCreature) continue;
        const uint32_t id = pack.u32(o, kIdField);
        if (!id) continue;
        const uint32_t name = pack.u32(o, kNameField);
        const uint64_t guid = pack.u64(o, 0);
        for (const cmap::TextNameAnchor& a : cmap::text_name_anchors())
            if (a.type == kCreature && a.guid == guid) {
                ++anchors_;
                anchors_kept_ += a.text == name && a.id == id;
            }
        NpcFact& f = facts_.try_emplace(id).first->second;
        f.id = id;
        if (!f.name_text) f.name_text = name;
        if (!f.about_text) f.about_text = pack.u32(o, kAboutField);
        Guid g{};
        if (o.end - o.begin >= g.size()) std::memcpy(g.data(), pack.content.data() + o.begin, g.size());
        if (g != Guid{}) by_guid_[g].push_back(id);
    }
}

void NpcFactScan::add_scene(uint32_t file_id, const extract::CinematicView& scene) {
    for (const extract::CinematicSpecies& s : scene.species)
        if (s.id != Guid{}) cast_.emplace_back(s.id, file_id);
}

NpcFacts NpcFactScan::finish() {
    NpcFacts out;
    out.unread = unread_;
    out.names_moved = anchors_kept_ != anchors_;
    for (const SpeakerIndex::CreatureLine& l : speakers_.creature_lines())
        if (const auto it = facts_.find(l.creature); it != facts_.end()) it->second.lines.push_back(l.text);
    for (const auto& [guid, file] : cast_)
        if (const auto who = by_guid_.find(guid); who != by_guid_.end())
            for (uint32_t id : who->second) facts_.at(id).scenes.push_back(file);
    for (auto& [id, f] : facts_) {
        if (out.names_moved) f.name_text = f.about_text = 0;
        std::sort(f.scenes.begin(), f.scenes.end());
        f.scenes.erase(std::unique(f.scenes.begin(), f.scenes.end()), f.scenes.end());
        if (f.name_text || f.about_text || !f.lines.empty() || !f.scenes.empty()) out.npcs.push_back(std::move(f));
    }
    return out;
}

std::optional<NpcFacts> scan_npc_facts(const NpcFileReader& read, const std::vector<uint32_t>& scene_files,
                                       const PackCancel& cancel, const std::function<void(size_t, size_t)>& progress,
                                       npc::CreatureBookScan* book) {
    NpcFactScan scan;
    // The content packs sit at consecutive file ids from the root, and references across
    // packs count from it: one that does not read keeps its number.
    for (uint32_t i = 0; i < kMaxSpeakerPacks; ++i) {
        if (cancel()) return std::nullopt;
        if (progress) progress(i, 0);
        const uint32_t file = cschema::CONTENT_ROOT_FILE_ID + i;
        const std::vector<uint8_t> bytes = read(file);
        if (!bytes.empty() && !core::is_packfile(bytes, "cntc")) break;   // past the last pack
        const auto pack = bytes.empty() ? std::nullopt : cntc::parse_pack(bytes, 0, file);
        if (!pack) {
            if (bytes.empty() && read(file + 1).empty()) break;   // nothing more
            scan.failed();
            if (book) book->failed();
            continue;
        }
        scan.add_pack(i, *pack);
        if (book) book->add_pack(i, *pack, bytes);
    }
    for (size_t i = 0; i < scene_files.size(); ++i) {
        if (cancel()) return std::nullopt;
        if (progress && i % 64 == 0) progress(i, scene_files.size());
        const extract::CinematicView scene = extract::read_cinematic(read(scene_files[i]));
        if (scene.ok) scan.add_scene(scene_files[i], scene);
        else scan.failed();
    }
    return scan.finish();
}

bool save_npc_facts(const NpcFacts& facts, const std::filesystem::path& file) {
    std::string out(kMagic, kMagicSize);
    put(out, static_cast<uint32_t>(facts.revision.size()));
    out += facts.revision;
    put(out, facts.names_moved);
    put(out, facts.unread);
    put(out, static_cast<uint32_t>(facts.npcs.size()));
    for (const NpcFact& f : facts.npcs) {
        put(out, f.id);
        put(out, f.name_text);
        put(out, f.about_text);
        put(out, f.lines);
        put(out, f.scenes);
    }
    std::string error;
    return core::write_atomic(file, out, error);
}

std::optional<NpcFacts> load_npc_facts(const std::filesystem::path& file, const std::string& revision) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) return std::nullopt;
    const std::string in((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (in.size() < kMagicSize || std::memcmp(in.data(), kMagic, kMagicSize) != 0) return std::nullopt;
    Reader r{in, kMagicSize};
    NpcFacts out;
    const uint32_t length = r.u32();
    if (!r.ok || length > in.size() - r.at) return std::nullopt;
    out.revision = in.substr(r.at, length);
    r.at += length;
    if (out.revision != revision) return std::nullopt;
    out.names_moved = r.u32() != 0;
    out.unread = r.u32();
    const uint32_t n = r.u32();
    if (!r.ok || n > (in.size() - r.at) / 20) return std::nullopt;
    out.npcs.reserve(n);
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        NpcFact f;
        f.id = r.u32();
        f.name_text = r.u32();
        f.about_text = r.u32();
        f.lines = r.list();
        f.scenes = r.list();
        if (!out.npcs.empty() && out.npcs.back().id >= f.id) return std::nullopt;
        out.npcs.push_back(std::move(f));
    }
    if (!r.ok || r.at != in.size()) return std::nullopt;
    return out;
}

} // namespace castlemist::ui::shell
