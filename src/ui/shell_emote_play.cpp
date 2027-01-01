/// @file
/// @brief Finding what an emote's variant plays, and the clock that plays it
///        (castlemist/ui/shell_emote_play.h). The worker is shell_emote_session.cpp.

#include "castlemist/ui/shell_emote_play.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <unordered_set>

#include <nlohmann/json.hpp>

#include "castlemist/core/packfile.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ui/model_surface.h"

namespace castlemist::ui::shell {
namespace {

namespace cm = castlemist::model;
namespace ex = castlemist::extract;
namespace rp = castlemist::ripper;

constexpr size_t kModelsKept = 12;
/// How many more models, the nearest first, a search for a skeleton's body looks at once
/// one fits. Reading all 2,965 listed ones takes 40 s in debug, and on the 2026-12 archive
/// it finds no better one for any of the 42 skeletons.
constexpr int kLookFurther = 64;
constexpr size_t kMinGeomBytes = 128;  ///< a bank's GEOM chunk is empty: 28 to 32 bytes (shell_anim.cpp)

std::string token_name(uint64_t tok) {
    std::string s = cm::labelName64(tok);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

std::string secs(float s) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f s", static_cast<double>(s));
    return b;
}

std::vector<std::string> joint_names(const ModelPreview& m) {
    std::vector<std::string> out;
    out.reserve(m.joints.size());
    for (const auto& j : m.joints) out.push_back(j.name);
    return out;
}

/// The share of @p some that is also in @p all, 0..1.
float share_of(const std::vector<std::string>& some, const std::vector<std::string>& all) {
    const std::unordered_set<std::string> x(some.begin(), some.end()), y(all.begin(), all.end());
    if (x.empty()) return 0.0f;
    size_t hit = 0;
    for (const std::string& n : x) hit += y.count(n);
    return static_cast<float>(hit) / static_cast<float>(x.size());
}

/// The ones of @p names that are in @p of.
std::vector<std::string> only(const std::vector<std::string>& names, const std::vector<std::string>& of) {
    const std::unordered_set<std::string> y(of.begin(), of.end());
    std::vector<std::string> out;
    for (const std::string& n : names)
        if (y.count(n)) out.push_back(n);
    return out;
}

/// Moves entry @p at of a newest-first list to its front.
template <class V>
void to_front(V& v, size_t at) {
    std::rotate(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(at), v.begin() + static_cast<std::ptrdiff_t>(at) + 1);
}

} // namespace

// ----------------------------------------------------------------- clips --

std::vector<EmotePart> emote_parts(uint64_t token, const cm::EmoteAnimation::Timing& t,
                                   const std::vector<uint64_t>& tokens, std::vector<std::string>* missing) {
    static const char* const kNames[3] = {"intro", "loop", "outro"};
    const uint32_t ms[3] = {t.intro, t.loop, t.outro};
    const int timed = (ms[0] > 0) + (ms[1] > 0) + (ms[2] > 0);
    const auto whole = [&](int clip) {
        EmotePart p;
        p.clip = clip;
        if (timed == 1 && ms[1]) p.kind = EmotePart::Loop;
        return std::vector<EmotePart>{p};
    };
    if ((token >> 60) != 0 && timed <= 1) {
        const auto it = std::find(tokens.begin(), tokens.end(), token);
        if (it != tokens.end()) return whole(static_cast<int>(it - tokens.begin()));
    }
    const rp::EmoteParts r = rp::resolve_emote_parts(token, t.intro, t.loop, t.outro, tokens);
    // The table's own clip holds the whole emote when the timed intro and loop have none.
    if (r.intro < 0 && r.loop < 0 && r.fallback >= 0 && !r.fallbackDuplicate && (r.outro < 0 || ms[0] || ms[1]))
        return whole(r.fallback);
    const int clips[3] = {r.intro, r.loop, r.outro};
    const double total = double(ms[0]) + double(ms[1]) + double(ms[2]);
    std::vector<EmotePart> out;
    double at = 0;
    for (int k = 0; k < 3; ++k) {
        if (clips[k] >= 0 && total > 0) {
            EmotePart p;
            p.kind = k;
            p.clip = clips[k];
            p.start = static_cast<float>(at / total);
            p.span = static_cast<float>(ms[k] / total);
            out.push_back(p);
        }
        at += ms[k];
    }
    if (missing && !out.empty())
        for (int k = 0; k < 3; ++k)
            if (ms[k] > 0 && clips[k] < 0) missing->push_back(kNames[k]);
    return out;
}

// ---------------------------------------------------------------- bodies --

namespace {
bool ends_with(const std::string& s, const char* tail) {
    const size_t n = std::strlen(tail);
    return s.size() > n && s.compare(s.size() - n, n, tail) == 0;
}
} // namespace

const castlemist::composite::CompositeRace* emote_body_race(const castlemist::composite::Composite& comp,
                                                            uint32_t skeletonFile) {
    if (!skeletonFile) return nullptr;
    const castlemist::composite::CompositeRace* other = nullptr;
    for (const castlemist::composite::CompositeRace& r : comp.races) {
        if (r.skeleton_file != skeletonFile || r.skin_styles.empty()) continue;
        if (!r.faces.empty() && (ends_with(r.name, "Male") || ends_with(r.name, "Female"))) return &r;
        if (!other || (other->faces.empty() && !r.faces.empty())) other = &r;
    }
    return other;
}

std::string emote_race_label(const std::string& race) {
    if (ends_with(race, "Female")) return race.substr(0, race.size() - 6) + " female";
    if (ends_with(race, "Male")) return race.substr(0, race.size() - 4) + " male";
    return race;
}

float emote_rig_coverage(const std::vector<std::string>& skeleton, const std::vector<std::string>& model) {
    return share_of(skeleton, model);
}

size_t emote_body_bytes(const ModelPreview& body) {
    size_t n = 0;
    for (const ModelTextureCPU& t : body.textures) n += t.rgba.size();
    for (const auto& c : body.cubeMaps) n += c.second.size();
    for (const ModelMeshCPU& m : body.meshes)
        n += m.vertices.size() * sizeof(m.vertices[0]) + m.indices.size() * sizeof(m.indices[0]);
    return n;
}

namespace {

class DatEmoteSource final : public EmoteSource {
public:
    DatEmoteSource(std::string path, std::shared_ptr<const nlohmann::json> tpl, std::vector<uint32_t> models)
        : path_(std::move(path)), tpl_(std::move(tpl)), emote_models_(std::move(models)) {}

