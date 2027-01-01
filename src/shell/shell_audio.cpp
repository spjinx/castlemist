/// @file
/// @brief The shell's audio viewers (shell_audio.h): the AudioView global's data and
///        callbacks, the bank list's model, and the transport.

#include "shell_audio.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_tools.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string_view>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;
namespace ex = castlemist::extract;

const char kSep[] = "  \xC2\xB7  ";

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

std::string channels_label(unsigned ch) {
    return ch == 1 ? "mono" : ch == 2 ? "stereo" : std::to_string(ch) + " channels";
}

std::string rate_label(unsigned hz) {
    char b[32];
    if (hz % 1000 == 0) std::snprintf(b, sizeof b, "%u kHz", hz / 1000);
    else std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
    return b;
}

} // namespace

/// The bank list: one row per bank number the filter keeps, built when the list draws
/// it. A row's dots are base-4 digits, one per language tab (AudioView.dot).
class AudioBankModel final : public slint::Model<AudioBankItem> {
public:
    const ex::BankIndexView* index = nullptr;
    const cm::BankPresence* presence = nullptr;
    const std::vector<cm::BankLanguageTab>* tabs = nullptr;
    const std::vector<uint32_t>* banks = nullptr;
    int language = 0;

    size_t row_count() const override { return banks ? banks->size() : 0; }
    std::optional<AudioBankItem> row_data(size_t i) const override {
        if (!banks || i >= banks->size() || !index || !tabs) return std::nullopt;
        const uint32_t bank = (*banks)[i];
        AudioBankItem it{};
        it.bank = static_cast<int>(bank);
        it.label = ss("#" + std::to_string(bank));
        const std::vector<int> dots = cm::bank_presence_dots(*index, *tabs, presence, bank);
        int code = 0, scale = 1;
        for (size_t t = 0; t < dots.size() && t < 12; ++t, scale *= 4) code += dots[t] * scale;
        it.dots = code;
        if (language >= 0 && static_cast<size_t>(language) < tabs->size()) {
            const uint32_t file = index->bank_file(static_cast<uint32_t>((*tabs)[static_cast<size_t>(language)].language), bank);
            if (file) it.files = ss("file " + std::to_string(file));
        }
        return it;
    }
    void changed() { notify_reset(); }
};

AudioViewer::AudioViewer(App& app) : app_(app), bank_model_(std::make_shared<AudioBankModel>()) {
    bank_model_->tabs = &tabs_;
    bank_model_->banks = &banks_;
    wire();
}

AudioViewer::~AudioViewer() { shutdown(); }

void AudioViewer::shutdown() {
    alive_.reset();
    clock_timer_.stop();
    bank_rest_.stop();
    session_.reset();  // stops its sound, joins the worker
}

void AudioViewer::wire() {
    const auto& v = app_.ui->global<AudioView>();
    v.set_languages(languages_);
    v.set_banks(bank_model_);
    v.set_sounds(sounds_);
    v.set_script_tabs(script_tab_items_);
    v.set_grounds(ground_items_);
    v.set_choices(choice_items_);
    v.set_rows(row_items_);
    v.set_shared_scripts(shared_items_);
    v.set_time_label(ss(cm::audio_time_label(0, 0)));

    // A save dialog runs its own message loop: it opens from the event loop, never
    // from inside the Slint callback of the click.
    const std::weak_ptr<bool> alive = alive_;
    auto later = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };

    v.on_language_selected([this](int tab) { select_language(tab); });
    v.on_bank_filter_edited([this](slint::SharedString t) { set_bank_filter(str(t)); });
    v.on_bank_clicked([this](int row) {
        bank_rest_.stop();
        click_bank(row);
    });
    // By the keys: the bank loads once the selection rests, as the file list's does.
    // The timer keeps the bank, not the row: a filter edit moves the rows under it.
    v.on_bank_moved([this](int row) {
        if (row < 0 || static_cast<size_t>(row) >= banks_.size()) return;
        pending_bank_ = banks_[static_cast<size_t>(row)];
        bank_rest_.start(slint::TimerMode::SingleShot, milliseconds(70), [this] {
            const auto it = std::find(banks_.begin(), banks_.end(), static_cast<uint32_t>(pending_bank_));
            pending_bank_ = -1;
            if (it != banks_.end()) click_bank(static_cast<int>(it - banks_.begin()));
        });
    });
    v.on_bank_file_open([this] {
        if (const cm::AudioState* s = state()) open_file_entry(s->bank_file);
    });
    v.on_hide_encrypted_toggled([this] { toggle_hide_encrypted(); });
    v.on_sort_sounds([this](int column) {
        if (!session_ || column < 0 || column > static_cast<int>(cm::BankColumn::Size)) return;
        descending_ = column == static_cast<int>(sort_column_) && !descending_;
        sort_column_ = static_cast<cm::BankColumn>(column);
        const auto& view = app_.ui->global<AudioView>();
        view.set_sort_column(column);
        view.set_descending(descending_);
        view.set_sound_scroll_y(0);
        rebuild_sounds();
    });
    v.on_sound_play([this](int row) { play_sound(row); });
    v.on_sound_export([this, later](int row) {
        if (!session_ || row < 0 || static_cast<size_t>(row) >= sound_rows_.size()) return;
        // Sorting or filtering may move the row before the save dialog runs.
        const auto bank = session_->state().bank_view;
        later([this, bank, sound = sound_rows_[static_cast<size_t>(row)]] {
            if (session_ && bank && session_->state().bank_view == bank) export_sound(sound);
        });
    });
    v.on_script_tab_selected([this](int tab) { select_script_tab(tab); });
    v.on_script_filter_edited([this](slint::SharedString t) { set_script_filter(str(t)); });
    v.on_ground_selected([this](int ground) { select_ground(ground); });
    v.on_choice_picked([this](int choice, int value) { pick_choice(choice, value); });
    v.on_handler_play([this] { play_handler(); });
    v.on_row_clicked([this](int row) { click_row(row); });
    v.on_row_toggled([this](int row) { toggle_row(row); });
    v.on_row_play([this](int row) { play_row(row); });
    v.on_row_export([this, later](int row) { later([this, row] { export_row(row); }); });
    v.on_row_open([this, later](int row) { later([this, row] { open_row(row); }); });
    v.on_shared_show([this](int shared) { return show_shared(shared); });
    v.on_shared_open([this, later](int shared) { later([this, shared] { open_shared(shared); }); });
    v.on_play_toggled([this] { toggle_play(); });
    v.on_stop([this] { stop(); });
    v.on_seek([this](float position, bool final) { seek(position, final); });
    v.on_tune_volume_moved([this](int position, bool final) { tune_volume(position, final); });
    v.on_tune_pitch_moved([this](int position, bool final) { tune_pitch(position, final); });
    v.on_tune_volume_reset([this] { tune_reset(true); });
    v.on_tune_pitch_reset([this] { tune_reset(false); });
    v.on_echo_toggled([this] { toggle_echo(); });
    v.on_echo_place_open([this, later](float x, float y) { later([this, x, y] { open_echo_menu(x, y); }); });
    v.set_tune_volume_max(cm::kTuneVolumeMax);
    v.set_tune_pitch_max(cm::kTunePitchMax);
    v.set_tune_note(ss(cm::kTuneUnitsNote));
}

