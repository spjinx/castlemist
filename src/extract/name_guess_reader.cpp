/// @file
/// @brief The bounded MODL reader behind name guesses (name_guess.h): mesh and
///        material names, stored mesh bounds and skeleton traits (a rig's body, a
///        model's weapon attach points), and nothing else.
///
/// The list asks for a guess whenever a model row scrolls into view, so this reads
/// archive entries nobody chose to open. It therefore does not run the model
/// extractor (castlemist::model::Extractor), which decodes vertices, tangent frames,
/// cloth, animation and effects with reads that are not all checked (a follow-up
/// item of review R23). This reader walks the struct template like the extractor
/// does, but only to the fields a guess uses, and every read is checked against the
/// data, every array span is checked before it is walked, and the whole walk has a
/// work budget (GuessReadLimits).
///
/// The fields mirror the extractor's (parseGeometry, parseMesh, parseSkeleton,
/// decodeFilenameAt), so on well-formed data both give the same clues; the
/// real-data suite checks that on a sample of retail models.

#include "castlemist/extract/name_guess.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/model_materials.h"
#include "castlemist/extract/model_similar.h"

#include "castlemist/core/packfile.h"
#include "castlemist/db/catalog_facts.h"
#include "castlemist/db/index_builder.h"
#include "castlemist/format/collision_manifest.h"
#include "castlemist/format/font_files.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2_audio.hpp"  // parseAsnd
#include "castlemist/native/gw2model_types.hpp"  // labelName64

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <nlohmann/json.hpp>

namespace castlemist::extract {

namespace {

using json = nlohmann::json;

// Thrown inside the reader to end the walk with a status.
struct Stop {
    GuessRead why;
};

class GuessReader {
public:
    GuessReader(std::span<const uint8_t> data, const json& tpl, const GuessReadLimits& limits)
        : d_(data.data()), n_(data.size()), tpl_(tpl), lim_(limits) {}

    // The packfile header and the chunk table of a @p container packfile. Throws Stop.
    void open(const char* container = "MODL") {
        if (n_ < 12 || d_[0] != 'P' || d_[1] != 'F') throw Stop{GuessRead::NotModel};
        if (std::memcmp(d_ + 8, container, 4) != 0) throw Stop{GuessRead::NotModel};
        const auto types = tpl_.find("types");
        if (types == tpl_.end() || !types->is_object()) throw Stop{GuessRead::Unsupported};
        types_ = &*types;
        ptr_ = (u16(2) & 4) ? 8 : 4;
        container_ = container;
        const size_t header = u16(6);
        if (header < 12 || header > n_) throw Stop{GuessRead::Malformed};
        size_t pos = header;
        for (uint32_t i = 0; fits(pos, 16); ++i) {
            if (i >= lim_.max_chunks) throw Stop{GuessRead::OverBudget};
            Chunk c;
            std::memcpy(c.fourcc, d_ + pos, 4);
            const uint64_t size = u32(pos + 4);
            c.version = u16(pos + 8);
            const size_t hdr = u16(pos + 10);
            const uint64_t next = static_cast<uint64_t>(pos) + 8 + size;
            // A chunk that runs past the data: the stream is truncated.
            if (next > n_ || hdr < 12 || hdr > 8 + size) throw Stop{GuessRead::Malformed};
            c.data = pos + hdr;
            c.end = static_cast<size_t>(next);
            chunks_.push_back(c);
            pos = static_cast<size_t>(next);
        }
    }

    // GEOM meshes -> labels and bounds; SKEL -> bone count or rig reference.
    void read_clues(NameClues& out) {
        out = {};
        float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
        bool any = false;
        uint32_t kept = 0;
        if (const Chunk* g = find("GEOM")) {
            const std::string root = chunk_type(*g);
            const Field* meshes = root.empty() ? nullptr : field(root, "meshes");
            if (meshes) {
                const std::string mesh_type = element_struct(*meshes->def);
                if (mesh_type.empty()) throw Stop{GuessRead::Unsupported};
                const uint32_t count = u32(g->data + meshes->offset);
                if (count > lim_.max_meshes) throw Stop{GuessRead::OverBudget};
                const size_t base = follow(g->data + meshes->offset + 4);
                if (base && count) {
                    need(base, static_cast<uint64_t>(count) * ptr_);  // the pointer array, before walking it
                    for (uint32_t i = 0; i < count; ++i) {
                        MeshInfo m;
                        // A mesh that points outside the data is skipped, as the
                        // extractor skips a mesh it cannot parse; the budget still counts.
                        try {
                            if (!read_mesh(mesh_type, base + static_cast<size_t>(i) * ptr_, m)) continue;
                        } catch (const Stop& stop) {
                            if (stop.why != GuessRead::Malformed) throw;
                            continue;
                        }
                        ++kept;
                        out.mesh_names.push_back(std::move(m.mesh_name));
                        out.material_names.push_back(std::move(m.material_name));
                        if (m.vertex_count == 0) continue;
                        for (int k = 0; k < 3; ++k) {
                            lo[k] = any ? std::min(lo[k], m.min[k]) : m.min[k];
                            hi[k] = any ? std::max(hi[k], m.max[k]) : m.max[k];
                        }
                        any = true;
                    }
                }
            }
        }
        if (kept == 0) throw Stop{GuessRead::NoMeshes};
        out.shape.known = true;
        out.shape.meshes = kept;
        if (any)
            for (int k = 0; k < 3; ++k) out.shape.size[k] = hi[k] - lo[k];
        // The skeleton is optional, as in the extractor: a malformed one is no skeleton.
        Skeleton s;
        try {
            read_skeleton(s, false);
        } catch (const Stop& stop) {
            if (stop.why != GuessRead::Malformed) throw;
        }
        out.shape.external_rig = s.external_ref;
        out.shape.inline_bones = s.external_ref ? 0 : s.bone_count;
        // The skeleton's own attach points -> the weapon trait. Read after the bone
        // count, so a model whose names run past the data or the work budget keeps
        // the clues above, as before names were read, and only loses the trait. So
        // does one whose names were not all read whole (more bones than the cap, a
        // name with no NUL before the end of the data or within the 256 bytes the
        // extractor reads): the unread bytes could hold the Holster point that vetoes
        // the trait (review W1 M2, W1b).
        if (out.shape.inline_bones) {
            Skeleton named;
            try {
                read_skeleton(named, true, kWholeNameCap);
                if (named.all_names) out.shape.weapon_trait = weapon_trait_from_points(named.bone_names);
            } catch (const Stop& stop) {
                if (stop.why != GuessRead::Malformed && stop.why != GuessRead::OverBudget) throw;
            }
        }
    }

    // SKEL bone names -> the rig trait.
    void read_rig(std::string& trait) {
        Skeleton s;
        read_skeleton(s, true, 64);
        trait = rig_trait_from_bones(s.bone_names);
    }

    // The texture fileIds the materials of permutation 0 list, as the extractor's
    // parseMaterials reads them (MODL permutations[0].materials[i]->textures[j].filename).
    // No MODL chunk, an absent field or an empty array: none. A chunk the template cannot
    // name, or a nonempty array whose struct it does not define: Unsupported (review R25
    // L2: never Ok with none). A nonempty array with a null pointer, or a root field
    // past its chunk: Malformed. More distinct textures than max_clue_textures:
    // OverBudget, as soon as they are seen (M4).
    // @p materials (optional) gets each material that names a shader (model_materials.h).
    void read_textures(std::set<uint32_t>& out, std::vector<ModelMaterial>* materials) {
        out.clear();
        const Chunk* c = find("MODL");
        if (!c) return;
        const std::string root = root_type(*c);
        const Field* perms = field(root, "permutations");
        if (!perms) return;
        const size_t pf = root_field(*c, *perms);
        if (u32(pf) == 0) return;
        uint64_t perm_size = 0;
        const std::string perm_type = element_type(*perms, perm_size);
        // Only element 0 is read, so only it has to be there.
        const size_t perm = span_at(pf, perm_size, UINT32_MAX, 1).base;
        const Field* mats = field(perm_type, "materials");
        if (!mats || u32(perm + mats->offset) == 0) return;
        uint64_t mat_size = 0;
        const std::string mat_type = element_type(*mats, mat_size);
        const Span ms = span_at(perm + mats->offset, static_cast<uint64_t>(ptr_), lim_.max_meshes);
        const Field* texs = field(mat_type, "textures");
        const Field* file = materials ? field(mat_type, "filename") : nullptr;
        if (!texs && !file) return;
        std::string tex_type;  // looked up once a material lists a texture
        uint64_t stride = 0;
        const Field* fname = nullptr;
        const Field* ftoken = nullptr;
        for (uint32_t i = 0; i < ms.count; ++i) {
            const size_t m = follow(ms.base + static_cast<size_t>(i) * ptr_);
            if (!m) continue;  // a null material, which the extractor skips too
            const uint32_t count = texs ? u32(m + texs->offset) : 0;
            ModelMaterial* mat = nullptr;
            if (file) {
                const uint32_t id = filename_at(m + file->offset);
                if (id) {
                    mat = &materials->emplace_back();
                    mat->slot = i;
                    mat->shader_file_id = id;
                    read_settings(mat_type, m, *mat);
                }
            }
            if (!count) continue;
            if (tex_type.empty()) {
                tex_type = element_type(*texs, stride);
                fname = field(tex_type, "filename");
                ftoken = field(tex_type, "token");
            }
            const Span ts = span_at(m + texs->offset, stride, lim_.max_meshes);
            for (uint32_t t = 0; t < ts.count; ++t) {
                const size_t at = ts.base + static_cast<size_t>(t) * stride;
                const uint32_t fid = fname ? filename_at(at + fname->offset) : 0;
                if (mat) mat->textures.push_back({ftoken ? u64(at + ftoken->offset) : 0, fid});
                if (fid && out.insert(fid).second && out.size() > lim_.max_clue_textures)
                    throw Stop{GuessRead::OverBudget};
            }
        }
    }

