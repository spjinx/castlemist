/// @file
/// @brief The animation viewer's reading of animation files and the anic graph
///        (castlemist/extract/anim_view.h).

#include "castlemist/extract/anim_view.h"

#include <algorithm>
#include <iterator>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <span>
#include <unordered_map>
#include <unordered_set>

#include <nlohmann/json.hpp>

#include "castlemist/core/packfile.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/granny_clips.hpp"

#include "internal.h"

namespace castlemist::extract {
namespace {

namespace cm = castlemist::model;

std::string hex64(uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%016llx", static_cast<unsigned long long>(v));
    return b;
}

/// A token as the engine prints it; its hex when it holds no letters.
std::string token_label(uint64_t tok) {
    std::string s = cm::labelName64(tok);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s.empty() ? hex64(tok) : s;
}

std::string fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

/// The value types by number, as the game's program names them.
const char* property_type_name(uint32_t type) {
    static const char* const names[] = {"bool", "float", "token64", "int", "string"};
    return type < std::size(names) ? names[type] : nullptr;
}

/// A property's value as text, by its type.
std::string property_value(const cm::AnimClipProperty& p) {
    std::string s;
    switch (p.type) {
    case 0:
        s = (p.val & 0xFFFFFFFFull) ? "on" : "off";
        break;
    case 3:
        s = std::to_string(static_cast<int32_t>(p.val & 0xFFFFFFFFull));
        break;
    case 1: {
        const uint32_t bits = static_cast<uint32_t>(p.val & 0xFFFFFFFFull);
        float f;
        std::memcpy(&f, &bits, 4);
        s = fmt("%g", f);
        break;
    }
    case 2:
        s = "\"" + token_label(p.val) + "\"";
        break;
    default:
        s = std::to_string(p.val);
        break;
    }
    const char* type = property_type_name(p.type);
    s += "  (" + (type ? std::string(type) : "type " + std::to_string(p.type)) + ", stored " + hex64(p.val) + ")";
    if (const std::string does = clip_property_text(p.id); !does.empty()) s += "  " + does;
    if (p.strFile) s += "  file " + std::to_string(p.strFile);
    return s;
}

void sort_events(std::vector<AnimEvent>& ev) {
    std::stable_sort(ev.begin(), ev.end(), [](const AnimEvent& a, const AnimEvent& b) { return a.time < b.time; });
}

void add_clip_events(const cm::AnimClip& clip, const cm::AnimClipExtras* x, AnimClipInfo& out) {
    if (x) {
        const size_t n = std::min(x->triggerTimes.size(), x->triggerTokens.size());
        for (size_t i = 0; i < n; ++i) {
            AnimEvent e;
            e.kind = AnimEventKind::Trigger;
            e.time = x->triggerTimes[i];
            e.token = x->triggerTokens[i];
            e.name = token_label(e.token);
            e.payload = "trigger " + hex64(e.token);
            out.events.push_back(std::move(e));
        }
        // An odd one out (never seen: the two arrays pair up in every clip read) is
        // still shown, as what it is.
        for (size_t i = n; i < x->triggerTimes.size(); ++i) {
            AnimEvent e;
            e.kind = AnimEventKind::Trigger;
            e.time = x->triggerTimes[i];
            e.name = "(no token)";
            e.payload = "a trigger time without a token";
            e.proven = false;
            out.events.push_back(std::move(e));
        }
        for (const cm::AnimClipProperty& p : x->properties) {
            AnimEvent e;
            e.kind = AnimEventKind::Property;
            e.time = p.time;
            e.token = p.id;
            e.name = token_label(p.id);
            e.payload = property_value(p);
            e.fileId = p.strFile;
            e.proven = property_type_name(p.type) && !clip_property_text(p.id).empty();
            out.events.push_back(std::move(e));
        }
    }
    for (const cm::AnimClip::VisTrack& t : clip.visTracks) {
        bool visible = true;  // castlemist's reading: visible at the start, each key toggles
        for (float k : t.keys) {
            visible = !visible;
            AnimEvent e;
            e.kind = AnimEventKind::Visibility;
            e.time = k;
            e.token = t.bone;
            e.name = token_label(t.bone);
            e.payload = std::string(visible ? "shows" : "hides") + " bone " + e.name;
            e.proven = false;
            out.events.push_back(std::move(e));
        }
    }
    sort_events(out.events);
}

/// The first clip of an animation-only file's bytes that carries a blob.
bool first_blob(const std::vector<uint8_t>& bytes, const nlohmann::json& tpl, cm::AnimClip& into) {
    if (bytes.empty()) return false;
    cm::Model full;
    try {
        full = cm::Extractor(bytes, tpl).extractEffects();
    } catch (const std::exception&) {
        return false;
    }
    for (cm::AnimClip& f : full.anim.clips) {
        if (f.rawGranny.empty()) continue;
        into.rawGranny = std::move(f.rawGranny);
        into.fixups = std::move(f.fixups);
        into.grannyFileOffset = f.grannyFileOffset;
        into.ptrSize = f.ptrSize;
        into.lodOnly = false;
        return true;
    }
    return false;
}

/// The full clip in place of an absent or reduced blob, as resolveAnimImports loads it.
void load_full(cm::AnimClip& c, const nlohmann::json& tpl, const AnimReadFile& read) {
    if (!c.lodFileId || (!c.rawGranny.empty() && !c.lodOnly) || !read) return;
    std::vector<uint8_t> bytes;
    try {
        bytes = read(c.lodFileId);
    } catch (const std::exception&) {
        return;
    }
    first_blob(bytes, tpl, c);
}

void set_error(std::string* error, const std::string& what) {
    if (error) *error = what;
}

} // namespace

AnimFileView read_anim_file(const std::vector<uint8_t>& modl, const nlohmann::json& tpl, bool decode) {
    AnimFileView out;
    if (!castlemist::core::is_packfile(modl, "MODL")) return out;
    cm::Model model;
    cm::AnimBankExtras extras;
    try {
        cm::Extractor ex(modl, tpl);
        model = decode ? ex.extract() : ex.extractEffects();
        extras = ex.parseAnimBankExtras();
    } catch (const std::exception&) {
        return out;
    }
    out.isModel = true;
    out.hasAnim = model.anim.present;
    out.hasBank = extras.hasBank;
    out.hasSkeleton = !model.skeleton.bones.empty();
    out.hasGeometry = decode ? !model.meshes.empty() : castlemist::core::has_chunk(modl, "GEOM");
    out.version = model.anim.present ? static_cast<int>(model.anim.chunkVersion) : -1;
    out.type = model.anim.typeKey;
    out.externalSkeleton = model.skeleton.externalRef;
    out.modelReference = model.anim.modelReference;
    out.soundScript = model.soundScript;
    out.compounds = std::move(extras.compounds);
    out.fallbacks = std::move(extras.fallbacks);
    for (const auto& b : model.skeleton.bones) out.joints.push_back(b.name);

    std::unordered_set<uint64_t> seen;
    for (size_t i = 0; i < model.anim.clips.size(); ++i) {
        const cm::AnimClip& c = model.anim.clips[i];
        // The extras list one entry per bank animation, in this order; an inline clip has none.
        const cm::AnimClipExtras* x = extras.hasBank && i < extras.clips.size() ? &extras.clips[i] : nullptr;
        AnimClipInfo info;
        info.token = c.token;
        info.ownIndex = static_cast<int>(i);
        info.fullFileId = c.lodFileId;
        info.moveSpeed = c.moveSpeed;
        if (x) {
            info.additive = x->isAdditive != 0;
            info.variantCount = x->variantCount;
        }
        if (decode && !c.rawGranny.empty()) {
            castlemist::granny::Anim a = castlemist::granny::decodeClip(c);
            if (a.valid) {
                info.decoded = true;
                info.reduced = c.lodOnly;
                info.grannyName = a.name;
                info.duration = a.duration;
                info.timeStep = a.timeStep;
                info.frames = a.timeStep > 1e-6f ? std::max(1, static_cast<int>(std::lround(a.duration / a.timeStep))) : 0;
                info.tracks = static_cast<int>(a.tracks.size());
                for (const auto& t : a.tracks) info.bones.push_back(t.name);
            } else if (a.status == castlemist::granny::Status::Malformed) {
                info.malformed = true;
                info.error = a.error;
                info.grannyName = a.name;
            }
        }
        info.name = c.token ? token_label(c.token) : info.grannyName;
        add_clip_events(c, x, info);
        if (c.token) seen.insert(c.token);
        out.clips.push_back(std::move(info));
    }
    out.ownClips = out.clips.size();

    // What the imports declare: a name and (from V25) a duration each. An earlier
    // bank shadows a later one's clip of the same name, as when they are loaded.
    for (const cm::AnimImport& imp : model.anim.imports) {
        out.imports.push_back(imp.fileId);
        for (const cm::AnimImportSequence& s : imp.sequences) {
            if (s.token && !seen.insert(s.token).second) continue;
            AnimClipInfo info;
            info.token = s.token;
            info.name = s.token ? token_label(s.token) : std::string();
            info.bankFileId = imp.fileId;
            info.duration = s.duration;
            out.clips.push_back(std::move(info));
        }
    }
    return out;
}

std::optional<AnimClipLoad> fetch_anim_clip(const std::vector<uint8_t>& modl, const nlohmann::json& tpl,
                                            const AnimReadFile& read, const AnimClipRequest& what, std::string* error) {
    cm::Model model;
    cm::AnimBankExtras extras;
    try {
        cm::Extractor ex(modl, tpl);
        model = ex.extractEffects();
        extras = ex.parseAnimBankExtras();
    } catch (const std::exception& e) {
        set_error(error, std::string("the file did not parse: ") + e.what());
        return std::nullopt;
    }
    // `x`: the bank's extras, the clip being its `index`-th animation.
    const auto finish = [&](cm::AnimClip c, const cm::AnimBankExtras& x, size_t index) -> std::optional<AnimClipLoad> {
        AnimClipInfo info;
        add_clip_events(c, x.hasBank && index < x.clips.size() ? &x.clips[index] : nullptr, info);
        load_full(c, tpl, read);
        if (c.rawGranny.empty()) {
            set_error(error, c.lodFileId ? "the clip's file " + std::to_string(c.lodFileId) + " holds no animation"
                                         : std::string("the clip holds no animation data"));
            return std::nullopt;
        }
        AnimClipLoad load;
        load.clip = std::move(c);
        load.events = std::move(info.events);
        return load;
    };
    // The three clips a name plays in a row; a bank may leave out the start or the end.
    const auto compound = [&](std::vector<cm::AnimClip>& clips, const cm::AnimBankExtras& x, uint32_t bank) -> std::optional<AnimClipLoad> {
        constexpr uint64_t kName = 0x0FFFFFFFFFFFFFFFull;
        if (!what.parts || !what.token) return std::nullopt;
        const auto it = std::find_if(x.compounds.begin(), x.compounds.end(),
                                     [&](const cm::AnimCompound& k) { return (k.token & kName) == (what.token & kName); });
        if (it == x.compounds.end()) return std::nullopt;
        std::vector<AnimClipLoad> found;
        const uint64_t names[3] = {it->start, it->loop, it->end};
        for (int part = 0; part < 3; ++part) {
            if (!names[part]) continue;
            for (size_t i = 0; i < clips.size(); ++i) {
                if (clips[i].token != names[part]) continue;
                clips[i].bankFileId = bank;
                if (auto load = finish(clips[i], x, i)) {
                    load->part = part;
                    found.push_back(std::move(*load));
                }
                break;
            }
        }
        if (found.empty()) return std::nullopt;
        AnimClipLoad out = std::move(found.front());
        out.next.assign(std::make_move_iterator(found.begin() + 1), std::make_move_iterator(found.end()));
        return out;
    };
    std::vector<cm::AnimClip>& own = model.anim.clips;
    if (what.ownIndex >= 0) {
        const size_t i = static_cast<size_t>(what.ownIndex);
        if (i >= own.size()) {
            set_error(error, "no clip " + std::to_string(what.ownIndex) + " in this file");
            return std::nullopt;
        }
        return finish(std::move(own[i]), extras, i);
    }
    if (what.token && !what.bankFileId)
        for (size_t i = 0; i < own.size(); ++i)
            if (own[i].token == what.token) return finish(std::move(own[i]), extras, i);
    if (!what.bankFileId)
        if (auto load = compound(own, extras, 0)) return load;

    // The imports: the named bank first, then the ones that declare the clip, then
    // the ones that declare nothing (<= V24 lists may be empty).
    std::vector<const cm::AnimImport*> order;
    for (const cm::AnimImport& imp : model.anim.imports)
        if (what.bankFileId && imp.fileId == what.bankFileId) order.push_back(&imp);
    for (const cm::AnimImport& imp : model.anim.imports) {
        if (what.bankFileId && imp.fileId == what.bankFileId) continue;
        const bool declares = std::any_of(imp.sequences.begin(), imp.sequences.end(),
                                          [&](const cm::AnimImportSequence& s) { return s.token == what.token; });
        if (declares) order.push_back(&imp);
    }
    for (const cm::AnimImport& imp : model.anim.imports)
        if (imp.sequences.empty() && !(what.bankFileId && imp.fileId == what.bankFileId)) order.push_back(&imp);
    if (!read) order.clear();
    for (const cm::AnimImport* imp : order) {
        std::vector<uint8_t> bytes;
        try {
            bytes = read(imp->fileId);
        } catch (const std::exception&) {
            continue;
        }
        if (bytes.empty()) continue;
        cm::Model bank;
        cm::AnimBankExtras bankExtras;
        try {
            cm::Extractor ex(bytes, tpl);
            bank = ex.extractEffects();
            bankExtras = ex.parseAnimBankExtras();
        } catch (const std::exception&) {
            continue;
        }
        for (size_t i = 0; i < bank.anim.clips.size(); ++i) {
            if (bank.anim.clips[i].token != what.token) continue;
            bank.anim.clips[i].bankFileId = imp->fileId;
            return finish(std::move(bank.anim.clips[i]), bankExtras, i);
        }
        if (auto load = compound(bank.anim.clips, bankExtras, imp->fileId)) return load;
    }
    // A named bank that is not among the imports (the entry itself is the bank).
    if (what.token && what.bankFileId)
        for (size_t i = 0; i < own.size(); ++i)
            if (own[i].token == what.token) return finish(std::move(own[i]), extras, i);
    set_error(error, "no clip named " + token_label(what.token) + " in this file or its imports");
    return std::nullopt;
}

AnimReadFile anim_file_reader(Gw2Dat& dat) {
    return [&dat](uint32_t fileId) { return load_modl_bytes_by_fileid(dat, fileId); };
}

std::vector<uint8_t> anim_read_base(Gw2Dat& dat, uint32_t baseId) {
    if (baseId == 0 || baseId - 1 >= dat.mft_data_list.size()) return {};
    const MftData& e = dat.mft_data_list[baseId - 1];
    try {
        std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, e);
        if (e.compression_flag != 0 && raw.size() < 12) return {};
        return castlemist::cmp::decode_entry(raw, e.compression_flag != 0);
    } catch (const std::exception&) {
        return {};
    }
}

