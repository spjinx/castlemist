/// @file
/// @brief Tools > Transformations for the shell: everything a character can turn into, with a
///        picture, the skills on its bar and what starts it, and the one picked in 3D.
///
/// The list comes from the content packs (castlemist/format/transformations.h) and shows before
/// the names do; names, pictures and models are read on workers. Of the pictures only those
/// asked for last are kept, and only one model at a time.
#pragma once

#include "castlemist/format/transformations.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/wiki_thing.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

struct Gw2Dat;
struct ModelPreview;

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- pure --

/// The list with its names, ready to be searched.
struct NamedTransformations {
    std::shared_ptr<const transform::Transformations> all;
    transform::Names names;
    std::vector<transform::Name> titles;   ///< by row of the list
    std::vector<std::string> keys;         ///< in lower case: its name, its skills, what starts it
    const std::vector<transform::Transformation>& list() const { return all->list; }
};
std::shared_ptr<const NamedTransformations> name_transformations(std::shared_ptr<const transform::Transformations> all, transform::Names names);

struct TransformationQuery {
    LinkSearch search;
    int kind = -1;            ///< a transform::Kind; -1: all
    bool with_model = false;
    bool empty_ones = false;  ///< those of which nothing is known too
};

struct TransformationView {
    std::vector<uint32_t> rows;   ///< in the list
    size_t all = 0;               ///< how many each choice at the left would show
    std::array<size_t, transform::kKinds> kinds{};
    size_t hidden = 0;            ///< empty ones that the search would show
};
TransformationView view_transformations(const NamedTransformations& all, const TransformationQuery& query);

/// The kinds a transformation is listed under, as bits; those with none are Unknown.
uint8_t listed_kinds(const transform::Transformation& t);
/// "Skill: Rampage", "Tonic or item: Endless Choya Tonic and 2 more", "Map or story, from its folder's name".
std::string cause_line(const transform::Transformation& t, const transform::Names& names);

/// A line of the details at the right.
struct TransformationLine {
    enum class Look : uint8_t { Head, Thing, Text };
    Look look = Look::Text;
    std::string key;       ///< "1" to "0": the key of a skill
    uint32_t icon = 0;     ///< file
    std::string text;
    std::string note;
    bool faint = false;    ///< no open name
    bool operator==(const TransformationLine&) const = default;
};
std::vector<TransformationLine> transformation_lines(const transform::Transformation& t, const transform::Names& names);

// ---------------------------------------------------------------- tool --

class TransformationTool {
public:
    /// What an on_change tells the window to read again.
    enum Changed : unsigned { Rows = 1, Detail = 2, Status = 4, Side = 8, View = 16, Pictures = 32, Top = 64 };   ///< Top: to the row picked
    using Picture = ripper::ImageRgba;