    // A material's constants. Bad ones cost only themselves: the material's shader and
    // textures, and every other clue of the model, are kept.
    void read_settings(const std::string& mat_type, size_t material, ModelMaterial& out) {
        try {
            const Field* f = field(mat_type, "constants");
            if (!f || u32(material + f->offset) == 0) return;
            if (u32(material + f->offset) > lim_.max_meshes) throw Stop{GuessRead::Malformed};
            uint64_t stride = 0;
            const std::string type = element_type(*f, stride);
            const Span s = span_at(material + f->offset, stride, lim_.max_meshes);
            const Field* name = field(type, "name");
            const Field* value = field(type, "value");
            if (!name || !value) throw Stop{GuessRead::Unsupported};
            out.settings.reserve(s.count);
            for (uint32_t i = 0; i < s.count; ++i) {
                const size_t at = s.base + static_cast<size_t>(i) * stride;
                ModelMaterialSetting& set = out.settings.emplace_back();
                set.token = u32(at + name->offset);
                for (int k = 0; k < 4; ++k) set.value[k] = f32(at + value->offset + 4 * k);
            }
        } catch (const Stop& stop) {
            if (stop.why != GuessRead::Malformed && stop.why != GuessRead::Unsupported) throw;
            out.settings.clear();
            out.settings_read = false;
        }
    }

    // Which parts the model has (name_guess.h ModelParts). Each part is its own try: a
    // malformed one is absent, as the extractor shows nothing for it; a chunk the
    // template cannot name stops the read (Unsupported).
    void read_parts(ModelParts& out) {
        out = {};
        auto part = [&](auto&& read) {
            try {
                read();
            } catch (const Stop& stop) {
                if (stop.why != GuessRead::Malformed) throw;
            }
        };
        part([&] {
            const Chunk* c = find("GEOM");
            if (!c) return;
            const Field* meshes = field(root_type(*c), "meshes");
            if (!meshes) return;
            // A count is not a mesh: the model has meshes once one of them reads (its
            // pointer is set and its first field lies in the payload). A null or cut mesh
            // array leaves it without, as the extractor would draw nothing.
            const uint32_t count = u32(root_field(*c, *meshes));
            if (count == 0 || count > lim_.max_meshes) return;
            const size_t base = follow(root_field(*c, *meshes) + 4);
            if (!base) return;
            need(base, static_cast<uint64_t>(count) * ptr_);
            // ModelMeshDataV66.boneBindings: a mesh skinned to more than one of the
            // skeleton's bones (every mesh of the archive binds at least one).
            const std::string mesh_type = element_struct(*meshes->def);
            const Field* bindings = mesh_type.empty() ? nullptr : field(mesh_type, "boneBindings");
            // A mesh counts once its whole record lies in the payload (and its bindings
            // read): a pointer with a few bytes left behind it is not a mesh. Each record is
            // its own try, as the preview extractor skips a bad mesh and keeps going
            // (gw2model.hpp parseGeometry): one bad record, wherever it lies, leaves the
            // others counted; a null slot contributes nothing. Once a mesh is bound there
            // is nothing more to learn, and the scan stops.
            const uint64_t record = mesh_type.empty() ? 0 : type_size(mesh_type);
            for (uint32_t i = 0; i < count && !out.bound; ++i) {
                try {
                    const size_t mesh = follow(base + static_cast<size_t>(i) * ptr_);
                    if (!mesh) continue;
                    need(mesh, std::max<uint64_t>(record, 4));
                    const bool bound = bindings && u32(mesh + bindings->offset) > 1;
                    out.meshes = true;
                    out.bound = bound;
                } catch (const Stop& stop) {
                    if (stop.why != GuessRead::Malformed) throw;
                }
            }
        });
        part([&] {
            const Chunk* c = find("MODL");
            if (!c) return;
            const Field* perms = field(root_type(*c), "permutations");
            if (!perms) return;
            const size_t pf = root_field(*c, *perms);
            if (u32(pf) == 0) return;
            uint64_t perm_size = 0;
            const std::string perm_type = element_type(*perms, perm_size);
            const size_t perm = span_at(pf, perm_size, UINT32_MAX, 1).base;
            const Field* mats = field(perm_type, "materials");
            out.materials = mats && u32(perm + mats->offset) != 0;
        });
        part([&] {
            const Chunk* c = find("ANIM");
            if (!c) return;
            // Older ANIM roots are the bank themselves. V24/V25 point to a bank.
            std::string bank_type = root_type(*c);
            size_t b = c->data;
            if (const Field* bank = field(bank_type, "bank")) {
                bank_type = target_struct(*bank->def);
                b = follow(root_field(*c, *bank));
            }
            if (!b || bank_type.empty()) return;
            auto populated = [&](const Field* f) { return f && u32(b + f->offset) != 0; };
            const Field* clips = field(bank_type, "animations");
            const bool has_clips = populated(clips);
            const bool has_compounds = populated(field(bank_type, "compoundAnimations"));
            const bool has_imports = populated(field(bank_type, "imports"));
            out.animations = has_clips || has_compounds || has_imports;
            out.imports_only = has_imports && !has_clips && !has_compounds;
            out.fallbacks = populated(field(bank_type, "fallbacks"));

            if (!has_clips) return;
            const Field* token = field(element_struct(*clips->def), "token");
            if (!token) return;
            constexpr uint32_t kMaxBankClips = 8192;  // same bound as parseAnim
            const Span slots = span_at(b + clips->offset, ptr_, UINT32_MAX, kMaxBankClips);
            for (uint32_t i = 0; i < std::min(slots.count, kMaxBankClips) && !out.own_clip; ++i) {
                part([&] {
                    if (const size_t clip = follow(slots.base + i * slots.stride))
                        out.own_clip = u64(clip + token->offset) != kZeroPoseToken;
                });
            }
        });
        part([&] {
            // ModelFileAnimationV25.anim (PackGrannyAnimationTypeV1): the Granny bytes
            // the model carries itself, an array_ptr whose count comes first.
            const Chunk* c = find("ANIM");
            if (!c) return;
            const Field* anim = field(root_type(*c), "anim");
            if (!anim || anim->def->value("kind", "") != "struct") return;
            const Field* bytes = field(anim->def->value("type", ""), "animation");
            if (bytes) out.granny = u32(root_field(*c, *anim) + bytes->offset) != 0;
        });
        part([&] {
            Skeleton s;
            read_skeleton(s, false);
            out.skeleton = s.bone_count != 0;
            out.rig_file_id = s.external_ref;
        });
    }

    // The models a map's props place, with how often, as the extractor's parseMapProps
    // reads them (prp2 propArray, propAnimArray, propMetaArray, and propInstanceArray
    // with its extra transforms; propToolArray and propVolumeArray are not drawn). No
    // prp2 chunk: none. Unsupported, Malformed and OverBudget as read_textures(); more
    // distinct models than max_clue_models stops the read as soon as it is seen.
    void read_props(std::map<uint32_t, uint32_t>& out) {
        out.clear();
        const Chunk* c = find("prp2");
        if (!c) return;
        const std::string root = root_type(*c);
        auto add = [&](uint32_t fid, uint64_t n) {
            const auto [it, fresh] = out.try_emplace(fid, 0u);
            if (fresh && out.size() > lim_.max_clue_models) throw Stop{GuessRead::OverBudget};
            it->second = static_cast<uint32_t>(std::min<uint64_t>(UINT32_MAX, it->second + n));
        };
        // One root array of placement structs: false when the field is absent or empty.
        auto array = [&](const char* name, std::string& type, Span& s) {
            const Field* f = field(root, name);
            if (!f) return false;
            const size_t at = root_field(*c, *f);
            if (u32(at) == 0) return false;
            uint64_t size = 0;
            type = element_type(*f, size);
            s = span_at(at, size, lim_.max_placements);
            return true;
        };
        for (const char* name : {"propArray", "propAnimArray", "propMetaArray"}) {
            std::string type;
            Span s;
            if (!array(name, type, s)) continue;
            const Field* fname = field(type, "filename");
            if (!fname) continue;
            for (uint32_t i = 0; i < s.count; ++i)
                if (const uint32_t fid = filename_at(s.base + static_cast<size_t>(i) * s.stride + fname->offset))
                    add(fid, 1);
        }
        std::string type;
        Span s;
        if (!array("propInstanceArray", type, s)) return;
        const Field* fname = field(type, "filename");
        if (!fname) return;
        const Field* tf = field(type, "transforms");
        std::string tr_type;  // looked up once an instance has transforms
        uint64_t tr_size = 0;
        for (uint32_t i = 0; i < s.count; ++i) {
            const size_t e = s.base + static_cast<size_t>(i) * s.stride;
            const uint32_t fid = filename_at(e + fname->offset);
            if (!fid) continue;
            uint64_t n = 1;  // the base placement
            if (tf && u32(e + tf->offset) != 0) {
                if (tr_type.empty()) tr_type = element_type(*tf, tr_size);
                n += span_at(e + tf->offset, tr_size, lim_.max_placements).count;
            }
            add(fid, n);
        }
    }

