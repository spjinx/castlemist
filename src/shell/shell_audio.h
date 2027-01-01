/// @file
/// @brief The shell's audio viewers (ui/audio.slint): a voice bank index (ABIX), a bank (ABNK) and a
///        sound script (AMSP), with the player of the classic window.
///
/// One AudioViewer per App. It owns the loading session (castlemist/ui/shell_audio.h,
/// AudioSession: one worker thread), turns its state into the rows the AudioView
/// global shows, and drives the transport. The bank list is a model of its own that
/// builds a row only when the list draws it (an index names some 38,000 banks).
///
/// UI thread throughout; the session's results arrive on it through
/// slint::invoke_from_event_loop.

#pragma once

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (AudioView and its structs)

#include "castlemist/ui/shell_audio.h"
#include "castlemist/ui/sound_programs.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;
class AudioBankModel;

class AudioViewer {
public:
    explicit AudioViewer(App& app);
    ~AudioViewer();

    /// Another entry started loading: let go of the one on show.
    void entry_opened();
    /// The classic pane applied an entry: open it here if it is a bank, bank index or script.
    void entry_applied(uint32_t base);
    /// The loop is ending: stop the timers, the sound and the worker.
    void shutdown();

    // ---- what the AudioView callbacks do (also driven by the tour) ----
    void select_language(int tab);
    void set_bank_filter(const std::string& text);
    void click_bank(int row);
    void toggle_hide_encrypted();
    void play_sound(int row);
    void export_sound(const cm::BankSoundRow& sound);
    void select_script_tab(int tab);
    /// Picks a ground of a script with step sounds (row of ground_choices(); 0 = all):
    /// the Sounds tab then lists that ground's steps, and one of them plays.
    void select_ground(int ground);
    const std::vector<cm::ScriptGroundChoice>& ground_choices() const { return grounds_; }
    /// The choices of the handler selected (Handlers tab): what it plays by ground, feet or
    /// who walks. Picking one plays the sound that comes of it.
    void pick_choice(int choice, int value);
    void play_handler();
    int handler() const;                   ///< the handler the selected row belongs to, -1 none
    const std::vector<castlemist::extract::SoundChoice>& choices() const { return choices_; }
    void set_script_filter(const std::string& text);
    void click_row(int row);
    void toggle_row(int row);
    void play_row(int row);
    void export_row(int row);
    void open_row(int row);
    /// The line "Also uses the shared script": lists that script's sounds (it clears the
    /// filter and the ground) and says which row they start at, or -1; and opens its file.
    int show_shared(int shared);
    void open_shared(int shared);
    void toggle_play();
    void stop();
    void seek(float position, bool final);
    /// The tune bar: the selected sound's volume and pitch sliders (positions), and
    /// back to what the script sets. Let go while that sound plays: it plays on with
    /// the new values from the same place.
    void tune_volume(int position, bool final);
    void tune_pitch(int position, bool final);
    void tune_reset(bool volume);
    /// The Echo switch and its place (cm::echo_choices): on for every sound, until turned off.
    void toggle_echo();
    void open_echo_menu(float x, float y);
    void set_echo_place(uint64_t place);
    /// The place the echo is of now: what the user picked, else the script's own, else the cave.
    uint64_t echo_place() const;
    /// The sound the tune bar is for (-1 none) and what it plays with.
    int tune_sound() const;
    cm::AudioTuning tuning_of(int sound) const;
    /// Silences what the viewer plays (the screenshot tour; nothing is heard).
    void set_muted(bool muted);

    // ---- state, for the tour ----
    const cm::AudioState* state() const;
    /// Nothing is loading and the worker has nothing in hand.
    bool settled() const;
    const std::vector<cm::BankLanguageTab>& language_tabs() const { return tabs_; }
    const std::vector<uint32_t>& banks() const { return banks_; }
    const std::vector<cm::BankSoundRow>& sound_rows() const { return sound_rows_; }
    const std::vector<cm::ScriptRow>& script_rows() const { return rows_; }
    const std::vector<cm::ScriptTabInfo>& script_tabs() const { return script_tabs_; }

private:
    void wire();
    void ensure_session(const std::string& dat_path);
    void close();
    void sync();
    void rebuild_index();
    void rebuild_banks();
    void rebuild_sounds();
    void rebuild_rows();
    void push_transport();
    void run_clock(bool on);
    /// @p volume and @p pitch: what a handler adds to the sound's own.
    void play_script_sound(int sound, float volume = 1.0f, float pitch = 1.0f);
    void push_choices();                   ///< the choices and the line of the handler selected
    void push_tune();
    void retune(int sound);
    /// What file @p fileId of sound @p sound plays with: the sliders, the file's and
    /// the script's own volume.
    cm::AudioTuning file_tuning(int sound, uint32_t fileId) const;
    void open_file_entry(uint32_t fileId);
    std::string file_label(uint32_t fileId) const;
    /// What a sound number of the rows names (cm::script_sound_at).
    cm::ScriptSoundAt sound_at(int sound) const;

