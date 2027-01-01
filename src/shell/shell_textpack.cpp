/// @file
/// @brief The text pack view's C++ half (shell_textpack.h).

#include "shell_textpack.h"
#include "shown_text.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <utility>

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/media/audio_player.h"

namespace castlemist::shell {

namespace snd = castlemist::snd;

namespace {

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

/// One line for a cell: no line breaks, and no more than a cell can show.
std::string cell_text(const std::wstring& w, size_t most) {
    std::wstring s = w.size() > most ? w.substr(0, most) + L"..." : w;
    for (wchar_t& c : s)
        if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
    return to_utf8(s);
}

std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

} // namespace

std::shared_ptr<TextPackPane> TextPackPane::create(App& app) {
    std::shared_ptr<TextPackPane> p(new TextPackPane(app));
    p->bind();
    p->worker_ = std::thread([raw = p.get()] { raw->run(); });   // joined in shutdown(), before `raw` goes
    return p;
}

TextPackPane::~TextPackPane() { shutdown(); }

void TextPackPane::shutdown() {
    if (down_) return;
    down_ = true;
    sound_timer_.stop();
    {
        std::lock_guard<std::mutex> lock(m_);
        quit_ = true;
        open_job_.reset();
        page_job_.reset();
        sound_job_.reset();
    }
    stop_.store(true);
    open_id_.fetch_add(1);
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

bool TextPackPane::settled() const {
    std::lock_guard<std::mutex> lock(m_);
    return !open_job_ && !page_job_ && !sound_job_ && !speakers_due_ && in_hand_ == 0;
}

void TextPackPane::bind() {
    auto& g = app_.ui->global<TextPackView>();
    g.set_rows(rows_);
    g.set_languages(languages_);
    std::weak_ptr<TextPackPane> weak = weak_from_this();
    g.on_search([weak](slint::SharedString q) {
        auto p = weak.lock();
        if (!p || !p->active_) return;
        p->request_.search = to_wide(std::string(q.data(), q.size()));
        p->request_.start = 0;
        p->request_.target.clear();
        p->request();
    });
    g.on_jump([weak](slint::SharedString t) {
        auto p = weak.lock();
        if (!p || !p->active_) return;
        const std::string id = trimmed(std::string(t.data(), t.size()));
        if (id.empty()) return;
        p->request_.target = id;
        p->jumped_ = true;
        p->request();
    });
    g.on_change_language([weak](int i) {
        auto p = weak.lock();
        if (!p || !p->active_ || i == p->request_.language) return;
        p->request_.language = i;
        p->request_.target.clear();
        p->stop_sound();   // the sound belongs to the language
        p->request();
    });
    g.on_move_page([weak](int step) {
        auto p = weak.lock();
        if (!p || !p->active_) return;
        // From the page asked for last, so quick clicks add up.
        size_t start = p->request_.start;
        if (step < 0) start = start >= cm::kPackPage ? start - cm::kPackPage : 0;
        else if (start + cm::kPackPage < p->page_.total) start += cm::kPackPage;
        if (start == p->request_.start) return;
        p->request_.start = start;
        p->request_.target.clear();
        p->request();
    });
    g.on_activate([weak](int row) {
        if (auto p = weak.lock()) p->activate(row);
    });
    g.on_pick([weak](int row) {
        if (auto p = weak.lock()) p->pick(row);
    });
    g.on_toggle_known([weak] {
        auto p = weak.lock();
        if (!p || !p->active_ || p->page_.manifest) return;
        p->request_.known_only = !p->request_.known_only;
        p->request_.start = 0;
        p->request_.target.clear();
        p->app_.ui->global<TextPackView>().set_known_only(p->request_.known_only);
        p->request();
    });
    g.on_stop([weak] {
        if (auto p = weak.lock()) {
            p->stop_sound();
            p->set_status("");
        }
    });
}

void TextPackPane::set_status(const std::string& s) { app_.ui->global<TextPackView>().set_status(ss(s)); }

void TextPackPane::show(std::vector<uint8_t> bytes, std::string dat_path) {
    if (down_) return;
    stop_sound();
    active_ = true;
    request_ = {};
    page_ = {};
    jumped_ = false;
    auto& g = app_.ui->global<TextPackView>();
    rows_->set_vector(std::vector<PackLine>{});
    languages_->set_vector(std::vector<slint::SharedString>{});
    g.set_query("");
    g.set_target("");
    g.set_known_only(false);
    g.set_known_label("Known speakers only");
    g.set_summary("");
    g.set_status("");
    g.set_previous(false);
    g.set_next(false);
    g.set_marked(-1);
    g.set_busy(true);
    g.set_manifest(false);
    g.set_active(true);
    {
        std::lock_guard<std::mutex> lock(m_);
        Open o;
        o.id = open_id_.fetch_add(1) + 1;
        o.bytes = std::move(bytes);
        o.dat_path = std::move(dat_path);
        open_job_ = std::move(o);
        page_job_ = PageJob{page_serial_.fetch_add(1) + 1, request_};
        sound_job_.reset();
        speakers_due_ = false;
    }
    submits_.fetch_add(1);
    cv_.notify_all();
}

void TextPackPane::hide() {
    if (!active_) return;
    active_ = false;
    stop_sound();
    {
        std::lock_guard<std::mutex> lock(m_);
        open_id_.fetch_add(1);   // whatever the worker has in hand is for no one now
        open_job_.reset();
        page_job_.reset();
        sound_job_.reset();
        speakers_due_ = false;
        drop_ = true;
    }
    submits_.fetch_add(1);
    cv_.notify_all();
    page_ = {};
    rows_->set_vector(std::vector<PackLine>{});   // let go of the page
    auto& g = app_.ui->global<TextPackView>();
    g.set_active(false);
    g.set_busy(false);
}

void TextPackPane::entry_opened() {
    stop_sound();
    sound_serial_.fetch_add(1);   // a sound still decoding is for the old entry
}

void TextPackPane::request() {
    if (down_ || !active_) return;
    {
        std::lock_guard<std::mutex> lock(m_);
        page_job_ = PageJob{page_serial_.fetch_add(1) + 1, request_};
    }
    submits_.fetch_add(1);
    app_.ui->global<TextPackView>().set_busy(true);
    cv_.notify_all();
}

void TextPackPane::stop_sound() {
    sound_timer_.stop();
    sound_serial_.fetch_add(1);
    if (ours_) {
        snd::unload();   // not stop(): nothing else may pick this clip up again
        ours_ = false;
    }
    auto& g = app_.ui->global<TextPackView>();
    g.set_playing(false);
    if (playing_row_ >= 0) g.set_marked(-1);
    playing_row_ = -1;
}

void TextPackPane::activate(int row) {
    if (!active_ || row < 0 || static_cast<size_t>(row) >= page_.rows.size()) return;
    const cm::PackRow& r = page_.rows[static_cast<size_t>(row)];
    if (!r.enabled) {
        set_status(r.reason);
        return;
    }
    if (page_.manifest) {
        // On the next turn: opening an entry replaces this view while its callback runs.
        App* app = &app_;
        const uint32_t base = r.base;
        slint::invoke_from_event_loop([app, base] { app->open_base(base); });
        return;
    }
    stop_sound();
    playing_row_ = row;
    {
        std::lock_guard<std::mutex> lock(m_);
        sound_job_ = Sound{sound_serial_.load(), r.voice, snd::playback_generation()};
    }
    submits_.fetch_add(1);
    app_.ui->global<TextPackView>().set_marked(row);
    set_status("Loading the sound...");
    cv_.notify_all();
}

void TextPackPane::pick(int row) {
    if (!active_ || row < 0 || static_cast<size_t>(row) >= page_.rows.size()) return;
    const cm::PackRow& r = page_.rows[static_cast<size_t>(row)];
    std::string s = "Text " + std::to_string(r.id) + ": " + cell_text(r.line, 600);
    if (!page_.manifest) s += "   Who says it: " + r.speaker + ".";
    if (!r.reason.empty()) s += "   " + r.reason;
    set_status(s);
}

void TextPackPane::push_rows() {
    std::vector<PackLine> lines;
    lines.reserve(page_.rows.size());
    for (const cm::PackRow& r : page_.rows) {
        PackLine l{};
        l.id = ss(std::to_string(r.id));
        const uint32_t detail = page_.manifest ? r.file : r.voice;
        l.detail = ss(detail ? std::to_string(detail) : std::string("none"));
        l.speaker = ss(r.speaker);
        l.speaker_dim = r.speaker_dim;
        l.line = ss(cell_text(r.line, 300));
        l.dim = r.dim;
        l.action = ss(r.action);
        l.enabled = r.enabled;
        lines.push_back(std::move(l));
    }
    rows_->set_vector(std::move(lines));
}

void TextPackPane::land_open(uint64_t open, std::string error) {
    if (down_ || !active_ || open != open_id_.load()) return;
    // The file did not read: say why, show no lines.
    page_ = {};
    rows_->set_vector(std::vector<PackLine>{});
    auto& g = app_.ui->global<TextPackView>();
    g.set_busy(false);
    g.set_summary("No lines");
    g.set_previous(false);
    g.set_next(false);
    g.set_status(ss(error));
}

void TextPackPane::land_page(uint64_t open, uint64_t serial, cm::PackPage page, bool speakers, bool refresh) {
    if (down_ || !active_ || open != open_id_.load() || serial != page_serial_.load()) return;
    // The voice playing: a refreshed search can put it on another row.
    const uint32_t playing = refresh && playing_row_ >= 0 && static_cast<size_t>(playing_row_) < page_.rows.size()
                                 ? page_.rows[static_cast<size_t>(playing_row_)].voice : 0;
    page_ = std::move(page);
    request_.start = page_.start;
    request_.language = page_.language;
    request_.target.clear();
    auto& g = app_.ui->global<TextPackView>();
    push_rows();
    std::vector<slint::SharedString> langs;
    for (const std::wstring& l : page_.languages) langs.push_back(ss(to_utf8(l)));
    if (langs.size() != languages_->row_count()) languages_->set_vector(std::move(langs));
    g.set_language(page_.language);
    g.set_manifest(page_.manifest);
    g.set_summary(ss(cm::pack_summary(page_)));
    g.set_known_label(ss(cm::pack_known_label(page_)));
    g.set_previous(page_.start > 0);
    g.set_next(page_.start + cm::kPackPage < page_.total);
    g.set_busy(false);
    if (refresh) {   // the same page with its speakers: the view stays where it is
        if (g.get_status() == "Finding who says each line...") set_status(page_.note);
        if (page_.jumped || request_.known_only) g.set_marked(page_.jumped ? 0 : -1);
        if (playing) {
            const auto at = std::find_if(page_.rows.begin(), page_.rows.end(),
                                         [playing](const cm::PackRow& r) { return r.voice == playing; });
            playing_row_ = at == page_.rows.end() ? -1 : static_cast<int>(at - page_.rows.begin());
            g.set_marked(playing_row_);
        }
        return;
    }
    if (playing_row_ >= 0) playing_row_ = -1;   // the sound goes on; its row is no longer on show
    g.set_scroll_y(0);
    g.set_marked(jumped_ && page_.jumped ? 0 : -1);
    jumped_ = false;
    if (!page_.note.empty()) set_status(page_.note);
    else if (!speakers) set_status("Finding who says each line...");
    else if (!ours_) set_status("");
}

void TextPackPane::land_sound(uint64_t open, uint64_t serial, uint32_t voice, uint64_t player, bool ok,
                              snd::Pcm pcm) {
    if (down_ || !active_ || open != open_id_.load() || serial != sound_serial_.load()) return;
    // Another entry took the player while this one decoded.
    if (player != snd::playback_generation()) return;
    auto& g = app_.ui->global<TextPackView>();
    const double seconds = pcm.seconds();
    if (!ok || !snd::play_decoded(std::move(pcm))) {
        g.set_marked(-1);
        playing_row_ = -1;
        set_status(ok ? "The sound device did not open." : "This sound could not be decoded.");
        return;
    }
    ours_ = true;
    g.set_playing(true);
    char text[96];
    std::snprintf(text, sizeof text, "Playing voice %u (%.1f seconds).", voice, seconds);
    set_status(text);
    std::weak_ptr<TextPackPane> weak = weak_from_this();
    sound_timer_.start(slint::TimerMode::Repeated, std::chrono::milliseconds(150), [weak] {
        auto p = weak.lock();
        if (!p || snd::is_playing()) return;
        // Ran to its end (or another view took the player).
        p->sound_timer_.stop();
        p->ours_ = false;
        auto& v = p->app_.ui->global<TextPackView>();
        v.set_playing(false);
        if (p->playing_row_ >= 0) v.set_marked(-1);
        p->playing_row_ = -1;
        p->set_status("");
    });
}

// The worker. It alone touches the browser.
void TextPackPane::run() {
    auto held = std::make_unique<cm::PackBrowser>();
    uint64_t opened = 0;        // the file the browser holds; 0 for none
    cm::PackRequest last;       // the page last served, to show again with its speakers
    uint64_t last_serial = 0;
    bool have_last = false;
    const std::weak_ptr<TextPackPane> weak = weak_from_this();
    // A result goes to the UI thread, which counts it landed.
    const auto post = [this, weak](std::function<void(TextPackPane&)> land) {
        slint::invoke_from_event_loop([this, weak, land = std::move(land)] {
            auto p = weak.lock();
            if (!p) return;
            {
                std::lock_guard<std::mutex> lock(m_);
                --in_hand_;
            }
            land(*p);
        });
    };
    const auto done = [this] {
        std::lock_guard<std::mutex> lock(m_);
        --in_hand_;
    };
    for (;;) {
        cm::PackBrowser& browser = *held;
        std::optional<Open> open;
        std::optional<PageJob> page;
        std::optional<Sound> sound;
        uint64_t seen = 0;
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [&] { return quit_ || open_job_ || page_job_ || sound_job_ || speakers_due_ || drop_; });
            if (quit_) return;
            if (drop_) {
                drop_ = false;
                opened = 0;
                have_last = false;
                lock.unlock();
                held = std::make_unique<cm::PackBrowser>();   // the archive handle and the speaker tables go
                continue;
            }
            if (open_job_) {
                open = std::move(open_job_);
                open_job_.reset();
            } else if (page_job_) {
                page = std::move(page_job_);
                page_job_.reset();
            } else if (sound_job_) {
                sound = std::move(sound_job_);
                sound_job_.reset();
            }
            ++in_hand_;
            seen = submits_.load();
        }
        if (open) {
            const uint64_t id = open->id;
            std::string error;
            opened = 0;
            have_last = false;
            try {
                browser.open(open->bytes, open->dat_path, [&] { return stop_.load() || open_id_.load() != id; });
            } catch (const std::exception& e) {
                error = e.what();
            } catch (...) {
                error = "This file could not be read.";
            }
            if (stop_.load() || open_id_.load() != id) {
                done();
                continue;
            }
            if (!error.empty()) {
                {
                    std::lock_guard<std::mutex> lock(m_);
                    if (open_id_.load() == id) page_job_.reset();   // nothing to page; a newer file keeps its own
                }
                post([id, error](TextPackPane& p) { p.land_open(id, error); });
                continue;
            }
            opened = id;
            {
                std::lock_guard<std::mutex> lock(m_);
                speakers_due_ = !browser.speakers_ready() && open_id_.load() == id;
            }
            done();
        } else if (page) {
            if (!opened || opened != open_id_.load()) {
                done();
                continue;
            }
            const uint64_t serial = page->serial, id = opened;
            cm::PackPage result;
            try {
                result = browser.page(page->request, [&] {
                    return stop_.load() || open_id_.load() != id || page_serial_.load() != serial;
                });
            } catch (const std::exception&) {
                result = {};
            }
            if (result.languages.empty()) {   // cancelled: a newer request is on its way
                done();
                continue;
            }
            last = page->request;
            last.start = result.start;
            last.language = result.language;
            // Until the speakers are read "Known speakers only" lists every line: the text
            // gone to is looked up again in the shorter list that comes with them.
            if (browser.speakers_ready() || !last.known_only) last.target.clear();
            last_serial = serial;
            have_last = true;
            const bool speakers = browser.speakers_ready();
            post([id, serial, speakers, result = std::move(result)](TextPackPane& p) mutable {
                p.land_page(id, serial, std::move(result), speakers, false);
            });
        } else if (sound) {
            if (!opened || opened != open_id_.load() || sound->serial != sound_serial_.load()) {
                done();
                continue;
            }
            snd::Pcm pcm;
            bool ok = false;
            try {
                ok = browser.decode(sound->voice, pcm);
            } catch (const std::exception&) {
                ok = false;
            }
            const uint64_t id = opened;
            post([id, s = *sound, ok, pcm = std::move(pcm)](TextPackPane& p) mutable {
                p.land_sound(id, s.serial, s.voice, s.player, ok, std::move(pcm));
            });
        } else {
            // Nothing asked for: read who says each line, a pack at a time, and stop as
            // soon as something is (the next call goes on where this one stopped).
            const uint64_t id = opened;
            bool ready = false;
            if (id && id == open_id_.load()) {
                try {
                    browser.load_speakers(
                        [&] { return stop_.load() || open_id_.load() != id || submits_.load() != seen; });
                    ready = browser.speakers_ready();
                } catch (const std::exception&) {
                    browser.give_up_speakers();   // the packs do not read: no speaker is known
                    ready = true;
                }
            } else {
                std::lock_guard<std::mutex> lock(m_);
                speakers_due_ = false;
            }
            if (!ready) {
                done();
                continue;
            }
            {
                std::lock_guard<std::mutex> lock(m_);
                speakers_due_ = false;
            }
            // The page on show again, now with its speakers.
            cm::PackPage result;
            if (have_last && last_serial == page_serial_.load()) {
                const uint64_t serial = last_serial;
                try {
                    result = browser.page(last, [&] {
                        return stop_.load() || open_id_.load() != id || page_serial_.load() != serial;
                    });
                } catch (const std::exception&) {
                    result = {};
                }
                if (!result.languages.empty()) {
                    post([id, serial, result = std::move(result)](TextPackPane& p) mutable {
                        p.land_page(id, serial, std::move(result), true, true);
                    });
                    continue;
                }
            }
            done();
        }
    }
}

} // namespace castlemist::shell