    // The meshes' vertices and triangles, where they lie in the data, and the bone names
    // (model_similar.h). A mesh that points outside the data, or whose vertices do not
    // start with three floats, is left out, and so is a far stand-in.
    void read_print(ModelPrint& out) {
        const Chunk* c = find("GEOM");
        if (!c) throw Stop{GuessRead::NoMeshes};
        const Field* meshes = field(root_type(*c), "meshes");
        if (!meshes) throw Stop{GuessRead::Unsupported};
        const std::string mesh_type = element_struct(*meshes->def);
        const Field* flags = field(mesh_type, "flags");
        const Field* geometry = field(mesh_type, "geometry");
        const std::string geo_type = geometry ? target_struct(*geometry->def) : std::string();
        const Field* verts = field(geo_type, "verts");
        const Field* inds = field(geo_type, "indices");
        if (!verts || !inds) throw Stop{GuessRead::Unsupported};
        const std::string vert_type = verts->def->value("type", std::string());
        const Field* count = field(vert_type, "vertexCount");
        const Field* buffer = field(vert_type, "mesh");
        const std::string buffer_type = buffer ? buffer->def->value("type", std::string()) : std::string();
        const Field* fvf = field(buffer_type, "fvf");
        const Field* bytes = field(buffer_type, "vertices");
        const Field* list = field(inds->def->value("type", std::string()), "indices");
        if (!count || !fvf || !bytes || !list) throw Stop{GuessRead::Unsupported};

        const Span slots = span_at(root_field(*c, *meshes), static_cast<uint64_t>(ptr_), lim_.max_meshes);
        std::vector<MeshBytes> found;
        // Meshes may point at the same buffers: what they add up to is bounded by the file's
        // size, or a small file could ask for hours of work.
        uint64_t left = kPrintWork * n_;
        for (uint32_t i = 0; i < slots.count; ++i) {
            try {
                const size_t s = follow(slots.base + static_cast<size_t>(i) * ptr_);
                const size_t geo = s ? follow(s + geometry->offset) : 0;
                if (!geo || (flags && (u32(s + flags->offset) & kStandIn))) continue;
                MeshBytes m;
                m.vertices = u32(geo + verts->offset + count->offset);
                const size_t buf = geo + verts->offset + buffer->offset;
                const uint32_t layout = u32(buf + fvf->offset);
                // Bit 0: a position. Bit 28 makes it three half floats, which no shipped mesh has.
                if (!m.vertices || !(layout & 1) || (layout & 0x10000000)) continue;
                const Span vs = span_at(buf + bytes->offset, 1, UINT32_MAX);
                const Span is = span_at(geo + inds->offset + list->offset, 2, UINT32_MAX);
                if (vs.count % m.vertices || vs.count / m.vertices < 12) continue;
                m.points = d_ + vs.base;
                m.stride = vs.count / m.vertices;
                m.indices = d_ + is.base;
                m.triangles = is.count / 3;
                if (!m.triangles) continue;
                const uint64_t work = uint64_t(vs.count) + uint64_t(is.count) * 2;
                if (work > left) throw Stop{GuessRead::OverBudget};
                left -= work;
                found.push_back(m);
            } catch (const Stop& stop) {
                if (stop.why != GuessRead::Malformed) throw;
            }
        }
        if (found.empty()) throw Stop{GuessRead::NoMeshes};
        // The skeleton is optional, as in read_clues(); one not read whole is none.
        Skeleton s;
        try {
            read_skeleton(s, true, kWholeNameCap);
            if (s.external_ref || !s.all_names) s.bone_names.clear();
        } catch (const Stop& stop) {
            if (stop.why != GuessRead::Malformed && stop.why != GuessRead::OverBudget) throw;
            s.bone_names.clear();
        }
        out = make_model_print(found, s.bone_names);
        if (out.meshes.empty()) throw Stop{GuessRead::NoMeshes};
    }

