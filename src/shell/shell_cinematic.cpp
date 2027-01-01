/// @file
/// @brief The shell's cinematic viewer (shell_cinematic.h): the CineView global's data
///        and callbacks, the timeline's painted rows, and the voice transport.

#include "shell_cinematic.h"

#include "shell_app.h"
#include "shell_cinematic_stage.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/shell_bridge.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;
namespace ex = castlemist::extract;

const char kDot[] = "  \xC2\xB7  ";

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

std::string seconds(float s) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f s", static_cast<double>(s));
    return b;
}

uint32_t argb(const slint::Color& c) {
    return (uint32_t(c.alpha()) << 24) | (uint32_t(c.red()) << 16) | (uint32_t(c.green()) << 8) | c.blue();
}

slint::Image image_of(const cm::CineStrip& s) {
    if (s.width <= 0 || s.height <= 0) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(s.width), static_cast<uint32_t>(s.height));
    std::memcpy(buf.begin(), s.rgba.data(), s.rgba.size());
    return slint::Image(buf);
}

constexpr float kRowH = 24.0f;     // CineLayout.row-h
constexpr float kPlotH = 66.0f;    // TrackPanel row-h less its margins

} // namespace

/// What the painted models share: the scene, the window and the pixels to paint at.
struct CinePaint {
    const ex::CinematicView* view = nullptr;
    int sequence = 0;
    float from = 0.0f, to = 1.0f, length = 0.0f;
    int width = 0;          ///< physical px
    float scale = 1.0f;
    cm::CinePalette palette;
};

/// The timeline's rows: a group's strip is painted when the list draws its row.
class CineGroupModel final : public slint::Model<CineGroupItem> {
public:
    const std::vector<cm::CineGroupRow>* rows = nullptr;
    const CinePaint* paint = nullptr;

    size_t row_count() const override { return rows ? rows->size() : 0; }
    std::optional<CineGroupItem> row_data(size_t i) const override {
        if (!rows || i >= rows->size() || !paint || !paint->view) return std::nullopt;
        const cm::CineGroupRow& r = (*rows)[i];
        CineGroupItem it{};
        it.kind = ss(r.kind);
        it.tone = r.tone;
        it.name = ss(r.name);
        it.tip = ss(r.tip);
        it.unknown = r.unknown;
        auto c = cache_.find(i);
        if (c == cache_.end()) {
            slint::Image img;
            if (const ex::CinematicGroupView* g = cm::cine_group(*paint->view, paint->sequence, r.group))
                img = image_of(cm::cine_paint_group(*g, paint->from, paint->to, paint->length, paint->width,
                                                    static_cast<int>(std::lround(kRowH * paint->scale)), paint->palette));
            c = cache_.emplace(i, img).first;
        }
        it.strip = c->second;
        return it;
    }
    void reset() {
        cache_.clear();
        notify_reset();
    }
    void repaint() {
        cache_.clear();
        for (size_t i = 0; i < row_count(); ++i) notify_row_changed(i);
    }

private:
    mutable std::map<size_t, slint::Image> cache_;
};

/// The open group's tracks, each with its curve painted when drawn.
class CineTrackModel final : public slint::Model<CineTrackItem> {
public:
    const ex::CinematicGroupView* group = nullptr;
    std::vector<cm::CineTrackRow> rows;
    std::vector<cm::CineRecordRow> records;
    const CinePaint* paint = nullptr;

    size_t row_count() const override { return group ? rows.size() + records.size() : 0; }
    std::optional<CineTrackItem> row_data(size_t i) const override {
        if (i >= row_count() || !paint) return std::nullopt;
        CineTrackItem it{};
        if (i < records.size()) {
            const auto& record = records[i];
            it.record = true;
            it.name = ss(record.title);
            it.fields = ss(record.fields);
            it.values = ss(record.values);
            const auto c = record.swatch;
            if (c) it.swatch = slint::Color::from_rgb_uint8(uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c));
            return it;
        }
        const cm::CineTrackRow& r = rows[i - records.size()];
        it.name = ss(r.name + "  " + r.channel);
        it.type = ss(r.type);
        it.counts = ss(r.counts);
        it.range = ss(r.range);
        std::string trig;
        for (const std::string& t : r.triggers) trig += (trig.empty() ? "" : "    ") + t;
        if (r.more_triggers) trig += "    +" + std::to_string(r.more_triggers) + " more";
        it.triggers = ss(trig);
        auto c = cache_.find(i);
        if (c == cache_.end()) {
            slint::Image img;
            if (static_cast<size_t>(r.track) < group->track.size())
                img = image_of(cm::cine_paint_track(group->track[static_cast<size_t>(r.track)], paint->from, paint->to, paint->width,
                                                    static_cast<int>(std::lround(kPlotH * paint->scale)), paint->palette));
            c = cache_.emplace(i, img).first;
        }
        it.plot = c->second;
        return it;
    }
    void reset() {
        cache_.clear();
        notify_reset();
    }
    void repaint() {
        cache_.clear();
        for (size_t i = 0; i < rows.size(); ++i) notify_row_changed(i);
    }

