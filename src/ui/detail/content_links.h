/// @file
/// @brief The info panel's "Game content" section: which game objects (items,
///        skins, maps, ...) use the selected file, with their names and chat
///        links. The formatting is kept free of Win32 and the network so it is
///        testable; content_names.cpp gathers the data and fetches the names.

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/format/content_map.h"

namespace castlemist::ui {

/// One content object that uses the file, and the items that unlock it.
struct LinkedObject {
    castlemist::cmap::ContentRef ref;
    std::vector<castlemist::cmap::ContentRef> granted_by;
};

/// A display name for (type, id): nullptr = not fetched yet, "" = the API has none.
using NameLookup = std::function<const std::string*(uint32_t type, uint32_t id)>;

inline uint64_t content_name_key(uint32_t type, uint32_t id) { return (static_cast<uint64_t>(type) << 32) | id; }

/// "Skin 6506  Astralaria  [&CmoZAAA=]": kind and id, the name when known (or
/// that it is being looked up), and the chat link when the type has one.
std::wstring format_content_ref(const castlemist::cmap::ContentRef& r, const NameLookup& name);

/// The whole section for `users` (the first of `total` objects that use the file).
/// `folder`: the content folder of what uses it, whole, or "". `used`: something does,
/// even when `total` is 0 -- the map keeps one object per (type, id), and types without an
/// API id repeat them, so an object can be missing while its code name is known.
std::wstring format_content_links(const std::vector<LinkedObject>& users, size_t total, const NameLookup& name,
                                  bool used = false, const std::wstring& folder = {});

/// Search box text that means "search by name": anything but digits and spaces
/// (digits alone stay a base id / file id search).
bool is_name_query(const std::wstring& text);

/// The form name_matches() compares against: trimmed and lower-cased.
std::wstring name_query_key(const std::wstring& text);

/// Whether the UTF-8 game name contains `key` (from name_query_key), ignoring case.
bool name_matches(const std::string& name, const std::wstring& key);
/// name_matches() for one key and many names.
class NameKey {
public:
    explicit NameKey(const std::wstring& key);
    bool operator()(const std::string& name) const;

private:
    std::wstring wide_;
    std::string ascii_;  ///< the key when it is plain ASCII, else empty
};

/// The name cache file (content_names.tsv, "type<TAB>id<TAB>name" lines): every
/// complete line of @p path into @p names; a last line without its newline is a
/// write cut short and is skipped. False when the file cannot be opened.
bool load_name_cache(const std::wstring& path, std::unordered_map<uint64_t, std::string>& names);

/// Append @p text (whole lines) to the name cache at @p path, in one checked
/// write (T09b-F05, R10). A torn last line left by a crash is cut off first
/// (back to the last newline), so it can never be completed into a valid
/// looking record; a write that fails or comes up short is cut back to where
/// it started. False with @p error on any failure.
bool append_name_cache(const std::wstring& path, const std::string& text, std::string* error = nullptr);

} // namespace castlemist::ui