// ----------------------------------------------------------------- entries --

void AudioViewer::ensure_session(const std::string& dat_path) {
    if (session_ && dat_path == dat_path_) return;
    session_.reset();
    dat_path_ = dat_path;
    index_seen_ = presence_seen_ = script_seen_ = echo_seen_ = nullptr;
    bank_seen_ = facts_seen_ = playback_seen_ = shared_seen_ = 0;
    cm::AudioSession::Env env = cm::audio_session_env(dat_path);
    const std::weak_ptr<bool> alive = alive_;
    env.post = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    env.changed = [this] { sync(); };
    session_ = std::make_unique<cm::AudioSession>(std::move(env));
    session_->set_muted(muted_);
}

void AudioViewer::close() {
    run_clock(false);
    bank_rest_.stop();
    if (session_ && session_->state().kind) session_->close();
}

void AudioViewer::entry_opened() { close(); }

void AudioViewer::entry_applied(uint32_t) {
    const cm::AudioDocEntry e = cm::audio_doc_entry();
    if (!e.kind) {
        close();
        return;
    }
    ensure_session(e.dat_path);
    bank_filter_.clear();
    script_filter_.clear();
    expanded_.clear();
    variant_.clear();
    language_ = 0;
    bank_row_ = -1;
    row_ = -1;
    script_tab_ = 0;
    ground_ = 0;
    picked_.clear();
    playing_sound_ = -1;
    playing_owner_ = 0;
    tunes_.clear();
    echo_place_ = 0;
    const auto& v = app_.ui->global<AudioView>();
    v.set_ground(0);
    v.set_tune_shown(false);
    v.set_bank_filter("");
    v.set_script_filter("");
    v.set_current_bank(-1);
    v.set_current_row(-1);
    v.set_language(0);
    v.set_script_tab(0);
    v.set_bank_scroll_y(0);
    v.set_sound_scroll_y(0);
    v.set_row_scroll_y(0);
    v.set_notice("");
    if (e.kind == 1) session_->open_index(e.base, e.bytes);
    else if (e.kind == 3) {
        hide_encrypted_ = false;
        v.set_hide_encrypted(false);
        session_->open_bank(e.base, e.bytes);
    } else session_->open_script(e.base, e.bytes);
}

const cm::AudioState* AudioViewer::state() const { return session_ ? &session_->state() : nullptr; }

bool AudioViewer::settled() const {
    if (!session_) return false;
    const cm::AudioState& s = session_->state();
    return !s.loading && !s.bank_loading && !s.playback.loading && session_->idle();
}

// -------------------------------------------------------------------- sync --

