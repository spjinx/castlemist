/// @file
/// @brief The composite data viewer's part preview and session
///        (castlemist/ui/shell_composite.h): a part's mesh drawn with its texture,
///        and one worker thread that parses the file and draws parts.
///
/// Threads, as in the audio viewers' session (shell_audio_session.cpp). The public
/// calls run on the UI thread: they bump a generation and queue a job. The worker owns
/// the archive handle; what it finds goes back through Env::post as a closure over
/// CompositeState, dropped when the generation has moved on. CompositeState is only
/// ever touched on the UI thread.

#include "castlemist/ui/shell_composite.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <deque>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/material_edit.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ripper/thumbnail.h"

namespace castlemist::ui::shell {
namespace {

namespace cmp = castlemist::composite;
namespace rp = castlemist::ripper;

const char kSep[] = " \xC2\xB7 ";     // " · "
const char kTimes[] = " \xC3\x97 ";   // " × "

bool is_skin(const ModelPreview& m, const ModelMeshCPU& mesh) {
    if (mesh.materialIndex >= m.materials.size()) return false;
    std::string name = m.materials[mesh.materialIndex].materialName;
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return name.find("skin") != std::string::npos;
}

bool has_texture(const ModelPreview& m, const ModelMeshCPU& mesh) {
    if (mesh.materialIndex >= m.materials.size()) return false;
    const int t = m.materials[mesh.materialIndex].diffuseTex;
    return t >= 0 && static_cast<size_t>(t) < m.textures.size() && m.textures[static_cast<size_t>(t)].width > 0 &&
           !m.textures[static_cast<size_t>(t)].rgba.empty();
}

ImagePixels pixels_of(int w, int h, std::vector<uint8_t> rgba, std::string format) {
    ImagePixels p;
    p.width = w;
    p.height = h;
    p.rgba = std::make_shared<const std::vector<uint8_t>>(std::move(rgba));
    p.format = std::move(format);
    return p;
}

/// The texture at 2x into the atlas from (ax, ay), clipped to the atlas.
void blit_2x(rp::ImageRgba& atlas, const ModelTextureCPU& tex, int ax, int ay) {
    for (int y = 0; y < tex.height * 2; ++y) {
        const int dy = ay + y;
        if (dy < 0 || dy >= atlas.h) continue;
        for (int x = 0; x < tex.width * 2; ++x) {
            const int dx = ax + x;
            if (dx < 0 || dx >= atlas.w) continue;
            const uint8_t* s = &tex.rgba[(static_cast<size_t>(y / 2) * tex.width + x / 2) * 4];
            uint8_t* d = &atlas.px[(static_cast<size_t>(dy) * atlas.w + dx) * 4];
            for (int c = 0; c < 4; ++c) d[c] = s[c];
        }
    }
}

} // namespace

PartPreview compose_part_preview(const cmp::Composite& comp, const cmp::CompositeFileData& fd, const ModelPreview* model,
                                 const ModelTextureCPU* texture, int size) {
    PartPreview out;
    const bool tex_ok = texture && texture->width > 0 && texture->height > 0 &&
                        texture->rgba.size() >= static_cast<size_t>(texture->width) * texture->height * 4;
    if (tex_ok) {
        out.texture = pixels_of(texture->width, texture->height, texture->rgba, texture->fmt);
        out.texture_note = "texture " + std::to_string(fd.texture_base) + kSep + std::to_string(texture->width) + kTimes +
                           std::to_string(texture->height) + (texture->fmt.empty() ? "" : kSep + texture->fmt);
    } else if (fd.texture_base) {
        out.texture_note = "texture " + std::to_string(fd.texture_base) + " did not decode";
    } else {
        out.texture_note = "no texture";
    }
    if (!model) {
        out.mesh_note = fd.mesh_base ? "mesh " + std::to_string(fd.mesh_base) + " did not load" : "no mesh";
        return out;
    }

    ModelPreview m = *model;
    // Hanging hair and cloth can be cloth pieces only (no static mesh): drawn in their
    // authored rest shape, as the Character Ripper exports them.
    size_t cloth = 0;
    for (const ClothPieceCPU& cp : m.clothPieces) {
        if (cp.vertices.empty() || cp.indices.size() < 3) continue;
        ModelMeshCPU mesh;
        mesh.vertices = cp.vertices;
        mesh.indices = cp.indices;
        mesh.materialIndex = cp.materialIndex;
        mesh.meshName = "cloth";
        m.meshes.push_back(std::move(mesh));
        ++cloth;
    }
    if (m.meshes.empty()) {
        out.mesh_note = "mesh " + std::to_string(fd.mesh_base) + " has no geometry";
        return out;
    }
    size_t tris = 0;
    for (const ModelMeshCPU& mesh : m.meshes) tris += mesh.indices.size() / 3;
    std::string where;
    if (tex_ok) {
        // Which meshes address the atlas, and where: the research note's rule.
        const cmp::BlitRectSet* set = fd.blit_set < comp.blit_sets.size() ? &comp.blit_sets[fd.blit_set] : nullptr;
        std::vector<rp::MeshUvInfo> infos;
        for (const ModelMeshCPU& mesh : m.meshes) {
            rp::MeshUvInfo info;
            info.verts = mesh.vertices.size();
            info.umin = info.vmin = std::numeric_limits<float>::max();
            info.umax = info.vmax = -std::numeric_limits<float>::max();
            for (const GVertex& v : mesh.vertices) {
                const float u = rp::wrap_uv(v.u), vv = rp::wrap_uv(v.v);
                info.umin = std::min(info.umin, u);
                info.umax = std::max(info.umax, u);
                info.vmin = std::min(info.vmin, vv);
                info.vmax = std::max(info.vmax, vv);
            }
            info.skin = is_skin(m, mesh);
            infos.push_back(info);
        }
        std::optional<cmp::BlitRect> rect;
        if (set) rect = rp::choose_armor_rect(*set, infos);
        if (set && !rect) {
            // Body parts are skin meshes themselves: the rect holding most of any mesh.
            std::vector<rp::MeshUvInfo> all = infos;
            for (rp::MeshUvInfo& i : all) i.skin = false;
            rect = rp::choose_armor_rect(*set, all);
        }
        int target = -1;  // the texture's index in m.textures
        if (rect && set) {
            rp::ImageRgba atlas{static_cast<int>(rp::kAtlasSize), static_cast<int>(rp::kAtlasSize), {}};
            atlas.px.assign(static_cast<size_t>(atlas.w) * atlas.h * 4, 150);
            for (size_t i = 3; i < atlas.px.size(); i += 4) atlas.px[i] = 255;
            blit_2x(atlas, *texture, static_cast<int>(rect->x0), static_cast<int>(rect->y0));
            ModelTextureCPU t;
            t.fileId = fd.texture_base;
            t.width = atlas.w;
            t.height = atlas.h;
            t.rgba = std::move(atlas.px);
            t.fmt = "atlas";
            m.textures.push_back(std::move(t));
            target = static_cast<int>(m.textures.size() - 1);
            for (size_t k = 0; k < set->rects.size(); ++k)
                if (set->rects[k].x0 == rect->x0 && set->rects[k].y0 == rect->y0 && set->rects[k].x1 == rect->x1 &&
                    set->rects[k].y1 == rect->y1) {
                    out.atlas_rect = static_cast<int>(k);
                    break;
                }
            where = "drawn in rect " + std::to_string(out.atlas_rect) + " of " + set->name;
        } else {
            // UVs over the whole square (some hair styles): the texture itself.
            m.textures.push_back(*texture);
            target = static_cast<int>(m.textures.size() - 1);
            where = "texture over the whole mesh";
        }
        // Materials that sample the runtime atlas have no texture of their own.
        for (ModelMeshCPU& mesh : m.meshes) {
            if (has_texture(m, mesh) || mesh.materialIndex >= m.materials.size()) continue;
            m.materials[mesh.materialIndex].diffuseTex = target;
        }
        // A mesh without a material gets one that points at the texture.
        bool bare = false;
        for (const ModelMeshCPU& mesh : m.meshes) bare = bare || mesh.materialIndex >= m.materials.size();
        if (bare) {
            ModelMaterialCPU mat;
            mat.diffuseTex = target;
            m.materials.push_back(mat);
            for (ModelMeshCPU& mesh : m.meshes)
                if (mesh.materialIndex >= m.materials.size() - 1) mesh.materialIndex = static_cast<uint32_t>(m.materials.size() - 1);
        }
    }
    // Heads face the camera; the rest turn three quarters to show their shape.
    const bool head = fd.type >= 4 && fd.type <= 7;
    rp::ThumbnailView view = head ? rp::front_view() : rp::three_quarter_top_view();
    view.background = {40, 42, 48, 255};
    rp::ImageRgba img = rp::render_thumbnail(m, size, view);
    out.mesh = pixels_of(img.w, img.h, std::move(img.px), "mesh");
    out.mesh_note = "mesh " + std::to_string(fd.mesh_base) + kSep + std::to_string(m.meshes.size()) +
                    (m.meshes.size() == 1 ? " mesh" : " meshes") +
                    (cloth ? " (" + std::to_string(cloth) + " cloth)" : std::string()) + kSep +
                    composite_count_label(tris) + " triangles" +
                    (where.empty() ? "" : kSep + where);
    return out;
}

// ---------------------------------------------------------------- source --

namespace {

/// The archive, opened on the worker at the first read; tried again on the next call
/// when it did not open.
class DatSource final : public CompositeSource {
public:
    explicit DatSource(std::string path) : path_(std::move(path)) {}
    std::shared_ptr<ModelPreview> model(uint32_t fileId) override {
        ensure();
        ::ModelLoadOptions o;
        o.wantGame = false;
        return ::load_model_by_fileid(dat_, fileId, o);
    }
    bool texture(uint32_t fileId, ModelTextureCPU& out) override {
        ensure();
        return ::decode_texture_rgba(dat_, fileId, out);
    }
    GameMaterial game_material(uint32_t modelFile, uint32_t index, uint32_t materialBase,
                               ModelPreview& textures) override {
        namespace ex = castlemist::extract;
        ensure();
        const auto tpl = castlemist::tpl::get_or_auto_load();
        if (!tpl) return {};
        const ex::TextureLookup lookup = ex::model_texture_lookup(dat_, textures, nullptr);
        GameMaterial current;
        current.index = index;
        if (modelFile) {
            const std::vector<ex::ModelMaterialRef> refs = ex::load_model_materials(dat_, *tpl, modelFile);
            const castlemist::model::Material* source = ex::find_model_material(refs, index);
            if (!source) return {};
            return ex::rebuild_game_material(dat_, *tpl, current, source, ex::MaterialEdit{}, lookup);
        }
        const std::vector<uint32_t> ids = get_by_file_id(dat_, materialBase);
        if (ids.empty()) return {};
        castlemist::model::Material bare{};
        bare.materialFile = ids.front();
        return ex::rebuild_game_material(dat_, *tpl, current, &bare, ex::MaterialEdit{}, lookup);
    }

private:
    void ensure() {
        if (opened_) return;
        if (path_.empty()) throw std::runtime_error("no archive is open");
        Gw2Dat dat;
        try {
            load_dat_file(dat, path_);
        } catch (const std::exception& e) {
            throw std::runtime_error(std::string("the archive did not open: ") + e.what());
        }
        dat_ = std::move(dat);
        opened_ = true;
    }
    std::string path_;
    Gw2Dat dat_;
    bool opened_ = false;
};

} // namespace

std::unique_ptr<CompositeSource> composite_dat_source(const std::string& datPath) {
    return std::make_unique<DatSource>(datPath);
}

// --------------------------------------------------------------- session --

struct CompositeSession::Impl : std::enable_shared_from_this<CompositeSession::Impl> {
    Env env;
    CompositeState state;   // UI thread
    bool dead = false;      // UI thread