private:
    mutable std::map<size_t, slint::Image> cache_;
};

namespace {
CinePaint g_paint;  // one viewer per App, so one set of paint facts
}

CinematicViewer::CinematicViewer(App& app)
    : app_(app), group_model_(std::make_shared<CineGroupModel>()), track_model_(std::make_shared<CineTrackModel>()) {
    group_model_->rows = &groups_;
    group_model_->paint = &g_paint;
    track_model_->paint = &g_paint;
    CinematicStage::Voice voice;
    voice.play = [this](uint32_t id) {
        if (session_ && bank_index_) session_->play_voice(id, "voice " + std::to_string(id));
    };
    voice.stop = [this] { stop(); };
    voice.words = [this](int text) { return words_of(text); };
    stage_ = std::make_unique<CinematicStage>(app_, std::move(voice));
    wire();
}

CinematicViewer::~CinematicViewer() { shutdown(); }

void CinematicViewer::shutdown() {
    alive_.reset();
    clock_.stop();
    if (stage_) stage_->shutdown();
    session_.reset();
}

void CinematicViewer::wire() {
    const auto& v = app_.ui->global<CineView>();
    v.set_tabs(tabs_model_);
    v.set_ticks(ticks_);
    v.set_groups(group_model_);
    v.set_tracks(track_model_);
    v.set_lines(line_items_);
    v.set_kinds(kinds_);
    v.set_resources(resource_items_);

    const std::weak_ptr<bool> alive = alive_;
    auto later = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    v.on_tab_selected([this](int t) { select_tab(t); });
    // A menu runs its own loop: opened from the event loop, not inside the click.
    v.on_sequence_menu([this, later](float x, float y) { later([this, x, y] { open_sequence_menu(x, y); }); });
    v.on_strip_resized([this](float w) {
        if (std::fabs(w - strip_w_) < 0.5f) return;
        strip_w_ = w;
        push_window();
    });
    v.on_group_filter_edited([this](slint::SharedString t) { set_filter(str(t)); });
    v.on_group_clicked([this](int row) { click_group(row); });
    v.on_detail_changed([this] { rebuild_detail(); });
    v.on_close_detail([this] { close_detail(); });
    v.on_zoom([this](float f, float a) { zoom(f, a); });
    v.on_pan_to([this](float f) { pan_to(f); });
    v.on_fit([this] { fit(); });
    v.on_line_play([this](int row) { play_line(row); });
    v.on_stop([this] { stop(); });
    v.on_resource_open([this, later](int row) { later([this, row] { open_resource(row); }); });
}

// ----------------------------------------------------------------- entries --

void CinematicViewer::ensure_session(const std::string& dat_path, uint32_t bank_index) {
    if (session_ && dat_path == dat_path_ && bank_index == bank_index_) return;
    session_.reset();
    dat_path_ = dat_path;
    bank_index_ = bank_index;
    view_seen_ = nullptr;
    lookup_seen_ = playback_seen_ = serial_seen_ = 0;
    cm::CinematicSession::Env env = cm::cinematic_session_env(dat_path, bank_index);
    const std::weak_ptr<bool> alive = alive_;
    env.post = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    env.changed = [this] { sync(); };
    session_ = std::make_unique<cm::CinematicSession>(std::move(env));
    session_->set_muted(muted_);
}

void CinematicViewer::close() {
    clock_.stop();
    if (stage_) stage_->set_scene(nullptr, -1, dat_path_);
    if (session_) session_->close();
}

void CinematicViewer::entry_opened() { close(); }