std::shared_ptr<ModelPreview> build_anim_host(const std::vector<uint8_t>& modl, Gw2Dat& dat, const nlohmann::json& tpl) {
    ModelLoadOptions opts;
    opts.resolveAnimImports = false;
    opts.clothMeshes = true;
    std::shared_ptr<ModelPreview> host = build_model_preview(modl, dat, tpl, opts);
    if (host) set_preview_clips(*host, {});
    return host;
}

std::shared_ptr<ModelPreview> build_anim_model_full(const std::vector<uint8_t>& modl, Gw2Dat& dat, const nlohmann::json& tpl) {
    ModelLoadOptions opts;
    opts.clothMeshes = true;
    return build_model_preview(modl, dat, tpl, opts);
}

namespace {
std::atomic<bool> g_light_entries{false};
}
void set_animation_entries_light(bool on) { g_light_entries.store(on); }
bool animation_entries_light() { return g_light_entries.load(); }

AnimClipBatch fetch_anim_clips(const std::vector<uint8_t>& modl, const nlohmann::json& tpl, const AnimReadFile& read,
                               const std::vector<uint64_t>& tokens, const std::function<bool()>& stop) {
    struct Found {
        cm::AnimClip clip;
        bool additive = false;
    };
    std::unordered_map<uint64_t, Found> found;
    std::unordered_set<uint64_t> wanted(tokens.begin(), tokens.end());
    std::vector<uint64_t> order = tokens;
    AnimClipBatch out;
    std::vector<cm::AnimImport> imports;
    const auto stopped = [&] { return stop && stop(); };
    const auto take = [&](const std::vector<uint8_t>& bytes, uint32_t bank, bool first) {
        try {
            cm::Extractor ex(bytes, tpl);
            cm::Model model = ex.extractEffects();
            const cm::AnimBankExtras extras = ex.parseAnimBankExtras();
            if (first) imports = model.anim.imports;
            // A name can stand for a start, a loop and an end: those are wanted in its place.
            for (const cm::AnimCompound& k : extras.compounds) {
                if (!k.token || found.count(k.token) || !wanted.erase(k.token)) continue;
                out.compounds.push_back(k);
                for (const uint64_t part : {k.start, k.loop, k.end})
                    if (part && wanted.insert(part).second) order.push_back(part);
            }
            for (size_t i = 0; i < model.anim.clips.size() && !stopped(); ++i) {
                cm::AnimClip& c = model.anim.clips[i];
                if (!c.token || !wanted.count(c.token) || found.count(c.token)) continue;
                c.bankFileId = bank;
                load_full(c, tpl, read);
                if (c.rawGranny.empty()) continue;
                const bool additive = extras.hasBank && i < extras.clips.size() && extras.clips[i].isAdditive != 0;
                found.emplace(c.token, Found{std::move(c), additive});
            }
        } catch (const std::exception&) {
            // A bank that does not parse has none of them.
        }
    };
    take(modl, 0, true);
    for (const cm::AnimImport& imp : imports) {
        if (!read || stopped() || found.size() == wanted.size()) break;
        // An old bank's import declares nothing: it may have any of them.
        if (!imp.sequences.empty() && std::none_of(imp.sequences.begin(), imp.sequences.end(), [&](const cm::AnimImportSequence& s) {
                return wanted.count(s.token) && !found.count(s.token);
            }))
            continue;
        std::vector<uint8_t> bytes;
        try {
            bytes = read(imp.fileId);
        } catch (const std::exception&) {
        }
        if (!bytes.empty()) take(bytes, imp.fileId, false);
    }
    for (const uint64_t t : order) {
        const auto it = found.find(t);
        if (it == found.end()) continue;
        out.clips.push_back(std::move(it->second.clip));
        out.additive.push_back(it->second.additive ? 1 : 0);
        found.erase(it);
    }
    return out;
}

