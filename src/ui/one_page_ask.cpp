/// @file
/// @brief What a page asks of the archive, its index and the content map (castlemist/ui/one_page.h).

#include "castlemist/ui/one_page.h"

#include "castlemist/db/entry_kind.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/file_links.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/armor_preview.h"

#include <algorithm>
#include <set>
#include <unordered_map>

namespace castlemist::ui::shell {
namespace {

constexpr size_t kMapsShown = 60;
constexpr size_t kLargestRead = size_t{64} << 20;   // a file that names others is far smaller, but for maps

FileWord word_of(uint32_t base) {
    const db::EntryInfo e = db::lookup(base);
    if (!e.found) return {FileSort::Other, "File"};
    db::CatalogInput in;
    in.base_id = base, in.type = e.type, in.container = e.container, in.magic = e.magic;
    in.geom = std::ranges::any_of(e.chunks, [](const std::string& c) { return c.starts_with("GEOM"); });
    in.size = e.size > 0 ? static_cast<uint64_t>(e.size) : 0;
    const db::Kind kind = db::classify(in);
    if (e.container == "MODL") return {in.geom ? FileSort::Model : FileSort::Other, in.geom ? "Model" : db::kind_label(kind)};
    switch (db::kind_def(kind).tone) {
    case db::kTextures: return {FileSort::Picture, "Picture"};
    case db::kAudio: return {FileSort::Sound, kind == db::Kind::AudioScripts ? "Sound script" : "Sound"};
    case db::kShaders:
    case db::kMaterials: return {FileSort::Shader, "Shader"};
    default: return {kind == db::Kind::Map ? FileSort::Map : FileSort::Other, db::kind_label(kind)};
    }
}

} // namespace

struct OneArchive::Impl {
    cmap::GameTexts texts;
    std::function<std::string(uint32_t, uint32_t)> known;
    std::shared_ptr<const format::MapNames> maps;
    std::unordered_map<uint32_t, FileWord> words;
    std::unordered_map<uint32_t, cmap::GameText> read;

    std::string name(uint32_t type, uint32_t id, bool content_map) const {
        std::string s = known ? known(type, id) : std::string();
        return s.empty() && content_map ? cmap::text_names()->name(type, id) : s;
    }
    // What the things that use a file are called: one name, or the first with how many more.
    std::string file_name(uint32_t file, bool content_map) const {
        if (maps)
            if (std::string s = maps->file_label(file); !s.empty()) return s;
        if (!content_map) return {};
        std::set<std::string> names;
        std::string first;
        for (const cmap::ContentRef& r : cmap::users_of(file)) {
            if (names.size() > 500) break;
            std::string s = name(r.type, r.id, true);
            if (s.empty()) continue;
            if (first.empty()) first = s;
            names.insert(std::move(s));
        }
        return names.size() < 2 ? first : first + " and " + std::to_string(names.size() - 1) + " more";
    }
};

OneArchive::OneArchive(cmap::TextSource texts, std::function<std::string(uint32_t type, uint32_t id)> known, std::shared_ptr<const format::MapNames> maps)
    : impl_(new Impl{cmap::GameTexts(std::move(texts)), std::move(known), std::move(maps), {}, {}}) {}
OneArchive::~OneArchive() = default;

bool OneArchive::has_file(Gw2Dat& dat, uint32_t file) {
    uint32_t base = 0, row = 0;
    return mft_row_of_file_id(dat, file, base, row);
}

OneAsk OneArchive::ask(Gw2Dat& dat, bool content_map) {
    OneAsk out;
    Impl* im = impl_.get();
    out.content_map = content_map;
    out.maps = im->maps.get();
    out.name = [im, content_map](uint32_t type, uint32_t id) { return im->name(type, id, content_map); };
    out.text = [im](uint32_t text) {
        if (const auto it = im->read.find(text); it != im->read.end()) return it->second;
        cmap::GameText got;
        try {
            got = im->texts.read(text);
        } catch (const std::exception&) {   // the game has the archive locked: asked again the next time
            return got;
        }
        return im->read.emplace(text, std::move(got)).first->second;
    };
    out.file = [im, &dat](uint32_t file) {
        if (const auto it = im->words.find(file); it != im->words.end()) return it->second;
        uint32_t base = 0, row = 0;
        FileWord w;
        if (mft_row_of_file_id(dat, file, base, row)) w = word_of(base);
        return im->words.emplace(file, std::move(w)).first->second;
    };
    out.file_name = [im, content_map](uint32_t file) { return im->file_name(file, content_map); };
    if (content_map)
        out.dye = [](uint32_t dye) -> std::optional<uint32_t> {
            const cmap::Palette* p = ripper::dye_palette();
            if (!p) return std::nullopt;
            const auto c = std::ranges::find(p->colors, dye, &cmap::PaletteColor::id);
            if (c == p->colors.end()) return std::nullopt;
            const auto rgb = ripper::dye_swatch(*p, *c, 0);
            return uint32_t{rgb[0]} << 16 | uint32_t{rgb[1]} << 8 | rgb[2];
        };
    out.placed = [&dat](uint32_t file, size_t& all) {
        std::vector<std::pair<uint32_t, uint32_t>> maps;
        uint32_t base = 0, row = 0;
        all = 0;
        if (!mft_row_of_file_id(dat, file, base, row)) return maps;
        for (const db::MapPlacement& m : db::maps_placing(base, kMapsShown, &all))
            if (const std::vector<uint32_t> ids = get_by_file_id(dat, m.map_base_id); !ids.empty()) maps.emplace_back(*std::ranges::min_element(ids), m.placements);
        return maps;
    };
    out.names_files = [im, &dat, file_word = out.file](uint32_t file) -> std::vector<uint32_t> {
        const FileSort sort = file_word(file).sort;
        uint32_t base = 0, row = 0;
        if (sort == FileSort::Picture || sort == FileSort::Map || !mft_row_of_file_id(dat, file, base, row)) return {};
        try {
            return extract::read_file_links(read_entry(dat.file_info.file_path, dat.mft_data_list[row], kLargestRead)).files;
        } catch (const std::exception&) {
            return {};
        }
    };
    return out;
}

} // namespace castlemist::ui::shell
