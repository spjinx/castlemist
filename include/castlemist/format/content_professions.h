/// @file
/// @brief Which profession a skill, trait, specialization or training track belongs to, and
///        which picture of a specialization is its icon, read from the archive alone.
/// @ingroup format
///
/// The content packs hold one object per profession (type 315), in the folder
/// Gw2.Common.Profession.<name>. Its pointers lead to the profession's specializations,
/// traits, skills and training tracks, and theirs lead on. A skill none of them points at
/// (a pet's, a bundle's) goes by its content folder, when that has a profession's name.
/// docs/research/asset-names.md has the counts against the web API.

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace castlemist::cmap {

/// By bit of a profession mask.
inline constexpr std::array<std::string_view, 9> kProfessions = {"Elementalist", "Engineer", "Guardian", "Mesmer", "Necromancer",
                                                                 "Ranger", "Revenant", "Thief", "Warrior"};
/// The professions a content folder's full name names: "Gw2.Common.Profession.Mesmer" -> Mesmer.
uint16_t folder_professions(std::string_view folder);

inline constexpr uint32_t kSpecializationType = 386;

/// What a specialization uses a picture for. None when it is not proven.
enum class ImageRole : uint8_t { None, Icon, Background };

/// Never changes once built.
class ContentProfessions {
public:
    /// The professions of an object, as a mask over kProfessions; 0: none, or not known.
    uint16_t of(uint32_t type, uint32_t id) const;
    /// What specializations use @p file_id for.
    ImageRole role(uint32_t file_id) const;
    size_t size() const { return rows_.size(); }
    /// fn(type, id, mask), by type, then id.
    template <class Fn> void each(Fn&& fn) const {
        for (const Row& r : rows_) fn(static_cast<uint32_t>(r.key >> 32), static_cast<uint32_t>(r.key), r.mask);
    }

    /// The content map cache's section (as ContentTextNames).
    void save(std::string& out) const;
    bool load(std::span<const char>& in);

private:
    friend class ProfessionScan;
    struct Row {
        uint64_t key;  ///< type << 32 | id
        uint16_t mask;
    };
    std::vector<Row> rows_;                              // by key
    std::vector<std::pair<uint32_t, ImageRole>> roles_;  // by file
};

/// Gathers the objects while the content packs are read, then follows their pointers.
class ProfessionScan {
public:
    struct Pointer {
        bool external = false;
        uint32_t target_file_index = 0;  ///< external: as externalOffsets has it
        uint32_t offset = 0;             ///< the target's first byte in its pack
    };
    /// Whether add() wants an object of this type, and whether with its pointers.
    static bool wants(uint32_t type);
    static bool wants_pointers(uint32_t type);

    /// @p files: {field, fileRefs index} of its file slots. @p folder_code: of its code name.
    void add(uint32_t pack, uint32_t offset, uint32_t type, uint32_t id, std::string_view folder_code,
             const std::vector<Pointer>& pointers, const std::vector<std::pair<uint32_t, uint32_t>>& files);
    /// The full name of a folder code, from the root pack.
    void name_folder(std::string_view code, std::string_view name);
    /// @p pack_of: the pack an external pointer leads to, or nullopt.
    ContentProfessions finish(const std::function<std::optional<uint32_t>(uint32_t target_file_index)>& pack_of,
                              const std::vector<uint32_t>& file_refs);

private:
    struct Node {
        uint64_t at;  ///< pack << 32 | offset
        uint32_t type, id;
        uint16_t mask = 0;
    };
    struct Edge {
        uint32_t from;  ///< node
        uint32_t pack;
        Pointer to;
    };
    struct Images { uint32_t icon, background, profession_big, profession; };
    std::vector<Node> nodes_;
    std::vector<Edge> edges_;
    std::vector<std::pair<uint32_t, uint32_t>> in_folder_;  // {node, folder code's number}: professions and skills
    std::unordered_map<std::string, uint32_t> codes_;
    std::unordered_map<std::string, uint16_t> folders_;
    std::vector<Images> images_;
    bool images_ok_ = true;
};

/// The loaded content map's professions; never null. Safe from any thread.
std::shared_ptr<const ContentProfessions> professions();

} // namespace castlemist::cmap
