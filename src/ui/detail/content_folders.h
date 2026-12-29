/// @file
/// @brief The content folders the Name column shows ("Gw2.Common.Skin.Armor"): one
///        archive's folder names by name code, the folder of a file's user, and which
///        folders a name search finds. Win32-free but for case folding, so it is testable.

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/mft_listview.h"

namespace castlemist::ui {

/// fileId -> the code name of an object that uses it (cmap::file_code_names).
using CodeNames = std::unordered_map<uint32_t, std::string>;

class ContentFolders {
public:
    using Folder = castlemist::mft::ContentFolderName;
    using NamesByCode = std::unordered_map<std::string, std::string>;  ///< name code -> full name (UTF-8)
    /// Reads the archive's names. Nullopt: it could not be read just now, so ask again later.
    using Read = std::function<std::optional<NamesByCode>()>;

    /// How long after a failed read the next one waits (the game or its launcher may hold
    /// Gw2.dat for a moment).
    static constexpr uint64_t kRetryMs = 5000;

    /// Makes the names those of @p archive, calling @p read when they are of another archive
    /// or an earlier read failed at least kRetryMs before @p now_ms. Otherwise a comparison.
    void refresh(const std::string& archive, uint64_t now_ms, const Read& read);

    /// The folder of the first of @p file_ids whose user's folder has a name, or null.
    /// The pointer lives until the names change (refresh).
    const Folder* of(const std::vector<uint32_t>& file_ids, const CodeNames& code_names) const;

    /// The folders whose name contains @p key (name_query_key form). "Gw2.Common." and
    /// "Gw2.World." start every name, so they are never matched.
    std::unordered_set<const Folder*> matching(const std::wstring& key) const;

    /// The folder an object with this code name ("vl8Av.4gynM") is in, or null.
    const Folder* of_object(const std::string& code_name) const;

private:
    struct Entry {
        Folder name;
        std::wstring key;  // what a search reads: lower-cased, without the shared start
    };
    std::unordered_map<std::string, Entry> folders_;  // by name code
    std::string archive_;
    bool tried_ = false;
    bool failed_ = false;
    uint64_t tried_ms_ = 0;
};

/// The base ids of @p rows, in order, used by an object in @p objects (content_name_key), or
/// showing one of the folders @p key finds. @p shows_folder says whether a row's Name cell
/// is its folder now (a row with a better name is not found by its folder); it is asked
/// only for rows whose folder matches. @p folders may be null. @p last_file is the highest
/// file id of @p rows, when the caller has it; 0: looked for.
std::vector<uint32_t> rows_matching_name(const std::vector<MftBaseIdData>& rows,
                                         const std::unordered_set<uint64_t>& objects, const ContentFolders* folders,
                                         const CodeNames& code_names, const std::wstring& key,
                                         const std::function<bool(uint32_t base_id)>& shows_folder, uint32_t last_file = 0);

} // namespace castlemist::ui