void CinematicViewer::entry_applied(uint32_t) {
    const cm::CinematicDocEntry e = cm::cinematic_doc_entry();
    if (!e.ok) {
        close();
        return;
    }
    // The classic player loaded the movie paused; the timeline is drawn over it.
    cm::cinematic_pause_movie();
    ensure_session(e.dat_path, e.bank_index_base);
    sequence_ = 0;
    filter_.clear();
    group_ = -2;
    const auto& v = app_.ui->global<CineView>();
    v.set_group_filter("");
    v.set_current_group(-1);
    v.set_group_scroll_y(0);
    v.set_track_scroll_y(0);
    v.set_line_scroll_y(0);
    v.set_resource_scroll_y(0);
    v.set_detail("");
    session_->open(e.base, e.bytes);
}

void CinematicViewer::show_movie(bool movie) {
    cm::set_cinematic_movie(movie);
    if (movie) {
        stage_->show(false);
        stop();
    } else {
        cm::cinematic_pause_movie();
    }
    app_.refresh_viewer();
    if (!movie && app_.applied_base) entry_applied(app_.applied_base);
}

const cm::CinematicState* CinematicViewer::state() const { return session_ ? &session_->state() : nullptr; }

bool CinematicViewer::settled() const {
    if (!session_) return true;  // nothing of ours is loading
    const cm::CinematicState& s = session_->state();
    if (!s.open) return true;
    return !s.loading && (!s.view || !s.view->ok || s.lookup_done) && !s.playback.loading && session_->idle();
}

void CinematicViewer::set_muted(bool muted) {
    muted_ = muted;
    if (session_) session_->set_muted(muted);
}

// -------------------------------------------------------------------- sync --

void CinematicViewer::sync() {
    if (!session_ || !alive_ || app_.quitting) return;
    const cm::CinematicState& s = session_->state();
    const auto& v = app_.ui->global<CineView>();
    v.set_loading(s.loading);
    v.set_error(ss(s.error));
    if (s.view.get() != view_seen_) {
        view_seen_ = s.view.get();
        rebuild_scene();
    }
    if (s.lookup_serial != lookup_seen_) {
        lookup_seen_ = s.lookup_serial;
        rebuild_lines();
        rebuild_resources();
    }
    if (s.playback.serial != playback_seen_) {
        playback_seen_ = s.playback.serial;
        push_playback();
        rebuild_lines();
        if (s.playback.ready || s.playback.loading)
            clock_.start(slint::TimerMode::Repeated, milliseconds(250), [this] {
                push_playback();
                if (!session_ || !session_->playing()) {
                    clock_.stop();
                    rebuild_lines();
                }
            });
    }
}

void CinematicViewer::rebuild_scene() {
    const cm::CinematicState& s = session_->state();
    const auto& v = app_.ui->global<CineView>();
    const ex::CinematicView* view = s.view && s.view->ok ? s.view.get() : nullptr;
    g_paint.view = view;
    if (view && view->startIndex >= 0) sequence_ = view->startIndex;
    if (view && static_cast<size_t>(sequence_) >= view->sequence.size()) sequence_ = 0;
    v.set_many_sequences(view && view->sequence.size() > 1);
    select_sequence(sequence_);
    stage_->show(v.get_tab() == 3);
}

void CinematicViewer::select_sequence(int sequence) {
    const auto& v = app_.ui->global<CineView>();
    const ex::CinematicView* view = g_paint.view;
    sequence_ = sequence;
    if (stage_) stage_->set_scene(view ? session_->state().view : nullptr, sequence_, dat_path_);
    group_ = -2;
    v.set_current_group(-1);
    v.set_detail("");
    track_model_->group = nullptr;
    track_model_->rows.clear();
    track_model_->records.clear();
    track_model_->reset();
    if (!view) {
        v.set_sequence_label("");
        v.set_summary("");
        groups_.clear();
        group_model_->reset();
        lines_.clear();
        line_items_->set_vector({});
        resources_.clear();
        resource_items_->set_vector({});
        tabs_model_->set_vector({});
        return;
    }
    v.set_sequence_label(ss(cm::cine_sequence_label(*view, sequence_)));
    v.set_summary(ss(cm::cine_sequence_summary(*view, sequence_)));
    span_ = cm::cine_sequence_span(*view, sequence_);
    from_ = span_.from;
    to_ = span_.to;
    g_paint.sequence = sequence_;
    g_paint.length = static_cast<size_t>(sequence_) < view->sequence.size() ? view->sequence[static_cast<size_t>(sequence_)].length : 0.0f;
    rebuild_groups();
    push_window();
    rebuild_lines();
    rebuild_resources();
}