    // What the model is, in numbers (db::ModelFactsClue). Each group is its own try: one that
    // does not read whole stays unread, and never becomes a 0 or a part of the number.
    void read_facts(castlemist::db::ModelFactsClue& out) {
        out = {};
        const auto group = [](auto&& read) {
            try {
                read();
            } catch (const Stop&) {
            }
        };
        std::vector<SlotFacts> slots;
        group([&] {
            slots = read_slots();
            out.materials = std::count_if(slots.begin(), slots.end(), [](const SlotFacts& s) { return s.there; });
        });
        group([&] { read_mesh_facts(out, slots); });
        group([&] { read_clip_facts(out); });
        const auto effects = [&](const char* data, const char* list, int64_t& n) {
            group([&] {
                const Chunk* c = find("MODL");
                const Field* f = c ? field(root_type(*c), data) : nullptr;
                const size_t at = f ? follow(root_field(*c, *f)) : 0;
                const Field* a = at ? field(target_struct(*f->def), list) : nullptr;
                if (at && !a) throw Stop{GuessRead::Unsupported};
                uint64_t size = 0;
                n = at && u32(at + a->offset) ? span_at(at + a->offset, (element_type(*a, size), size), UINT32_MAX).count : 0;
            });
        };
        effects("cloudData", "clouds", out.particles);
        effects("lightData", "effectLights", out.lights);
        effects("streakData", "streaks", out.streaks);
        effects("lightningData", "systems", out.lightning);
        group([&] {
            Skeleton s;
            read_skeleton(s, false);
            out.bones = s.external_ref ? 0 : s.bone_count;
        });
    }

private:
    /// A material slot, as read_facts() needs it.
    struct SlotFacts {
        int index = 0;               ///< the slot; the names are markNamedFarCopies()'s
        uint32_t materialFile = 0;
        bool there = false;          ///< the slot holds a material
        bool glows = false;
    };
    // The material slots of permutation 0, as read_textures() walks them.
    std::vector<SlotFacts> read_slots() {
        std::vector<SlotFacts> out;
        const Chunk* c = find("MODL");
        if (!c) return out;
        const Field* perms = field(root_type(*c), "permutations");
        if (!perms) throw Stop{GuessRead::Unsupported};
        const size_t pf = root_field(*c, *perms);
        if (u32(pf) == 0) return out;
        uint64_t size = 0;
        const std::string perm_type = element_type(*perms, size);
        const size_t perm = span_at(pf, size, UINT32_MAX, 1).base;
        const Field* mats = field(perm_type, "materials");
        if (!mats) throw Stop{GuessRead::Unsupported};
        if (u32(perm + mats->offset) == 0) return out;
        const std::string mat_type = element_type(*mats, size);
        const Span ms = span_at(perm + mats->offset, static_cast<uint64_t>(ptr_), lim_.max_meshes);
        const Field* file = field(mat_type, "filename");
        const Field* texs = field(mat_type, "textures");
        if (!file || !texs) throw Stop{GuessRead::Unsupported};
        for (uint32_t i = 0; i < ms.count; ++i) {
            SlotFacts& s = out.emplace_back();
            s.index = static_cast<int>(i);
            const size_t m = follow(ms.base + static_cast<size_t>(i) * ptr_);
            if (!m) continue;
            s.there = true;
            s.materialFile = filename_at(m + file->offset);
            if (u32(m + texs->offset) == 0) continue;
            uint64_t stride = 0;
            const std::string tex_type = element_type(*texs, stride);
            const Field* name = field(tex_type, "filename");
            const Field* token = field(tex_type, "token");
            if (!name || !token) throw Stop{GuessRead::Unsupported};
            const Span ts = span_at(m + texs->offset, stride, lim_.max_meshes);
            for (uint32_t t = 0; t < ts.count && !s.glows; ++t) {
                const size_t at = ts.base + static_cast<size_t>(t) * stride;
                s.glows = is_glow_picture(u64(at + token->offset), filename_at(at + name->offset));
            }
        }
        return out;
    }
    // The meshes the model view draws at first, counted and measured.
    void read_mesh_facts(castlemist::db::ModelFactsClue& out, const std::vector<SlotFacts>& slots) {
        const Chunk* c = find("GEOM");
        const Field* meshes = c ? field(root_type(*c), "meshes") : nullptr;
        if (c && !meshes) throw Stop{GuessRead::Unsupported};
        const size_t list_at = c ? root_field(*c, *meshes) : 0;
        if (!c || u32(list_at) == 0) {
            out.meshes = 0;
            return;
        }
        const std::string mesh_type = element_struct(*meshes->def);
        const Field* flags = field(mesh_type, "flags");
        const Field* name = field(mesh_type, "meshName");
        const Field* vis = field(mesh_type, "visBone");
        const Field* material = field(mesh_type, "materialIndex");
        const Field* morphs = field(mesh_type, "morphTargets");
        const Field* geometry = field(mesh_type, "geometry");
        const std::string geo_type = geometry ? target_struct(*geometry->def) : std::string();
        const Field* verts = field(geo_type, "verts");
        const Field* inds = field(geo_type, "indices");
        const std::string vert_type = verts ? verts->def->value("type", std::string()) : std::string();
        const Field* count = field(vert_type, "vertexCount");
        const Field* buffer = field(vert_type, "mesh");
        const std::string buffer_type = buffer ? buffer->def->value("type", std::string()) : std::string();
        const Field* fvf = field(buffer_type, "fvf");
        const Field* bytes = field(buffer_type, "vertices");
        const Field* list = inds ? field(inds->def->value("type", std::string()), "indices") : nullptr;
        if (!flags || !material || !count || !fvf || !bytes || !list) throw Stop{GuessRead::Unsupported};

        struct Triangles {
            size_t base = 0;
            uint32_t count = 0;   ///< indices
            bool empty() const { return count < 3; }
        };
        struct MeshFacts {        // the names are markNamedFarCopies()'s
            uint64_t meshToken = 0, visBone = 0;
            uint32_t flags = 0, materialIndex = 0;
            Triangles indices;
            uint32_t vertices = 0, layout = 0, shapes = 0;
            Span points;
        };
        const Span at = span_at(list_at, static_cast<uint64_t>(ptr_), lim_.max_meshes);
        std::vector<MeshFacts> found;
        uint64_t left = kPrintWork * n_;   // as read_print()
        for (uint32_t i = 0; i < at.count; ++i) {
            const size_t s = follow(at.base + static_cast<size_t>(i) * ptr_);
            const size_t geo = s ? follow(s + geometry->offset) : 0;
            if (!geo) continue;            // the model view has nothing to draw there either
            MeshFacts m;
            m.flags = u32(s + flags->offset);
            m.meshToken = name ? u64(s + name->offset) : 0;
            m.visBone = vis ? u64(s + vis->offset) : 0;
            m.materialIndex = u32(s + material->offset);
            m.shapes = morphs ? u32(s + morphs->offset) : 0;
            const Span is = span_at(geo + inds->offset + list->offset, 2, UINT32_MAX);
            m.indices = {is.base, is.count};
            if (m.indices.empty()) continue;
            m.vertices = u32(geo + verts->offset + count->offset);
            const size_t buf = geo + verts->offset + buffer->offset;
            m.layout = u32(buf + fvf->offset);
            m.points = span_at(buf + bytes->offset, 1, UINT32_MAX);
            const uint64_t work = uint64_t(m.points.count) + uint64_t(is.count) * 2;
            if (work > left) throw Stop{GuessRead::OverBudget};
            left -= work;
            found.push_back(m);
        }
        castlemist::model::markNamedFarCopies(found, slots);
        std::vector<uint32_t> marks;
        for (const MeshFacts& m : found) marks.push_back(m.flags);
        const std::vector<bool> shown = lod_view_default_shown(marks);

        int64_t parts = 0, triangles = 0, vertices = 0, glow = 0, shapes = 0;
        float lo[3], hi[3];
        bool measured = true, any = false;
        std::vector<bool> used;
        for (size_t i = 0; i < found.size(); ++i) {
            if (!shown[i]) continue;
            const MeshFacts& m = found[i];
            ++parts;
            triangles += m.indices.count / 3;
            shapes += m.shapes;
            glow += m.materialIndex < slots.size() && slots[m.materialIndex].glows;
            // Bit 0: a position. Bit 28 makes it three half floats, which no shipped mesh has.
            const size_t stride = m.vertices ? m.points.count / m.vertices : 0;
            const bool points = stride >= 12 && (m.layout & 1) && !(m.layout & 0x10000000);
            measured = measured && points;
            used.assign(m.vertices, false);
            const uint8_t* index = d_ + m.indices.base;
            for (uint32_t k = 0; k < m.indices.count / 3 * 3; ++k) {
                const uint32_t v = static_cast<uint32_t>(index[2 * k] | (index[2 * k + 1] << 8));
                if (v >= m.vertices || used[v]) continue;
                used[v] = true;
                ++vertices;
                if (!points) continue;
                float p[3];
                std::memcpy(p, d_ + m.points.base + v * stride, sizeof p);
                if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) continue;
                for (int a = 0; a < 3; ++a) {
                    lo[a] = any ? std::min(lo[a], p[a]) : p[a];
                    hi[a] = any ? std::max(hi[a], p[a]) : p[a];
                }
                any = true;
            }
        }
        out.meshes = parts;
        out.triangles = triangles;
        out.vertices = vertices;
        out.shapes = shapes;
        if (out.materials >= 0) out.glow = glow;
        if (measured && any)
            for (int a = 0; a < 3; ++a) out.size[a] = hi[a] - lo[a];
    }
    // The bank's clips, and the files it takes more from (read_parts() says which bank).
    void read_clip_facts(castlemist::db::ModelFactsClue& out) {
        const Chunk* c = find("ANIM");
        if (!c) {
            out.clips = out.imports = 0;
            return;
        }
        std::string bank_type = root_type(*c);
        size_t b = c->data;
        if (const Field* bank = field(bank_type, "bank")) {
            bank_type = target_struct(*bank->def);
            b = follow(root_field(*c, *bank));
        }
        if (!b) {
            out.clips = out.imports = 0;
            return;
        }
        const Field* clips = field(bank_type, "animations");
        const Field* imports = field(bank_type, "imports");
        const Field* token = clips ? field(element_struct(*clips->def), "token") : nullptr;
        if (!clips || !token) throw Stop{GuessRead::Unsupported};
        const Span slots = span_at(b + clips->offset, ptr_, 1u << 16);
        int64_t n = 0;
        for (uint32_t i = 0; i < slots.count; ++i)
            if (const size_t clip = follow(slots.base + i * slots.stride)) n += u64(clip + token->offset) != kZeroPoseToken;
        out.clips = n;
        out.imports = imports ? u32(b + imports->offset) : 0;
    }
    /// The clip token that decodes to "zeropose", the rest pose (test_npc.cpp, decodes_a_packed_clip_name).
    static constexpr uint64_t kZeroPoseToken = 0x2cdf07c8baULL;
    /// ModelMeshData.flags of a copy drawn only from afar (gw2model.hpp bindingToken()).
    static constexpr uint32_t kStandIn = 0x5;
    /// How many times its own size a model's vertices and indices may add up to.
    static constexpr uint64_t kPrintWork = 4;
    struct Chunk {
        char fourcc[5] = {0, 0, 0, 0, 0};
        uint16_t version = 0;
        size_t data = 0;
        size_t end = 0;  // one past the chunk's last byte
    };
    struct Field {
        size_t offset = 0;
        const json* def = nullptr;
    };
    struct MeshInfo {
        std::string mesh_name, material_name;
        float min[3] = {0, 0, 0}, max[3] = {0, 0, 0};
        uint32_t vertex_count = 0;
    };
    struct Skeleton {
        uint32_t external_ref = 0;
        uint32_t bone_count = 0;
        std::vector<std::string> bone_names;
        // Every name was read whole: the count was under the cap and every name ended
        // in its NUL within the bytes read (read with names only).
        bool all_names = true;
    };
    // The bytes of a bone name the weapon pass reads, as the extractor's readCStr()
    // (gw2model.hpp): a name without its NUL in them is not known whole.
    static constexpr size_t kWholeNameCap = 256;

    // ---- checked reads

    void spend(uint64_t k = 1) {
        work_ += k;
        if (work_ > lim_.max_work) throw Stop{GuessRead::OverBudget};
    }
    // [pos, pos + k) lies inside the data, written so that it cannot overflow.
    bool fits(size_t pos, uint64_t k) const { return k <= n_ && pos <= n_ - k; }
    void need(size_t pos, uint64_t k) {
        spend();
        if (!fits(pos, k)) throw Stop{GuessRead::Malformed};
    }
    uint16_t u16(size_t p) {
        need(p, 2);
        return static_cast<uint16_t>(d_[p] | (d_[p + 1] << 8));
    }
    uint32_t u32(size_t p) {
        need(p, 4);
        return d_[p] | (d_[p + 1] << 8) | (d_[p + 2] << 16) | (static_cast<uint32_t>(d_[p + 3]) << 24);
    }
    uint64_t u64(size_t p) { return u32(p) | (static_cast<uint64_t>(u32(p + 4)) << 32); }
    float f32(size_t p) {
        const uint32_t u = u32(p);
        float f;
        std::memcpy(&f, &u, 4);
        return f;
    }
    // A self-relative pointer field at p -> its absolute target inside the data, or
    // 0 for null. A target outside the data is Malformed.
    size_t follow(size_t p) {
        need(p, static_cast<uint64_t>(ptr_));
        uint64_t v = 0;
        for (int i = 0; i < ptr_; ++i) v |= static_cast<uint64_t>(d_[p + i]) << (8 * i);
        if (v == 0) return 0;
        int64_t off;
        if (ptr_ == 4)
            off = static_cast<int32_t>(static_cast<uint32_t>(v));
        else
            std::memcpy(&off, &v, 8);
        if (off < 0 ? static_cast<uint64_t>(-(off + 1)) + 1 > p : static_cast<uint64_t>(off) >= n_ - p)
            throw Stop{GuessRead::Malformed};
        return static_cast<size_t>(static_cast<int64_t>(p) + off);
    }
    // A C string at p: up to the first NUL, `cap` bytes or the end of the data. With
    // @p whole, whether its NUL came first (else the string may go on).
    std::string cstring(size_t p, size_t cap, bool* whole = nullptr) {
        need(p, 1);
        const size_t limit = std::min(n_ - p, cap);
        const void* nul = std::memchr(d_ + p, 0, limit);
        const size_t len = nul ? static_cast<size_t>(static_cast<const uint8_t*>(nul) - (d_ + p)) : limit;
        spend(1 + len / 64);
        if (whole) *whole = nul != nullptr;
        return std::string(reinterpret_cast<const char*>(d_ + p), len);
    }

    // ---- the struct template (as the extractor reads it: scalarSize, fieldSize, typeSize)