void AudioViewer::sync() {
    if (!session_ || !alive_ || app_.quitting) return;
    const cm::AudioState& s = session_->state();
    const auto& v = app_.ui->global<AudioView>();
    if (s.kind != kind_seen_ || s.loading != loading_seen_) {
        kind_seen_ = s.kind;
        loading_seen_ = s.loading;
        v.set_kind(s.kind);
        v.set_loading(s.loading);
    }
    v.set_error(ss(s.error));
    if (s.index.get() != index_seen_) {
        index_seen_ = s.index.get();
        rebuild_index();
    }
    if (s.presence.get() != presence_seen_) {
        presence_seen_ = s.presence.get();
        bank_model_->presence = s.presence.get();
        bank_model_->changed();
    }
    // Cheap strings, and they also follow a lookup that failed (presence stays null).
    v.set_presence_note(ss(cm::bank_presence_note(s)));
    v.set_presence_legend(ss(cm::bank_presence_legend(s)));
    if (s.bank_serial != bank_seen_) {
        bank_seen_ = s.bank_serial;
        rebuild_sounds();
    }
    if (s.script.get() != script_seen_) {
        script_seen_ = s.script.get();
        script_tabs_.clear();
        std::vector<AudioTabItem> tabs;
        if (s.script && s.script->ok) {
            script_tabs_ = cm::script_tabs(*s.script);
            for (const cm::ScriptTabInfo& t : script_tabs_) tabs.push_back(AudioTabItem{ss(t.label), ss(cm::audio_count_label(t.count))});
            v.set_summary(ss(cm::script_summary(*s.script)));
        } else {
            v.set_summary("");
        }
        script_tab_items_->set_vector(std::move(tabs));
        // The grounds of its step sounds, with how many sounds each has.
        grounds_.clear();
        ground_ = 0;
        std::vector<AudioTabItem> grounds;
        if (s.script && s.script->ok) {
            grounds_ = cm::script_ground_choices(*s.script);
            for (const cm::ScriptGroundChoice& g : grounds_) grounds.push_back(AudioTabItem{ss(g.label), ss(cm::audio_count_label(g.count))});
        }
        ground_items_->set_vector(std::move(grounds));
        v.set_ground(0);
        show_grounds();
        rebuild_rows();
    }
    if (s.shared_serial != shared_seen_) {
        shared_seen_ = s.shared_serial;
        std::vector<slint::SharedString> lines;
        for (size_t i = 0; i < s.shared.size(); ++i) {
            lines.push_back(ss(cm::shared_script_label(s.shared[i])));
            expanded_.insert(cm::script_row_key(cm::ScriptRowKind::SharedScript, static_cast<int>(i)));   // open at first
        }
        shared_items_->set_vector(std::move(lines));
        rebuild_rows();
    }
    if (s.facts_serial != facts_seen_) {
        facts_seen_ = s.facts_serial;
        rebuild_rows();
    }
    if (s.echo.get() != echo_seen_) {
        echo_seen_ = s.echo.get();
        push_tune();
    }
    if (s.playback.serial != playback_seen_) {
        playback_seen_ = s.playback.serial;
        push_transport();
        run_clock(s.playback.ready || s.playback.loading);
        // The playing marks of the rows.
        if (s.bank_view) rebuild_sounds();
        else if (s.kind == 2) rebuild_rows();
    }
    v.set_notice(ss(s.notice));
    v.set_notice_is_error(s.notice_is_error);
}

void AudioViewer::rebuild_index() {
    const cm::AudioState& s = session_->state();
    tabs_.clear();
    banks_.clear();
    std::vector<AudioTabItem> items;
    if (s.index && s.index->ok) {
        tabs_ = cm::bank_language_tabs(*s.index);
        for (const cm::BankLanguageTab& t : tabs_) items.push_back(AudioTabItem{ss(t.label), ss(cm::audio_count_label(t.banks))});
        banks_ = cm::bank_index_filter(*s.index, bank_filter_);
    }
    languages_->set_vector(std::move(items));
    bank_model_->index = s.index.get();
    bank_model_->language = language_;
    rebuild_banks();
    // The first bank shows at once, as the list's first row.
    if (!banks_.empty() && !tabs_.empty() && s.bank < 0) click_bank(0);
}

void AudioViewer::rebuild_banks() {
    const cm::AudioState& s = session_->state();
    const auto& v = app_.ui->global<AudioView>();
    if (s.index && s.index->ok) {
        bank_model_->language = language_;
        bank_model_->changed();
        v.set_bank_count(ss(cm::bank_index_count_label(banks_.size(), s.index->used.size())));
        // The selected bank stays selected when the filter keeps it.
        bank_row_ = -1;
        for (size_t i = 0; i < banks_.size(); ++i)
            if (static_cast<int>(banks_[i]) == s.bank) bank_row_ = static_cast<int>(i);
        v.set_current_bank(bank_row_);
    } else {
        bank_model_->changed();
        v.set_bank_count("");
    }
}

void AudioViewer::rebuild_sounds() {
    const cm::AudioState& s = session_->state();
    const auto& v = app_.ui->global<AudioView>();
    sound_rows_.clear();
    std::vector<AudioSoundItem> items;
    v.set_bank_title(ss(s.kind == 3 ? "Soundbank" : s.bank >= 0 ? "Bank #" + std::to_string(s.bank) : std::string()));
    v.set_bank_file(ss(s.bank_file ? "file " + std::to_string(s.bank_file) : std::string()));
    v.set_bank_file_link(s.bank_file && cm::base_of_file_id(s.bank_file) != 0);
    v.set_bank_loading(s.bank_loading);
    v.set_bank_error(ss(s.bank_error));
    if (s.bank_view && s.bank_view->ok) {
        sound_rows_ = cm::bank_sound_rows(*s.bank_view, s.bank_lines, hide_encrypted_, sort_column_, descending_);
        const bool live = s.playback.ready || s.playback.loading;
        for (const cm::BankSoundRow& r : sound_rows_) {
            AudioSoundItem it{};
            it.slot = ss(r.slot);
            it.voice = ss(r.voice);
            it.format = ss(r.format);
            it.length = ss(r.length);
            it.size = ss(r.size);
            it.note = ss(r.note);
            it.playable = r.playable;
            it.exportable = r.exportable;
            it.muted = !r.playable && !r.exportable;
            it.playing = live && s.playback.bank_sound == r.sound && s.playback.fileId == s.bank_file;
            items.push_back(it);
        }
        v.set_bank_status(ss(cm::bank_playable_label(*s.bank_view)));
    } else {
        v.set_bank_status("");
    }
    sounds_->set_vector(std::move(items));
}

std::string AudioViewer::file_label(uint32_t fileId) const {
    return cm::viewer_name_of_file(fileId);
}