void CinematicViewer::rebuild_groups() {
    const ex::CinematicView* view = g_paint.view;
    groups_ = view ? cm::cine_group_rows(*view, sequence_, filter_) : std::vector<cm::CineGroupRow>{};
    const auto& v = app_.ui->global<CineView>();
    size_t all = 0;
    if (view && static_cast<size_t>(sequence_) < view->sequence.size())
        all = view->sequence[static_cast<size_t>(sequence_)].trackGroup.size() + (view->trackGroup ? 1 : 0);
    v.set_group_count(ss(filter_.empty() ? std::string() : std::to_string(groups_.size()) + " of " + std::to_string(all) + " groups"));
    int current = -1;
    for (size_t i = 0; i < groups_.size(); ++i)
        if (group_ != -2 && groups_[i].group == group_) current = static_cast<int>(i);
    v.set_current_group(current);
    group_model_->reset();
}

void CinematicViewer::push_window() {
    const auto& v = app_.ui->global<CineView>();
    const float span = std::max(1e-3f, span_.to - span_.from);
    v.set_window_from((from_ - span_.from) / span);
    v.set_window_to((to_ - span_.from) / span);
    v.set_window_label(ss(seconds(from_) + " \xE2\x80\x93 " + seconds(to_)));
    std::vector<CineTickItem> ticks;
    for (const cm::CineTick& t : cm::cine_ruler(from_, to_, std::max(1.0f, strip_w_))) {
        CineTickItem it{};
        it.x = t.x;
        it.label = ss(t.label);
        ticks.push_back(it);
    }
    ticks_->set_vector(std::move(ticks));
    const float scale = app_.ui->window().scale_factor();
    g_paint.from = from_;
    g_paint.to = to_;
    g_paint.scale = scale > 0.0f ? scale : 1.0f;
    g_paint.width = std::max(1, static_cast<int>(std::lround(std::max(1.0f, strip_w_) * g_paint.scale)));
    const auto& theme = app_.ui->global<Theme>();
    g_paint.palette.baseline = argb(theme.get_hairline());
    g_paint.palette.curve = argb(theme.get_accent());
    group_model_->repaint();
    track_model_->repaint();
}

void CinematicViewer::rebuild_detail() {
    const auto& v = app_.ui->global<CineView>();
    const ex::CinematicView* view = g_paint.view;
    const ex::CinematicGroupView* g = view && group_ != -2 ? cm::cine_group(*view, sequence_, group_) : nullptr;
    track_model_->group = g;
    track_model_->rows.clear();
    track_model_->records.clear();
    auto swatches = g ? cm::cine_light_swatches(*g) : std::vector<cm::CineRecordRow>{};
    v.set_has_swatches(!swatches.empty());
    if (swatches.empty()) v.set_show_swatches(false);
    if (g) {
        if (v.get_show_swatches() && !swatches.empty())
            track_model_->records = std::move(swatches);
        else if (v.get_show_records())
            track_model_->records = cm::cine_record_rows(*g);
        else
            track_model_->rows = cm::cine_track_rows(*g, view->version, v.get_hide_empty());
    }
    v.set_detail(ss(g ? cm::cine_group_detail(*g) : std::string()));
    v.set_track_scroll_y(0);
    track_model_->reset();
}

std::string CinematicViewer::voice_text(uint32_t voice) const {
    const cm::CinematicState* s = state();
    if (!s) return {};
    if (!s->lookup_done) return "(looking up voice " + std::to_string(voice) + "\xE2\x80\xA6)";
    const auto it = std::lower_bound(s->voices.begin(), s->voices.end(), voice,
                                     [](const ex::CinematicVoiceText& a, uint32_t b) { return a.voiceId < b; });
    if (it == s->voices.end() || it->voiceId != voice) return {};
    if (!it->text.empty()) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, it->text.data(), static_cast<int>(it->text.size()), nullptr, 0, nullptr, nullptr);
        std::string out(static_cast<size_t>(std::max(0, n)), '\0');
        if (n > 0) WideCharToMultiByte(CP_UTF8, 0, it->text.data(), static_cast<int>(it->text.size()), out.data(), n, nullptr, nullptr);
        return out;
    }
    if (it->textId) return "(text " + std::to_string(it->textId) + " of voice " + std::to_string(voice) + " did not resolve)";
    return "(the text packs name no text for voice " + std::to_string(voice) + ")";
}

