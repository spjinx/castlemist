/// @file
/// @brief What Tools > Emotes and finishers says of the one picked, and how it goes out of the window: into the main
///        window or into a file (castlemist/ui/shell_emotes.h).

#include "castlemist/ui/shell_emotes.h"

#include "detail/emote_tool_impl.h"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <exception>
#include <new>
#include <thread>

#include "castlemist/exportgltf/vrchat_export.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/ui/export_jobs.h"

namespace castlemist::ui::shell {

namespace fx = castlemist::skillfx;

namespace {

constexpr size_t kNumbersShown = 12;

std::string label(uint64_t token) {
    const std::string name = castlemist::model::labelName64(token & 0x0FFFFFFFFFFFFFFFull);
    const uint64_t part = token >> 60;
    return part ? name + (part < 10 ? "0" : "") + std::to_string(part) : name;
}

/// "0.8 s"
std::string seconds_text(double s) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f s", std::max(0.0, s));
    return b;
}

std::string part_words(const fx::SkillPart& p) {
    std::string what = p.kind == 0 ? "Sound" : p.kind == 2 ? "Picture on the ground" : p.kind == 4 ? "Beam" : p.kind == 5 ? "Change of the body's look"
                     : p.kind == 7 ? "Screen color" : p.kind == 8 ? "Camera shake" : p.kind == 9 ? "Push of the camera" : p.model && p.sound ? "Effect with sound" : "Effect";
    if (p.model && p.bone) what += " at \"" + castlemist::model::labelName64(p.bone) + "\"";
    return what;
}

bool shown(const fx::SkillPart& p) { return p.model || p.sound || !p.cues.empty() || p.picture || fx::glows(p) || p.shake; }

std::string bodies_text(uint16_t bodies) {
    const int n = std::popcount(bodies);
    if (n == static_cast<int>(kEmoteBodies)) return "All ten bodies a player can have.";
    if (!n) return "No body a player can have.";
    const bool without = n > 5;
    std::string out;
    for (size_t b = 0; b < kEmoteBodies; ++b)
        if (static_cast<bool>(bodies >> b & 1) != without) out += (out.empty() ? "" : ", ") + std::string(emote_body_name(b));
    return (without ? "All bodies but: " : "Only: ") + out + ".";
}

} // namespace

void EmoteTool::show_detail() {
    detail_ = {};
    const EmoteEntry* e = entry();
    if (!e) return;
    Info& d = detail_;
    d.any = true, d.finisher = picked_finisher_;
    d.name = e->name;
    d.about = e->about;
    const auto now = act();
    const auto note = [&](std::string text) {
        if (!text.empty()) d.notes.push_back(std::move(text));
    };
    bool all_shown = true;
    const auto add_effect = [&](const fx::SkillPart& p, double at, const std::string& more, bool plays) {
        Part row;
        row.at = at;
        row.time = plays ? skill_seconds(at) : "";
        row.what = part_words(p) + more;
        row.file = p.model ? p.model : p.sound ? p.sound : p.picture;
        row.shown = shown(p);
        row.plays = plays;
        all_shown &= row.shown || !plays;
        d.parts.push_back(std::move(row));
    };
    // The clips of the body, once they are known.
    double at = 0;
    for (const fx::ActClip& c : now ? now->clips : std::vector<fx::ActClip>()) {
        Part row;
        row.at = at;
        row.time = skill_seconds(at);
        const double lasts = c.kind == fx::ActClip::Lies ? fx::kLiesBefore : c.seconds;
        if (lasts < 0.05) continue;   // one picture, to come to rest in
        row.what = std::string(fx::act_clip_word(c.kind)) + ", " + seconds_text(lasts) + " (" + label(c.name) + ")";
        d.parts.push_back(std::move(row));
        at += lasts;
    }
    if (picked_finisher_) {
        const fx::BookFinisher& f = content_->book.finishers[e->at];
        size_t untimed = 0;
        for (const fx::FinisherEffect& x : f.effects) {
            add_effect(x.part, fx::kLiesBefore + (x.begin_ms + x.part.delay_ms) / 1000.0, "", true);
            untimed += !x.timed;
        }
        for (const fx::SkillPart& p : f.on_doer) add_effect(p, 0, ", on the one who finishes", false);
        d.bodies = "Any player who lies on the ground.";
        d.numbers = "Finisher " + std::to_string(f.id) + (f.skill ? ", done with skill " + std::to_string(f.skill) : "") + ".";
        if (now) d.numbers += " It runs " + seconds_text(now->show.total - fx::kLiesBefore) + " in all.";
        note("The game's server says when the player dies. Here it is as the finisher starts. That is our choice.");
        note("How long the player lies there before is our choice too.");
        if (untimed && f.effects.size() > 1) note("The files do not say when each effect starts. Here they start together.");
        if (f.doer_clip) note("The one who finishes does a move of their own (" + label(f.doer_clip) + "). That one is not shown.");
        uint32_t item = 0;
        if (content_->finishers)
            for (const MountThing& t : content_->finishers->list)
                if (t.id == f.id) item = t.item;
        d.wiki = item ? WikiThing{WikiKind::Item, item, e->name, 0} : WikiThing{WikiKind::Emote, 0, "Finisher", 0};
    } else {
        const fx::BookEmote& m = content_->book.emotes[e->at];
        const int body = body_now(), race = body < 0 ? -1 : body / 2, sex = body < 0 ? -1 : body % 2;
        bool others = false;
        for (const fx::EmoteEffect& x : m.effects)
            if (x.fits(race, sex)) add_effect(x.part, x.part.delay_ms / 1000.0, x.held ? ", as long as the emote" : "", true);
            else others = true;
        d.bodies = bodies_text(e->bodies);
        if (!e->bodies && e->creatures)
            d.bodies = "No player. " + std::to_string(e->creatures) + (e->creatures == 1 ? " kind of creature has it." : " kinds of creatures have it.");
        d.numbers = "Emote ";
        for (size_t i = 0; i < std::min(e->ids.size(), kNumbersShown); ++i) d.numbers += (i ? ", " : "") + std::to_string(e->ids[i]);
        if (e->ids.size() > kNumbersShown) d.numbers += " and " + std::to_string(e->ids.size() - kNumbersShown) + " more";
        d.numbers += ". Clip " + (m.clip ? label(m.clip) : std::string("none")) + ".";
        note(who_note_);
        if (e->by_clip) note("The game has no name for this emote. These are the words of its clip's name.");
        if (e->ids.size() > 1) note("The game has it " + std::to_string(e->ids.size()) + " times: the same move with the same effects.");
        if (now && now->loops) note("It goes on until you press Stop. Then the end part plays, when it has one.");
        if (e->stands_in) note("Not every body has this clip. One without it plays another, as in the game.");
        if (!e->bodies && !e->creatures)
            note(looking_ ? "Looking for a creature that has this move..."
                 : m.clip ? "No player and no creature has this move, so there is nobody to show it."
                          : "The files name no clip for this emote.");
        if (others) note("It has other effects for other races or for the other sex.");
        d.wiki = {WikiKind::Emote, 0, "Emote", 0};
    }
    if (!all_shown) note("It also does something we cannot show, such as another material on the body.");
    note(stage().left_out);
    std::ranges::stable_sort(d.parts, {}, [](const Part& p) { return std::pair(!p.plays, p.at); });
}