void set_preview_clips(ModelPreview& model, const std::vector<cm::AnimClip>& clips) {
    model.animationTokens.clear();
    model.animClips.clear();
    model.animClipBank.clear();
    model.animClipTokens.clear();
    model.animClipErrors.clear();
    model.animClipMoveSpeed.clear();
    model.clipFootDowns.clear();
    model.animClipVis.clear();
    model.animClipAims.clear();
    model.animClipConsts.clear();
    model.animClipUvs.clear();
    model.animClipEffectTracks.clear();
    append_decoded_clips(clips, model);
    std::unordered_map<uint64_t, int> joint;
    for (size_t j = 0; j < model.joints.size(); ++j) joint[cm::tokenizeBoneName(model.joints[j].name)] = static_cast<int>(j);
    for (auto& tracks : model.animClipEffectTracks)
        for (auto& t : tracks) {
            const auto it = t.bone ? joint.find(t.bone) : joint.end();
            t.boneJoint = it == joint.end() ? -1 : it->second;
        }
}

AnimFit clip_fit(const std::vector<std::string>& trackBones, const std::vector<std::string>& jointNames) {
    AnimFit f;
    f.tracks = static_cast<int>(trackBones.size());
    const std::unordered_set<std::string> joints(jointNames.begin(), jointNames.end());
    for (const std::string& b : trackBones)
        if (joints.count(b)) ++f.matched;
    return f;
}