    std::atomic<uint64_t> gen{0};       // the entry on show
    std::atomic<uint64_t> previewGen{0};

    struct Job {
        std::function<void()> run;
        std::function<void(const std::string&)> fail;
    };
    std::thread thread;
    mutable std::mutex m;
    std::condition_variable cv, idle_cv;
    std::deque<Job> jobs;
    bool stop = false;
    bool running = false;

    // Worker-owned.
    std::unique_ptr<CompositeSource> source;
    std::shared_ptr<const CompositeDoc> doc;

    void submit(std::function<void()> job, std::function<void(const std::string&)> fail) {
        {
            std::lock_guard<std::mutex> lock(m);
            if (stop) return;
            jobs.push_back(Job{std::move(job), std::move(fail)});
            if (!thread.joinable()) thread = std::thread([this] { run(); });
        }
        cv.notify_one();
    }

    void run() {
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(m);
                running = false;
                if (jobs.empty()) idle_cv.notify_all();
                cv.wait(lock, [this] { return stop || !jobs.empty(); });
                if (stop) return;
                job = std::move(jobs.front());
                jobs.pop_front();
                running = true;
            }
            std::string why;
            try {
                job.run();
                continue;
            } catch (const std::exception& e) {
                why = e.what();
            } catch (...) {
                why = "an unknown error";
            }
            try {
                if (job.fail) job.fail(why.empty() ? std::string("an unknown error") : why);
            } catch (...) {
            }
        }
    }

    void post(uint64_t g, std::function<void(CompositeState&)> update) {
        if (!env.post) return;
        env.post([self = shared_from_this(), g, update = std::move(update)] {
            if (self->dead || self->gen.load() != g) return;
            update(self->state);
            ++self->state.serial;
            if (self->env.changed) self->env.changed();
        });
    }

    void job_open(uint64_t g, std::shared_ptr<const std::vector<uint8_t>> bytes) {
        if (gen.load() != g) return;
        doc.reset();
        std::string error;
        std::optional<cmp::Composite> comp = cmp::parse_composite(*bytes, &error);
        if (!comp) {
            post(g, [error](CompositeState& s) {
                s.loading = false;
                s.error = error.empty() ? std::string("the file did not read") : error;
            });
            return;
        }
        std::shared_ptr<const CompositeDoc> d = make_composite_doc(std::move(*comp));
        doc = d;
        post(g, [d](CompositeState& s) {
            s.loading = false;
            s.doc = d;
        });
    }

    void job_preview(uint64_t g, uint64_t p, int race, int part) {
        if (gen.load() != g || previewGen.load() != p) return;
        if (!doc || race < 0 || static_cast<size_t>(race) >= doc->parts.size() || part < 0 ||
            static_cast<size_t>(part) >= doc->parts[static_cast<size_t>(race)].size())
            throw std::runtime_error("no such part");
        const cmp::CompositeFileData& fd = *doc->parts[static_cast<size_t>(race)][static_cast<size_t>(part)].fd;
        if (!source && env.open) source = env.open();
        if (!source) throw std::runtime_error("no archive is open");
        std::shared_ptr<ModelPreview> model = fd.mesh_base ? source->model(fd.mesh_base) : nullptr;
        if (previewGen.load() != p) return;
        ModelTextureCPU tex;
        const bool have_tex = fd.texture_base && source->texture(fd.texture_base, tex);
        if (previewGen.load() != p) return;
        auto preview = std::make_shared<const PartPreview>(
            compose_part_preview(*doc->comp, fd, model.get(), have_tex ? &tex : nullptr, env.thumb));
        post(g, [self = shared_from_this(), p, preview](CompositeState& s) {
            if (self->previewGen.load() != p) return;
            s.preview_loading = false;
            s.preview = preview;
            ++s.preview_serial;
        });
    }
};