void EmoteTool::open_part(size_t at) {
    if (at < detail_.parts.size() && detail_.parts[at].file && host_.open_file) host_.open_file(detail_.parts[at].file);
}

// ---------------------------------------------------------- to the outside --

EmoteTool::SaveAsk EmoteTool::ask() const {
    SaveAsk a;
    a.name = save_name();
    if (picked_finisher_) {
        for (const fx::FinisherEffect& x : content_->book.finishers[entry()->at].effects)
            if (!a.model) a.model = x.part.model;
        return a;
    }
    if (auto o = order()) a.order = std::move(*o);
    if (host_.hold_map) a.hold = host_.hold_map();
    return a;
}

bool EmoteTool::can_save() const {
    const EmoteEntry* e = entry();
    if (!e || working() || !host_.map_ready()) return false;
    if (picked_finisher_) return std::ranges::any_of(content_->book.finishers[e->at].effects, [](const fx::FinisherEffect& x) { return x.part.model != 0; });
    const auto now = act();
    return now && !now->clips.empty();
}

std::string EmoteTool::save_name() const {
    const EmoteEntry* e = entry();
    return e ? exportgltf::safe_file_name(e->name) : std::string();
}

void EmoteTool::save(bool fbx, const std::string& path) {
    if (!can_save() || path.empty() || !host_.save) return;
    SaveAsk a = ask();
    a.fbx = fbx, a.path = path;
    saving_ = true;
    said_.clear();
    emit(Status);
    const ExportJob job = begin_export_job(ExportOwner::Emotes, (fbx ? "FBX export: " : "glTF export: ") + a.name, true);
    // The window may close meanwhile: the export goes on, and its line has nowhere to go.
    std::thread([this, a = std::move(a), job, run = host_.save, tell = impl_->worker.poster()]() mutable {
        std::string line;
        try {
            line = run(a, *job);
        } catch (const std::bad_alloc&) {
            line = "Not saved: there is not enough memory for this model.";
        } catch (const std::exception& e) {
            line = std::string("Not saved: ") + e.what();
        }
        a = {};
        job->finish();
        tell([this, line] {
            saving_ = false;
            said_ = line;
            emit(Status);
        });
    }).detach();
}

void EmoteTool::open_model() {
    if (!can_save()) return;
    SaveAsk a = ask();
    if (picked_finisher_) return host_.open_file(a.model);
    if (!host_.make || !host_.open_made) return;
    opening_ = true;
    said_.clear();
    emit(Status);
    const std::string title = entry()->name, note = who_names()[static_cast<size_t>(who_)] + " with this move";
    impl_->worker.run([this, a = std::move(a), make = host_.make, title, note]() mutable -> ToolWorker::Done {
        auto made = std::make_shared<Made>();
        try {
            *made = make(a);
        } catch (const std::exception& e) {
            made->why = e.what();
        }
        a = {};
        return [this, made, title, note] {
            opening_ = false;
            said_ = made->model ? "Opened in the main window." : "It did not open: " + made->why + ".";
            emit(Status);
            if (made->model) host_.open_made(made->model, title, note);
        };
    });
}

std::string EmoteTool::status() const {
    if (reading_) return "Reading the emotes from the archive...";
    if (!error_.empty()) return error_;
    if (saving_) return "Saving...";
    if (opening_) return "Putting the body together...";
    if (!said_.empty()) return said_;
    if (!wait_.gone().empty()) return wait_.gone();
    const SkillStageState& s = stage();
    if (s.loading) return s.phase.empty() ? "Loading..." : s.phase + "...";
    if (stage_wanted_) return "Waiting for the names and clothes...";
    if (looking_) return "Looking for the creatures that have each move...";
    return {};
}

std::string EmoteTool::empty_text() const {
    if (reading_) return "Reading the emotes...";
    if (!error_.empty()) return error_;
    if (!rows_.empty()) return {};
    return !typed_.empty() ? "Nothing fits what you typed." : looking_ ? "Still looking through the creatures..." : "Nothing here.";
}

} // namespace castlemist::ui::shell
