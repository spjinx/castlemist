/// @file
/// @brief Tools > Collectibles for the shell: every mount skin, mini, novelty, glider and outfit
///        of the archive as a grid with pictures, and the one picked in 3D.
///
/// The list comes from the content packs (castlemist/format/collectibles.h) and shows before
/// the names do; names, pictures and models are read on workers. Of the pictures only those
/// asked for last are kept, and only one model at a time.
#pragma once

#include "castlemist/character/favorites_store.h"
#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/model_looks.h"
#include "castlemist/format/collectibles.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/wiki_thing.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct Gw2Dat;
struct ModelPreview;

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- pure --

/// The ids that the web API's own lists have, by kind.
struct PublicLists {
    std::array<std::vector<uint32_t>, collect::kKinds> ids;   ///< sorted
    int64_t time = 0;                                         ///< when they were asked for: seconds since 1970
    bool has(collect::Kind kind, uint32_t id) const;
};
/// The ids of one list as the API answers it ("[1,2,3]"); nullopt when it is no such answer.
std::optional<std::vector<uint32_t>> read_id_list(const std::string& json);
std::string write_public_lists(const PublicLists& lists);
/// Nullopt for a file that is broken or lacks a kind.
std::optional<PublicLists> read_public_lists(const std::string& json);

/// The list with its names, ready to be searched.
struct NamedCollectibles {
    std::vector<collect::Collectible> list;
    std::vector<collect::Name> names;
    std::vector<std::string> keys;   ///< in lower case: the name, the kind, the mount or slot
};
std::shared_ptr<const NamedCollectibles> name_list(std::shared_ptr<const collect::Collectibles> list, std::vector<collect::Name> names);

struct CollectibleQuery {
    int kind = 0;               ///< a collect::Kind; -1: every one
    int group = -1;             ///< a mount or a slot of that kind; -1: every one
    bool not_public = false;    ///< only what the public lists do not have
    LinkSearch search;
};
struct CollectibleView {
    std::vector<uint32_t> rows;   ///< in NamedCollectibles::list
    size_t all = 0;               ///< how many each choice at the left would show
    std::array<size_t, collect::kKinds> kinds{};
    std::map<std::pair<int, int>, size_t> groups;   ///< by kind and group
};
CollectibleView view_collectibles(const NamedCollectibles& all, const CollectibleQuery& query, const PublicLists* lists);

/// The word the favorites file has for a kind ("mount-skin"), and back.
const char* collectible_favorite_kind(collect::Kind kind);
std::optional<collect::Kind> collectible_of_favorite(const std::string& word);

/// How many mounts or slots a kind has; 0 for one without.
size_t group_count(collect::Kind kind);
const char* group_name(collect::Kind kind, size_t group);

// ---------------------------------------------------------------- tool --

class CollectibleTool {
public:
    /// What an on_change tells the window to read again.
    enum Changed : unsigned { Rows = 1, Detail = 2, Status = 4, Side = 8, View = 16 };
    using Picture = ripper::ImageRgba;

    /// What is asked for the 3D view.
    struct Ask {
        collect::Collectible what;
        uint32_t file = 0;    ///< the model to show; 0: it is dressed
        int body = 0;         ///< who wears an outfit: a row of bodies()
        bool map = false;     ///< the content map may be read: dyes and dressing need it
    };
    struct Answer {
        std::shared_ptr<ModelPreview> model;
        std::string note;     ///< why there is none, or what is missing
        int clip = -1;        ///< how it stands: a row of the model's clips, or -1
        std::array<float, 3> lo{}, hi{};   ///< the box it stands in; no size: the model's own
    };
    struct Lists {
        std::shared_ptr<const PublicLists> lists;
        std::string note;     ///< why they are old or missing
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
        std::function<Picture(Gw2Dat* dat, const Ask& ask, int side)> drawn;     ///< a picture of the model; on a worker
        std::function<Answer(Gw2Dat* dat, const Ask& ask)> model;                ///< on a worker
        std::function<std::string(Gw2Dat* dat, uint32_t text)> text;             ///< "" when locked; on a worker
        std::function<Lists()> public_lists;                                     ///< on a worker: goes online
        std::function<std::shared_ptr<void>()> hold_map;   ///< keeps the content map as it is while held
        std::function<void(uint32_t file)> open_file;
        std::function<void(std::shared_ptr<ModelPreview> model, const std::string& title, const std::string& note)> open_made;
        std::function<void(const cschema::ContentObjectId&)> open_object;   ///< the shell's window has it
    };
    static Host app_host();