void AudioViewer::rebuild_rows() {
    const cm::AudioState& s = session_->state();
    const auto& v = app_.ui->global<AudioView>();
    rows_.clear();
    std::vector<AudioRowItem> items;
    if (s.script && s.script->ok && script_tab_ >= 0 && static_cast<size_t>(script_tab_) < script_tabs_.size()) {
        cm::ScriptRowOptions o;
        o.tab = script_tabs_[static_cast<size_t>(script_tab_)].tab;
        o.filter = script_filter_;
        if (o.tab == cm::ScriptTab::Sounds && ground_ > 0 && static_cast<size_t>(ground_) < grounds_.size())
            o.ground = grounds_[static_cast<size_t>(ground_)].word;
        o.expanded = expanded_;
        o.shared = s.shared;
        o.uses = s.uses;
        o.programs = s.programs;
        o.facts = [&s](uint32_t id) -> const cm::ScriptFileFacts* {
            const auto it = s.facts.find(id);
            return it == s.facts.end() ? nullptr : &it->second;
        };
        o.file_name = [this](uint32_t id) { return file_label(id); };
        rows_ = cm::script_rows(*s.script, o);
        const bool live = s.playback.ready || s.playback.loading;
        for (const cm::ScriptRow& r : rows_) {
            AudioRowItem it{};
            it.kind = static_cast<int>(r.kind);
            it.depth = r.depth;
            it.name = ss(r.name);
            it.chip = ss(r.chip);
            it.a = ss(r.a);
            it.b = ss(r.b);
            it.c = ss(r.c);
            it.tip = ss(r.tip);
            it.expandable = r.expandable;
            it.expanded = r.expanded;
            it.playable = r.playable;
            it.exportable = r.exportable;
            it.link = r.link;
            it.unproven = r.unproven;
            if (live) {
                if (r.kind == cm::ScriptRowKind::File)
                    it.playing = r.fileId == s.playback.fileId &&
                                 playing_owner_ == cm::script_file_owner(o.tab == cm::ScriptTab::Playlists, r.item);
                else if (r.kind == cm::ScriptRowKind::Sound) it.playing = r.sound == playing_sound_;
            }
            items.push_back(it);
        }
    }
    row_items_->set_vector(std::move(items));
    if (row_ >= static_cast<int>(rows_.size())) row_ = -1;
    v.set_current_row(row_);
    v.set_row_note(ss(row_ >= 0 ? rows_[static_cast<size_t>(row_)].tip : std::string()));
    push_choices();
    push_tune();
}

void AudioViewer::push_transport() {
    const cm::AudioState& s = session_->state();
    const auto& v = app_.ui->global<AudioView>();
    const cm::AudioPlayback& b = s.playback;
    v.set_clip_loading(b.loading);
    v.set_has_clip(b.ready);
    v.set_clip_label(ss(b.loading || b.ready || !b.error.empty() ? b.label : std::string()));
    v.set_clip_error(ss(b.error));
    std::string facts;
    if (b.ready) {
        facts = b.codec + kSep + cm::audio_length_label(static_cast<float>(b.seconds));
        if (b.channels) facts += kSep + channels_label(b.channels);
        if (b.sampleRate) facts += kSep + rate_label(b.sampleRate);
        facts += kSep + cm::audio_size_label(b.bytes);
        const cm::AudioTuning& t = b.tuning;
        if (b.plays > 1) facts += kSep + std::string("loop, played ") + std::to_string(b.plays) + " times";
        if (t.volume != 1.0f || t.pitch != 1.0f)
            facts += kSep + std::string("gain ") + cm::tune_volume_label(t.volume) + ", rate " + cm::tune_pitch_label(t.pitch);
        if (t.echoSend > 0.0f)
            if (const cm::AudioState* st = state(); st && st->echo)
                for (const ex::EchoRoom& r : st->echo->rooms)
                    if (r.numbers == t.echo) {
                        facts += kSep + std::string("echo ") + r.title;
                        break;
                    }
        if (muted_) facts += std::string(kSep) + "muted";
    }
    v.set_clip_facts(ss(facts));
    const double pos = session_->position(), dur = session_->duration();
    v.set_playing(session_->playing());
    v.set_position(dur > 0 ? static_cast<float>(std::clamp(pos / dur, 0.0, 1.0)) : 0.0f);
    v.set_time_label(ss(cm::audio_time_label(pos, b.ready ? dur : 0.0)));
}

void AudioViewer::run_clock(bool on) {
    if (!on) {
        clock_timer_.stop();
        return;
    }
    if (clock_timer_.running()) return;
    clock_timer_.start(slint::TimerMode::Repeated, milliseconds(100), [this] {
        if (!session_ || !alive_ || scrubbing_) return;
        const bool was = app_.ui->global<AudioView>().get_playing();
        push_transport();
        // Ran to its end: the row's mark goes.
        if (was && !session_->playing() && !session_->paused()) {
            if (session_->state().bank_view) rebuild_sounds();
            else rebuild_rows();
        }
    });
}

// ------------------------------------------------------------ bank index --

void AudioViewer::select_language(int tab) {
    if (!session_ || tab < 0 || static_cast<size_t>(tab) >= tabs_.size()) return;
    language_ = tab;
    app_.ui->global<AudioView>().set_language(tab);
    bank_model_->language = tab;
    bank_model_->changed();
    const cm::AudioState& s = session_->state();
    if (s.bank >= 0) session_->select_bank(s.bank, tabs_[static_cast<size_t>(tab)].language);
}

void AudioViewer::set_bank_filter(const std::string& text) {
    if (!session_) return;
    // A bank still waiting for the selection to rest is not opened from the old rows.
    bank_rest_.stop();
    pending_bank_ = -1;
    bank_filter_ = text;
    const cm::AudioState& s = session_->state();
    banks_ = s.index && s.index->ok ? cm::bank_index_filter(*s.index, text) : std::vector<uint32_t>();
    app_.ui->global<AudioView>().set_bank_scroll_y(0);
    rebuild_banks();
    // A filter that leaves one bank shows it.
    if (banks_.size() == 1 && static_cast<int>(banks_[0]) != s.bank) click_bank(0);
}

