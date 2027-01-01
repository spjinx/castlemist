/// @file
/// @brief Loads what a MoveRunner needs from the archive (castlemist/ripper/move_data.h).

#include "castlemist/ripper/move_data.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/clip_feet.h"
#include "castlemist/ripper/travel_figure.h"

#include "mount_marks.h"
#include "mount_package.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>

#include <nlohmann/json.hpp>

namespace castlemist::ripper {

namespace cm = castlemist::model;
namespace ex = castlemist::extract;
namespace nd = castlemist::cntc;

namespace {

// Content types (docs/research/gw2-proofs-movement.md).
constexpr uint32_t kTree = 101, kMount = 298, kMountSkin = 302;
constexpr uint32_t kSkinModel = 64;      // the skin's field with the model's file
constexpr uint32_t kMaxPacks = 256;
// A mount: its package, the number of its kind, the energy it gets back in a second.
constexpr uint32_t kMountPackage = 0x38, kMountKind = 0x60, kMountRefill = 0x88;
/// The movement package of each kind of mount, by the kind's number in the archive (from 0 on).
struct Kind {
    const char* package;
    castlemist::world::Ride ride;
};
using castlemist::world::Ride;
constexpr Kind kKinds[] = {{"+ILhx.3PxGi", Ride::Jackal},   {"nYWex.ojJEZ", Ride::Griffon}, {"EbrNG.NXW1T", Ride::Springer},
                           {"6Hmw8.azsxy", Ride::Skimmer},  {"L3J6E.lptuO", Ride::Raptor},  {"Tgce8.3wXI6", Ride::Beetle},
                           {"C3dJ5.faGGk", Ride::Warclaw},  {"soUQE.X7UEf", Ride::Skyscale}, {"UvQS8.p9wu/", Ride::Skiff},
                           {"tbPUM.jieLY", Ride::Turtle}};

}  // namespace

std::shared_ptr<const MoveLibrary> read_move_library(const ex::AnimReadFile& read, const std::function<bool()>& stop) {
    // An object by where it lies: its pack's place in file order, and its offset.
    using Place = PackPlace;
    MountPackages movement;
    MountMarks marks;
    std::map<Place, std::vector<Place>> mount_refs;
    struct Mount {
        Place package;
        uint32_t kind;
        float refill;
    };
    std::vector<Mount> mounts;
    std::vector<std::pair<uint32_t, Place>> skins;   // a file reference's number, the mount
    std::vector<uint32_t> file_refs;
    uint32_t anchor = 0;    // external refs count from the pack with the file table
    auto out = std::make_shared<MoveLibrary>();

    struct Waiting {   // a step of a tree and the modifier it waits for, which another pack may hold
        std::shared_ptr<BlendTree> tree;
        size_t node;
        Place modifier;
    };
    std::vector<Waiting> waiting;

    uint32_t packs = 0;
    for (; packs < kMaxPacks; ++packs) {
        if (stop && stop()) return nullptr;
        const uint32_t file = castlemist::cschema::CONTENT_ROOT_FILE_ID + packs;
        const std::vector<uint8_t> bytes = read(file);
        const std::optional<nd::Pack> pack = bytes.empty() ? std::nullopt : nd::parse_pack(bytes, 0, file);
        if (!pack) break;
        if (file_refs.empty() && !pack->file_refs.empty()) {
            file_refs = pack->file_refs;
            anchor = packs;
        }
        const std::span<const uint8_t> content(pack->content);
        const auto target = [&](const nd::Ref& r) -> Place {
            return {r.external ? anchor + r.target_file_index : packs, r.target_offset};
        };
        for (const nd::Object& o : pack->objects) {
            const Place at{packs, o.begin};
            movement.keep(*pack, packs, o, target);
            marks.keep(*pack, packs, o, target);
            if (o.type == kTree) {
                if (auto t = read_blend_tree(content, o.begin, o.end, o.code_name)) {
                    auto tree = std::make_shared<BlendTree>(std::move(*t));
                    for (size_t k = 0; k < tree->nodes.size(); ++k) {
                        const TreeNode& n = tree->nodes[k];
                        if (n.kind != 16 && n.kind != 17 && n.kind != 23) continue;
                        for (const nd::Ref& r : o.refs)
                            if (r.target_offset == n.tag) {
                                waiting.push_back({tree, k, target(r)});
                                break;
                            }
                    }
                    out->trees.push_back(std::move(tree));
                } else ++out->unread;
            } else if (o.type == kMount) {
                std::vector<Place>& refs = mount_refs[at];
                for (const nd::Ref& r : o.refs) refs.push_back(target(r));
                for (const nd::Ref& r : o.refs) {
                    if (r.field != kMountPackage || o.end - o.begin < kMountRefill + 4) continue;
                    Mount m{target(r), 0, 0.0f};
                    std::memcpy(&m.kind, content.data() + o.begin + kMountKind, 4);
                    std::memcpy(&m.refill, content.data() + o.begin + kMountRefill, 4);
                    mounts.push_back(m);
                }
            } else if (o.type == kMountSkin) {
                for (const auto& [field, index] : o.files)
                    if (field == kSkinModel)
                        for (const nd::Ref& r : o.refs) skins.push_back({index, target(r)});
            }
        }
    }
    if (!packs) return nullptr;
    for (const Waiting& w : waiting) w.tree->nodes[w.node].modifier = movement.modifier_name(w.modifier);

    std::map<Place, std::shared_ptr<const castlemist::world::MountPackage>> packages;
    for (const Place& at : movement.packages()) {
        if (auto p = movement.read(at)) packages[at] = std::make_shared<const castlemist::world::MountPackage>(std::move(*p));
        else ++out->unreadPackages;
    }
    auto travel = std::make_shared<castlemist::world::TravelKit>();
    travel->modifiers = movement.all_modifiers();
    for (const Mount& m : mounts) {
        const auto p = packages.find(m.package);
        if (p == packages.end() || m.kind >= std::size(kKinds) || p->second->name != kKinds[m.kind].package) continue;
        castlemist::world::MountKit& kit = travel->mounts[static_cast<size_t>(kKinds[m.kind].ride)];
        kit.package = p->second;
        // A sum of no energy a second, as the turtle has it, means it is not written down.
        if (std::isfinite(m.refill) && m.refill > 0.0f && m.refill < 1000.0f) kit.refill = m.refill;
    }
    out->travel = std::move(travel);
    out->marks = marks.all(file_refs);
    for (const auto& [index, mount] : skins) {
        const uint32_t model = index < file_refs.size() ? file_refs[index] : 0;
        const auto refs = mount_refs.find(mount);
        if (!model || refs == mount_refs.end()) continue;
        for (const Place& r : refs->second) {
            const auto p = packages.find(r);
            if (p != packages.end()) out->packages.emplace(model, p->second);
        }
    }
    return out;
}

int machine_of_model(const ex::AnimGraphView& graph, uint32_t model_file, uint32_t rig_file) {
    for (const uint32_t file : {model_file, rig_file})
        for (const cm::AnimMachineModelRef& m : graph.set.models)
            if (file && m.modelFileId == file && m.machineIndex < graph.set.machines.size()) return static_cast<int>(m.machineIndex);
    return -1;
}

MoveModel load_move_model(uint32_t model_file, const ex::AnimGraphView& graph,
                          const std::function<std::shared_ptr<const MoveLibrary>()>& library, const nlohmann::json& tpl,
                          const ex::AnimReadFile& read, const std::function<bool()>& stop, char stance,
                          std::optional<castlemist::world::Ride> travels) {
    MoveModel out;
    const auto fail = [&out](const char* why) {
        MoveModel none;
        none.machine = out.machine;
        none.error = why;
        return none;
    };
    const std::vector<uint8_t> model = read(model_file);
    if (model.empty()) return fail("The model's file could not be read.");
    const ex::AnimFileView view = ex::read_anim_file(model, tpl, false);
    out.machine = machine_of_model(graph, model_file, view.externalSkeleton);
    // The list has only some skins of each mount: for the jackal not even the first. The others are put on the same
    // mount, so they move as one of the list does.
    constexpr uint32_t kListed[castlemist::world::kRides] = {0, 1749836, 1750673, 1750290, 1749707, 1818803, 1996517, 2109104, 2135476, 2563852, 2577407};
    if (out.machine < 0 && travels && *travels != castlemist::world::Ride::Foot)
        out.machine = machine_of_model(graph, kListed[static_cast<size_t>(*travels)], 0);
    if (out.machine < 0) return fail("The game has no movement for this model.");

    MoveSetup& s = out.setup;
    s.machine = std::make_shared<const cm::AnimMachine>(graph.set.machines[static_cast<size_t>(out.machine)]);
    s.fallbacks = graph.extras.fallbacks;
    out.mount = is_mount_machine(*s.machine);
    out.player = is_player_machine(*s.machine);
    if (!out.mount && !find_state(*s.machine, "Ground Idle")) return fail("This model has no ground movement.");

    std::set<std::array<uint8_t, 16>> named;
    const auto trees_of = [&named](const std::vector<cm::AnimMachineAction>& actions) {
        for (const cm::AnimMachineAction& a : actions)
            if (a.kind == cm::AnimMachineAction::PlayBlendTree) {
                std::array<uint8_t, 16> id;
                std::memcpy(id.data(), a.blendTree, id.size());
                named.insert(id);
            }
    };
    for (const cm::AnimMachineState& st : s.machine->states) {
        trees_of(st.actions);
        for (const cm::AnimMachineTransition& t : st.transitions) trees_of(t.actions);
    }
    if (!named.empty()) {
        const std::shared_ptr<const MoveLibrary> lib = library ? library() : nullptr;
        if (!lib) return fail("The blend trees could not be read.");
        for (const auto& t : lib->trees)
            if (named.count(t->id)) s.trees.push_back(t);
        if (out.mount) {
            const auto own = lib->packages.find(model_file);
            if (own != lib->packages.end()) s.mount = own->second;
            else
                for (const cm::AnimMachineModelRef& m : graph.set.models) {
                    const auto other = m.machineIndex == static_cast<uint32_t>(out.machine) ? lib->packages.find(m.modelFileId)
                                                                                            : lib->packages.end();
                    if (other == lib->packages.end()) continue;
                    s.mount = other->second;
                    out.settings_of = m.modelFileId;
                    break;
                }
            if (!s.mount) return fail("The game's speed values for this mount were not found.");
            // Its own list, else that of one that moves as it does.
            const auto list_of = [&](const cm::AnimMachineModelRef& m) {
                std::array<uint8_t, 16> id;
                std::memcpy(id.data(), m.listeners, id.size());
                const auto it = lib->marks.find(id);
                return it == lib->marks.end() ? nullptr : it->second;
            };
            const uint32_t listed = travels ? kListed[static_cast<size_t>(*travels)] : 0;
            for (const uint32_t file : {model_file, view.externalSkeleton, listed})
                for (const cm::AnimMachineModelRef& m : graph.set.models)
                    if (!out.marks && file && m.modelFileId == file) out.marks = list_of(m);
            for (const cm::AnimMachineModelRef& m : graph.set.models)
                if (!out.marks && m.machineIndex == static_cast<uint32_t>(out.machine)) out.marks = list_of(m);
            s.numbers = castlemist::world::mount_numbers(s.mount);
        }
    }

    // The clips a file can play: the model's own list, and its rig file's when it has another.
    std::vector<std::pair<std::vector<uint8_t>, std::vector<uint64_t>>> sources;
    std::vector<uint64_t> plain;   // without the names that are clips in a row: the export has only their parts
    const auto source = [&sources, &plain](std::vector<uint8_t> bytes, const ex::AnimFileView& v) {
        std::vector<uint64_t> tokens;
        for (const ex::AnimClipInfo& c : v.clips)
            if (c.token) tokens.push_back(c.token);
        plain.insert(plain.end(), tokens.begin(), tokens.end());
        for (const cm::AnimCompound& k : v.compounds)
            if (k.token && std::find(tokens.begin(), tokens.end(), k.token) == tokens.end()) tokens.push_back(k.token);
        sources.push_back({std::move(bytes), std::move(tokens)});
    };
    source(model, view);
    if (view.externalSkeleton) {
        std::vector<uint8_t> rig = read(view.externalSkeleton);
        if (!rig.empty()) {
            const ex::AnimFileView v = ex::read_anim_file(rig, tpl, false);
            source(std::move(rig), v);
        }
    }
    MoveSetup names;   // every clip there is, by name alone: what the states pick from
    names.fallbacks = s.fallbacks;
    for (const auto& src : sources)
        for (const uint64_t t : src.second) {
            MoveClip c;
            c.token = t;
            names.clips.push_back(std::move(c));
        }

    if (travels) {
        cm::AnimMachine more = *s.machine;
        std::vector<uint64_t> have;
        for (const MoveClip& c : names.clips) have.push_back(c.token);
        add_own_moves(more, *travels, have);
        s.machine = std::make_shared<const cm::AnimMachine>(std::move(more));
    }

    // A creature that carries a weapon has no unarmed clips: the letter its idle is found with.
    const cm::AnimMachineState* idle = find_state(*s.machine, "Ground Idle");
    uint64_t idle_name = 0;
    if (idle)
        for (const cm::AnimMachineAction& a : idle->actions)
            if (a.kind == cm::AnimMachineAction::PlayAnimation) idle_name = a.sequence;
    if (!out.mount && idle_name) {
        std::string letters = "u";
        for (char c = 'a'; c <= 'z'; ++c)
            if (c != 'u') letters += c;
        for (const char c : letters) {
            names.stance = c;
            if (move_clip(names, idle_name, true) >= 0) break;
            names.stance = 'u';
        }
    }
    AnimatorPlan plan;   // the Unity export's, of the ground tree
    if (!out.mount) {
        out.stances = ground_tree_stances(*s.machine, plain);
        if (std::find(out.stances.begin(), out.stances.end(), stance) != out.stances.end()) names.stance = stance;
        plan = plan_animator(*s.machine, plain, names.stance, is_ground_tree_state, s.fallbacks);
    }
    s.stance = names.stance;

    std::vector<uint64_t> tokens;
    for (const uint64_t sequence : move_sequences(*s.machine, s.trees, s.stance, travels.has_value()))
        for (const bool loops : {true, false}) {
            const int at = move_clip(names, sequence, loops);
            const uint64_t t = at >= 0 ? names.clips[static_cast<size_t>(at)].token : 0;
            if (t && std::find(tokens.begin(), tokens.end(), t) == tokens.end()) tokens.push_back(t);
        }
    for (const AnimatorState& st : plan.states)
        if (st.clip >= 0 && std::find(tokens.begin(), tokens.end(), plain[static_cast<size_t>(st.clip)]) == tokens.end())
            tokens.push_back(plain[static_cast<size_t>(st.clip)]);
    if (tokens.empty()) return fail("This model has none of the clips its movement asks for.");

    auto clips = std::make_shared<std::vector<castlemist::granny::Anim>>();
    auto parts = std::make_shared<std::vector<ex::ClipVisTracks>>();
    std::set<uint64_t> have;
    for (const auto& src : sources) {
        std::vector<uint64_t> want;
        for (const uint64_t t : tokens)
            if (!have.count(t) && std::find(src.second.begin(), src.second.end(), t) != src.second.end()) want.push_back(t);
        if (want.empty()) continue;
        const ex::AnimClipBatch got = ex::fetch_anim_clips(src.first, tpl, read, want, stop);
        const size_t first = s.clips.size();
        for (size_t i = 0; i < got.clips.size(); ++i) {
            if (stop && stop()) return fail("Stopped.");
            ModelPreview one;
            ex::set_preview_clips(one, {got.clips[i]});
            if (one.animClips.empty() || !have.insert(got.clips[i].token).second) continue;
            std::string name = cm::labelName64(got.clips[i].token);
            while (!name.empty() && name.back() == ' ') name.pop_back();
            if (const uint64_t part = got.clips[i].token >> 60) {
                name.resize(std::min(name.size(), name.find_last_not_of("0123456789 ") + 1));
                name += part == 4 ? " (start)" : part == 8 ? " (loop)" : part == 12 ? " (end)" : " (" + std::to_string(part) + ")";
            }
            MoveClip c;
            c.token = got.clips[i].token;
            c.name = std::move(name);
            c.duration = one.animClips.front().duration;
            c.speed = got.clips[i].moveSpeed;
            c.additive = got.additive[i] != 0;
            s.clips.push_back(std::move(c));
            clips->push_back(std::move(one.animClips.front()));
            parts->push_back(std::move(one.animClipVis.front()));
        }
        for (const cm::AnimCompound& k : got.compounds) {
            const auto part = [&](uint64_t t) {
                for (size_t i = first; t && i < s.clips.size(); ++i)
                    if (s.clips[i].token == t) return static_cast<int>(i);
                return -1;
            };
            MoveClip c;
            c.token = k.token;
            c.name = cm::labelName64(k.token);
            c.start = part(k.start);
            c.loop = part(k.loop);
            c.end = part(k.end);
            if (!c.parts() || !have.insert(k.token).second) continue;
            for (const int p : {c.start, c.loop, c.end})
                if (p >= 0) c.duration += s.clips[static_cast<size_t>(p)].duration;
            for (const int p : {c.loop, c.start})
                if (p >= 0) c.speed = std::max(c.speed, s.clips[static_cast<size_t>(p)].speed);
            s.clips.push_back(std::move(c));
            clips->push_back({});   // keeps the lists side by side; nothing plays it
            parts->push_back({});
        }
    }
    if (s.clips.empty()) return fail("The clips of this model could not be read.");
    out.clips = std::move(clips);
    out.clip_parts = std::move(parts);

    // The tree by the places of the clips that were read. One that could not be read is not in it.
    std::vector<int> read_as(plain.size(), -1);
    std::vector<float> speeds(plain.size(), 0.0f), feet(plain.size(), 0.0f);
    std::optional<cm::Skeleton> rig;   // read when a clip holds no speed
    for (AnimatorState& st : plan.states) {
        if (st.clip < 0) continue;
        const size_t at = static_cast<size_t>(st.clip);
        for (size_t i = 0; i < s.clips.size() && read_as[at] < 0; ++i)
            if (s.clips[i].token == plain[at] && !s.clips[i].parts()) read_as[at] = static_cast<int>(i);
        if (read_as[at] < 0) st.clip = -1;
        else speeds[at] = s.clips[static_cast<size_t>(read_as[at])].speed;
        if (st.clip < 0 || speeds[at] > 0.0f || feet[at] > 0.0f || st.name == "Ground Idle" || st.name == "Ground Alert") continue;
        if (!rig) rig = rig_of(model, tpl, read);
        feet[at] = feet_speed(pose_bones(*rig), (*out.clips)[static_cast<size_t>(read_as[at])]);
    }
    out.ground = ground_tree(plan, speeds, feet);
    for (MovePlace& p : out.ground.places) p.clip = read_as[static_cast<size_t>(p.clip)];

    if (!out.mount && !out.player) {
        // A creature's limits come from its own speeds, which the model does not store. Its walk
        // and run clips were made for them.
        const auto speed = [&s](const char* state) {
            const cm::AnimMachineState* st = find_state(*s.machine, state);
            for (size_t i = 0; st && i < st->actions.size(); ++i) {
                if (st->actions[i].kind != cm::AnimMachineAction::PlayAnimation) continue;
                const int at = move_clip(s, st->actions[i].sequence, true);
                if (at >= 0) return s.clips[static_cast<size_t>(at)].speed;
            }
            return 0.0f;
        };
        const float walk = speed("Ground Walk Forward"), run = speed("Ground Run Forward");
        out.own_gaits = walk > 0.0f && run > 0.0f;
        if (out.own_gaits) s.gaits = creature_gaits(walk, run);
    }
    return out;
}

}  // namespace castlemist::ripper