std::vector<AnimEvent> sound_events(const cm::SoundScript& script, uint64_t clipToken) {
    std::vector<AnimEvent> out;
    if (!clipToken) return out;
    for (const cm::SoundTrigger& t : script.triggers) {
        if (t.name != clipToken) continue;
        for (const cm::SoundMarker& mk : t.markers) {
            AnimEvent e;
            e.kind = AnimEventKind::Sound;
            e.time = mk.time;
            e.token = mk.cue;
            e.name = token_label(mk.cue);
            const auto ms = std::find_if(script.sounds.begin(), script.sounds.end(),
                                         [&](const cm::MetaSound& m) { return m.name == mk.cue; });
            if (ms == script.sounds.end()) {
                e.payload = "cue " + e.name + " (no sound of that name in the script)";
            } else {
                e.payload = "sound " + e.name;
                if (ms->category) e.payload += ", category " + token_label(ms->category);
                if (!ms->files.empty()) {
                    e.fileId = ms->files.front().fileId;
                    e.payload += ms->files.size() == 1 ? ", file " : ", files ";
                    for (size_t i = 0; i < ms->files.size() && i < 4; ++i)
                        e.payload += (i ? ", " : "") + std::to_string(ms->files[i].fileId);
                    if (ms->files.size() > 4) e.payload += ", ...";
                }
            }
            if (mk.type) e.payload += "  (marker type " + std::to_string(mk.type) + ")";
            out.push_back(std::move(e));
        }
    }
    sort_events(out);
    return out;
}