void AudioViewer::click_bank(int row) {
    if (!session_ || row < 0 || static_cast<size_t>(row) >= banks_.size() || tabs_.empty()) return;
    const cm::AudioState& s = session_->state();
    const uint32_t bank = banks_[static_cast<size_t>(row)];
    bank_row_ = row;
    app_.ui->global<AudioView>().set_current_bank(row);
    // The tab on show, unless it names no file for this bank and another one does.
    int tab = language_;
    if (s.index && !s.index->bank_file(static_cast<uint32_t>(tabs_[static_cast<size_t>(tab)].language), bank)) {
        for (size_t t = 0; t < tabs_.size(); ++t)
            if (s.index->bank_file(static_cast<uint32_t>(tabs_[t].language), bank)) {
                tab = static_cast<int>(t);
                break;
            }
    }
    if (tab != language_) {
        language_ = tab;
        app_.ui->global<AudioView>().set_language(tab);
        bank_model_->language = tab;
        bank_model_->changed();
    }
    app_.ui->global<AudioView>().set_sound_scroll_y(0);
    session_->select_bank(static_cast<int>(bank), tabs_[static_cast<size_t>(tab)].language);
}

void AudioViewer::toggle_hide_encrypted() {
    hide_encrypted_ = !hide_encrypted_;
    app_.ui->global<AudioView>().set_hide_encrypted(hide_encrypted_);
    if (session_) rebuild_sounds();
}

void AudioViewer::play_sound(int row) {
    if (!session_ || row < 0 || static_cast<size_t>(row) >= sound_rows_.size()) return;
    const cm::BankSoundRow& r = sound_rows_[static_cast<size_t>(row)];
    const cm::AudioState& s = session_->state();
    // The row on show plays: its Play pauses and goes on.
    if ((s.playback.ready || s.playback.loading) && s.playback.bank_sound == r.sound && s.playback.fileId == s.bank_file) {
        toggle_play();
        return;
    }
    const std::string bank = s.kind == 3 ? "Soundbank " + std::to_string(s.base) : "Bank #" + std::to_string(s.bank);
    session_->play_bank_sound(r.sound, bank + kSep + "voice " + r.voice);
}

void AudioViewer::export_sound(const cm::BankSoundRow& r) {
    const auto bank = session_->state().bank_view;
    if (!r.exportable || !bank || static_cast<size_t>(r.sound) >= bank->sounds.size()) return;
    const std::string ext = cm::audio_extension(bank->sounds[static_cast<size_t>(r.sound)].codec);
    const std::wstring wext = to_wide(ext);
    const std::wstring filter = L"Audio (*" + wext + L")" + std::wstring(1, L'\0') + L"*" + wext + std::wstring(1, L'\0') +
                                L"All files" + std::wstring(1, L'\0') + L"*.*" + std::wstring(2, L'\0');
    const auto path = cm::pick_save_file(app_.top, L"Export the voice", filter.c_str(), wext.c_str() + 1,
                                         to_wide("voice_" + r.voice + ext));
    if (path && session_ && session_->state().bank_view == bank) session_->export_bank_sound(r.sound, *path);
}

// ---------------------------------------------------------- sound script --

void AudioViewer::select_script_tab(int tab) {
    if (!session_ || tab < 0 || static_cast<size_t>(tab) >= script_tabs_.size()) return;
    script_tab_ = tab;
    row_ = -1;
    const auto& v = app_.ui->global<AudioView>();
    v.set_script_tab(tab);
    v.set_row_scroll_y(0);
    show_grounds();
    rebuild_rows();
}

void AudioViewer::show_grounds() {
    const bool sounds = script_tab_ >= 0 && static_cast<size_t>(script_tab_) < script_tabs_.size() &&
                        script_tabs_[static_cast<size_t>(script_tab_)].tab == cm::ScriptTab::Sounds;
    app_.ui->global<AudioView>().set_grounds_shown(sounds && !grounds_.empty());
}

void AudioViewer::select_ground(int ground) {
    if (!session_ || ground < 0 || static_cast<size_t>(ground) >= grounds_.size()) return;
    ground_ = ground;
    row_ = -1;
    const auto& v = app_.ui->global<AudioView>();
    v.set_ground(ground);
    v.set_row_scroll_y(0);
    rebuild_rows();
    // A ground was picked: play its step.
    const cm::AudioState& s = session_->state();
    if (ground == 0 || !s.script || !s.script->ok) return;
    const int sound = cm::script_ground_step(*s.script, s.programs.get(), grounds_[static_cast<size_t>(ground)].word);
    if (sound >= 0) play_script_sound(sound);
}

void AudioViewer::set_script_filter(const std::string& text) {
    if (!session_) return;
    script_filter_ = text;
    row_ = -1;
    app_.ui->global<AudioView>().set_row_scroll_y(0);
    rebuild_rows();
}