    std::shared_ptr<const EmoteModel> model(uint32_t file) override {
        if (!ensure()) return nullptr;
        std::vector<uint8_t> bytes = read_(file);
        if (!castlemist::core::is_packfile(bytes, "MODL")) return nullptr;
        auto m = std::make_shared<EmoteModel>();
        m->file = file;
        for (const castlemist::core::PackfileChunk& c : castlemist::core::chunks(bytes))
            if (std::memcmp(c.name, "GEOM", 4) == 0 && c.size >= kMinGeomBytes) m->meshes = true;
        auto view = std::make_shared<ex::AnimFileView>(ex::read_anim_file(bytes, *tpl_, /*decode=*/false));
        if (!view->isModel) return nullptr;
        m->tokens.reserve(view->clips.size());
        for (const ex::AnimClipInfo& c : view->clips) {
            m->tokens.push_back(c.token);
            m->banks.push_back(c.bankFileId);
        }
        m->imports = view->imports;
        m->view = std::move(view);
        m->bytes = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
        return m;
    }
    std::shared_ptr<ModelPreview> build(const EmoteModel& m) override {
        return ensure() && m.bytes ? ex::build_anim_host(*m.bytes, dat_, *tpl_) : nullptr;
    }
    std::string race_of(uint32_t skeletonFile) override {
        if (!ensure()) return {};
        if (!comp_read_) {
            comp_ = rp::load_composite(dat_);
            comp_read_ = true;
        }
        const castlemist::composite::CompositeRace* r = comp_ ? emote_body_race(*comp_, skeletonFile) : nullptr;
        return r ? r->name : std::string();
    }
    std::shared_ptr<ModelPreview> race_body(const std::string& race) override {
        // assemble_character_model opens its own handle: nothing of this object but the
        // path is used, so it is safe beside the worker.
        castlemist::character::CharacterManifest who;  // nothing worn
        who.race = race;                               // race + gender make the Composite's name
        rp::AssemblyOptions opt;
        opt.weapons = rp::WeaponPlacement::None;
        opt.face_morphs = false;
        auto out = std::make_shared<ModelPreview>();
        const rp::AssemblyReport rep = rp::assemble_character_model(who, path_, *out, opt);
        return rep.ok && !out->meshes.empty() ? out : nullptr;
    }
    bool clip(const EmoteModel& m, int index, cm::AnimClip& out, std::string& error) override {
        if (!ensure() || !m.view || index < 0 || static_cast<size_t>(index) >= m.view->clips.size()) return false;
        const ex::AnimClipInfo& c = m.view->clips[static_cast<size_t>(index)];
        std::optional<ex::AnimClipLoad> l =
            ex::fetch_anim_clip(*m.bytes, *tpl_, read_, {c.token, c.ownIndex, c.bankFileId}, &error);
        if (!l) return false;
        out = std::move(l->clip);
        return true;
    }
    bool readable(uint32_t file) override { return ensure() && !read_(file).empty(); }
    std::vector<uint32_t> listed_models(uint32_t graphBase) override {
        std::vector<uint32_t> out = emote_models_;
        if (graphBase && ensure()) {
            const std::vector<uint8_t> anic = ex::anim_read_base(dat_, graphBase);
            if (!anic.empty()) {
                const ex::AnimGraphView graph = ex::read_anim_graph(anic, *tpl_);
                for (const cm::AnimMachineModelRef& r : graph.set.models) out.push_back(r.modelFileId);
            }
        }
        return out;
    }

private:
    bool ensure() {
        if (!opened_) {
            opened_ = true;
            try {
                load_dat_file(dat_, path_);
                read_ = [inner = ex::anim_file_reader(dat_)](uint32_t id) {
                    try {
                        return inner(id);
                    } catch (const std::exception&) {
                        return std::vector<uint8_t>();
                    }
                };
                ok_ = tpl_ != nullptr;
            } catch (const std::exception&) {
                ok_ = false;
            }
        }
        return ok_;
    }
    std::string path_;
    std::shared_ptr<const nlohmann::json> tpl_;
    std::vector<uint32_t> emote_models_;
    Gw2Dat dat_;
    ex::AnimReadFile read_;
    std::optional<castlemist::composite::Composite> comp_;
    bool comp_read_ = false, opened_ = false, ok_ = false;
};

} // namespace

std::shared_ptr<EmoteSource> emote_dat_source(const std::string& datPath, std::shared_ptr<const nlohmann::json> tpl,
                                              std::vector<uint32_t> emoteModels) {
    return std::make_shared<DatEmoteSource>(datPath, std::move(tpl), std::move(emoteModels));
}

// -------------------------------------------------------------- resolver --

float EmotePlay::seconds() const {
    float s = 0;
    for (const EmotePart& p : parts) s += p.play;
    return s;
}

EmoteResolver::EmoteResolver(std::shared_ptr<EmoteSource> source, RaceBody race_body, size_t body_cache)
    : source_(std::move(source)), race_body_(std::move(race_body)), body_cache_(body_cache) {
    if (!race_body_) race_body_ = [this](const std::string& race, const Cancelled&) { return source_->race_body(race); };
}

std::shared_ptr<const EmoteModel> EmoteResolver::model(uint32_t file) {
    for (size_t i = 0; i < models_.size(); ++i)
        if (models_[i]->file == file) {
            to_front(models_, i);
            return models_.front();
        }
    std::shared_ptr<const EmoteModel> m;
    try {
        m = source_->model(file);
    } catch (const std::exception&) {
    }
    if (!m) return nullptr;
    models_.insert(models_.begin(), m);
    if (models_.size() > kModelsKept) models_.pop_back();
    return m;
}

std::shared_ptr<const ModelPreview> EmoteResolver::body(const std::string& key,
                                                        const std::function<std::shared_ptr<ModelPreview>()>& make) {
    for (size_t i = 0; i < bodies_.size(); ++i)
        if (bodies_[i].first == key) {
            to_front(bodies_, i);
            return bodies_.front().second;
        }
    std::shared_ptr<ModelPreview> b;
    try {
        b = make();
    } catch (const std::exception&) {
    }
    if (!b) return nullptr;
    fit_model_bounds(*b);  // a composed body comes without bounds
    bodies_.insert(bodies_.begin(), {key, b});
    size_t bytes = 0;
    for (const auto& kept : bodies_) bytes += emote_body_bytes(*kept.second);
    while (bodies_.size() > 1 && bytes > body_cache_) {  // the newest stays, whatever its size
        bytes -= emote_body_bytes(*bodies_.back().second);
        bodies_.pop_back();
    }
    return b;
}

std::shared_ptr<const ModelPreview> EmoteResolver::body_of(const EmoteModel& m) {
    return body(std::to_string(m.file), [&] { return source_->build(m); });
}

EmoteResolver::Rig& EmoteResolver::rig(uint32_t file) {
    const auto known = rigs_.find(file);
    if (known != rigs_.end()) return known->second;
    Rig r;
    try {
        // Not through model(): a search reads a thousand files, the cache holds twelve.
        if (const std::shared_ptr<const EmoteModel> m = source_->model(file)) {
            r.meshes = m->meshes;
            r.imports = m->imports;
        }
    } catch (const std::exception&) {
    }
    return rigs_.emplace(file, std::move(r)).first->second;
}

/// The first animation file @p m takes clips from that does not read; 0 when all do.
uint32_t EmoteResolver::unread_bank(const EmoteModel& m, const Cancelled& cancelled) {
    for (uint32_t f : m.imports) {
        if (cancelled && cancelled()) return 0;
        auto known = readable_.find(f);
        if (known == readable_.end()) {
            bool ok = false;
            try {
                ok = source_->readable(f);
            } catch (const std::exception&) {
            }
            known = readable_.emplace(f, ok).first;
        }
        if (!known->second) return f;
    }
    return 0;
}

EmotePlay EmoteResolver::resolve(const EmoteAsk& ask, const Cancelled& cancelled, const Progress& progress, bool load) {
    EmotePlay out;
    const auto stale = [&] { return cancelled && cancelled(); };
    const auto say = [&](const std::string& s) {
        if (progress) progress(s);
    };
    const auto fail = [](EmoteWhy why, std::string message) {
        EmotePlay f;
        f.why = why;
        f.message = std::move(message);
        return f;
    };
    const auto dropped = [&] { return fail(EmoteWhy::Cancelled, ""); };
    const uint32_t file = ask.timing.modelFileId;
    const std::string id = std::to_string(file);
    const auto bank_failed = [&](uint32_t bank) {
        return fail(EmoteWhy::BankFailed,
                    "Animation file " + std::to_string(bank) + " could not be read, so there is nothing to play.");
    };

    if (stale()) return dropped();
    const std::shared_ptr<const EmoteModel> own = file ? model(file) : nullptr;
    const auto no_clip = [&] {
        // The clip may be in a file that did not read: then "no clip" would be a guess.
        if (const uint32_t bank = unread_bank(*own, cancelled)) return bank_failed(bank);
        if (stale()) return dropped();
        return fail(EmoteWhy::NoClip, "Model file " + id + " has no clip for this emote, so there is nothing to play.");
    };
    if (!own) return fail(EmoteWhy::NoFile, "Model file " + id + " could not be read, so there is no body to play this on.");
    std::vector<std::string> missing;
    std::vector<EmotePart> parts;
    if (!ask.body_only) parts = emote_parts(ask.token, ask.timing, own->tokens, &missing);
    const bool lacks_clip = !ask.body_only && parts.empty();
    std::shared_ptr<const EmoteModel> holder = own;  // the file the clips come from
    std::string race;
    const auto race_of = [&](uint32_t skeleton) {
        try {
            return source_->race_of(skeleton);
        } catch (const std::exception&) {
            return std::string();
        }
    };
    std::vector<std::string> bones;                  // a bare skeleton's

    if (own->meshes) {
        if (lacks_clip) return no_clip();
        out.body_file = file;
        out.label = "Model " + id;
        if (load) {
            say("Loading model " + id + "...");
            out.body = body_of(*own);
        }
    } else if (race = race_of(file); !race.empty()) {
        if (lacks_clip) return no_clip();
        out.body_file = file;
        out.race = race;
        out.label = emote_race_label(race);
        if (load) {
            say("Building the " + out.label + " body...");
            out.body = body("race " + race, [&] { return race_body_(race, cancelled); });
        }
    } else {
        // A bare skeleton: of the listed models that take clips from it, the one that has
        // the most of its bones, then the nearest file. When the skeleton file lacks the
        // clip, only a model that has the clip itself will do.
        say("Looking for a model that uses skeleton " + id + "...");
        if (const std::shared_ptr<const ModelPreview> bare = body_of(*own)) bones = joint_names(*bare);
        if (bones.empty())
            return fail(EmoteWhy::BodyFailed, "Skeleton file " + id + " could not be read, so there is no body to play this on.");
        if (!ask.body_only && listed_graph_ != ask.graph_base) {  // the graph is known only once the index is there
            try {
                listed_ = source_->listed_models(ask.graph_base);
            } catch (const std::exception&) {
                listed_.clear();
            }
            std::sort(listed_.begin(), listed_.end());
            listed_.erase(std::unique(listed_.begin(), listed_.end()), listed_.end());
            listed_graph_ = ask.graph_base;
        }
        std::vector<uint32_t> order = ask.body_only ? ask.body_models : listed_;
        const auto away = [file](uint32_t f) { return f > file ? f - file : file - f; };
        std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return away(a) < away(b); });
        const bool own_clip = !lacks_clip;
        std::shared_ptr<const EmoteModel> best;
        std::shared_ptr<ModelPreview> best_body;  // only the winner goes to the cache
        float best_covers = 0;
        bool any_user = false;
        int further = kLookFurther;
        for (uint32_t f : order) {
            if (stale()) return dropped();
            if (best && further-- == 0) break;
            if (f == file) continue;
            Rig& r = rig(f);
            if (!r.meshes || std::find(r.imports.begin(), r.imports.end(), file) == r.imports.end()) continue;
            any_user = true;
            std::shared_ptr<const EmoteModel> user;
            std::shared_ptr<ModelPreview> built;
            if (!r.built) {
                r.built = true;
                user = model(f);
                try {
                    if (user) built = source_->build(*user);
                } catch (const std::bad_alloc&) {
                    r.built = false;  // not the file's fault: another click tries it again
                } catch (const std::exception&) {
                }
                if (built && !built->meshes.empty()) r.joints = joint_names(*built);
            }
            const float covers = emote_rig_coverage(bones, r.joints);
            if (covers < kEmoteRigCoverage || covers <= best_covers) continue;
            if (!user) user = model(f);
            if (!user) continue;
            if (!own_clip) {
                std::vector<std::string> gone;
                std::vector<EmotePart> theirs = emote_parts(ask.token, ask.timing, user->tokens, &gone);
                if (theirs.empty()) continue;
                parts = std::move(theirs);
                missing = std::move(gone);
                holder = user;
            }
            best = std::move(user);
            best_body = std::move(built);
            best_covers = covers;
            if (covers >= 1.0f) break;  // none is better, and the rest are farther
        }
        if (!best) {
            if (!own_clip) return no_clip();
            return fail(EmoteWhy::NoBody, "File " + id + " is only a skeleton, and no model " +
                                              (any_user ? "has enough of its bones" : "that uses it was found") +
                                              ", so there is no body to play this on.");
        }
        out.body_file = best->file;
        out.label = "Model " + std::to_string(best->file);
        if (load) out.body = body(std::to_string(best->file), [&] { return best_body ? best_body : source_->build(*best); });
        out.note = "File " + id + " is only a skeleton. This model uses it.";
    }
    if (stale()) return dropped();
    for (size_t i = 0; i < parts.size(); ++i)
        out.clip_names += (i ? " + " : "") + token_name(holder->tokens[static_cast<size_t>(parts[i].clip)]);
    if (!load) {
        out.parts = std::move(parts);
        return out;
    }
    if (!out.body || out.body->meshes.empty())
        return fail(EmoteWhy::BodyFailed, "The body (" + out.label + ") did not load, so there is nothing to play this on.");
    if (ask.body_only) return out;

    say("Loading the clip...");
    const std::vector<std::string> joints = joint_names(*out.body);
    const cm::EmoteAnimation::Timing& t = ask.timing;
    const float ms[4] = {float(t.intro), float(t.loop), float(t.outro), float(t.intro) + float(t.loop) + float(t.outro)};
    std::vector<cm::AnimClip> clips;
    std::string error;
    float bar_s = 0, play_s = 0, loop_s = 0;
    for (EmotePart& p : parts) {
        cm::AnimClip c;
        const size_t at = static_cast<size_t>(p.clip);
        bool got = false;
        try {
            got = source_->clip(*holder, p.clip, c, error);
        } catch (const std::exception&) {
        }
        if (stale()) return dropped();
        if (!got) {
            const uint32_t bank = at < holder->banks.size() ? holder->banks[at] : 0;
            bool there = !bank;
            try {
                there = there || source_->readable(bank);
            } catch (const std::exception&) {
            }
            if (!there) return bank_failed(bank);
            break;
        }
        // Alone first: a clip that does not decode is left out, which would shift the rest.
        ModelPreview one;
        ex::set_preview_clips(one, {c});
        if (one.animClips.empty()) break;
        const castlemist::granny::Anim& a = one.animClips.front();
        if (!std::isfinite(a.duration) || a.duration < 0) break;
        std::vector<std::string> tracks;
        for (const auto& track : a.tracks) tracks.push_back(track.name);
        // A body found for the clip has to have the bones it moves: all but a few helpers
        // on a race's body; on a bare skeleton's, those the skeleton has (a clip may move
        // a few more: 149 tracks for the 147 bones of skeleton 17501). A model names its own clips itself,
        // and there the files differ both ways (77 of 155 tracks are bones of model 14211,
        // 200 of 445 bones of model 3800174 have a track): only strangers are turned away.
        const bool fits = !race.empty()    ? share_of(tracks, joints) >= 0.9f
                          : !bones.empty() ? share_of(only(tracks, bones), joints) >= kEmoteRigCoverage
                                           : std::max(share_of(tracks, joints), share_of(joints, tracks)) >= 0.5f;
        if (!fits)
            return fail(EmoteWhy::WrongRig, "The clip " + out.clip_names + " moves other bones than this body has (" +
                                                out.label + "), so it is not played.");
        p.clip = static_cast<int>(clips.size());
        p.seconds = static_cast<float>(a.duration);
        const float stored = ms[p.kind] / 1000.0f;
        // A loop goes round until its time is up; no clip is cut short of one round.
        // Times are stored in whole milliseconds, clips in frames: within a frame of a whole
        // number of rounds, it is that many, not a stutter at the end.
        // The game starts the emote's first clip at the start offset (gw2-proofs-movement.md).
        if (clips.empty() && t.startOffset / 1000.0f < p.seconds) p.from = t.startOffset / 1000.0f;
        p.play = p.seconds - p.from;
        if (p.kind == EmotePart::Loop && p.seconds > 0 && stored > p.seconds) {
            const float rounds = std::round(stored / p.seconds) * p.seconds;
            p.play = std::fabs(stored - rounds) <= 1.0f / 30 + 1e-3f ? rounds : stored;
        }
        if (p.play > p.seconds * 1.05f) loop_s = p.seconds;
        bar_s += stored;
        play_s += p.play;
        clips.push_back(std::move(c));
    }
    if (clips.size() != parts.size())
        return fail(EmoteWhy::ClipFailed,
                    "The clip " + out.clip_names + " could not be read, so there is nothing to play.");
    auto carrier = std::make_shared<ModelPreview>();
    carrier->joints = out.body->joints;  // the effect tracks bind to the body's joints
    ex::set_preview_clips(*carrier, clips);
    out.clips = std::move(carrier);
    out.parts = std::move(parts);
    const auto add = [&out](const std::string& s) { out.note += (out.note.empty() ? "" : " ") + s; };
    if (!missing.empty()) {
        std::string names;
        for (const std::string& n : missing) names += (names.empty() ? "" : " or ") + n;
        add("There is no " + names + " clip.");
    }
    if (loop_s > 0) add("The " + secs(loop_s) + " loop repeats to fill its time.");
    if (bar_s > 0 && std::fabs(bar_s - play_s) > 0.1f) add("The bar says " + secs(bar_s) + ", but this plays for " + secs(play_s) + ".");
    return out;
}