CompositeSession::CompositeSession(Env env) : impl_(std::make_shared<Impl>()) { impl_->env = std::move(env); }

CompositeSession::~CompositeSession() {
    impl_->dead = true;
    {
        std::lock_guard<std::mutex> lock(impl_->m);
        impl_->stop = true;
        impl_->jobs.clear();
    }
    impl_->cv.notify_all();
    if (impl_->thread.joinable()) impl_->thread.join();
}

const CompositeState& CompositeSession::state() const { return impl_->state; }

void CompositeSession::open(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes) {
    const uint64_t g = ++impl_->gen;
    ++impl_->previewGen;
    CompositeState& s = impl_->state;
    const uint64_t serial = s.serial, preview_serial = s.preview_serial;
    s = CompositeState{};
    s.serial = serial + 1;
    s.preview_serial = preview_serial + 1;
    s.base = base;
    s.open = true;
    s.loading = true;
    if (!bytes) {
        s.loading = false;
        s.error = "no bytes";
        return;
    }
    std::weak_ptr<Impl> weak = impl_;
    impl_->submit([weak, g, bytes] {
                      if (auto self = weak.lock()) self->job_open(g, bytes);
                  },
                  [weak, g](const std::string& why) {
                      if (auto self = weak.lock())
                          self->post(g, [why](CompositeState& st) {
                              st.loading = false;
                              st.error = "the file did not read: " + why;
                          });
                  });
}