    /// A line at the left: a kind, or one of its mounts or slots.
    struct SideRow {
        int kind = -1, group = -1;
        std::string label;
        size_t count = 0;
        bool current = false;
    };
    enum class PictureState { Loading = 0, Ready = 1, None = 2 };
    struct Row {
        std::string name, number;
        int kind = 0;
        uint32_t key = 0;        ///< what its picture is kept by
        bool locked = false;     ///< no open name
    };
    struct Picked {
        bool any = false;
        std::string title, line;       ///< "Pyroclast Skyscale"; "Mount skin 512 · Skyscale"
        std::string about;
        std::string not_public;        ///< "The game's public list does not have it."
        std::string link, link_note;
        std::string files;             ///< "Model 123 · Icon 456"
        size_t models = 0, model_at = 0;
        bool worn = false;             ///< bodies() can be picked
        bool can_open = false;
        uint32_t key = 0;
        WikiThing wiki;                ///< for the button to its page
    };
    static constexpr size_t kPicturesKept = 600;
    /// Who can wear an outfit: "Human female".
    static const std::vector<std::string>& bodies();
    /// The clip a mount, a mini or a novelty stands with, by its clips' names (the archive pads
    /// them with spaces) and lengths in seconds. A weapon stands as it is held (extract/carried_item.h: "drawna",
    /// or the plain one of a red, a green, a blue and a plain sword), a glider
    /// as it glides, if that shows something. Without such a clip or an idle only those count that show the model
    /// whole. @p shows: extract::what_clips_show(); empty: all do. @p vis and @p bones: the clips' visibility keys and
    /// the bones the parts name, which tell the versions of a weapon apart. -1: none, so it stands at rest.
    static int standing_clip(const std::vector<std::pair<std::string, float>>& clips, const std::vector<extract::ClipShows>& shows = {},
                             std::vector<extract::ClipVisTracks> vis = {}, const std::vector<uint64_t>& bones = {});

    explicit CollectibleTool(Host host);
    ~CollectibleTool();
    CollectibleTool(const CollectibleTool&) = delete;
    CollectibleTool& operator=(const CollectibleTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(size_t at)> on_row;   ///< that row has its picture now

    void start();
    /// Makes the 3D view, a child of @p top.
    void attach(HWND top);
    ModelSurface* surface() { return surface_.get(); }

    std::vector<SideRow> side() const;
    void pick_side(int kind, int group);
    void search(const std::string& typed);
    void only_not_public(bool on);
    bool not_public() const { return query_.not_public; }
    bool asking_public() const { return asking_; }

    size_t row_count() const { return view_.rows.size(); }
    Row row(size_t at) const;
    const collect::Collectible* at(size_t row) const;
    /// The picture of a row on show; null while it is read, without pixels when it has none.
    /// All are read at most @p side pixels wide and high (picture_side.h); another side than before reads them again.
    const Picture* picture(size_t at, int side);
    int picked_row() const { return picked_row_; }
    void pick(int at);
    const Picked& picked() const { return picked_; }
    /// The one picked, for its star.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks one by its number, as soon as the list is read; on_shown says in which row it is.
    void show(collect::Kind kind, uint32_t id);
    std::function<void(int row)> on_shown;
    /// Another of its models.
    void step_model(int by);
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
    bool busy() const { return reading_ || naming_ || asking_ || loading_model_; }
    float progress() const;
    /// How long the last of each took, in milliseconds (the tour's log).
    struct Times {
        double list = 0, names = 0, model = 0;
    };
    const Times& times() const { return times_; }
    size_t pictures_waiting() const { return wanted_.size() + (drawing_ ? 1 : 0); }
    const NamedCollectibles* all() const { return all_.get(); }

private:
    struct Impl;
    void emit(unsigned changed);
    void read();
    void name();
    void ask_public();
    void list();
    void timer(UINT_PTR id);
    void next_pictures();
    void show_picked();
    void load_model();
    void play();
    bool picked_not_public() const;

    Host host_;
    std::shared_ptr<const collect::Collectibles> list_;
    std::shared_ptr<const NamedCollectibles> all_;
    std::shared_ptr<const PublicLists> lists_;
    CollectibleQuery query_;
    CollectibleView view_;
    std::string typed_, error_, lists_note_;
    std::optional<std::pair<collect::Kind, uint32_t>> show_;   ///< waits for the list
    std::string not_there_;                                    ///< what show() did not find
    int picked_row_ = -1;          ///< in view_.rows
    int64_t picked_at_ = -1;       ///< in all_->list
    Picked picked_;
    int body_ = 0, idle_ = -1;
    std::array<float, 3> lo_{}, hi_{};
    bool moving_ = true;
    char_editor::RecentCache<Picture> pictures_{kPicturesKept};
    int side_ = 0;                                     ///< of the pictures
    std::vector<uint32_t> wanted_;                     ///< in all_->list; the newest last
    std::unordered_map<uint32_t, size_t> shown_at_;    ///< where the grid last asked for it
    std::shared_ptr<ModelPreview> model_;
    std::string view_note_;
    bool without_dyes_ = false;    ///< the model on show waits for the content map
    Times times_;
    uint64_t archive_ = 0, epoch_ = 0;
    unsigned read_gen_ = 0, name_gen_ = 0, model_gen_ = 0, text_gen_ = 0;
    size_t packs_total_ = 0;
    bool reading_ = false, naming_ = false, asking_ = false, loading_model_ = false, drawing_ = false, picture_timer_ = false;
    bool map_was_ready_ = false;
    std::unique_ptr<ModelSurface> surface_;
    std::shared_ptr<ContentTreeSource> source_;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
