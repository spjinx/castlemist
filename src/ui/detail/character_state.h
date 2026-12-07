/// @file
/// @brief The Character Ripper dialog's data state and its transitions, kept
///        free of Win32 so the rules about what survives a failed fetch are testable.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/character/fetch.h"
#include "castlemist/character/key_source.h"

namespace castlemist::ui {

/// R10: the key of the characters-list request in flight, held by the UI
/// thread, so the worker's completion (a posted message) never carries a
/// credential. A result is matched to it by request id; closing the dialog
/// clears it, so a completion still queued then finds nothing.
struct PendingKey {
    PendingKey() = default;
    PendingKey(const PendingKey&) = delete;
    PendingKey& operator=(const PendingKey&) = delete;
    ~PendingKey() { clear(); }

    /// Request @p req uses @p key; replaces (and wipes) any earlier one.
    void start(unsigned req, const std::string& key) {
        clear();
        request_ = req;
        key_ = key;
    }
    /// The key of request @p req when it is the pending one (then no longer
    /// held here; it may be empty, a saved key with no text), else nullopt.
    std::optional<std::string> take(unsigned req) {
        if (req == 0 || req != request_) return std::nullopt;
        std::optional<std::string> out(key_);
        clear();
        return out;
    }
    /// Forget (and wipe) the pending key.
    void clear() {
        castlemist::character::secure_wipe(key_);
        key_.clear();
        request_ = 0;
    }
    bool empty() const { return request_ == 0; }

private:
    unsigned request_ = 0;
    std::string key_;
};

struct RipperState {
    std::vector<std::string> names;                       // character names, combo order
    std::optional<castlemist::character::FetchResult> current;  // what the table shows
    std::string current_key;                              // key `names` came from
    /// (slot, race-correct mesh) from the last export of `current`; Open model
    /// prefers it over the manifest's default model. Cleared whenever `current` changes.
    std::vector<std::pair<std::string, uint32_t>> exported_mesh;

    /// A characters-list request for `key` finished. Success adopts the key and
    /// its names; failure forgets the previous account entirely, so no later
    /// fetch can pair one account's character names with another's key.
    void names_done(const std::string& key, std::vector<std::string> new_names, const std::string& error) {
        current.reset();
        exported_mesh.clear();
        castlemist::character::secure_wipe(current_key);   // T09b-F04
        if (!error.empty()) {
            names.clear();
            return;
        }
        names = std::move(new_names);
        current_key = key;
    }

    /// A character fetch finished. A failure drops the previously shown
    /// character, so the table and Save never present a different character
    /// than the one selected.
    void fetch_done(std::optional<castlemist::character::FetchResult> result, const std::string& error) {
        exported_mesh.clear();
        if (!error.empty()) current.reset();
        else current = std::move(result);
    }
};

} // namespace castlemist::ui