    static int scalar_size(const std::string& k) {
        static const std::pair<const char*, int> tbl[] = {
            {"byte", 1},   {"byte3", 3},   {"byte4", 4},   {"byte16", 16}, {"word", 2},     {"word3", 6},
            {"dword", 4},  {"dword2", 8},  {"dword4", 16}, {"qword", 8},   {"float", 4},    {"float2", 8},
            {"float3", 12}, {"float4", 16}, {"double", 8}, {"token32", 4}, {"token64", 8}};
        for (const auto& e : tbl)
            if (k == e.first) return e.second;
        return -1;
    }
    uint64_t field_size(const json& f, int depth) {
        const std::string k = f.value("kind", std::string("dword"));
        if (k == "ptr" || k == "char_ptr" || k == "wchar_ptr" || k == "filename" || k == "fileref") return ptr_;
        if (k == "array_ptr" || k == "ptr_array_ptr" || k == "variant") return 4 + ptr_;
        if (k == "struct") return type_size(f.value("type", std::string()), depth + 1);
        if (k == "array") {
            const uint64_t cnt = static_cast<uint64_t>(std::max(0, f.value("count", 0)));
            const auto el = f.find("element");
            int64_t es = 4;
            if (el != f.end() && el->is_string())
                es = scalar_size(el->get<std::string>());
            else if (el != f.end() && el->is_object() && el->contains("struct"))
                es = static_cast<int64_t>(type_size((*el)["struct"].get<std::string>(), depth + 1));
            return cnt * static_cast<uint64_t>(es < 0 ? 4 : es);
        }
        const int s = scalar_size(k);
        return s < 0 ? 4 : static_cast<uint64_t>(s);
    }
    const json* type_def(const std::string& name) const {
        const auto t = types_->find(name);
        if (t == types_->end() || !t->is_object()) return nullptr;
        const auto f = t->find("fields");
        return f != t->end() && f->is_array() ? &*f : nullptr;
    }
    uint64_t type_size(const std::string& name, int depth = 0) {
        if (depth > 16) throw Stop{GuessRead::Unsupported};  // a template that nests itself
        const json* fields = type_def(name);
        if (!fields) return 0;
        uint64_t total = 0;
        for (const json& f : *fields) total += field_size(f, depth);
        return total;
    }
    // Field `name` of struct `type`, laid out once per type.
    const Field* field(const std::string& type, const char* name) {
        auto it = layouts_.find(type);
        if (it == layouts_.end()) {
            std::vector<std::pair<std::string, Field>> layout;
            if (const json* fields = type_def(type)) {
                uint64_t o = 0;
                for (const json& f : *fields) {
                    layout.push_back({f.value("name", std::string()), Field{static_cast<size_t>(o), &f}});
                    o += field_size(f, 0);
                }
            }
            it = layouts_.emplace(type, std::move(layout)).first;
        }
        for (const auto& [n, f] : it->second)
            if (n == name) return &f;
        return nullptr;
    }
    static std::string element_struct(const json& f) {
        const auto el = f.find("element");
        return el != f.end() && el->is_object() ? el->value("struct", std::string()) : std::string();
    }
    static std::string target_struct(const json& f) {
        const auto t = f.find("target");
        return t != f.end() && t->is_object() ? t->value("struct", std::string()) : std::string();
    }

    // ---- chunks

    const Chunk* find(const char* fourcc) const {
        for (const Chunk& c : chunks_)
            if (std::strcmp(c.fourcc, fourcc) == 0) return &c;
        return nullptr;
    }
    // The extractor's chunkType(): fileTypes, then chunks, then strucTabs (a tab whose
    // usedBy names this container or a chunk this file carries; else the first).
    std::string chunk_type(const Chunk& c) const {
        const std::string vs = std::to_string(c.version);
        // j[a][b][v] (or j[a][v] with no b) when it is a string.
        auto member = [](const json* j, const std::string& key) -> const json* {
            if (!j || !j->is_object()) return nullptr;
            const auto it = j->find(key);
            return it == j->end() ? nullptr : &*it;
        };
        auto lookup = [&](const json& j, const std::string& a, const std::string& b, const std::string& v,
                          std::string& out) {
            const json* x = member(&j, a);
            if (!b.empty()) x = member(x, b);
            const json* z = member(x, v);
            if (!z || !z->is_string()) return false;
            out = z->get<std::string>();
            return true;
        };
        std::string out;
        if (const auto ft = tpl_.find("fileTypes"); ft != tpl_.end() && lookup(*ft, container_, c.fourcc, vs, out))
            return out;
        if (const auto ch = tpl_.find("chunks"); ch != tpl_.end() && lookup(*ch, c.fourcc, "", vs, out)) return out;
        const auto st = tpl_.find("strucTabs");
        if (st == tpl_.end() || !st->is_object()) return {};
        const auto tabs = st->find(c.fourcc);
        if (tabs == st->end() || !tabs->is_array()) return {};
        const json* fallback = nullptr;
        for (const json& tab : *tabs) {
            const auto v = tab.find("versions");
            if (v == tab.end() || !v->is_object() || !v->contains(vs) || !(*v)[vs].is_string()) continue;
            if (!fallback) fallback = &tab;
            const auto used = tab.find("usedBy");
            if (used == tab.end() || !used->is_array()) continue;
            for (const json& u : *used) {
                if (!u.is_string()) continue;
                const std::string un = u.get<std::string>();
                bool hit = un == container_;
                for (const Chunk& k : chunks_) hit = hit || un == k.fourcc;
                if (hit) return (*v)[vs].get<std::string>();
            }
        }
        return fallback ? (*fallback)["versions"][vs].get<std::string>() : std::string();
    }

    // ---- the index clue walkers' checks (review R25 L2)

    // The struct a chunk's root is: named by the template and defined by it, else
    // Unsupported.
    std::string root_type(const Chunk& c) {
        const std::string root = chunk_type(c);
        if (root.empty() || !type_def(root)) throw Stop{GuessRead::Unsupported};
        return root;
    }
    // A root field of chunk @p c: where it is, once its bytes are known to lie inside the
    // chunk itself, not merely inside the file (an undersized chunk followed by another).
    size_t root_field(const Chunk& c, const Field& f) {
        spend();
        const uint64_t size = field_size(*f.def, 0);
        const uint64_t room = c.end > c.data ? c.end - c.data : 0;
        if (f.offset > room || size > room - f.offset) throw Stop{GuessRead::Malformed};
        return c.data + f.offset;
    }
    // The struct of a nonempty array's elements, with its size: named and defined by the
    // template, else Unsupported.
    std::string element_type(const Field& f, uint64_t& size) {
        const std::string t = element_struct(*f.def);
        size = t.empty() || !type_def(t) ? 0 : type_size(t);
        if (!size) throw Stop{GuessRead::Unsupported};
        return t;
    }
    struct Span {
        uint32_t count = 0;
        size_t base = 0;
        uint64_t stride = 0;
    };
    // The {count, pointer} array at @p p. A count of 0 is an empty array, whatever the
    // pointer. Over @p cap: OverBudget. A nonzero count with a null pointer: Malformed.
    // Its first @p check elements (all of them by default) are checked to lie in the
    // data before anything walks them.
    Span span_at(size_t p, uint64_t stride, uint32_t cap, uint32_t check = UINT32_MAX) {
        Span s;
        s.count = u32(p);
        if (s.count == 0) return s;
        if (s.count > cap) throw Stop{GuessRead::OverBudget};
        s.base = follow(p + 4);
        if (!s.base) throw Stop{GuessRead::Malformed};
        s.stride = stride;
        need(s.base, static_cast<uint64_t>(std::min(s.count, check)) * stride);
        return s;
    }

    // ---- GEOM

    // One ModelMeshData* through the pointer at `slot`. False = skip it (null, as
    // the extractor skips a mesh it cannot parse); a target outside the data throws.
    bool read_mesh(const std::string& type, size_t slot, MeshInfo& m) {
        const size_t s = follow(slot);
        if (!s) return false;
        need(s, type_size(type));
        // The whole name (labelName64), not the cut-off key: mesh_label() splits it into words.
        if (const Field* f = field(type, "meshName")) m.mesh_name = castlemist::model::labelName64(u64(s + f->offset));
        if (const Field* f = field(type, "materialName"))
            if (const size_t at = follow(s + f->offset)) m.material_name = cstring(at, 256);
        if (const Field* f = field(type, "minBound"))
            for (int k = 0; k < 3; ++k) m.min[k] = f32(s + f->offset + 4 * k);
        if (const Field* f = field(type, "maxBound"))
            for (int k = 0; k < 3; ++k) m.max[k] = f32(s + f->offset + 4 * k);
        // geometry -> verts.vertexCount only: no vertex, index or LOD data.
        const Field* geometry = field(type, "geometry");
        if (!geometry) return false;  // the extractor drops a mesh without one
        const size_t geo = follow(s + geometry->offset);
        if (!geo) return false;
        const std::string geo_type = target_struct(*geometry->def);
        const Field* verts = geo_type.empty() ? nullptr : field(geo_type, "verts");
        if (!verts) return false;
        const Field* vc = field(verts->def->value("type", std::string()), "vertexCount");
        m.vertex_count = vc ? u32(geo + verts->offset + vc->offset) : 0;
        return true;
    }

    // ---- SKEL