AnimGraphView read_anim_graph(const std::vector<uint8_t>& anic, const nlohmann::json& tpl) {
    AnimGraphView out;
    if (!castlemist::core::is_packfile(anic, "anic")) return out;
    try {
        cm::Extractor ex(anic, tpl);
        out.set = ex.parseAnimMachines();
        out.extras = ex.parseAnimGraphExtras();
    } catch (const std::exception&) {
        return out;
    }
    out.ok = !out.set.machineType.empty();
    for (size_t i = 0; i < out.extras.sequences.size(); ++i) out.sequenceIndex.emplace(out.extras.sequences[i].sequence, i);
    return out;
}

float sequence_length(const cm::AnimSequenceData& data) {
    double ms = 0;
    for (const cm::AnimSequenceStep& s : data.steps) ms += s.hasMove && !s.hasAction ? s.moveDuration : s.actionDuration;
    return static_cast<float>(ms / 1000.0);
}

double sequence_clip_time(const cm::AnimSequenceData& data, double ms) {
    double at = 0, clip = 0, speed = 1;
    for (const cm::AnimSequenceStep& s : data.steps) {
        const double dur = s.hasMove && !s.hasAction ? s.moveDuration : s.actionDuration;
        speed = std::isfinite(s.animationSpeed) ? std::max(0.0f, s.animationSpeed) : 1.0f;
        if (ms <= at + dur) break;
        at += dur;
        clip += dur * speed;
    }
    return (clip + (ms - at) * speed) / 1000.0;  // past the last step the clip keeps its speed
}