void AudioViewer::click_row(int row) {
    if (!session_ || row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
    row_ = row;
    const auto& v = app_.ui->global<AudioView>();
    v.set_current_row(row);
    v.set_row_note(ss(rows_[static_cast<size_t>(row)].tip));
    push_choices();
    push_tune();
}

// ------------------------------------------------------ a handler's choices --

int AudioViewer::handler() const {
    if (row_ < 0 || static_cast<size_t>(row_) >= rows_.size()) return -1;
    const cm::ScriptRow& r = rows_[static_cast<size_t>(row_)];
    return r.kind == cm::ScriptRowKind::Handler || r.kind == cm::ScriptRowKind::Code ? r.item : -1;
}

void AudioViewer::push_choices() {
    const auto& v = app_.ui->global<AudioView>();
    const cm::AudioState& s = session_->state();
    const int h = handler();
    choices_.clear();
    run_ = {};
    if (h >= 0 && s.programs && s.script && s.script->ok) {
        choices_ = ex::sound_choices(s.programs->set, h, picked_);
        run_ = cm::run_script_handler(*s.programs, *s.script, s.uses, h, picked_);
    }
    std::vector<AudioChoiceItem> items;
    for (const ex::SoundChoice& c : choices_) {
        AudioChoiceItem it{};
        it.label = ss(c.label);
        it.picked = c.picked;
        auto values = std::make_shared<slint::VectorModel<AudioTabItem>>();
        for (const ex::SoundChoice::Value& value : c.values) {
            AudioTabItem t{};
            t.label = ss(value.label);
            values->push_back(t);
        }
        it.values = values;
        items.push_back(it);
    }
    choice_items_->set_vector(std::move(items));
    const cm::ScriptSoundAt at = sound_at(run_.sound);
    v.set_handler_line(ss(run_.line));
    v.set_handler_playable(at && !at.sound().files.empty());
}

void AudioViewer::pick_choice(int choice, int value) {
    if (!session_ || choice < 0 || static_cast<size_t>(choice) >= choices_.size()) return;
    const ex::SoundChoice& c = choices_[static_cast<size_t>(choice)];
    if (value < 0 || static_cast<size_t>(value) >= c.values.size()) return;
    picked_ = ex::merge_sound_settings(picked_, {c.values[static_cast<size_t>(value)].set});
    push_choices();
    push_tune();
    play_handler();
}

void AudioViewer::play_handler() {
    if (session_ && run_.sound >= 0) play_script_sound(run_.sound, run_.volume, run_.pitch);
}

void AudioViewer::toggle_row(int row) {
    if (!session_ || row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
    const cm::ScriptRow& r = rows_[static_cast<size_t>(row)];
    if (!r.expandable) return;
    if (expanded_.erase(r.key) == 0) {
        expanded_.insert(r.key);
        // What is known of its files is looked up as it opens.
        const cm::AudioState& s = session_->state();
        std::vector<uint32_t> files;
        if (const cm::ScriptSoundAt at = sound_at(r.item); at && r.kind == cm::ScriptRowKind::Sound)
            files = cm::script_sound_files(*at.script, at.index);
        if (s.script && r.kind == cm::ScriptRowKind::Playlist && static_cast<size_t>(r.item) < s.script->playlists.size())
            for (const ex::ScriptFile& f : s.script->playlists[static_cast<size_t>(r.item)].files) files.push_back(f.fileId);
        if (!files.empty()) session_->describe_files(files);
    }
    row_ = row;
    rebuild_rows();
}

cm::ScriptSoundAt AudioViewer::sound_at(int sound) const {
    const cm::AudioState* s = state();
    return s && s->script && s->script->ok ? cm::script_sound_at(s->script.get(), s->uses, sound) : cm::ScriptSoundAt{};
}

void AudioViewer::play_script_sound(int sound, float volume, float pitch) {
    const cm::ScriptSoundAt at = sound_at(sound);
    if (!at) return;
    const std::vector<uint32_t> files = cm::script_sound_files(*at.script, at.index);
    if (files.empty()) return;
    // Each Play on the sound plays its next file: the variants in the script's order.
    size_t& next = variant_[sound];
    const size_t pick = next % files.size();
    next = pick + 1;
    playing_sound_ = sound;
    playing_volume_ = volume;
    playing_pitch_ = pitch;
    playing_owner_ = cm::script_file_owner(false, sound);
    std::string label = at.sound().label + kSep + "file " + std::to_string(files[pick]);
    if (files.size() > 1) label += "  (" + std::to_string(pick + 1) + " of " + std::to_string(files.size()) + ")";
    session_->play_file(files[pick], label, file_tuning(sound, files[pick]));
}

void AudioViewer::play_row(int row) {
    if (!session_ || row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
    const cm::ScriptRow& r = rows_[static_cast<size_t>(row)];
    if (!r.playable) return;
    click_row(row);
    const cm::AudioState& s = session_->state();
    if (r.kind == cm::ScriptRowKind::File) {
        const bool playlist = script_tabs_[static_cast<size_t>(script_tab_)].tab == cm::ScriptTab::Playlists;
        // The same file under another sound is another clip: its own values and label.
        const uint64_t owner_key = cm::script_file_owner(playlist, r.item);
        if (cm::script_file_on_show(s.playback, playing_owner_, owner_key, r.fileId)) {
            toggle_play();
            return;
        }
        playing_sound_ = playlist ? -1 : r.item;
        playing_volume_ = playing_pitch_ = 1.0f;
        playing_owner_ = owner_key;
        std::string owner;
        if (const cm::ScriptSoundAt at = sound_at(r.item); at && !playlist) owner = at.sound().label;
        if (s.script && playlist && static_cast<size_t>(r.item) < s.script->playlists.size()) owner = s.script->playlists[static_cast<size_t>(r.item)].label;
        session_->play_file(r.fileId, (owner.empty() ? std::string() : owner + kSep) + "file " + std::to_string(r.fileId),
                            playlist ? cm::AudioTuning{} : file_tuning(r.item, r.fileId));
        return;
    }
    // A handler plays what it picks with the choices on show.
    if (r.kind == cm::ScriptRowKind::Handler && run_.sound >= 0) play_handler();
    else if (r.sound >= 0) play_script_sound(r.sound);
}

void AudioViewer::export_row(int row) {
    if (!session_ || row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
    const cm::ScriptRow& r = rows_[static_cast<size_t>(row)];
    if (!r.exportable || !r.fileId) return;
    const cm::AudioState& s = session_->state();
    const auto it = s.facts.find(r.fileId);
    const std::string ext = it != s.facts.end() && !it->second.extension.empty() ? it->second.extension : std::string(".bin");
    const std::wstring wext = to_wide(ext);
    const std::wstring filter = L"Audio (*" + wext + L")" + std::wstring(1, L'\0') + L"*" + wext + std::wstring(1, L'\0') +
                                L"All files" + std::wstring(1, L'\0') + L"*.*" + std::wstring(2, L'\0');
    std::string stem = "sound_" + std::to_string(r.fileId);
    if (const cm::ScriptSoundAt at = sound_at(r.item);
        at && script_tabs_[static_cast<size_t>(script_tab_)].tab == cm::ScriptTab::Sounds && !at.sound().label.empty())
        stem = at.sound().label + "_" + std::to_string(r.fileId);
    // The rows, and the session, can be another entry's once the dialog closes.
    const uint32_t file = r.fileId;
    const auto path = cm::pick_save_file(app_.top, L"Export the sound", filter.c_str(), wext.c_str() + 1,
                                         cm::file_safe_name(to_wide(stem + ext)));
    if (path && session_) session_->export_file(file, *path);
}

void AudioViewer::open_file_entry(uint32_t fileId) {
    if (!fileId) return;
    const uint32_t base = cm::base_of_file_id(fileId);
    if (base) app_.open_base(base);
}

void AudioViewer::open_row(int row) {
    if (!session_ || row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
    const cm::ScriptRow& r = rows_[static_cast<size_t>(row)];
    if (r.link) open_file_entry(r.fileId);
}

int AudioViewer::show_shared(int shared) {
    const cm::AudioState* s = state();
    if (!s || shared < 0 || static_cast<size_t>(shared) >= s->shared.size()) return -1;
    // A filter or a ground may hide the group.
    script_filter_.clear();
    ground_ = 0;
    const auto& v = app_.ui->global<AudioView>();
    v.set_script_filter("");
    v.set_ground(0);
    expanded_.insert(cm::script_row_key(cm::ScriptRowKind::SharedScript, shared));
    row_ = -1;
    rebuild_rows();
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].kind == cm::ScriptRowKind::SharedScript && rows_[i].item == shared) {
            click_row(static_cast<int>(i));
            return static_cast<int>(i);
        }
    return -1;
}

void AudioViewer::open_shared(int shared) {
    const cm::AudioState* s = state();
    if (s && shared >= 0 && static_cast<size_t>(shared) < s->shared.size()) open_file_entry(s->shared[static_cast<size_t>(shared)].fileId);
}

// ------------------------------------------------------------- transport --

void AudioViewer::toggle_play() {
    if (!session_) return;
    // A sound's clip that ran to its end plays again with its sliders as they are now.
    const cm::AudioPlayback& b = session_->state().playback;
    std::optional<cm::AudioTuning> want;
    if (playing_sound_ >= 0 && b.fileId) {
        want = file_tuning(playing_sound_, b.fileId);
        want->start = b.tuning.start;   // the same clip again, not a new draw
    }
    session_->toggle_pause(want ? &*want : nullptr);
    push_transport();
    run_clock(true);
}

void AudioViewer::stop() {
    if (!session_) return;
    session_->stop();
    playing_sound_ = -1;
    playing_owner_ = 0;
    push_transport();
    run_clock(false);
    if (session_->state().bank_view) rebuild_sounds();
    else rebuild_rows();
}

void AudioViewer::seek(float position, bool final) {
    if (!session_) return;
    const double dur = session_->duration();
    if (dur <= 0) return;
    // While dragging only the playhead moves; the player follows when let go.
    scrubbing_ = !final;
    if (!final) {
        const auto& v = app_.ui->global<AudioView>();
        v.set_position(std::clamp(position, 0.0f, 1.0f));
        v.set_time_label(ss(cm::audio_time_label(position * dur, dur)));
        return;
    }
    session_->seek(std::clamp(static_cast<double>(position), 0.0, 1.0) * dur);
    push_transport();
}

// ---------------------------------------------------------- volume, pitch --

int AudioViewer::tune_sound() const {
    const cm::AudioState* s = state();
    if (!s || s->kind != 2 || !s->script || !s->script->ok) return -1;
    int sound = -1;
    if (row_ >= 0 && static_cast<size_t>(row_) < rows_.size() && script_tab_ >= 0 &&
        static_cast<size_t>(script_tab_) < script_tabs_.size()) {
        const cm::ScriptRow& r = rows_[static_cast<size_t>(row_)];
        const bool sounds = script_tabs_[static_cast<size_t>(script_tab_)].tab == cm::ScriptTab::Sounds;
        // A handler: the sound its choices pick now.
        if (handler() >= 0 && run_.sound >= 0) sound = run_.sound;
        else if (r.sound >= 0) sound = r.sound;
        else if (sounds && r.item >= 0 && (r.kind == cm::ScriptRowKind::File || r.kind == cm::ScriptRowKind::Fields ||
                                           r.kind == cm::ScriptRowKind::Field))
            sound = r.item;
    }
    if (sound < 0) sound = playing_sound_;
    return sound_at(sound) ? sound : -1;
}

cm::AudioTuning AudioViewer::tuning_of(int sound) const {
    const auto it = tunes_.find(sound);
    if (it != tunes_.end()) return it->second;
    const cm::ScriptSoundAt at = sound_at(sound);
    return at ? cm::sound_tuning(*at.script, at.index) : cm::AudioTuning{};
}

cm::AudioTuning AudioViewer::file_tuning(int sound, uint32_t fileId) const {
    cm::AudioTuning t = tuning_of(sound);
    if (const cm::ScriptSoundAt at = sound_at(sound)) {
        t.volume = cm::tune_file_gain(*at.script, at.index, fileId, t.volume);
        if (sound == playing_sound_) {
            t.volume *= playing_volume_;
            t.pitch *= playing_pitch_;
        }
        // The shape is the script's, whatever the sliders say; each play draws its own
        // start offset from the script's range.
        const cm::AudioTuning shape = cm::sound_tuning(*at.script, at.index);
        t.fadeIn = shape.fadeIn;
        t.fadeOut = shape.fadeOut;
        t.plays = shape.plays;
        t.start = cm::sound_start_offset(*at.script, at.index, static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX));
        if (const cm::AudioState* s = state(); echo_on_ && s && s->echo)
            if (const ex::EchoRoom* room = s->echo->room(echo_place())) {
                t.echo = room->numbers;
                t.echoSend = cm::echo_send(*s->echo, at.sound());
            }
    }
    return t;
}

void AudioViewer::push_tune() {
    const auto& v = app_.ui->global<AudioView>();
    const int sound = tune_sound();
    v.set_tune_shown(sound >= 0);
    if (sound < 0) return;
    const ex::ScriptSound& snd = sound_at(sound).sound();
    const cm::TuneStart vol = cm::tune_start(snd.volume, false), pitch = cm::tune_start(snd.pitch, true);
    const cm::AudioTuning t = tuning_of(sound);
    v.set_tune_title(ss(snd.label.empty() ? "sound " + std::to_string(sound) : snd.label));
    v.set_tune_volume(cm::tune_volume_position(t.volume));
    v.set_tune_volume_label(ss(cm::tune_volume_label(t.volume)));
    v.set_tune_volume_note(ss(vol.note));
    v.set_tune_volume_changed(t.volume != vol.value);
    v.set_tune_pitch(cm::tune_pitch_position(t.pitch));
    v.set_tune_pitch_label(ss(cm::tune_pitch_label(t.pitch)));
    v.set_tune_pitch_note(ss(pitch.note));
    v.set_tune_pitch_changed(t.pitch != pitch.value);
    const cm::AudioState& s = session_->state();
    v.set_echo_shown(s.echo != nullptr);
    if (!s.echo) return;
    const float send = cm::echo_send(*s.echo, snd);
    v.set_echo_can(send > 0.0f);
    v.set_echo_on(echo_on_);
    const uint64_t place = echo_place();
    if (const ex::EchoRoom* room = s.echo->room(place)) v.set_echo_place(ss(room->title));
    v.set_echo_note(ss(cm::echo_note(*s.echo, *s.script, place, send, echo_on_)));
}

// ------------------------------------------------------------------- echo --

uint64_t AudioViewer::echo_place() const {
    const cm::AudioState* s = state();
    if (!s || !s->echo || !s->script) return 0;
    for (const uint64_t want : {echo_place_, s->script->reverbOverride, echo_last_})
        if (s->echo->room(want)) return want;
    for (const ex::EchoRoom& r : s->echo->rooms)
        if (r.label == "cavea") return r.name;
    return s->echo->rooms.empty() ? 0 : s->echo->rooms.front().name;
}

void AudioViewer::toggle_echo() {
    echo_on_ = !echo_on_;
    push_tune();
    retune(playing_sound_);
}

void AudioViewer::set_echo_place(uint64_t place) {
    echo_place_ = echo_last_ = place;
    echo_on_ = true;   // a place was picked to be heard
    push_tune();
    retune(playing_sound_);
}

void AudioViewer::open_echo_menu(float x, float y) {
    const cm::AudioState* s = state();
    if (!s || !s->echo || !s->script || !app_.core_ready || app_.quitting) return;
    const std::vector<cm::EchoChoice> places = cm::echo_choices(*s->echo, *s->script);
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < places.size(); ++i)
        AppendMenuW(menu, MF_STRING | (places[i].name == echo_place() ? MF_CHECKED : 0), i + 1, to_wide(places[i].label).c_str());
    const POINT p = app_.to_screen(x, y);
    const UINT_PTR pick = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (pick && pick <= places.size()) set_echo_place(places[pick - 1].name);
}

void AudioViewer::tune_volume(int position, bool final) {
    const int sound = tune_sound();
    if (sound < 0) return;
    cm::AudioTuning t = tuning_of(sound);
    t.volume = cm::tune_volume_at(position);
    tunes_[sound] = t;
    push_tune();
    if (final) retune(sound);
}

void AudioViewer::tune_pitch(int position, bool final) {
    const int sound = tune_sound();
    if (sound < 0) return;
    cm::AudioTuning t = tuning_of(sound);
    t.pitch = cm::tune_pitch_at(position);
    tunes_[sound] = t;
    push_tune();
    if (final) retune(sound);
}

void AudioViewer::tune_reset(bool volume) {
    const int sound = tune_sound();
    const cm::ScriptSoundAt at = sound_at(sound);
    if (!at) return;
    const cm::AudioTuning file = cm::sound_tuning(*at.script, at.index);
    cm::AudioTuning t = tuning_of(sound);
    if (volume) t.volume = file.volume;
    else t.pitch = file.pitch;
    tunes_[sound] = t;
    push_tune();
    retune(sound);
}

// The sound on show takes the new values (AudioSession::retune): a request still
// decoding is replaced, a clip playing or paused plays again from the same place.
void AudioViewer::retune(int sound) {
    if (!session_ || sound < 0 || sound != playing_sound_) return;
    const cm::AudioPlayback& b = session_->state().playback;
    if (!b.fileId) return;
    // A slider moved: the clip keeps the start offset it was drawn.
    cm::AudioTuning t = file_tuning(sound, b.fileId);
    t.start = b.tuning.start;
    session_->retune(t);
}

void AudioViewer::set_muted(bool muted) {
    muted_ = muted;
    if (session_) session_->set_muted(muted);
}

} // namespace castlemist::shell