    /// What is asked for the 3D view.
    struct Ask {
        transform::Transformation what;
        int body = 0;         ///< who wears the armor: a row of bodies()
        bool map = false;     ///< the content map may be read: dressing needs it
    };
    struct Answer {
        std::shared_ptr<ModelPreview> model;
        std::string note;     ///< why there is none, or what is missing
        int clip = -1;        ///< how it stands: a row of the model's clips, or -1
        std::array<float, 3> lo{}, hi{};   ///< the box it stands in; no size: the model's own
    };

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::unique_ptr<ContentTreeSource>()> source;
        std::function<void(HWND notify)> prepare;   ///< starts the content map
        std::function<bool()> map_ready;
        std::function<uint64_t()> names_epoch;
        std::function<std::string(uint32_t type, uint32_t id)> known_name;   ///< on a worker; "" for none
        std::function<Picture(Gw2Dat* dat, uint32_t file, int side)> picture;    ///< on a worker
        std::function<Picture(Gw2Dat* dat, uint32_t body, int side)> drawn;      ///< a picture of a model file; on a worker
        std::function<Answer(Gw2Dat* dat, const Ask& ask)> model;                ///< on a worker
        /// A picture of the character that model() puts together; on the pictures' worker.
        std::function<Picture(Gw2Dat* dat, const Ask& ask, int side)> dressed;
        std::function<std::shared_ptr<void>()> hold_map;   ///< keeps the content map as it is while held
        std::function<void(uint32_t file)> open_file;
        std::function<void(std::shared_ptr<ModelPreview> model, const std::string& title, const std::string& note)> open_made;
        std::function<void(const cschema::ContentObjectId&)> open_object;   ///< the shell's window has it
    };
    static Host app_host();

    /// A line at the left: everything, or a kind.
    struct SideRow {
        int kind = -1;
        std::string label;
        size_t count = 0;
        bool current = false;
    };
    struct RowSkill {
        std::string key;       ///< "1" to "0"
        std::string name;
        uint32_t icon = 0;     ///< file; 0: it has none
    };
    struct Row {
        std::string name, number, cause;
        bool locked = false;   ///< no open name
        std::vector<RowSkill> skills;   ///< by key, up to ten
    };
    struct Picked {
        bool any = false;
        std::string title, line;
        std::vector<TransformationLine> lines;
        bool worn = false;     ///< bodies() can be picked
        bool can_open = false;
        WikiThing wiki;        ///< what starts it: the wiki has no pages for the transformations themselves
    };
    static constexpr size_t kPicturesKept = 600, kIconsKept = 3000;
    /// Who can wear the armor: "Human female".
    static const std::vector<std::string>& bodies();

    explicit TransformationTool(Host host);
    ~TransformationTool();
    TransformationTool(const TransformationTool&) = delete;
    TransformationTool& operator=(const TransformationTool&) = delete;

    std::function<void(unsigned changed)> on_change;

    void start();
    /// Makes the 3D view, a child of @p top.
    void attach(HWND top);
    ModelSurface* surface() { return surface_.get(); }

    std::vector<SideRow> side() const;
    void pick_side(int kind);
    void search(const std::string& typed);
    void only_with_model(bool on);
    void show_empty_ones(bool on);
    const TransformationQuery& query() const { return query_; }

    size_t row_count() const { return view_.rows.size(); }
    Row row(size_t at) const;
    const transform::Transformation* at(size_t row) const;
    /// The picture of a row on show: of its creature, else of what starts it, else of the character
    /// in its armor. Null while it is read, without pixels when it has none.
    /// At most @p side pixels wide and high (picture_side.h), as an icon().
    const Picture* picture(size_t row, int side);
    /// An icon, the same way.
    const Picture* icon(uint32_t file, int side);

    int picked_row() const { return picked_row_; }
    void pick(int at);
    /// What the star is of; nothing while nothing is picked.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks a favorite again, as soon as the list is read (favorite_things.h). The search and the
    /// filters go when they leave it out.
    void show_favorite(const std::string& kind, int64_t id);
    const std::string& typed() const { return typed_; }
    const Picked& picked() const { return picked_; }
    int body() const { return body_; }
    void set_body(int body);
    bool moving() const { return moving_; }
    void set_moving(bool on);
    /// Some clips are one still pose.
    bool can_move() const { return idle_ >= 0 && surface_ && surface_->clip_duration(idle_) > 0.1f; }

    /// The 3D view: what stands over it while it has nothing to show.
    bool has_view() const { return surface_ && surface_->has_model(); }
    std::string view_text() const;
    /// What is to know of the model on show.
    const std::string& view_note() const { return view_note_; }

    void open_model();
    void open_object();

    std::string status() const;
    std::string empty_text() const;
    bool busy() const { return reading_ || naming_ || loading_model_; }
    bool named() const { return all_ && !naming_; }
    float progress() const;
    /// How long the last of each took, in milliseconds (the tour's log).
    struct Times {
        double list = 0, names = 0, model = 0;
    };
    const Times& times() const { return times_; }
    size_t pictures_waiting() const { return wanted_.size() + (drawing_ ? 1 : 0); }   ///< some may wait for the content map
    const NamedTransformations* all() const { return all_.get(); }

private:
    struct Impl;
    /// A picture asked for: an icon file, a model file with the icon to take when it draws nothing, or
    /// a character that is put together.
    struct Want {
        uint64_t key = 0;       ///< sized_key()
        uint32_t icon = 0, body = 0;
        bool small = false;
        int64_t dressed = -1;   ///< a place in the list
    };
    void emit(unsigned changed);
    void read();
    void name();
    void list();
    bool show_waiting();
    void open_row(int row);
    void timer(UINT_PTR id);
    const Picture* wanted(char_editor::RecentCache<Picture, uint64_t>& cache, const Want& want);
    void next_pictures();
    void show_picked();
    void load_model();
    void play();

    Host host_;
    std::shared_ptr<const NamedTransformations> all_;
    TransformationQuery query_;
    TransformationView view_;
    std::string typed_, error_;
    FavoriteWait wait_;
    int picked_row_ = -1;          ///< in view_.rows
    int64_t picked_at_ = -1;       ///< in the list
    Picked picked_;
    int body_ = 0, idle_ = -1;
    std::array<float, 3> lo_{}, hi_{};
    bool moving_ = true;
    char_editor::RecentCache<Picture, uint64_t> pictures_{kPicturesKept}, icons_{kIconsKept};   ///< by sized_key()
    std::vector<Want> wanted_;     ///< the newest last
    std::shared_ptr<ModelPreview> model_;
    std::string view_note_;
    bool waits_for_map_ = false;
    Times times_;
    uint64_t archive_ = 0, epoch_ = 0;
    unsigned read_gen_ = 0, name_gen_ = 0, model_gen_ = 0;
    size_t packs_total_ = 0;
    bool reading_ = false, naming_ = false, loading_model_ = false, drawing_ = false, picture_timer_ = false;
    bool map_was_ready_ = false;
    std::unique_ptr<ModelSurface> surface_;
    std::shared_ptr<ContentTreeSource> source_;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