namespace {
constexpr uint32_t kRepeatStarts = 0x10, kRepeatEnds = 0x20;
}

std::string sequence_flags_text(uint32_t flags) {
    if ((flags & kRepeatStarts) && (flags & kRepeatEnds)) return "this step repeats";
    if (flags & kRepeatStarts) return "the repeat starts here";
    if (flags & kRepeatEnds) return "the repeat ends after this step";
    return {};
}

bool sequence_flags_known(uint32_t flags) { return (flags & ~(kRepeatStarts | kRepeatEnds)) == 0; }

std::string sequence_trigger_text(uint32_t number) { return number == 0 ? "the cast ends" : ""; }

std::string clip_property_text(uint64_t id) {
    // The list in the game's program. A name's top bits number its copies (footikax 1..4).
    static const std::unordered_map<uint64_t, const char*> known = {
        {0x50b32ca0b4b521ull, "picks the aiming setup"},                // aimikpreset
        {0x11eca4ea36a5c1ull, "own detail levels for this clip"},       // animcustlod
        {0x18fa11ec6a5c1ull, "detail tolerance of far clips"},          // animlodtol
        {0x169a3de6ull, "feet reach for the ground"},                   // footik
        {0xc0569a3de6ull, "the way a knee hinges"},                     // footikax 1..4
        {0x29569a3de6ull, "a leg's end bone"},                          // footikee 1..4
        {0x855f23b92140d69ull, "picks the bone chain group"},           // ikchaingroup
        {0x42b04171569ull, "bones reach for their goals"},              // ikenabled
        {0x195c984d69ull, "the spine follows the tilt"},                // ikspinec, and its bones 1..3
        {0x51c54c9f4ull, "the body tilts with the ground"},             // torient
        {0x17351c54c9f4ull, "most tilt forward, degrees"},              // torientfw
        {0xb151c54c9f4ull, "most tilt back, degrees"},                  // torientbk
        {0x49d1c54c9f4ull, "most tilt sideways, degrees"},              // torientsd
        {0x28e28e45811ecull, "part of the detail kept far away"},       // lodpercent 1..2
    };
    const auto it = known.find(id & 0x0FFFFFFFFFFFFFFFull);
    return it == known.end() ? std::string() : it->second;
}

