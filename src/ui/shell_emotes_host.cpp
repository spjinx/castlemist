/// @file
/// @brief What the app gives Tools > Emotes and finishers (EmoteTool::app_host): the archive, the names, the bodies,
///        the creatures, the sounds and the export.

#include "castlemist/ui/shell_emotes.h"

#include "detail/app_state.h"
#include "detail/entry_picture.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <optional>
#include <span>
#include <thread>

#include "castlemist/extract/anim_docs.h"
#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/character_sound.h"
#include "castlemist/format/content_names.h"
#include "castlemist/format/content_objects.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_content_tree.h"
#include "castlemist/ui/shell_emote_play.h"

namespace castlemist::ui::shell {

namespace fx = castlemist::skillfx;
namespace cs = castlemist::cschema;

namespace {

constexpr uint32_t kEmoteTable = 816197;                          // base id of the game's table of emotes
constexpr std::string_view kPlayersFolder = "Gw2.Common.Emote.Player";
constexpr unsigned kMostThreads = 6;

std::vector<uint64_t> clips_of(EmoteSource& source, uint32_t model) {
    const auto m = model ? source.model(model) : nullptr;
    return m ? m->tokens : std::vector<uint64_t>();
}

} // namespace

EmoteContent read_emote_content(ContentTreeSource& source, const std::string& dat_path, const std::function<std::string(uint32_t, uint32_t)>& known_name,
                                const std::function<bool()>& stop) {
    EmoteContent out;
    const auto stopped = [&] { return stop && stop(); };
    const auto pack = [&](uint32_t file) { return source.read_pack(file); };
    {
        const cntc::PackSet packs = fx::read_content_packs(pack, stop);
        if (stopped()) return out;
        out.book = fx::read_emote_book(packs);
    }
    // Whose folder an emote lies in says whether a player can do it.
    std::optional<std::vector<cs::ContentNamespace>> rows;
    if (auto meta = cs::parse_content_metadata(pack(cs::CONTENT_ROOT_FILE_ID))) rows = std::move(meta->namespaces);
    const cs::ContentObjectIndex folders(rows ? std::span<const cs::ContentNamespace>(*rows) : std::span<const cs::ContentNamespace>());
    cmap::GameTexts texts(source.texts, cmap::GameTexts::kKeepAll);
    const auto read = [&](uint32_t id) {
        cmap::GameText t = id ? texts.read(id) : cmap::GameText{};
        return t.locked ? std::string() : std::move(t.text);
    };
    out.texts.resize(out.book.emotes.size());
    for (size_t i = 0; i < out.texts.size() && !stopped(); ++i) {
        const fx::BookEmote& e = out.book.emotes[i];
        out.texts[i] = {read(e.text), read(e.text_to), read(e.unlock_text), folders.folder(e.folder).starts_with(kPlayersFolder)};
    }
    if (stopped()) return out;
    MountContent finishers;
    finishers.more = collect::load_more_skins(pack, {}, stop);
    std::erase_if(finishers.more.list, [](const collect::MoreSkin& s) { return s.kind != collect::MoreKind::Finisher; });
    out.finishers = make_mount_list(finishers, name_mounts(finishers, source.texts, known_name, stop));

    // The moves of the ten bodies.
    const auto tpl = tpl::get_or_auto_load();
    if (!tpl) {
        out.error = "The file with the game's formats is missing, so the moves cannot be read.";
        return out;
    }
    const auto models = emote_dat_source(dat_path, tpl, {});
    for (size_t b = 0; b < kEmoteBodies && !stopped(); ++b)
        if (const auto* body = extract::character_body(emote_body_race(b), emote_body_sex(b) ? "female" : "male")) {
            out.moves[b] = clips_of(*models, body->model);
            std::ranges::sort(out.moves[b]);
        }
    if (stopped()) return out;
    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    out.fallbacks = ripper::read_clip_fallbacks(dat);
    // A clip in one piece that goes round: the table gives it only the time of a middle part.
    for (const auto& e : extract::read_emotes(extract::anim_read_base(dat, kEmoteTable), *tpl).emotes)
        if (!(e.token >> 60) && !e.timings.empty() &&
            std::ranges::all_of(e.timings, [](const auto& t) { return t.intro == 0 && t.loop > 0 && t.outro == 0; }))
            out.goes_round.push_back(e.token);
    std::ranges::sort(out.goes_round);
    return out;
}

CreatureMoves read_creature_moves(const fx::EmoteBook& book, const std::string& dat_path, const std::function<bool()>& stop) {
    // The files first, on several threads; what is in them after that.
    std::vector<uint32_t> files;
    for (const fx::BookBody& b : book.bodies) files.push_back(b.model);
    std::ranges::sort(files);
    files.erase(std::ranges::unique(files).begin(), files.end());
    std::vector<std::vector<uint64_t>> clips(files.size());
    std::atomic<size_t> next{0};
    const auto tpl = tpl::get_or_auto_load();
    const auto work = [&] {
        try {
            const auto source = emote_dat_source(dat_path, tpl, {});
            for (size_t i; (i = next++) < files.size() && !(stop && stop());) {
                try {
                    clips[i] = clips_of(*source, files[i]);
                } catch (const std::exception&) {   // one that does not read has no moves
                }
            }
        } catch (const std::exception&) {
        }
    };
    if (tpl) {
        std::vector<std::jthread> pool;
        for (unsigned t = 1; t < std::clamp(std::thread::hardware_concurrency(), 1u, kMostThreads); ++t) pool.emplace_back(work);
        work();
    }
    return find_creature_moves(book, [&](uint32_t model) {
        const auto at = std::ranges::lower_bound(files, model);
        return at != files.end() && *at == model ? std::move(clips[static_cast<size_t>(at - files.begin())]) : std::vector<uint64_t>();
    }, stop);
}

EmoteTool::Host EmoteTool::app_host() {
    const SkillTool::Host skills = SkillTool::app_host();
    const MountTool::Host mounts = MountTool::app_host();
    Host h;
    h.dat_path = skills.dat_path;
    h.archive = skills.archive;
    h.content = []() -> std::function<std::shared_ptr<EmoteContent>(const std::function<bool()>&)> {
        std::shared_ptr<ContentTreeSource> source = content_tree_dat_source();
        if (!source || !g_app) return {};
        return [source, path = g_app->data_gw2.file_info.file_path](const std::function<bool()>& stop) {
            const auto known = [](uint32_t type, uint32_t id) { return content_name_copy(type, id).value_or(std::string()); };
            return std::make_shared<EmoteContent>(read_emote_content(*source, path, known, stop));
        };
    };
    h.creatures = [path = h.dat_path]() -> std::function<CreatureMoves(const fx::EmoteBook&, const std::function<bool()>&)> {
        return [file = path()](const fx::EmoteBook& book, const std::function<bool()>& stop) { return read_creature_moves(book, file, stop); };
    };
    h.prepare = skills.prepare;
    h.map_ready = skills.map_ready;
    h.hold_map = skills.hold_map;
    h.creature_name = [](uint32_t id) { return content_name_copy(kCreatureType, id).value_or(std::string()); };
    h.person = [](size_t body) {
        Who w = plain_person(emote_body_race(body), emote_body_sex(body) != 0);
        w.label = emote_body_name(body);
        return w;
    };
    h.creature = skills.creature;
    h.picture = [](Gw2Dat* dat, uint32_t file, int side) { return dat ? draw_file_icon(*dat, file, side) : Icon{}; };
    h.sounds = skills.sounds;
    h.volume = skills.volume;
    h.set_volume = skills.set_volume;
    h.open_file = skills.open_file;
    h.open_made = mounts.open_made;
    h.make = [path = h.dat_path()](const SaveAsk& ask) {
        Made made;
        made.model = stage_act_body(path, ask.order, nullptr, made.why);
        return made;
    };
    h.save = [path = h.dat_path(), model = mounts.model, save = mounts.save](const SaveAsk& ask, core::JobProgress& job) -> std::string {
        MountTool::SaveAsk what;
        what.fbx = ask.fbx, what.path = ask.path, what.name = ask.name;
        if (ask.order.act) {
            job.next("Putting the body together");
            std::string why;
            what.model = stage_act_body(path, ask.order, job.cancel_flag(), why);
            if (job.cancelled()) return "Export cancelled. No file was saved.";
            if (!what.model) return "Not saved: " + why + ".";
        } else {
            Gw2Dat dat;
            load_dat_file(dat, path);
            const MountTool::ModelAnswer got = model(&dat, ask.model);
            if (!got.model) return "Not saved: " + (got.note.empty() ? std::string("the model did not load.") : got.note);
            what.model = got.model, what.file = ask.model;
        }
        return save(what, job);
    };
    return h;
}

} // namespace castlemist::ui::shell
