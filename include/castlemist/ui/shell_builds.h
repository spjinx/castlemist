/// @file
/// @brief Tools > Builds for the shell: a build link as the game's build window shows it, and builds
///        of one's own made by clicking. The rules are format/build_book.h.
/// @ingroup ui
///
/// The names, pictures and texts come from the user's archive, read once on a worker. Only a
/// description that is locked there is asked of the game's web API, when it is picked.
#pragma once

#include "castlemist/format/build_book.h"
#include "castlemist/format/build_names.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/picture_side.h"
#include "castlemist/ui/wiki_thing.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct Gw2Dat;

namespace castlemist::ui::shell {

class BuildTool {
public:
    enum Changed : unsigned { Build = 1, Detail = 2, Status = 4, Field = 8, Archive = 16 };
    using Picture = ripper::ImageRgba;
    using Link = chat::BuildLink;

    /// What the archive says about builds.
    struct Data {
        build::Book book;
        build::Names names;
    };
    struct WebAnswer {
        std::string text;    ///< "" when it has none
        std::string error;   ///< a plain sentence
    };
    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::shared_ptr<const Data>(Gw2Dat* dat)> read;                   ///< on a worker; null: nothing there
        /// A line's background is cut to the part the game shows. On a worker.
        std::function<Picture(Gw2Dat* dat, uint32_t file, int side)> picture;
        std::function<WebAnswer(bool trait, uint32_t id)> web_text;                     ///< on a thread of its own
        std::function<void(uint32_t skill)> watch;
    };
    static Host app_host();

    /// What can be clicked for its description.
    struct Thing {
        enum class Kind : uint8_t { None, Skill, Trait, Spec, Pet };
        Kind kind = Kind::None;
        uint32_t id = 0;
        bool operator==(const Thing&) const = default;
    };
    /// Where in the build something goes.
    struct Place {
        enum class Kind : uint8_t { None, Spec, Skill, Companion, Weapon };
        Kind kind = Kind::None;
        uint8_t at = 0;        ///< the line, the bar's place, the pet or legend, the weapon in the link
        bool water = false;
        bool operator==(const Place&) const = default;
    };
    struct Cell {
        std::string name;
        std::string label;     ///< "Heal"; "" for none
        uint32_t icon = 0;
        Thing thing;
        Place place;
        bool on = false;       ///< chosen; a trait that comes by itself is
        bool picked = false;   ///< the one the details are of
        bool blank = false;    ///< only keeps the cells after it in their columns
    };
    struct SpecLine {
        std::string name;      ///< "" for an empty line
        uint32_t background = 0;
        bool elite = false;
        Cell spec;
        std::vector<Cell> minors, majors;   ///< 3 and 9 (columns of three), or none
    };
    struct Group {
        std::string title, note;
        std::vector<Cell> cells;
        size_t cols = build::kSlots;   ///< cells in a row
        int weapon = -1;       ///< which weapon of the link it is of, to take it out
    };
    struct Profession {
        uint8_t id = 0;
        std::string name;
        uint32_t icon = 0;
        bool current = false;
    };
    struct About {
        Thing thing;
        std::string title, kind, text;   ///< text only for what has no tooltip of its own
        uint32_t icon = 0;
        std::string web;       ///< the web API's words for a locked description, or why there are none
        bool can_watch = false;
        WikiThing wiki;
    };
    struct Choice {
        std::string name, note;
        uint32_t icon = 0;
        bool on = false;
        uint32_t value = 0;    ///< what choose() takes
        Thing thing;
    };

    /// The three trait lines of a build in words; also for the skill bar of the Skill preview.
    static std::vector<SpecLine> spec_lines(const Data& data, const Link& build);

    explicit BuildTool(Host host);
    ~BuildTool();
    BuildTool(const BuildTool&) = delete;
    BuildTool& operator=(const BuildTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    /// A picture asked for with want() is there; without pixels when it did not open.
    std::function<void(uint32_t file, int side, const Picture& picture)> on_picture;

    void start();

    // ---- the link
    /// What the field says now. A build in it is shown; anything else says why it is none.
    void type(const std::string& text);
    /// The same for a pasted text: the field then holds the link alone.
    void paste(const std::string& text);
    void example();                       ///< the next one of a few
    const std::string& wrong() const { return wrong_; }
    std::string link() const;             ///< of the build on show
    const std::optional<Link>& build() const { return build_; }
    /// The first thing that does not fit together in the build; "".
    std::string doubt() const;

    // ---- what is on show
    std::string title() const;            ///< "Ranger, Untamed"
    std::vector<Profession> professions() const;
    std::vector<SpecLine> lines() const;  ///< three
    std::vector<Group> groups() const;    ///< two beside each other, from the left
    static constexpr int kBackground = 0;   ///< as a side: the part of a trait line's background that shows, as large as it is
    void want(uint32_t file, int side);     ///< asks for a picture, once for each side (picture_side.h)

    // ---- making one
    bool changing() const { return changing_; }
    void change(bool on);
    void start_new(uint8_t profession);
    bool can_undo() const { return !before_.empty(); }
    void undo();

    // ---- clicks
    void click(const Cell& cell);         ///< of a line's name or a group
    void click_trait(size_t line, size_t at, bool minor);
    void remove_weapon(int at);
    const About& detail() const { return detail_; }
    /// The tooltip's object; nullopt for what has none.
    std::optional<cschema::ContentObjectId> detail_object() const;
    void watch();
    /// What can go in the place clicked, while changing.
    std::string choices_title() const;
    std::vector<Choice> choices() const;
    void choose(uint32_t value);
    void pick_weapons();                  ///< the choices are the weapons

    bool ready() const { return data_ && !data_->book.empty(); }
    bool busy() const { return reading_ || drawing_; }
    std::string status() const;           ///< with the line where the texts come from
    std::string empty_text() const;       ///< while nothing is on show
    size_t pictures_waiting() const { return waiting_.size() + (drawing_ ? 1 : 0); }

private:
    struct Impl;
    void emit(unsigned changed);
    void read();
    void next_pictures();
    void set_build(const Link& b);
    void show(const Thing& thing);
    void show_first();
    void take(build::Pasted p, bool pasted);
    Cell skill_cell(uint32_t skill, std::string label) const;
    Cell companion_cell(size_t at) const;
    static Cell spec_cell(const Data& data, uint8_t spec);
    void mark(Cell& cell) const;
    /// @p resting: with the legend that is not in use at the start.
    Group skill_group(bool water, bool resting) const;
    Group companion_group(bool water) const;
    Group weapon_group(size_t at) const;

    Host host_;
    std::shared_ptr<const Data> data_;
    std::optional<Link> build_;
    std::vector<Link> before_;           ///< for undo()
    std::string wrong_;
    bool changing_ = false;
    size_t example_ = 0;
    Place place_;                        ///< the one clicked last
    About detail_;
    unsigned detail_gen_ = 0;
    std::unordered_map<uint64_t, std::string> web_;   ///< by kind and id
    std::set<uint64_t> asked_;   ///< by sized_key()
    std::vector<uint64_t> waiting_;  ///< the next one last
    uint64_t archive_ = 0;
    unsigned generation_ = 0;
    bool reading_ = false, read_ = false, drawing_ = false;
    std::unique_ptr<Impl> impl_;         // last: its results use the rest
};

} // namespace castlemist::ui::shell