/// What text resource @p text says, for the line under the 3D picture.
std::string CinematicViewer::words_of(int text) const {
    for (const cm::CineLineRow& r : lines_) {
        const cm::CinematicState* s = state();
        if (!s || r.line < 0 || static_cast<size_t>(r.line) >= s->lines.size()) continue;
        if (s->lines[static_cast<size_t>(r.line)].text != text || !r.text_known) continue;
        return r.speaker.empty() ? r.text : r.speaker + ": " + r.text;
    }
    return {};
}

void CinematicViewer::rebuild_lines() {
    const cm::CinematicState* s = state();
    const ex::CinematicView* view = g_paint.view;
    lines_.clear();
    std::vector<CineLineItem> items;
    if (s && view) {
        lines_ = cm::cine_line_rows(*view, s->lines, -1, [this](uint32_t voice) { return voice_text(voice); });  // every sequence: each row names its own
        const bool live = s->playback.loading || (session_ && session_->playing());
        for (const cm::CineLineRow& r : lines_) {
            CineLineItem it{};
            it.time = ss(r.time);
            it.shown = ss(r.shown);
            it.style = ss(r.style);
            it.text = ss(r.text);
            it.speaker = ss(r.speaker);
            it.known = r.text_known;
            it.voice = ss(r.voice);
            it.playable = r.playable && bank_index_ != 0;
            it.playing = live && r.voiceId && r.voiceId == s->playback.voiceId;
            it.sequence = ss(view->sequence.size() > 1 ? r.sequence : std::string());
            items.push_back(it);
        }
    }
    line_items_->set_vector(std::move(items));
    const auto& v = app_.ui->global<CineView>();
    const size_t named = static_cast<size_t>(
        std::count_if(lines_.begin(), lines_.end(), [](const cm::CineLineRow& r) { return !r.speaker.empty(); }));
    v.set_dialogue_summary(ss(view && s ? cm::cine_dialogue_summary(*view, lines_.size(), s->unplaced.size(), named) +
                                              (bank_index_ ? std::string() : std::string(kDot) + "voices do not play: the index lists no voice bank index")
                                        : std::string()));
    // The tabs and their counts.
    std::vector<CineTabItem> tabs;
    if (view) {
        size_t groups = static_cast<size_t>(sequence_) < view->sequence.size() ? view->sequence[static_cast<size_t>(sequence_)].trackGroup.size() : 0;
        tabs.push_back(CineTabItem{ss("Timeline"), ss(std::to_string(groups))});
        tabs.push_back(CineTabItem{ss("Dialogue"), ss(std::to_string(lines_.size()))});
        tabs.push_back(CineTabItem{ss("Resources"), ss(s ? std::to_string(s->resources.size()) : std::string())});
        tabs.push_back(CineTabItem{ss("3D"), ss("")});
    }
    tabs_model_->set_vector(std::move(tabs));
}

void CinematicViewer::rebuild_resources() {
    const cm::CinematicState* s = state();
    const ex::CinematicView* view = g_paint.view;
    resources_.clear();
    std::vector<CineResourceItem> items;
    std::vector<CineTabItem> kinds;
    if (s && view) {
        auto kind_of = [s](uint32_t fileId) -> std::string {
            if (!s->lookup_done) return {};
            for (size_t i = 0; i < s->resources.size() && i < s->kinds.size(); ++i)
                if (s->resources[i].fileId == fileId) return s->kinds[i].empty() ? std::string("-") : s->kinds[i];
            return "-";
        };
        auto name_of = [](uint32_t fileId) { return cm::viewer_name_of_file(fileId); };
        resources_ = cm::cine_resource_rows(*view, s->resources, kind_of, name_of);
        for (const cm::CineResourceRow& r : resources_) {
            CineResourceItem it{};
            it.file = ss(r.file);
            it.kind = ss(r.kind);
            it.name = ss(r.name);
            it.via = ss(r.via);
            it.uses = ss(r.uses);
            it.link = r.link && cm::base_of_file_id(r.fileId) != 0;
            items.push_back(it);
        }
        for (const auto& [k, n] : cm::cine_resource_kinds(resources_)) kinds.push_back(CineTabItem{ss(k), ss(std::to_string(n))});
    }
    resource_items_->set_vector(std::move(items));
    kinds_->set_vector(std::move(kinds));
    const auto& v = app_.ui->global<CineView>();
    v.set_resource_note(ss(!s || !view          ? std::string()
                           : !s->lookup_done    ? "Asking the archive what each file is\xE2\x80\xA6"
                           : !s->lookup_error.empty() ? "The archive was not asked: " + s->lookup_error
                                                : std::string("Click a file to open it.")));
}