// ----------------------------------------------------------------- clock --

namespace {
float run_time(const EmotePart& p) { return std::isfinite(p.play) ? std::max(0.0f, p.play) : 0.0f; }
} // namespace

EmoteClock emote_advance(const std::vector<EmotePart>& parts, EmoteClock c, float dt, bool loop) {
    float all = 0;
    for (const EmotePart& p : parts) all += run_time(p);
    if (parts.empty() || all < 1e-4f) return {};  // a still pose
    if (!std::isfinite(c.time) || c.time < 0) c.time = 0;
    if (!std::isfinite(dt) || dt < 0) dt = 0;
    if (!c.playing) return c;
    c.part = std::clamp(c.part, 0, static_cast<int>(parts.size()) - 1);
    c.time += loop ? std::fmod(dt, all) : dt;
    for (;;) {
        const float length = run_time(parts[static_cast<size_t>(c.part)]);
        if (c.time < length) return c;
        const bool last = static_cast<size_t>(c.part) + 1 == parts.size();
        if (last && !loop) {
            c.time = length;
            c.playing = false;
            return c;
        }
        c.time -= length;
        c.part = last ? 0 : c.part + 1;
    }
}

float emote_clip_time(const EmotePart& p, float time) {
    if (!std::isfinite(time) || !std::isfinite(p.seconds) || p.seconds <= 0) return 0.0f;
    if (time <= 0) return p.from;
    const float at = time + p.from;
    if (at <= p.seconds) return at;
    if (p.kind != EmotePart::Loop) return p.seconds;
    const float t = std::fmod(at, p.seconds);
    // Stopped at the very end of the last round: its last frame, not the first.
    return time >= p.play && t < 1e-3f ? p.seconds : t;
}

float emote_bar_pos(const std::vector<EmotePart>& parts, const EmoteClock& c) {
    if (c.part < 0 || static_cast<size_t>(c.part) >= parts.size()) return 0.0f;
    const EmotePart& p = parts[static_cast<size_t>(c.part)];
    const float length = run_time(p);
    const float f = length > 0 && std::isfinite(c.time) ? std::clamp(c.time / length, 0.0f, 1.0f) : 0.0f;
    return std::clamp(p.start + p.span * f, 0.0f, 1.0f);
}

float emote_elapsed(const std::vector<EmotePart>& parts, const EmoteClock& c) {
    float s = c.time;
    for (int k = 0; k < c.part && static_cast<size_t>(k) < parts.size(); ++k) s += run_time(parts[static_cast<size_t>(k)]);
    return s;
}

bool emote_view_shown(const EmoteViewFacts& f) {
    return f.has_entry && f.emote_page && f.selected && f.has_body && !f.overlay && !f.minimized;
}
bool emote_view_left(const EmoteViewFacts& f) { return !f.has_entry || !f.emote_page; }

} // namespace castlemist::ui::shell