    App& app_;
    std::unique_ptr<cm::AudioSession> session_;
    std::string dat_path_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    bool muted_ = false;

    std::shared_ptr<slint::VectorModel<AudioTabItem>> languages_ = std::make_shared<slint::VectorModel<AudioTabItem>>();
    std::shared_ptr<AudioBankModel> bank_model_;
    std::shared_ptr<slint::VectorModel<AudioSoundItem>> sounds_ = std::make_shared<slint::VectorModel<AudioSoundItem>>();
    std::shared_ptr<slint::VectorModel<AudioTabItem>> script_tab_items_ = std::make_shared<slint::VectorModel<AudioTabItem>>();
    std::shared_ptr<slint::VectorModel<AudioRowItem>> row_items_ = std::make_shared<slint::VectorModel<AudioRowItem>>();
    std::shared_ptr<slint::VectorModel<slint::SharedString>> shared_items_ = std::make_shared<slint::VectorModel<slint::SharedString>>();
    std::shared_ptr<slint::VectorModel<AudioTabItem>> ground_items_ = std::make_shared<slint::VectorModel<AudioTabItem>>();
    std::shared_ptr<slint::VectorModel<AudioChoiceItem>> choice_items_ = std::make_shared<slint::VectorModel<AudioChoiceItem>>();

    // What was last pushed, so a state change only redoes what it touched.
    const void* index_seen_ = nullptr;
    const void* presence_seen_ = nullptr;
    const void* script_seen_ = nullptr;
    uint64_t bank_seen_ = 0, facts_seen_ = 0, playback_seen_ = 0, shared_seen_ = 0;
    int kind_seen_ = -1;
    bool loading_seen_ = false;

    // The bank index.
    std::vector<cm::BankLanguageTab> tabs_;
    std::vector<uint32_t> banks_;          ///< the bank numbers the list shows
    std::string bank_filter_;
    int language_ = 0;                     ///< the tab
    int bank_row_ = -1;
    cm::BankColumn sort_column_ = cm::BankColumn::Slot;
    bool descending_ = false;
    bool hide_encrypted_ = false;
    std::vector<cm::BankSoundRow> sound_rows_;
    slint::Timer bank_rest_;
    int64_t pending_bank_ = -1;   ///< the bank number the rest timer opens; -1 none

    // The sound script.
    std::vector<cm::ScriptTabInfo> script_tabs_;
    int script_tab_ = 0;
    std::string script_filter_;
    std::vector<cm::ScriptGroundChoice> grounds_;   ///< "All" first; empty for a script with no steps
    int ground_ = 0;
    void show_grounds();                   ///< the ground choice is on the Sounds tab only
    std::vector<castlemist::extract::SoundChoice> choices_; ///< of the handler selected
    std::vector<castlemist::extract::SoundRunSetting> picked_;   ///< what was picked, kept from one handler to the next
    cm::HandlerRun run_;                   ///< what the handler selected plays with it
    float playing_volume_ = 1.0f, playing_pitch_ = 1.0f;   ///< what a handler added to the sound playing
    std::set<uint64_t> expanded_;
    std::vector<cm::ScriptRow> rows_;
    int row_ = -1;
    std::map<int, size_t> variant_;        ///< sound -> the file its next Play plays
    int playing_sound_ = -1;               ///< the script's sound on show in the transport
    uint64_t playing_owner_ = 0;           ///< its sound or playlist (cm::script_file_owner), 0 none
    std::map<int, cm::AudioTuning> tunes_; ///< sound -> its sliders, once moved
    const void* echo_seen_ = nullptr;
    bool echo_on_ = false;                 ///< stays for the next script
    uint64_t echo_place_ = 0;              ///< the place picked for this script; 0 = not picked
    uint64_t echo_last_ = 0;               ///< ... for any script

    slint::Timer clock_timer_;
    bool scrubbing_ = false;               ///< the playhead is being dragged
};

/// CASTLEMIST_SHELL_TOUR_AUDIO=<dir>: opens a voice bank index and picks a bank, then
/// a sound script with a sound opened, plays a sound of each with the samples
/// silenced, writes a PNG of each into <dir> with tour.txt, and closes the
/// application (shell_audio_tour.cpp).
std::shared_ptr<void> make_audio_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