std::vector<AnimEvent> sequence_events_plain(const cm::AnimSequenceData& data) {
    std::vector<AnimEvent> out;
    double at = 0;
    for (size_t i = 0; i < data.steps.size(); ++i) {
        const cm::AnimSequenceStep& s = data.steps[i];
        const uint32_t dur = s.hasMove && !s.hasAction ? s.moveDuration : s.actionDuration;
        AnimEvent e;
        e.kind = AnimEventKind::Step;
        e.time = static_cast<float>(at / 1000.0);
        e.length = dur / 1000.0f;
        e.name = "step " + std::to_string(i + 1);
        e.payload = std::string(s.hasMove ? "move" : "action") + " " + std::to_string(dur) + " ms, speed " + fmt("%g", s.animationSpeed);
        if (s.flags) e.payload += ", flags " + std::to_string(s.flags);
        if (const std::string says = sequence_flags_text(s.flags); !says.empty()) e.payload += " (" + says + ")";
        if (s.hasMove) e.payload += ", velocity " + fmt("%g", s.velocity[0]) + ", " + fmt("%g", s.velocity[1]);
        e.proven = sequence_flags_known(s.flags);
        out.push_back(std::move(e));
        at += dur;
    }
    double charge = 0;
    for (size_t i = 0; i < data.chargeStages.size(); ++i) {
        const cm::AnimSequenceChargeStage& c = data.chargeStages[i];
        AnimEvent e;
        e.kind = AnimEventKind::ChargeStage;
        e.time = static_cast<float>(charge / 1000.0);
        e.length = c.duration / 1000.0f;
        e.name = "charge " + std::to_string(i + 1);
        e.payload = std::to_string(c.duration) + " ms, ends at charge level " + std::to_string(c.endingChargeLevel);
        e.proven = false;
        out.push_back(std::move(e));
        charge += c.duration;
    }
    for (const cm::AnimSequenceTrigger& t : data.triggers) {
        AnimEvent e;
        e.kind = AnimEventKind::SequenceTrigger;
        e.time = static_cast<float>(t.time / 1000.0);
        e.name = "trigger " + std::to_string(t.trigger);
        e.payload = "trigger number " + std::to_string(t.trigger) + " at " + std::to_string(t.time) + " ms, flags " +
                    std::to_string(t.flags);
        if (const std::string says = sequence_trigger_text(t.trigger); !says.empty()) e.payload += " (" + says + ")";
        else if (t.trigger >= 3 && t.trigger <= 5) e.payload += " (probably a hit)";
        e.proven = !sequence_trigger_text(t.trigger).empty();
        out.push_back(std::move(e));
    }
    sort_events(out);
    return out;
}