void CinematicViewer::push_playback() {
    const cm::CinematicState* s = state();
    const auto& v = app_.ui->global<CineView>();
    if (!s) return;
    const cm::CinePlayback& b = s->playback;
    std::string text;
    bool error = false;
    if (b.loading) text = "Loading " + b.label + "\xE2\x80\xA6";
    else if (!b.error.empty()) text = b.label + ": " + b.error, error = true;
    else if (b.ready) {
        char d[48];
        std::snprintf(d, sizeof d, "%.1f s", b.seconds);
        text = (session_ && session_->playing() ? "Playing " : "Played ") + b.label + kDot + b.codec + kDot + d;
        if (muted_) text += kDot + std::string("muted");
    }
    v.set_playback(ss(text));
    v.set_playback_error(error);
    v.set_can_stop(b.loading || (session_ && session_->playing()));
}

// ----------------------------------------------------------------- actions --

void CinematicViewer::select_tab(int tab) {
    app_.ui->global<CineView>().set_tab(tab);
    stage_->show(tab == 3);
}

void CinematicViewer::open_sequence_menu(float x, float y) {
    const ex::CinematicView* view = g_paint.view;
    if (!view || view->sequence.empty() || !app_.core_ready || app_.quitting) return;
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < view->sequence.size() && i < 256; ++i)
        AppendMenuW(menu, MF_STRING | (static_cast<int>(i) == sequence_ ? MF_CHECKED : 0), i + 1,
                    to_wide(cm::cine_sequence_label(*view, static_cast<int>(i))).c_str());
    const POINT p = app_.to_screen(x, y);
    const UINT_PTR pick = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (pick && pick <= view->sequence.size()) select_sequence(static_cast<int>(pick) - 1);
}

void CinematicViewer::set_filter(const std::string& text) {
    filter_ = text;
    rebuild_groups();
}

void CinematicViewer::click_group(int row) {
    if (row < 0 || static_cast<size_t>(row) >= groups_.size()) return;
    group_ = groups_[static_cast<size_t>(row)].group;
    app_.ui->global<CineView>().set_current_group(row);
    rebuild_detail();
}

void CinematicViewer::close_detail() {
    group_ = -2;
    app_.ui->global<CineView>().set_current_group(-1);
    rebuild_detail();
}

void CinematicViewer::zoom(float factor, float anchor) {
    if (!(factor > 0.0f)) return;
    const float span = span_.to - span_.from;
    const float width = std::clamp((to_ - from_) / factor, std::min(span, 0.05f), span);
    const float at = from_ + std::clamp(anchor, 0.0f, 1.0f) * (to_ - from_);
    from_ = std::clamp(at - std::clamp(anchor, 0.0f, 1.0f) * width, span_.from, span_.to - width);
    to_ = from_ + width;
    push_window();
}

void CinematicViewer::pan_to(float frac) {
    const float span = span_.to - span_.from;
    const float width = to_ - from_;
    from_ = std::clamp(span_.from + frac * span, span_.from, span_.to - width);
    to_ = from_ + width;
    push_window();
}

void CinematicViewer::fit() {
    from_ = span_.from;
    to_ = span_.to;
    push_window();
}

void CinematicViewer::play_line(int row) {
    if (!session_ || row < 0 || static_cast<size_t>(row) >= lines_.size()) return;
    const cm::CineLineRow& r = lines_[static_cast<size_t>(row)];
    if (!r.voiceId) return;
    const cm::CinematicState& s = session_->state();
    if ((s.playback.loading || session_->playing()) && s.playback.voiceId == r.voiceId) {
        stop();
        return;
    }
    session_->play_voice(r.voiceId, "voice " + std::to_string(r.voiceId));
}

void CinematicViewer::stop() {
    if (session_) session_->stop();
    clock_.stop();
    push_playback();
    rebuild_lines();
}

void CinematicViewer::open_resource(int row) {
    if (row < 0 || static_cast<size_t>(row) >= resources_.size()) return;
    const uint32_t base = cm::base_of_file_id(resources_[static_cast<size_t>(row)].fileId);
    if (base) app_.open_base(base);
}

} // namespace castlemist::shell
