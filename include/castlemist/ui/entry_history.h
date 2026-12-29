/// @file
/// @brief The entries the main window opened, for Back and Forward.
/// @ingroup ui

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace castlemist::ui::shell {

/// The entries (base ids) of one archive in the order they were opened, and the one on show.
class EntryHistory {
public:
    size_t size() const { return bases_.size(); }
    size_t at() const { return at_; }
    uint32_t base(size_t i) const { return i < bases_.size() ? bases_[i] : 0; }
    /// The archive generation (archive_generation()) the entries belong to.
    uint64_t archive() const { return archive_; }

    /// Forgets every entry: the next ones are of archive generation @p archive.
    void start(uint64_t archive) {
        bases_.clear();
        at_ = 0;
        archive_ = archive;
    }
    /// Entry @p base of @p archive opened. A new step cuts what Forward led to and returns its place;
    /// the entry on show (a step of Back or Forward, or opened again) adds none.
    std::optional<size_t> opened(uint32_t base, uint64_t archive) {
        if (archive != archive_) start(archive);
        if (!bases_.empty() && bases_[at_] == base) return std::nullopt;
        cut_forward();
        bases_.push_back(base);
        at_ = bases_.size() - 1;
        return at_;
    }
    bool can_step(int by) const { return by < 0 ? at_ > 0 : at_ + 1 < bases_.size(); }
    /// One step back (-1) or forward (1): the entry to open, or 0 when there is none.
    uint32_t step(int by) {
        if (!can_step(by)) return 0;
        at_ += by < 0 ? size_t(-1) : size_t(1);
        return bases_[at_];
    }
    /// Drops the entries after the one on show; false when there are none.
    bool cut_forward() {
        if (!can_step(1)) return false;
        bases_.resize(at_ + 1);
        return true;
    }

private:
    std::vector<uint32_t> bases_;
    size_t at_ = 0;
    uint64_t archive_ = 0;
};

} // namespace castlemist::ui::shell
