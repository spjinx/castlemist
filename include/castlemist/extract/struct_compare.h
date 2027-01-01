/// @file
/// @brief The fields of two packfiles against each other: which are equal, which changed, which
///        only one side has.
/// @ingroup extract
///
/// Both files are read with the struct template (castlemist/native/BinaryParser.h). Fields are
/// matched by name, so two versions of a struct can be compared. The elements of an array are
/// matched by an id or name field when they have one that tells them apart, else by place;
/// when one array is longer, equal elements at its end are matched from the end.
///
/// A field is one value. Offsets are no part of it: a value that only moved is equal.
/// compare_structs() is slow for a big file (call it on a worker); FieldRows walks the answer
/// as an open and closed tree and reads only the rows asked for. No UI here. Tested in
/// tests/test_extract_compare_struct.cpp.

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/native/BinaryParser.h"

namespace castlemist::extract {

enum class FieldState : uint8_t { Equal, Changed, OnlyLeft, OnlyRight };

/// One pair of matched nodes, or @p run pairs in a row that all have the same state.
struct FieldDiff {
    static constexpr uint32_t kNone = UINT32_MAX;
    FieldState state = FieldState::Equal;
    bool moved = false;          ///< equal, or changed, at another place among its neighbours
    uint32_t left = kNone;       ///< which child of the left parent; kNone: only the right has it
    uint32_t right = kNone;
    uint32_t run = 1;            ///< left, left + 1, ... and right, right + 1, ...; no children then
    uint64_t fields = 0;         ///< values below it, on either side
    uint64_t differ = 0;         ///< of them: changed or on one side only
    bool cut = false;            ///< what is below it was not all kept, only counted
    std::vector<FieldDiff> children;   ///< of a Changed pair, when both sides have something below it
};

/// How the compare goes on, for the window. The worker writes, any thread reads.
struct CompareProgress {
    std::atomic<bool> stop{false};
    std::atomic<float> done{0};   ///< 0 to 1
};

/// Two packfiles with what differs. The files stay open for the rows. Not for two threads at once.
struct StructCompare {
    std::shared_ptr<ParsedFile> left, right;
    FieldDiff root;
    uint64_t unknown = 0;        ///< of root.differ: whole parts that differ and whose fields are not known
    bool bytes_differ = false;   ///< the files are not the same bytes
    bool too_big = false;        ///< the reading stopped at kMostFields values: the rest is not compared
    bool cut = false;            ///< more differences than are kept: the later ones are only counted
};

inline constexpr uint64_t kMostFields = 60000000;
inline constexpr size_t kMostKept = 300000;

/// Null when one of them cannot be read with @p tpl (@p error) or the compare was stopped
/// (@p error stays empty).
std::shared_ptr<StructCompare> compare_structs(std::shared_ptr<const std::vector<uint8_t>> left,
                                               std::shared_ptr<const std::vector<uint8_t>> right,
                                               std::shared_ptr<const nlohmann::json> tpl, std::string& error,
                                               CompareProgress* progress = nullptr);

/// Whether a field called @p name tells the elements of an array apart ("fileId", "boneName"):
/// 0 no, else the lower the better.
int key_rank(const std::string& name);

/// @brief The compare as a list of rows: a tree that opens and closes.
class FieldRows {
public:
    struct Row {
        enum class Kind : uint8_t {
            Pair,    ///< one field, one struct or one array
            Equal,   ///< so many equal elements in a row, folded
            More,    ///< the next step of a long list
        };
        Kind kind = Kind::Pair;
        FieldState state = FieldState::Equal;
        bool moved = false;
        bool opens = false, open = false;
        int depth = 0;
        uint64_t fields = 0, differ = 0;
        uint32_t left_at = FieldDiff::kNone, right_at = FieldDiff::kNone;   ///< its place among its neighbours
        uint64_t count = 0;             ///< Equal and More: how many
        ParsedNodePtr left, right;      ///< null on the side that lacks it
    private:
        friend class FieldRows;
        const FieldDiff* diff = nullptr;     ///< null: below an equal or a one-sided one
        bool inner = false;                  ///< below a part that one side lacks: no difference of its own
        size_t from = 0;                     ///< More: where its parent's list goes on
    };
    static constexpr size_t kStep = 1000;    ///< rows of one list made at once

    explicit FieldRows(std::shared_ptr<StructCompare> compare);

    const StructCompare& compare() const { return *c_; }
    size_t size() const { return rows_.size(); }
    const Row& row(size_t at) const { return rows_[at]; }

    /// Only what differs, and what it is in.
    bool changes_only() const { return changes_only_; }
    /// Starts over: what holds a difference is open while that gives a short list.
    void set_changes_only(bool on);

    /// Opens or closes a row; on a More row, shows the next step.
    void toggle(size_t at);
    /// The first difference after row @p at (-1: from the start), or before it, opening what it is
    /// in. A difference is a value, or a whole part that one side lacks. -1: there is none.
    int next_change(int at);
    int previous_change(int at);

    /// What a row says.
    struct Text {
        std::string name;      ///< "materialIndex", "meshes[3]", "1,204 equal"
        std::string type;      ///< "dword"
        std::string left, right;
        std::string note;      ///< "3 of 214 differ", "moved"
    };
    Text text(size_t at) const;

private:
    void start();
    Row top() const;
    std::vector<Row> below(const Row& parent, size_t from) const;
    void open(size_t at);
    void close(size_t at);
    bool is_change(const Row& r) const;
    bool holds_change(const Row& r) const;

    std::shared_ptr<StructCompare> c_;
    std::vector<Row> rows_;
    bool changes_only_ = false;
};

/// One difference by its path, for the command line: "MODL / GEOM / meshes[3] / materialIndex".
struct FieldChange {
    std::string path, type;
    FieldState state = FieldState::Changed;
    bool moved = false;
    std::string left, right;
    uint64_t fields = 1;   ///< values in it: more than one for a part that one side lacks
};
/// The first @p most differences, in the file's order.
std::vector<FieldChange> list_changes(StructCompare& compare, size_t most);

} // namespace castlemist::extract
