/// @file
/// @brief The Character Ripper's "Dress up" page: other skins and dyes on the fetched character,
///        by slot, and its named looks.
/// @ingroup ui
///
/// The rules are castlemist::armor's (armor/dress.h), the list is Character Creation's wardrobe
/// (char_wardrobe.h), the looks are character/dress_store.h's. RipperTool owns one: its preview and
/// every export wear dressed().manifest.
///
/// Nothing heavy on the window thread: the Composite, the wardrobe, its icons and the API are read
/// by workers. No Slint here. UI thread only.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/armor/dress.h"
#include "castlemist/character/dress_store.h"
#include "castlemist/character/http.h"
#include "castlemist/character/manifest.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/wiki_thing.h"

namespace castlemist::ui::shell {

class DressTool {
public:
    enum Change : unsigned {
        Slots = 1, Skins = 2, Icons = 4, Dyes = 8, Palette = 16, Looks = 32, Note = 64, All = 127,
    };
    static constexpr int kAllChannels = 4;                 ///< the box behind the four: every channel at once
    static constexpr uint32_t kBundlesHead = UINT32_MAX;   ///< in found(): the line over the bundles

    struct Host {
        std::function<std::unique_ptr<castlemist::character::HttpClient>()> http;
        /// The API key the character came with. Whoever asks wipes it.
        std::function<std::string()> key;
    };
    struct SlotRow {
        std::string label, skin;
        bool changed = false;    ///< not what the character really wears
        bool covered = false;    ///< the outfit hides it
        bool empty = false;
        std::vector<uint32_t> dye_rgb;
    };
    struct DyeBox {
        std::string name;
        uint32_t id = 0, rgb = 0;
        bool used = false;       ///< the piece has this channel
        bool picked = false;     ///< its palette is open
    };
    struct DyeCell {
        uint32_t id = 0, rgb = 0;
        std::string name;
    };

    explicit DressTool(Host host);
    ~DressTool();
    DressTool(const DressTool&) = delete;
    DressTool& operator=(const DressTool&) = delete;

    std::function<void(unsigned changes)> on_change;
    std::function<void()> on_look;   ///< dressed() is another: compose the character again

    /// The character to dress; null: none for now (a fetch that failed). The look on stays until
    /// another character comes, who is shown as they really are.
    void set_character(const castlemist::character::CharacterManifest* worn);
    /// The page is on show: reads what the lists need, once.
    void open();

    /// The character in the look. As it really is until the game's pieces are read.
    const castlemist::armor::Dressed& dressed() const { return dressed_; }
    /// Why an export would miss the look ("" when it would not).
    std::string blocker();

    /// @name Slots
    /// @{
    std::vector<SlotRow> slots() const;       ///< by armor::kDressSlots, then the infusion
    int slot() const { return slot_; }
    std::string slot_label() const;
    void select_slot(int index);
    void take_off();                          ///< the slot on show
    void reset_slot();
    void reset_all();
    bool changed() const { return worn_ && !look_.empty(); }
    bool slot_changed() const;
    bool slot_worn() const;                   ///< something is on in the slot on show
    WikiThing wiki() const;                   ///< what is on in it, for the button to its page
    /// @}

    /// @name The outfit (the View page sets it too)
    /// @{
    uint32_t outfit() const;
    bool outfit_helm() const { return look_.outfit_helm; }
    void set_outfit(uint32_t id);
    void set_outfit_helm(bool on);
    /// @}

    /// @name The guild emblem
    /// @{
    bool takes_emblem() const;                ///< something that is on shows one
    const castlemist::character::GuildEmblem& emblem() const { return dressed_.manifest.emblem; }
    bool emblem_changed() const { return look_.emblem.has_value(); }
    /// An empty one takes it off.
    void set_emblem(const castlemist::character::GuildEmblem& e);
    void reset_emblem();
    /// @}

    /// @name Skins for the slot on show
    /// @{
    const std::vector<uint32_t>& found() const { return found_; }   ///< indices into rows()
    const std::vector<char_editor::WardrobeRow>& rows() const;
    char_editor::CharWardrobe* wardrobe() { return wardrobe_.get(); }
    bool on_now(const char_editor::WardrobeRow& row) const;
    std::string race() const;                 ///< "Charr Female"
    void set_filter(const std::string& text);
    void pick(int found_row);
    std::string skins_empty_text() const;
    std::string skins_count_text() const;     ///< "12 skins"
    bool need_names() const;
    void download_names();
    /// Only what the account has unlocked. Asks the API when it goes on, once per key and session.
    bool owned_only() const { return owned_only_; }
    bool owned_busy() const { return owned_busy_; }
    void set_owned_only(bool on);
    /// @}

    /// @name Dyes of the slot on show
    /// @{
    std::vector<DyeBox> dyes() const;         ///< four channels, then "All"
    int channel() const { return channel_; }  ///< -1: closed
    void open_channel(int channel);           ///< the open one again: closes it
    bool every_piece() const { return every_piece_; }
    void set_every_piece(bool on);
    const std::vector<DyeCell>& palette() const { return shown_dyes_; }
    int palette_current() const;
    void set_dye_filter(const std::string& text);
    void pick_dye(int cell);
    void own_color();
    /// @}

    /// @name Looks
    /// @{
    /// @p error: why the file cannot be read, "" when it can.
    std::vector<std::string> looks(std::string* error = nullptr) const;
    const std::string& look_name() const { return look_name_; }   ///< "" when none is loaded
    bool look_dirty() const { return !(look_ == saved_); }
    void load_look(const std::string& name);
    /// Asks first when that takes the place of another look: a second call does it.
    void save_look(const std::string& name);
    void rename_look(const std::string& name);
    void delete_look();                       ///< asks first, as save_look()
    /// @}

    /// One line to the user, "" when there is none.
    const std::string& note() const { return note_; }

private:
    struct Impl;
    void emit(unsigned changes) {
        if (on_change) on_change(changes);
    }
    void say(std::string note);
    bool ready() const;
    bool ready_now();   // starts reading what is missing
    void ensure();
    void refresh(unsigned changes);
    void look_done();
    void find();
    void set_dye(uint32_t color);
    bool open_store(castlemist::character::DressStore& store);
    bool save_store(const castlemist::character::DressStore& store);
    bool on_infusion() const { return static_cast<size_t>(slot_) == armor::kDressSlots.size(); }
    std::string slot_key() const { return on_infusion() ? armor::kInfusionSlot : armor::kDressSlots[static_cast<size_t>(slot_)].key; }
    uint32_t infusion() const;                 ///< the one that is on, 0: none
    void set_infusion(uint32_t item);
    std::string infusion_name(uint32_t item) const;

    std::unique_ptr<Impl> impl_;
    std::unique_ptr<char_editor::CharWardrobe> wardrobe_;
    std::optional<castlemist::character::CharacterManifest> worn_;
    castlemist::character::DressLook look_, saved_;
    castlemist::armor::Dressed dressed_;
    std::string who_;     // whose look it is; stays while worn_ is none
    std::string look_name_, note_, filter_, dye_filter_;
    std::string asked_;   // what a second click does
    std::vector<uint32_t> found_;
    std::vector<DyeCell> all_dyes_, shown_dyes_;
    int slot_ = 2, channel_ = -1;
    bool every_piece_ = false, page_open_ = false, owned_only_ = false, owned_busy_ = false;
};

} // namespace castlemist::ui::shell