    // With @p names, each bone name too, up to @p name_cap bytes; all_names says
    // whether every one was read whole.
    void read_skeleton(Skeleton& s, bool names, size_t name_cap = 0) {
        const Chunk* c = find("SKEL");
        if (!c) return;
        const std::string root = chunk_type(*c);
        if (root.empty()) return;
        if (const Field* f = field(root, "fileReference")) s.external_ref = filename_at(c->data + f->offset);
        const Field* sdf = field(root, "skeletonData");
        if (!sdf) return;
        const std::string sd_type = target_struct(*sdf->def);
        const size_t sd = follow(c->data + sdf->offset);
        if (!sd || sd_type.empty()) return;  // no inline data (an external rig)
        const Field* gmf = field(sd_type, "grannyModel");
        if (!gmf) return;
        const std::string gm_type = target_struct(*gmf->def);
        const size_t gm = follow(sd + gmf->offset);
        if (!gm || gm_type.empty()) return;
        const Field* gsf = field(gm_type, "Skeleton");
        if (!gsf) return;
        const std::string gs_type = target_struct(*gsf->def);
        const size_t gs = follow(gm + gsf->offset);
        if (!gs || gs_type.empty()) return;
        const Field* bf = field(gs_type, "Bones");
        if (!bf) return;
        const std::string bone_type = element_struct(*bf->def);
        const uint64_t stride = bone_type.empty() ? 0 : type_size(bone_type);
        if (!stride) return;
        const uint32_t declared = u32(gs + bf->offset);
        const size_t base = follow(gs + bf->offset + 4);
        if (!base || !declared) return;
        const uint32_t count = std::min(declared, lim_.max_bones);  // the extractor reads at most 4096 too
        need(base, static_cast<uint64_t>(count) * stride);
        s.bone_count = count;
        if (!names) return;
        s.all_names = declared <= lim_.max_bones;
        const Field* nf = field(bone_type, "Name");
        if (!nf) return;
        s.bone_names.reserve(count);
        for (uint32_t i = 0; i < count; ++i)
            if (const size_t at = follow(base + static_cast<size_t>(i) * stride + nf->offset)) {
                bool whole = false;
                s.bone_names.push_back(cstring(at, name_cap, &whole));
                if (!whole) s.all_names = false;
            }
    }

    // The extractor's decodeFilenameAt(): a "filename" field -> fileId (0 = none).
    uint32_t filename_at(size_t p) {
        const size_t t = follow(p);
        if (!t) return 0;
        const uint16_t lo = u16(t), hi = u16(t + 2);
        const uint16_t third = fits(t + 4, 2) ? u16(t + 4) : 0;
        const uint16_t fourth = fits(t + 6, 2) ? u16(t + 6) : 0;
        if (lo < 0x100 || hi < 0x100 || (third != 0 && (third < 0x100 || fourth != 0))) return 0;
        // Unsigned 32-bit throughout (review R25 M2): 0xFF00 * 0xFFFF + 0xFFFF fits, and
        // with both words >= 0x100 the result is at least 1, so nothing wraps. `long` is
        // 32 bits on Windows, where 0xFF00L * hi overflowed for hi >= 0x8081.
        return 0xFF00u * static_cast<uint32_t>(hi) + static_cast<uint32_t>(lo) - 0xFF00FFu;
    }

    const uint8_t* d_;
    size_t n_;
    const json& tpl_;
    const GuessReadLimits& lim_;
    const json* types_ = nullptr;
    int ptr_ = 8;
    std::string container_;
    uint64_t work_ = 0;
    std::vector<Chunk> chunks_;
    std::map<std::string, std::vector<std::pair<std::string, Field>>> layouts_;
};

template <class F>
GuessRead guarded(F&& f) {
    try {
        f();
        return GuessRead::Ok;
    } catch (const Stop& s) {
        return s.why;
    } catch (const std::bad_alloc&) {
        return GuessRead::TooLarge;
    } catch (const std::exception&) {
        return GuessRead::Unsupported;  // a template value of the wrong JSON type
    }
}

} // namespace

const char* guess_read_name(GuessRead r) {
    switch (r) {
    case GuessRead::Ok: return "ok";
    case GuessRead::NotModel: return "not a model";
    case GuessRead::NoMeshes: return "no meshes";
    case GuessRead::TooLarge: return "too large";
    case GuessRead::Malformed: return "malformed";
    case GuessRead::OverBudget: return "over budget";
    case GuessRead::Unsupported: return "unsupported template";
    case GuessRead::ReadFailed: return "read failed";
    case GuessRead::Cancelled: return "cancelled";
    }
    return "?";
}

GuessRead read_guess_clues(std::span<const uint8_t> modl, const nlohmann::json& tpl, NameClues& out,
                           const GuessReadLimits& limits) {
    NameClues c;
    const GuessRead r = guarded([&] {
        GuessReader rd(modl, tpl, limits);
        rd.open();
        rd.read_clues(c);
    });
    out = r == GuessRead::Ok ? std::move(c) : NameClues{};
    return r;
}

GuessRead read_model_print(std::span<const uint8_t> modl, const nlohmann::json& tpl, ModelPrint& out,
                           const GuessReadLimits& limits) {
    ModelPrint s;
    const GuessRead r = guarded([&] {
        GuessReader rd(modl, tpl, limits);
        rd.open();
        rd.read_print(s);
    });
    out = r == GuessRead::Ok ? std::move(s) : ModelPrint{};
    return r;
}

GuessRead read_guess_rig_trait(std::span<const uint8_t> modl, const nlohmann::json& tpl, std::string& trait,
                               const GuessReadLimits& limits) {
    std::string t;
    const GuessRead r = guarded([&] {
        GuessReader rd(modl, tpl, limits);
        rd.open();
        rd.read_rig(t);
    });
    trait = r == GuessRead::Ok ? std::move(t) : std::string();
    return r;
}

bool is_glow_picture(uint64_t token, uint32_t file_id) {
    // 27338 is four black pixels a side: the material has a place for a glow and leaves it dark.
    if (!file_id || file_id == 27338) return false;
    const std::string name = castlemist::model::labelName64(token);
    if (name.starts_with("emissive")) return true;
    const size_t at = name.find("glow");
    if (at == std::string::npos) return false;
    // What stands behind "glow" says what the picture is for. A mask, a noise, a flow or a
    // perturb picture only shapes a glow that another picture has.
    const std::string rest = name.substr(at + 4, name.find(' ', at) - (at + 4));
    for (const char* own : {"", "b", "fringe", "ramp", "wave", "light"})
        if (rest == own) return true;
    return false;
}

GuessRead read_model_facts(std::span<const uint8_t> modl, const nlohmann::json& tpl, castlemist::db::ModelFactsClue& out,
                           const GuessReadLimits& limits) {
    castlemist::db::ModelFactsClue f;
    const GuessRead r = guarded([&] {
        GuessReader rd(modl, tpl, limits);
        rd.open("MODL");
        rd.read_facts(f);
    });
    out = r == GuessRead::Ok ? f : castlemist::db::ModelFactsClue{};
    return r;
}

static GuessRead read_model_references(std::span<const uint8_t> modl, const nlohmann::json& tpl,
                                       std::vector<uint32_t>& out, const GuessReadLimits& limits,
                                       std::vector<ModelMaterial>* materials) {
    std::set<uint32_t> t;
    const GuessRead r = guarded([&] {
        GuessReader rd(modl, tpl, limits);
        rd.open("MODL");
        rd.read_textures(t, materials);
    });
    out.clear();
    if (r == GuessRead::Ok) out.assign(t.begin(), t.end());
    return r;
}

namespace {

// FNV-1a over whole values, with a last mix so that near values do not stay near.
struct LookHash {
    uint64_t h = 0xcbf29ce484222325ull;
    void add(uint64_t v) {
        for (int i = 0; i < 8; ++i) h = (h ^ ((v >> (8 * i)) & 0xff)) * 0x100000001b3ull;
    }
    uint64_t done() const {
        uint64_t x = h;
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
        return (x ^ (x >> 31)) | (x == 0);
    }
};

} // namespace

uint64_t ModelMaterial::look() const {
    LookHash h;
    h.add(shader_file_id);
    std::vector<ModelMaterialTexture> t = textures;
    std::stable_sort(t.begin(), t.end(), [](const auto& a, const auto& b) { return a.token < b.token; });
    h.add(t.size());
    for (const ModelMaterialTexture& x : t) h.add(x.token), h.add(x.file_id);
    std::vector<ModelMaterialSetting> s = settings;
    std::stable_sort(s.begin(), s.end(), [](const auto& a, const auto& b) { return a.token < b.token; });
    h.add(settings_read ? s.size() : ~uint64_t(0));
    for (const ModelMaterialSetting& x : s) {
        h.add(x.token);
        for (float v : x.value) {
            uint32_t u = 0;
            if (v != 0) std::memcpy(&u, &v, 4);  // -0 is 0
            h.add(u);
        }
    }
    return h.done();
}

uint32_t ModelMaterial::main_texture() const {
    uint32_t first = 0;
    for (const ModelMaterialTexture& t : textures) {
        if (!t.file_id) continue;
        if (castlemist::model::detokenizeName64(t.token) == "diffuse") return t.file_id;
        if (!first) first = t.file_id;
    }
    return first;
}

namespace {

// pack_material()'s first byte. Another layout needs another number, and a clue revision.
constexpr uint8_t kMaterialPack = 1;

template <class T>
void put(std::vector<uint8_t>& out, T v) {
    const size_t at = out.size();
    out.resize(at + sizeof v);
    std::memcpy(out.data() + at, &v, sizeof v);
}

template <class T>
T take(std::span<const uint8_t>& in) {
    T v{};
    std::memcpy(&v, in.data(), sizeof v);
    in = in.subspan(sizeof v);
    return v;
}

constexpr size_t kPackedTexture = 12, kPackedSetting = 20, kPackedHead = 10;

} // namespace

std::vector<uint8_t> pack_material(const ModelMaterial& m) {
    std::vector<uint8_t> out;
    out.reserve(kPackedHead + m.textures.size() * kPackedTexture + m.settings.size() * kPackedSetting);
    put<uint8_t>(out, kMaterialPack);
    put<uint8_t>(out, m.settings_read ? 1 : 0);
    put(out, static_cast<uint32_t>(m.textures.size()));
    put(out, static_cast<uint32_t>(m.settings.size()));
    for (const ModelMaterialTexture& t : m.textures) put(out, t.token), put(out, t.file_id);
    for (const ModelMaterialSetting& s : m.settings) {
        put(out, s.token);
        for (float v : s.value) put(out, v);
    }
    return out;
}

