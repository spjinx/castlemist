/// @file
/// @brief Tools > Compare: two files of the archive side by side.
/// @ingroup ui
///
/// CompareTool reads both sides on a worker, compares them (castlemist/extract/compare_files.h)
/// and holds what the window shows: the line on top, the facts, the fields and the bytes. The
/// window is src/shell/compare_window.cpp. Fields and bytes are compared when their tab is
/// opened, or when they decide what the line on top says. UI thread only.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/extract/compare_files.h"

namespace castlemist::ui::shell {

class CompareTool {
public:
    using View = castlemist::extract::CompareView;
    using File = std::shared_ptr<const castlemist::extract::CompareSide>;

    /// What it asks of the app; a test gives its own.
    struct Host {
        std::function<std::string()> dat_path;
        std::function<uint64_t()> archive;                               ///< moves with the archive
        std::function<bool(uint32_t base)> has;                          ///< there is such a file
        std::function<uint32_t(uint32_t file)> base_of_file;             ///< 0: none
        std::function<uint32_t(uint32_t base)> file_of_base;             ///< its lowest file id, 0: none
        std::function<std::vector<uint32_t>(const std::string&)> search; ///< base ids by name
        /// Base ids of what a chat link shows; @p why when there are none.
        std::function<std::vector<uint32_t>(const std::string& link, std::string& why)> of_link;
        std::function<std::string(uint32_t base)> name;                  ///< "" without one
        std::function<File(Gw2Dat*, uint32_t base, const std::function<bool()>& stop, std::string& error)> read;   ///< on the worker
        std::function<void(uint32_t base)> open;                         ///< shows it in the main window
    };
    static Host app_host();

    explicit CompareTool(Host host);
    ~CompareTool();

    enum Change : unsigned { Sides = 1, Hits = 2, Result = 4, Rows = 8, Status = 16 };
    std::function<void(unsigned)> on_change;

    // ---- the two sides (0 left, 1 right)
    struct Hit {
        uint32_t base = 0;
        std::string title, note;
    };
    static constexpr size_t kMostHits = 8;
    /// Looks for what was typed: a base id, a file id, a name or a chat link.
    void find(int side, const std::string& typed);
    const std::vector<Hit>& hits(int side) const { return slots_[side].hits; }
    const std::string& hits_note(int side) const { return slots_[side].hits_note; }   ///< why there are none
    void pick(int side, size_t hit);
    void close_hits(int side);

    void set(int side, uint32_t base);   ///< 0 clears it
    void swap();
    uint32_t base(int side) const { return slots_[side].base; }
    std::string title(int side) const;   ///< its name, else "File 123"
    std::string about(int side) const;   ///< "Base id 12, file id 34. Texture", or why it did not read
    bool failed(int side) const { return !slots_[side].error.empty(); }
    const File& file(int side) const { return slots_[side].file; }
    void open_file(int side);

    // ---- the result
    const castlemist::extract::FileCompare* result() const { return result_.get(); }
    std::string words() const;           ///< the line on top; "" before there is a result

    enum class Tab { Look, Fields, Bytes };   ///< Look: the models or the pictures
    bool has_tab(Tab t) const;
    Tab tab() const { return tab_; }
    void set_tab(Tab t);

    castlemist::extract::FieldRows* fields() { return fields_.get(); }
    std::string fields_note() const;     ///< in their place while there are none
    const castlemist::extract::ByteRows* bytes() const { return bytes_.get(); }
    std::string bytes_note() const;
    int current() const { return current_; }   ///< the row of the open tab the last jump went to, -1: none
    void go(bool forward);                      ///< to the next difference, or the one before
    void pick_row(int row);
    void toggle(int row);                       ///< of the fields
    void set_changes_only(bool on);
    bool changes_only() const { return changes_only_; }

    // ---- work
    bool busy() const { return !step().empty(); }
    std::string step() const;            ///< "Comparing the fields"
    float progress() const;              ///< 0 to 1; -1: not known
    void stop();
    bool stopped() const { return stopped_; }
    void again();                        ///< goes on after a stop
    std::string status() const;
    /// The archive may be another one by now: then both sides are read anew.
    void refresh();

    struct Times {
        double read[2] = {0, 0}, facts = 0, fields = 0, bytes = 0;   ///< ms
    };
    const Times& times() const { return times_; }

private:
    struct Impl;
    struct Slot {
        uint32_t base = 0;
        uint64_t serial = 0;             ///< of its reading
        std::shared_ptr<std::atomic<bool>> stop;
        bool loading = false;
        std::string error;
        File file;
        std::vector<Hit> hits;
        std::string hits_note;
    };
    void tell(unsigned what);
    void read(int side);
    void compare();
    void compare_fields();
    void compare_bytes();
    void drop_result();
    void need();

    Host host_;
    Slot slots_[2];
    uint64_t serial_ = 0, pair_ = 0, archive_ = 0;
    std::shared_ptr<const castlemist::extract::FileCompare> result_;
    std::shared_ptr<castlemist::extract::CompareProgress> comparing_, fielding_, byting_;   ///< set while it runs
    std::unique_ptr<castlemist::extract::FieldRows> fields_;
    std::string fields_error_;
    std::unique_ptr<castlemist::extract::ByteRows> bytes_;
    Tab tab_ = Tab::Look;
    std::optional<Tab> wanted_;          ///< picked by hand: kept for the next pair when it has it
    int current_ = -1;
    bool changes_only_ = false, stopped_ = false;
    Times times_;
    std::unique_ptr<Impl> impl_;         ///< last: its worker calls into the rest
};

/// What was typed, as hits. Pure but for @p host.
std::vector<CompareTool::Hit> compare_hits(const CompareTool::Host& host, const std::string& typed, std::string& why);

} // namespace castlemist::ui::shell