void CompositeSession::close() {
    ++impl_->gen;
    ++impl_->previewGen;
    CompositeState& s = impl_->state;
    const uint64_t serial = s.serial, preview_serial = s.preview_serial;
    s = CompositeState{};
    s.serial = serial + 1;
    s.preview_serial = preview_serial + 1;
    std::weak_ptr<Impl> weak = impl_;
    impl_->submit([weak] {
                      if (auto self = weak.lock()) self->doc.reset();
                  },
                  {});
}

void CompositeSession::preview_part(int race, int part) {
    CompositeState& s = impl_->state;
    if (!s.doc) return;
    const uint64_t g = impl_->gen.load();
    const uint64_t p = ++impl_->previewGen;
    s.preview_race = race;
    s.preview_part = part;
    s.preview_loading = true;
    s.preview_error.clear();
    s.preview.reset();
    ++s.preview_serial;
    ++s.serial;
    std::weak_ptr<Impl> weak = impl_;
    impl_->submit([weak, g, p, race, part] {
                      if (auto self = weak.lock()) self->job_preview(g, p, race, part);
                  },
                  [weak, g, p](const std::string& why) {
                      if (auto self = weak.lock())
                          self->post(g, [self, p, why](CompositeState& st) {
                              if (self->previewGen.load() != p) return;
                              st.preview_loading = false;
                              st.preview_error = "The part did not draw: " + why;
                              ++st.preview_serial;
                          });
                  });
}

void CompositeSession::drain() {
    std::unique_lock<std::mutex> lock(impl_->m);
    impl_->idle_cv.wait(lock, [this] { return impl_->stop || (impl_->jobs.empty() && !impl_->running); });
}

bool CompositeSession::idle() const {
    std::lock_guard<std::mutex> lock(impl_->m);
    return impl_->jobs.empty() && !impl_->running;
}

CompositeSession::Env composite_session_env(const std::string& datPath) {
    CompositeSession::Env env;
    env.open = [datPath] { return composite_dat_source(datPath); };
    return env;
}

} // namespace castlemist::ui::shell