bool unpack_material(std::span<const uint8_t> in, ModelMaterial& out) {
    out.textures.clear();
    out.settings.clear();
    out.settings_read = false;
    if (in.size() < kPackedHead || take<uint8_t>(in) != kMaterialPack) return false;
    const bool read = take<uint8_t>(in) != 0;
    const uint64_t textures = take<uint32_t>(in), settings = take<uint32_t>(in);
    if (in.size() != textures * kPackedTexture + settings * kPackedSetting) return false;
    for (uint64_t i = 0; i < textures; ++i) {
        const uint64_t token = take<uint64_t>(in);
        out.textures.push_back({token, take<uint32_t>(in)});
    }
    for (uint64_t i = 0; i < settings; ++i) {
        ModelMaterialSetting s;
        s.token = take<uint32_t>(in);
        for (float& v : s.value) v = take<float>(in);
        out.settings.push_back(s);
    }
    out.settings_read = read;
    return true;
}

GuessRead read_model_materials(std::span<const uint8_t> modl, const nlohmann::json& tpl, std::vector<ModelMaterial>& out,
                               const GuessReadLimits& limits) {
    std::vector<uint32_t> textures;
    std::vector<ModelMaterial> found;
    const GuessRead r = read_model_references(modl, tpl, textures, limits, &found);
    out = r == GuessRead::Ok ? std::move(found) : std::vector<ModelMaterial>{};
    return r;
}

GuessRead read_model_textures(std::span<const uint8_t> modl, const nlohmann::json& tpl, std::vector<uint32_t>& out,
                              const GuessReadLimits& limits) {
    return read_model_references(modl, tpl, out, limits, nullptr);
}

std::string ModelParts::kind() const {
    std::string k;
    if (meshes) k += 'g';
    if (bound) k += 'b';
    if (animations) k += 'a';
    if (own_clip) k += 'c';
    if (imports_only) k += 'i';
    if (fallbacks) k += 'f';
    if (granny) k += 'r';
    if (skeleton) k += 's';
    if (!skeleton && rig_file_id) k += 'x';
    if (materials) k += 'm';
    return k.empty() ? "-" : k;
}

GuessRead read_model_parts(std::span<const uint8_t> modl, const nlohmann::json& tpl, ModelParts& out,
                           const GuessReadLimits& limits) {
    ModelParts p;
    const GuessRead r = guarded([&] {
        GuessReader rd(modl, tpl, limits);
        rd.open("MODL");
        rd.read_parts(p);
    });
    out = r == GuessRead::Ok ? p : ModelParts{};
    return r;
}

std::vector<uint32_t> read_font_links(std::span<const uint8_t> afnt, size_t max_links, bool* failed) {
    if (failed) *failed = true;
    const uint8_t* d = afnt.data();
    const size_t n = afnt.size();
    auto u16 = [&](size_t p) { return static_cast<uint32_t>(d[p] | (d[p + 1] << 8)); };
    auto u32 = [&](size_t p) { return u16(p) | (u16(p + 2) << 16); };
    if (n < 12 || d[0] != 'P' || d[1] != 'F' || std::memcmp(d + 8, "AFNT", 4) != 0) return {};
    // The table's own fields first (format/font_files.h, docs/research/gw2-fonts.md): the
    // files its fonts' slots name, and nothing that only looks like a reference. The
    // scan below stays for a table in a layout that reader does not know.
    if (const format::font::AfntTable table = format::font::read_afnt(d, n); table.ok && !table.fonts.empty()) {
        std::set<uint32_t> named;
        for (const format::font::AfntFont& f : table.fonts)
            for (uint32_t id : f.files)
                if (id) named.insert(id);
        if (named.size() > max_links) return {};  // more distinct ones than a clue holds: Failed
        if (failed) *failed = false;
        return {named.begin(), named.end()};
    }
    // Each chunk's data, as core::chunks() walks them: a 16-byte chunk header (fourcc,
    // then the size of what follows that size field), the data up to the chunk's end.
    // The packfile header's size is at byte 6. A chunk that runs past the payload is
    // read up to the payload's end only; the walk stops at a size below the header's.
    // The budget is the whole 16-bit words of the chunks' data, from each chunk's first
    // even offset to its end: every word the scan reads, its three-word lookahead
    // included, lies in them. The chunks are walked and their words counted first, and
    // a table over either cap fails before any word is scanned, rather than return part
    // of the links.
    struct Range {
        size_t begin, end;
    };
    std::vector<Range> ranges;
    size_t words = 0;
    for (size_t at = u16(6); at + 16 <= n;) {
        if (ranges.size() == kMaxFontChunks) return {};  // more chunks than any font table: Failed
        const uint32_t size = u32(at + 4);
        if (size < 8) break;
        const size_t end = static_cast<size_t>(std::min<uint64_t>(n, uint64_t(at) + 8 + size));
        const size_t begin = (at + 16 + 1) & ~size_t(1);
        if (end > begin) words += (end - begin) / 2;
        if (words > kMaxFontScanWords) return {};  // more than any font table: Failed
        ranges.push_back({begin, end});
        at = end;
    }
    std::set<uint32_t> found;
    for (const Range& r : ranges) {
        for (size_t p = r.begin; p + 6 <= r.end;) {
            const uint32_t lo = u16(p), hi = u16(p + 2);
            const bool ref = lo >= 0x100 && hi >= 0x100 && u16(p + 4) == 0;
            p += ref ? 6 : 2;
            if (!ref) continue;
            found.insert(0xFF00u * hi + lo - 0xFF00FFu);  // GuessReader::filename_at()
            if (found.size() > max_links) return {};      // more distinct ones than a clue holds: Failed
        }
    }
    if (failed) *failed = false;
    return {found.begin(), found.end()};
}

GuessRead read_map_models(std::span<const uint8_t> mapc, const nlohmann::json& tpl,
                          std::vector<std::pair<uint32_t, uint32_t>>& out, const GuessReadLimits& limits) {
    std::map<uint32_t, uint32_t> m;
    const GuessRead r = guarded([&] {
        GuessReader rd(mapc, tpl, limits);
        rd.open("mapc");
        rd.read_props(m);
    });
    out.clear();
    if (r == GuessRead::Ok) out.assign(m.begin(), m.end());
    return r;
}

GuessReadLimits index_clue_limits() {
    GuessReadLimits l;
    // The builder already holds the whole decompressed entry, so there is no size cap
    // here; the walk is bounded by the counts and the work budget. The largest map of a
    // retail Gw2.dat places 2,585 models 59,988 times (2026-12-06): a few reads each.
    l.max_raw_bytes = UINT64_MAX;
    l.max_decompressed_bytes = UINT64_MAX;
    l.max_work = 8000000;
    l.max_clue_textures = static_cast<uint32_t>(castlemist::db::kMaxClueTextures);
    l.max_clue_models = static_cast<uint32_t>(castlemist::db::kMaxCluePlacements);
    return l;
}

namespace {

/// db::EntryClues::kind of an ASND: "<codec>:<format byte>", "?" for data that is not a
/// whole audio file (an encrypted or partial one).
std::string asnd_kind(const std::vector<uint8_t>& bytes) {
    castlemist::audio::AsndInfo a;
    if (!castlemist::audio::parseAsnd(bytes.data(), bytes.size(), a)) return {};
    using namespace castlemist::audio;
    const char* codec = a.codec == CODEC_MP3    ? "mp3"
                        : a.codec == CODEC_OGG  ? "ogg"
                        : a.codec == CODEC_MP2  ? "mp2"
                        : a.codec == CODEC_MP1  ? "mp1"
                        : a.codec == CODEC_WAV  ? "wav"
                        : a.codec == CODEC_FLAC ? "flac"
                                                : "?";
    return std::string(codec) + ":" + std::to_string(a.format);
}

} // namespace

std::vector<std::pair<uint32_t, uint32_t>> read_text_manifest_files(const std::vector<uint8_t>& txtm,
                                                                     size_t max_files, bool* failed,
                                                                     TextManifest* manifest) {
    TextManifest result;
    if (manifest) *manifest = {};
    if (failed) *failed = true;
    std::vector<std::pair<uint32_t, uint32_t>> out;
    castlemist::core::PackfileHeader h;
    if (!castlemist::core::read_header(txtm, h)) return out;
    // The txtm chunk's bytes: its root at +16, its end at +8 + the size field (the size
    // counts what follows that field, core::chunks()). Everything read lies inside.
    size_t begin = 0, end = 0;
    for (const castlemist::core::PackfileChunk& c : castlemist::core::chunks(txtm))
        if (std::memcmp(c.name, "txtm", 4) == 0) {
            begin = c.root;
            end = static_cast<size_t>(std::min<uint64_t>(txtm.size(), uint64_t(c.offset) + 8 + c.size));
            break;
        }
    const castlemist::core::PackfileReader r(txtm, h.pointer_size);
    const size_t stride = r.array_ptr_size(), ptr = static_cast<size_t>(r.pointer_size());
    // The self-relative pointer at @p from, when it is set and its target leaves @p room
    // bytes inside the chunk. The delta is checked against the distance left in its
    // direction before it is applied, so no value, however large, overflows.
    auto target = [&](size_t from, size_t room, size_t& to) {
        const int64_t rel = r.sptr(from);
        if (rel == 0 || from < begin || from > end || end - begin < room) return false;
        const uint64_t mag = rel < 0 ? uint64_t(0) - static_cast<uint64_t>(rel) : static_cast<uint64_t>(rel);
        if (rel > 0 ? mag > (end - room) - std::min(from, end - room) || from > end - room : mag > from - begin)
            return false;
        to = rel > 0 ? from + static_cast<size_t>(mag) : from - static_cast<size_t>(mag);
        return to >= begin && to <= end - room;
    };
    // An array_ptr at @p at: its elements, when every one lies inside the chunk. A count
    // with a null pointer, or a span that leaves the chunk, is malformed.
    auto array = [&](size_t at, size_t elem, size_t& first, uint32_t& count) {
        if (at < begin || at > end || end - at < stride) return false;
        count = r.u32(at);
        if (count == 0) return true;
        if (!target(at + 4, 0, first)) return false;
        return count <= (end - first) / elem;
    };
    // TextPackManifest { dword stringsPerFile; TextPackLanguage languages[] } and
    // TextPackLanguage { filename filenames[] } (the template); a filename field is a
    // pointer to the reference. Several languages may share one filename array, so every
    // slot walked is charged to one budget of @p max_files, whatever it yields.
    size_t langs = 0, slots = 0;
    uint32_t nl = 0;
    if (end == 0 || !array(begin + 4, stride, langs, nl) || nl > kMaxTextPackLanguages) return {};
    result.per_file = r.u32(begin);
    if (manifest) result.files.resize(nl);
    for (uint32_t l = 0; l < nl; ++l) {
        size_t names = 0;
        uint32_t nf = 0;
        if (!array(langs + size_t(l) * stride, ptr, names, nf)) return {};
        if (nf > max_files - std::min(slots, max_files)) return {};  // over budget: Failed
        slots += nf;
        if (manifest) result.files[l].resize(nf);
        for (uint32_t j = 0; j < nf; ++j) {
            // A null filename, or one pointing outside the chunk, is skipped; the reference
            // (two 16-bit words) is decoded from the checked target.
            size_t to = 0;
            if (!target(names + size_t(j) * ptr, 4, to)) continue;
            const uint32_t f = castlemist::core::decode_fileref(r.u16(to), r.u16(to + 2));
            if (f) out.emplace_back(f, l);
            if (manifest) result.files[l][j] = f;
        }
    }
    if (manifest) *manifest = std::move(result);
    if (failed) *failed = false;
    return out;
}