std::vector<AnimEvent> sequence_events(const cm::AnimSequenceData& data) {
    std::vector<AnimEvent> out = sequence_events_plain(data);
    for (AnimEvent& e : out) {
        const double from = e.time * 1000.0, to = (e.time + e.length) * 1000.0;
        const double clip = sequence_clip_time(data, from);
        if (e.length > 0) e.length = static_cast<float>(sequence_clip_time(data, to) - clip);
        e.time = static_cast<float>(clip);
    }
    sort_events(out);
    return out;
}

AnimHostMap build_anim_host_map(const std::vector<uint32_t>& modelFileIds, const nlohmann::json& tpl,
                                const AnimReadFile& read, const std::function<bool()>& cancelled) {
    AnimHostMap out;
    if (!read) return out;
    const auto add = [&](uint32_t file, uint32_t model) {
        if (!file || file == model) return;
        std::vector<uint32_t>& v = out.hosts[file];
        if (v.size() < 8 && std::find(v.begin(), v.end(), model) == v.end()) v.push_back(model);
    };
    const auto parse = [&](uint32_t fileId, cm::Model& into) {
        try {
            const std::vector<uint8_t> bytes = read(fileId);
            if (bytes.empty()) return false;
            into = cm::Extractor(bytes, tpl).extractEffects();
            return true;
        } catch (const std::exception&) {
            return false;
        }
    };
    // A bank is read once: the clip files it streams, for every model that imports it.
    std::unordered_map<uint32_t, std::vector<uint32_t>> bankClips;
    std::unordered_set<uint32_t> done;
    for (uint32_t modelId : modelFileIds) {
        if (cancelled && cancelled()) return out;
        if (!modelId || !done.insert(modelId).second) continue;
        cm::Model m;
        if (!parse(modelId, m)) continue;
        ++out.models;
        std::vector<uint64_t>& tokens = out.tokens[modelId];
        for (const cm::AnimClip& c : m.anim.clips)
            if (c.token) tokens.push_back(c.token);
        for (const cm::AnimImport& imp : m.anim.imports)
            for (const cm::AnimImportSequence& s : imp.sequences)
                if (s.token) tokens.push_back(s.token);
        std::sort(tokens.begin(), tokens.end());
        tokens.erase(std::unique(tokens.begin(), tokens.end()), tokens.end());
        tokens.shrink_to_fit();
        for (const cm::AnimClip& c : m.anim.clips) add(c.lodFileId, modelId);
        for (const cm::AnimImport& imp : m.anim.imports) {
            if (!imp.fileId) continue;
            add(imp.fileId, modelId);
            auto it = bankClips.find(imp.fileId);
            if (it == bankClips.end()) {
                if (cancelled && cancelled()) return out;
                std::vector<uint32_t> files;
                cm::Model bank;
                if (parse(imp.fileId, bank)) {
                    ++out.banks;
                    for (const cm::AnimClip& c : bank.anim.clips)
                        if (c.lodFileId) files.push_back(c.lodFileId);
                    out.clips += files.size();
                }
                it = bankClips.emplace(imp.fileId, std::move(files)).first;
            }
            for (uint32_t f : it->second) add(f, modelId);
        }
    }
    out.complete = true;
    return out;
}

} // namespace castlemist::extract
