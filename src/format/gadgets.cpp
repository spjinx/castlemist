/// @file
/// @brief The gadgets' models and kinds (castlemist/format/gadgets.h).

#include "castlemist/format/gadgets.h"

#include "castlemist/format/content_schema.h"

#include <algorithm>
#include <cstring>
#include <optional>

namespace castlemist::cschema {
namespace {

constexpr uint32_t kKindAt = 56, kModelAt = 120;   // of an object of type 199
constexpr uint32_t kCapturePoint = 3, kRingAt = 432;   // the kind, and where such a one names its ring's picture
constexpr uint32_t kMaxPacks = 64;                 // the packs' file ids are in a row; the archive has 32

uint32_t u32(std::span<const uint8_t> b, size_t at) {
    uint32_t v = 0;
    if (at + sizeof v <= b.size()) std::memcpy(&v, b.data() + at, sizeof v);
    return v;
}

} // namespace

GadgetTable read_gadgets(const ReadContentPack& read_pack, const std::function<bool()>& stop) {
    GadgetTable out;
    std::vector<uint32_t> file_refs;
    for (uint32_t n = 0; n < kMaxPacks; ++n) {
        if (stop && stop()) return {};
        const std::vector<uint8_t> pack = read_pack(CONTENT_ROOT_FILE_ID + n);
        const auto rows = read_content_objects_untyped(pack);
        if (!rows) break;
        if (n == 0) file_refs = read_content_file_refs(pack);
        if (std::none_of(rows->begin(), rows->end(), [](const auto& r) { return r.type == kGadgetType; })) continue;
        const std::span<const uint8_t> content = content_bytes(pack);
        const auto files = read_content_object_files(pack, file_refs);   // by row
        if (!files) continue;
        for (uint32_t row = 0; row < rows->size(); ++row) {
            const ContentObjectRow& r = (*rows)[row];
            if (r.type != kGadgetType) continue;
            ++out.gadgets;
            const uint32_t ref = u32(content, size_t{r.offset} + kModelAt);
            const uint32_t model = ref < file_refs.size() ? file_refs[ref] : 0;
            // The number is a file only when the pack says so; else a patch moved the field.
            const auto first = std::lower_bound(files->begin(), files->end(), row,
                                                [](const ContentObjectFile& f, uint32_t at) { return f.row < at; });
            const auto uses = [&](uint32_t file) {
                for (auto f = first; f != files->end() && f->row == row; ++f)
                    if (f->file_id == file) return true;
                return false;
            };
            if (!model || !uses(model)) {
                ++out.lost;
                continue;
            }
            std::vector<uint32_t>& kinds = out.kinds[model];
            const uint32_t kind = u32(content, size_t{r.offset} + kKindAt);
            const auto at = std::lower_bound(kinds.begin(), kinds.end(), kind);
            if (at == kinds.end() || *at != kind) kinds.insert(at, kind);
            if (kind != kCapturePoint) continue;
            const uint32_t ring = u32(content, size_t{r.offset} + kRingAt);
            if (ring < file_refs.size() && uses(file_refs[ring])) out.rings.emplace(model, file_refs[ring]);
        }
    }
    return out;
}

// The words are those of the program's own classes (AvGadgetContainer, GdCliGadgetMagicDoor, ...). 26 has no
// class of its own: its objects are called "WvW Siege Golem Site".
const char* gadget_kind_word(uint32_t kind) {
    switch (kind) {
    case 3: return "capture point";
    case 4: return "container";
    case 9: return "door";
    case 10: return "meter";
    case 16: return "boss";
    case 19: return "resource";
    case 23: return "turret";
    case 25: return "weapon display";
    case 26: return "siege weapon site";
    default: return "";
    }
}

std::string gadget_label(const std::vector<uint32_t>& kinds) {
    std::string words;
    for (const uint32_t k : kinds) {
        const std::string word = gadget_kind_word(k);
        if (!word.empty()) words += (words.empty() ? "" : ", ") + word;
    }
    return words.empty() ? "Gadget" : "Gadget: " + words;
}

} // namespace castlemist::cschema