std::vector<castlemist::db::ClueKind> index_clue_kinds() {
    if (kClueKindsSeen != kIndexClueRevision) return {};
    // Models are not here: revision 10 reads more of them. Neither are the texts, whose kinds
    // changed after revision 5 without a new number.
    return {
        {"ASND", "", 5, false},
        {"mapc", "", 5, true},
        {"", "dds", 5, false},
        {"", "png", 5, false},
        {"", "jpeg", 5, false},
        {"", "webp", 5, false},
    };
}

void read_index_clues(const std::string& type, const std::string& container, const std::vector<uint8_t>& bytes,
                      const nlohmann::json& tpl, castlemist::db::EntryClues& out) {
    out = {};
    if (type != "packfile") {
        // The catalogue's byte readers: no template, and nothing they read can fail.
        if (type == "text") {
            out.kind = castlemist::db::text_kind(bytes);
        } else if (type == "dds" || type == "png" || type == "jpeg" || type == "webp") {
            const castlemist::db::ImageSize s = castlemist::db::image_size(type, bytes);
            out.width = s.width;
            out.height = s.height;
        } else {
            return;  // not a clue entry: Failed
        }
        out.status = castlemist::db::ClueRead::Ok;
        return;
    }
    if (container == "ASND") {
        out.kind = asnd_kind(bytes);
        out.status = out.kind.empty() ? castlemist::db::ClueRead::Failed : castlemist::db::ClueRead::Ok;
        return;
    }
    if (container == "AFNT") {
        bool failed = false;
        for (uint32_t f : read_font_links(bytes, castlemist::db::kMaxClueLinks, &failed)) out.links.push_back({f, 0});
        out.status = failed ? castlemist::db::ClueRead::Failed : castlemist::db::ClueRead::Ok;
        return;
    }
    if (container == "txtm") {
        bool failed = false;
        for (const auto& [f, language] : read_text_manifest_files(bytes, castlemist::db::kMaxClueLinks, &failed))
            out.links.push_back({f, language + 1});
        out.status = failed || out.links.empty() ? castlemist::db::ClueRead::Failed : castlemist::db::ClueRead::Ok;
        return;
    }
    if (container == "cmaC") {
        using format::CollisionManifestRead;
        std::vector<format::CollisionManifestEntry> rows;
        const auto status = format::read_collision_manifest(bytes, tpl, rows);
        if (status == CollisionManifestRead::Ok) {
            out.status = castlemist::db::ClueRead::Ok;
            out.manifest_models.reserve(rows.size());
            for (auto& row : rows)
                out.manifest_models.push_back({row.model_file_id, row.collision_file_id, std::move(row.asset_path)});
        } else if (status == CollisionManifestRead::Unsupported) {
            out.status = castlemist::db::ClueRead::Unsupported;
        }
        return;
    }
    GuessRead r = GuessRead::NotModel;
    std::vector<ModelMaterial> materials;
    if (container == "MODL")
        r = read_model_references(bytes, tpl, out.textures, index_clue_limits(), &materials);
    else if (container == "mapc")
        r = read_map_models(bytes, tpl, out.placements, index_clue_limits());
    switch (r) {
    case GuessRead::Ok: out.status = castlemist::db::ClueRead::Ok; break;
    case GuessRead::Unsupported: out.status = castlemist::db::ClueRead::Unsupported; break;
    default: out.status = castlemist::db::ClueRead::Failed; break;
    }
    if (out.status != castlemist::db::ClueRead::Ok) {
        out.textures.clear();
        out.placements.clear();
        return;
    }
    for (const ModelMaterial& m : materials) {
        castlemist::db::ModelMaterialClue& c = out.materials.emplace_back();
        c.slot = m.slot;
        c.material_file_id = m.shader_file_id;
        c.texture_count = static_cast<uint32_t>(m.textures.size());
        c.look = m.look();
        c.file_count = static_cast<uint32_t>(
            std::count_if(m.textures.begin(), m.textures.end(), [](const auto& t) { return t.file_id != 0; }));
        if (m.settings_read) c.setting_count = static_cast<int32_t>(m.settings.size());
        c.main_texture = m.main_texture();
        c.data = pack_material(m);
    }
    // The parts are a second, separate read: a model whose textures read keeps them
    // whatever its other chunks hold, and then has no kind.
    if (container == "MODL") {
        ModelParts parts;
        if (read_model_parts(bytes, tpl, parts, index_clue_limits()) == GuessRead::Ok) {
            out.kind = parts.kind();
            if (parts.rig_file_id)
                out.links.push_back({parts.rig_file_id, castlemist::db::kModelRigLinkTag});
            // The label alone: what else a guess says needs other files, or says little.
            NameClues clues;
            if (read_guess_clues(bytes, tpl, clues, index_clue_limits()) == GuessRead::Ok) {
                clues.shape = {};
                const NameGuess g = guess_model_name(clues);
                if (g.source == GuessSource::ArtistLabel && out.kind.size() + 1 + g.text.size() <= castlemist::db::kMaxClueKindBytes)
                    out.kind += ' ' + g.text;
            }
        }
        // A model without one is only never found as similar.
        ModelPrint shape;
        if (read_model_print(bytes, tpl, shape, index_clue_limits()) == GuessRead::Ok)
            out.shape = pack_model_print(shape);
        castlemist::db::ModelFactsClue facts;
        if (read_model_facts(bytes, tpl, facts, index_clue_limits()) == GuessRead::Ok) out.model = facts;
    }
}

GuessRead decompress_for_guess(std::span<const uint8_t> raw, bool compressed, std::vector<uint8_t>& out,
                               const GuessReadLimits& limits) {
    out.clear();
    if (raw.size() > limits.max_raw_bytes) return GuessRead::TooLarge;
    if (!compressed) {
        if (raw.size() > limits.max_decompressed_bytes) return GuessRead::TooLarge;
        out.assign(raw.begin(), raw.end());
        return GuessRead::Ok;
    }
    // The declared size is the stream's own header (bytes 4..7, before the first CRC
    // at 0xFFFC). Check the guesser's own budget as well as the decoder's.
    if (castlemist::cmp::unframed_size(raw.size()) < 8) return GuessRead::Malformed;
    if (castlemist::cmp::compressed_entry_size(raw) >
        std::min(limits.max_decompressed_bytes, castlemist::cmp::max_entry_output))
        return GuessRead::TooLarge;
    try {
        out = castlemist::cmp::decompress_entry(raw);
        return GuessRead::Ok;
    } catch (const std::bad_alloc&) {
        out.clear();
        return GuessRead::TooLarge;
    } catch (const std::exception&) {
        out.clear();
        return GuessRead::ReadFailed;
    }
}

GuessRead read_entry_for_guess(const std::string& dat_path, const MftData& entry, std::vector<uint8_t>& out,
                               const GuessReadLimits& limits, const std::atomic<bool>* cancel) {
    out.clear();
    auto cancelled = [&] { return cancel && cancel->load(std::memory_order_relaxed); };
    if (entry.size == 0) return GuessRead::NotModel;
    if (entry.size > limits.max_raw_bytes) return GuessRead::TooLarge;  // before read_entry_bytes allocates it
    if (cancelled()) return GuessRead::Cancelled;
    std::vector<uint8_t> raw;
    try {
        raw = read_entry_bytes(dat_path, entry);
    } catch (const std::exception&) {
        return GuessRead::ReadFailed;
    }
    if (cancelled()) return GuessRead::Cancelled;
    const GuessRead r = decompress_for_guess(raw, entry.compression_flag != 0, out, limits);
    if (r == GuessRead::Ok && cancelled()) {
        out.clear();
        return GuessRead::Cancelled;
    }
    return r;
}

} // namespace castlemist::extract
