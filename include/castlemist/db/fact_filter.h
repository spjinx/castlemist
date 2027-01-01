/// @file
/// @brief Filters by what a file is: "models with at least 50,000 triangles", "pictures of 2048
///        pixels and more", "models that glow".
///
/// One place for the rules, so that the browser's list and gw2dat_cli answer alike. The facts
/// come from the index (index_db.h load_model_facts(), load_picture_facts()).
///
/// A file that could not be read is never a 0: it is left out, and counted.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace castlemist::db {

struct ModelFactsClue;

enum class Fact : uint8_t {
    // models
    Triangles, Vertices, Size, Parts, Materials, Clips, Bones, HasClips, HasEffects, HasGlow, HasRig, HasShapes,
    // pictures
    LongSide, Width, Height, Format,
    // every file
    FileSize,
    Count
};
inline constexpr size_t kFacts = static_cast<size_t>(Fact::Count);

enum class FactKind : uint8_t { Number, YesNo, Choice };
/// The files that have a fact.
enum class FactGroup : uint8_t { Model, Picture, Any };

struct FactDef {
    Fact fact;
    FactKind kind;
    FactGroup group;
    const char* key;     ///< the CLI's name for it
    const char* label;   ///< "Triangles", "Has clips"
    const char* unit;    ///< "" or "m", "px", "KB"
    double start;        ///< the number a new filter starts with
};
std::span<const FactDef> fact_defs();   ///< in the order of Fact
const FactDef& fact_def(Fact f);
const FactDef* fact_by_key(std::string_view key);

enum class FactOp : uint8_t { AtLeast, AtMost, Is };

struct FactFilter {
    Fact fact = Fact::Triangles;
    FactOp op = FactOp::AtLeast;   ///< Is for a yes or no, and for a choice
    double value = 0;              ///< a number in the fact's unit; 1 yes, 0 no
    std::string choice;            ///< the format
    bool operator==(const FactFilter&) const = default;
};

/// "50000", "50,000", "50 000", "2.5" or "2,5". Nothing for anything else, or below 0.
std::optional<double> read_fact_number(std::string_view text);
/// 50000 -> "50,000", 2.5 -> "2.5".
std::string fact_number_text(double value);
/// The value of a fact with its unit: "50,000", "3.4 m", "yes".
std::string fact_value_text(Fact f, double value);
/// A filter as people say it: "Triangles: at least 50,000", "Has clips: yes".
std::string fact_filter_text(const FactFilter& f);

/// What the index knows of each file, for the filters. Made once for an open index, then only read.
class FactTable {
public:
    enum class State : uint8_t { Has, DoesNotApply, Unread };
    struct Value {
        State state = State::DoesNotApply;
        double number = 0;   ///< of a format: its place for format_name()
    };

    /// @p rig_file: the file that holds its skeleton (0: none), @p rig_base that file's entry (0: not there).
    void add_model(uint32_t base_id, const ModelFactsClue& facts, uint32_t rig_file = 0, uint32_t rig_base = 0);
    /// 0 x 0: its size could not be read.
    void add_picture(uint32_t base_id, uint32_t width, uint32_t height, const std::string& format);
    /// After the last add_model(): gives each model the bones of its rig.
    void finish();

    /// @p size: the file's size in bytes, as the list has it.
    Value value(Fact f, uint32_t base_id, uint64_t size) const;
    /// The formats in the table, the most used first, with how many pictures have each.
    std::vector<std::pair<std::string, size_t>> formats() const;
    const std::string& format_name(size_t place) const { return format_[place]; }
    size_t models() const { return model_base_.size(); }
    size_t pictures() const { return picture_.size(); }

    bool has_models = false;     ///< the index has the models' facts; false: it needs an update
    bool has_pictures = false;
    bool has(FactGroup g) const { return g == FactGroup::Any || (g == FactGroup::Model ? has_models : has_pictures); }

private:
    static constexpr size_t kModelFacts = static_cast<size_t>(Fact::HasShapes) + 1;
    struct Picture {
        uint16_t width = 0, height = 0;
        uint16_t format = 0;
    };
    int32_t& slot(uint32_t base_id);
    std::vector<int32_t> slot_;     ///< base id -> 0 nothing, n: model n-1, -n: picture n-1
    std::vector<std::array<float, kModelFacts>> model_;   ///< NaN: unread, below 0: does not apply
    std::vector<uint32_t> model_base_;
    std::vector<uint32_t> rig_base_;   ///< of each model; UINT32_MAX: a rig that is not in the archive
    std::vector<Picture> picture_;
    std::vector<std::string> format_;
    std::vector<size_t> format_count_;
};

/// Reads the facts of the index in use. Its has_models and has_pictures say what an index from
/// before the facts lacks. Null, with @p why, without a readable index. Call on a worker.
std::shared_ptr<const FactTable> load_fact_table(std::string* why = nullptr);

enum class FactMatch : uint8_t {
    Yes,
    No,       ///< one of the filters says no, or is about another kind of file
    Unread,   ///< none says no, but one is about something that could not be read
};
/// @p filters: all of them have to fit.
FactMatch fact_match(const FactTable& t, std::span<const FactFilter> filters, uint32_t base_id, uint64_t size);

/// Whether the filters can be answered: false when one needs facts the index does not have.
bool facts_ready(const FactTable& t, std::span<const FactFilter> filters);

/// "312 models could not be read.", "1 picture could not be read."; "" for 0.
std::string unread_text(size_t count, std::span<const FactFilter> filters);

/// The CLI's way to write filters: "triangles>=50000, glow=yes, format=DXT5". Nothing, with
/// @p error, for something it does not know.
std::optional<std::vector<FactFilter>> parse_fact_filters(std::string_view text, std::string& error);

} // namespace castlemist::db
