/// @file
/// @brief The material viewer's rows and session (castlemist/ui/shell_material.h).

#include "castlemist/ui/shell_material.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <set>
#include <thread>

#include <nlohmann/json.hpp>

#include "castlemist/native/amat_texture_role.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ui/shell_composite.h"

namespace castlemist::ui::shell {
namespace {

namespace ex = castlemist::extract;

const char kDot[] = " \xC2\xB7 ";

std::string thousands(uint64_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

std::string plural(uint64_t n, const char* one, const char* many) {
    return thousands(n) + " " + (n == 1 ? one : many);
}

std::string hex32(uint32_t v, int digits = 8) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%0*X", digits, v);
    return b;
}

std::string hex64(uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llX", static_cast<unsigned long long>(v));
    return b;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool valid(const ex::AmatView& doc, int index) { return index >= 0 && static_cast<size_t>(index) < doc.shaders.size(); }

const char* stage_label(model::AmatShaderStage stage) {
    switch (stage) {
        case model::AmatShaderStage::Vertex: return "vertex";
        case model::AmatShaderStage::Pixel: return "pixel";
        default: return "unknown";
    }
}

std::string texture_label(const ex::AmatView& doc, uint32_t textureIndex) {
    if (textureIndex == model::kAmatNoTexture) return "engine texture";
    // The renderer's mapping (game_shader.cpp): ids from 33 up are engine globals.
    if (model::amatGlobalRole(textureIndex) != model::AmatGlobalRole::None) return model::amatGlobalRoleLabel(textureIndex);
    std::string s = "slot " + std::to_string(textureIndex);
    if (textureIndex < doc.texture_slots.size()) s += " " + doc.texture_slots[textureIndex].name;
    return s;
}

} // namespace

// ---------------------------------------------------------------- labels --

std::string material_summary(const ex::AmatView& doc) {
    std::string s = doc.bgfx_version >= 0 ? "BGFX v" + std::to_string(doc.bgfx_version) : "no BGFX chunk";
    s += kDot + plural(doc.techniques.size(), "technique", "techniques");
    s += kDot + plural(doc.shaders.size(), "shader", "shaders");
    s += kDot + plural(doc.sampler_states.size(), "sampler", "samplers");
    return s;
}

std::vector<MaterialFact> material_facts(const ex::AmatView& doc) {
    std::vector<MaterialFact> out;
    if (doc.has_grmt) {
        out.push_back({"Sort order", std::to_string(doc.sort_order)});
        out.push_back({"Flags", hex32(doc.flags)});
        out.push_back({"Texture array range", std::to_string(doc.tex_array_range)});
        out.push_back({"Texture count", std::to_string(doc.tex_count)});
        if (doc.sort_tri) out.push_back({"Sort triangles", std::to_string(doc.sort_tri)});
        if (doc.proc_anim) out.push_back({"Procedural animation", std::to_string(doc.proc_anim)});
        if (doc.debug_flags) out.push_back({"Debug flags", hex32(doc.debug_flags)});
    }
    std::string stages = thousands(doc.vertex_shaders) + " vertex, " + thousands(doc.pixel_shaders) + " pixel";
    if (doc.unknown_shaders) stages += ", " + thousands(doc.unknown_shaders) + " unknown";
    out.push_back({"Shaders", std::move(stages)});
    out.push_back({"Effects", thousands(static_cast<uint64_t>(doc.effects))});
    if (!doc.sampler_states.empty()) {
        std::string s;
        for (size_t i = 0; i < doc.sampler_states.size(); ++i) {
            if (i) s += "  ";
            s += hex32(doc.sampler_states[i]);
        }
        out.push_back({"Sampler states", s});
    }
    std::string chunks;
    for (const auto& c : doc.chunks) {
        if (!chunks.empty()) chunks += kDot;
        chunks += c.fourcc + " v" + std::to_string(c.version);
    }
    if (!chunks.empty()) out.push_back({"Chunks", chunks});
    if (!doc.tool_description.empty()) out.push_back({"Description", doc.tool_description});
    for (const ex::AmatViewToolConstant& k : doc.tool_constants) {
        char b[96];
        std::snprintf(b, sizeof b, "%g, %g, %g, %g", k.value[0], k.value[1], k.value[2], k.value[3]);
        out.push_back({k.name, b});
    }
    return out;
}

std::vector<MaterialSlotChip> material_slot_chips(const ex::AmatView& doc) {
    std::vector<MaterialSlotChip> out;
    for (size_t i = 0; i < doc.texture_slots.size(); ++i) {
        const ex::AmatViewTextureSlot& s = doc.texture_slots[i];
        MaterialSlotChip c;
        c.index = std::to_string(i);
        c.name = s.name.empty() ? hex64(s.token) : s.name;
        c.tip = s.tool_name.empty() ? "token " + hex64(s.token) : s.tool_name + " (token " + hex64(s.token) + ")";
        out.push_back(std::move(c));
    }
    return out;
}

// ------------------------------------------------------------------- tree --

std::vector<MaterialTreeRow> material_tree_rows(const ex::AmatView& doc) {
    std::vector<MaterialTreeRow> out;
    for (size_t t = 0; t < doc.techniques.size(); ++t) {
        const ex::AmatViewTechnique& tech = doc.techniques[t];
        MaterialTreeRow h;
        h.kind = MaterialTreeKind::Technique;
        h.title = "Technique " + std::to_string(t);
        h.sub = (tech.quality_name.empty() ? std::string("quality") : tech.quality_name) + kDot + hex32(tech.quality);
        out.push_back(std::move(h));
        for (size_t p = 0; p < tech.passes.size(); ++p) {
            if (tech.passes.size() > 1) {
                MaterialTreeRow ph;
                ph.kind = MaterialTreeKind::Pass;
                ph.title = "Pass " + std::to_string(p);
                ph.sub = plural(tech.passes[p].effects.size(), "effect", "effects");
                out.push_back(std::move(ph));
            }
            for (const ex::AmatViewEffect& e : tech.passes[p].effects) {
                MaterialTreeRow r;
                r.kind = MaterialTreeKind::Effect;
                r.title = e.name.empty() ? hex64(e.token) : e.name;
                r.sub = "token " + hex64(e.token);
                r.state = ex::render_state_label(e.render_state);
                r.flags = ex::pass_flags_label(e.pass_flags);
                r.pixel = static_cast<int>(e.pixel_shader);
                for (const auto& v : e.vertex_shaders) r.vertex.push_back({static_cast<int>(v.variant), static_cast<int>(v.shader)});
                out.push_back(std::move(r));
            }
        }
    }
    return out;
}

// ------------------------------------------------------------ shader list --

std::string material_shader_users(const ex::AmatView& doc, int index) {
    if (!valid(doc, index)) return {};
    std::string out;
    std::set<std::string> seen;
    for (const ex::AmatViewShaderUse& u : doc.shaders[static_cast<size_t>(index)].users) {
        if (u.technique < 0 || static_cast<size_t>(u.technique) >= doc.techniques.size()) continue;
        const auto& passes = doc.techniques[static_cast<size_t>(u.technique)].passes;
        if (u.pass < 0 || static_cast<size_t>(u.pass) >= passes.size()) continue;
        const auto& effects = passes[static_cast<size_t>(u.pass)].effects;
        if (u.effect < 0 || static_cast<size_t>(u.effect) >= effects.size()) continue;
        const ex::AmatViewEffect& e = effects[static_cast<size_t>(u.effect)];
        std::string name = e.name.empty() ? hex64(e.token) : e.name;
        if (u.variant >= 0) name += "/" + std::to_string(u.variant);
        if (!seen.insert(name).second) continue;
        if (!out.empty()) out += ", ";
        out += name;
    }
    return out;
}

std::vector<MaterialShaderRow> material_shader_rows(const ex::AmatView& doc) {
    std::vector<MaterialShaderRow> out;
    out.reserve(doc.shaders.size());
    for (const ex::AmatViewShader& s : doc.shaders) {
        MaterialShaderRow r;
        r.index = s.index;
        r.label = "#" + std::to_string(s.index);
        r.stage = stage_label(s.stage);
        if (s.instructions >= 0) r.instructions = std::to_string(s.instructions) + " instr.";
        r.users = material_shader_users(doc, s.index);
        if (r.users.empty()) r.users = "not used by any effect";
        r.unproven = !s.container_proven;
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<int> material_shader_filter(const ex::AmatView& doc, const std::string& filter) {
    std::string f = lower(filter);
    while (!f.empty() && f.front() == ' ') f.erase(f.begin());
    while (!f.empty() && f.back() == ' ') f.pop_back();
    std::vector<int> out;
    const bool hash = !f.empty() && f[0] == '#';
    const std::string digits = hash ? f.substr(1) : f;
    const bool number = !digits.empty() && std::all_of(digits.begin(), digits.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
    for (const ex::AmatViewShader& s : doc.shaders) {
        bool keep = f.empty();
        if (!keep && number) keep = hash ? std::to_string(s.index) == digits : std::to_string(s.index).rfind(digits, 0) == 0;
        if (!keep && !hash) {
            const std::string stage = stage_label(s.stage);
            keep = stage.rfind(f, 0) == 0 || lower(material_shader_users(doc, s.index)).find(f) != std::string::npos ||
                   lower(s.profile).rfind(f, 0) == 0;
        }
        if (keep) out.push_back(s.index);
    }
    return out;
}

// ----------------------------------------------------------- one shader --

std::string material_shader_title(const ex::AmatView& doc, int index) {
    if (!valid(doc, index)) return {};
    return "Shader #" + std::to_string(index);
}

std::string material_shader_facts(const ex::AmatView& doc, int index) {
    if (!valid(doc, index)) return {};
    const ex::AmatViewShader& s = doc.shaders[static_cast<size_t>(index)];
    std::string out = stage_label(s.stage);
    if (!s.profile.empty()) out += kDot + s.profile;
    if (s.instructions >= 0) out += kDot + plural(static_cast<uint64_t>(s.instructions), "instruction", "instructions");
    out += kDot + s.container;
    if (!s.container_proven) out += " (UNPROVEN)";
    out += kDot + plural(s.blob.size(), "byte", "bytes");
    return out;
}

std::vector<MaterialInfoRow> material_shader_left(const ex::AmatView& doc, int index) {
    std::vector<MaterialInfoRow> out;
    if (!valid(doc, index)) return out;
    const ex::AmatViewShader& s = doc.shaders[static_cast<size_t>(index)];
    out.push_back({MaterialInfoKind::Heading, "Uniforms", thousands(s.uniforms.size()), ""});
    if (s.uniforms.empty()) out.push_back({MaterialInfoKind::Note, "None.", "", ""});
    for (const ex::AmatViewUniform& u : s.uniforms)
        out.push_back({MaterialInfoKind::Row, u.name, ex::uniform_type_label(u), ex::uniform_register_label(u)});
    if (s.cbuffer_size) out.push_back({MaterialInfoKind::Note, "Constant buffer cb0: " + plural(s.cbuffer_size, "byte", "bytes"), "", ""});
    if (!s.samplers.empty()) {
        out.push_back({MaterialInfoKind::Heading, "Textures", thousands(s.samplers.size()), ""});
        for (const ex::AmatViewSamplerBind& b : s.samplers) {
            const std::string name = b.name.empty() ? (b.token ? hex64(b.token) : "(no name)") : b.name;
            out.push_back({MaterialInfoKind::Row, name, texture_label(doc, b.texture_index),
                           "t" + std::to_string(b.texture_slot) + kDot + "state " + std::to_string(b.state_index)});
        }
    }
    if (!s.constant_names.empty()) {
        out.push_back({MaterialInfoKind::Heading, "Material constants", thousands(s.constant_names.size()), ""});
        for (size_t i = 0; i < s.constant_names.size(); ++i)
            out.push_back({MaterialInfoKind::Row, s.constant_names[i].empty() ? "(empty token)" : s.constant_names[i],
                           "token", "#" + std::to_string(i)});
    }
    return out;
}

std::vector<MaterialInfoRow> material_shader_right(const ex::AmatView& doc, int index) {
    std::vector<MaterialInfoRow> out;
    if (!valid(doc, index)) return out;
    const ex::AmatViewShader& s = doc.shaders[static_cast<size_t>(index)];
    auto signature = [&](const char* title, const std::vector<ex::AmatViewSignature>& sig, const char* prefix) {
        out.push_back({MaterialInfoKind::Heading, title, thousands(sig.size()), ""});
        if (sig.empty()) out.push_back({MaterialInfoKind::Note, "None.", "", ""});
        for (const ex::AmatViewSignature& e : sig)
            out.push_back({MaterialInfoKind::Row, e.semantic, prefix + std::to_string(e.reg) + (e.mask.empty() ? "" : "." + e.mask), e.type});
    };
    signature("Inputs", s.inputs, "v");
    signature("Outputs", s.outputs, "o");
    if (s.stage == model::AmatShaderStage::Vertex || !s.attributes.empty()) {
        out.push_back({MaterialInfoKind::Heading, "Vertex attributes", thousands(s.attributes.size()), ""});
        std::string a;
        for (const std::string& x : s.attributes) a += (a.empty() ? "" : ", ") + x;
        out.push_back({MaterialInfoKind::Note, a.empty() ? "None." : a, "", ""});
    }
    if (!s.container_proven) {
        out.push_back({MaterialInfoKind::Heading, "UNPROVEN", "", ""});
        out.push_back({MaterialInfoKind::Note, "The blob's layers do not add up to its size (" + s.container +
                                                   "). What is shown is what could be read.", "", ""});
    }
    if (s.second_binary_size)
        out.push_back({MaterialInfoKind::Note, (doc.second_binary_field.empty() ? std::string("Second binary") : doc.second_binary_field) +
                                                   ": " + plural(s.second_binary_size, "byte", "bytes") + ", not shown (format UNPROVEN)", "", ""});
    return out;
}

// ---------------------------------------------------------------- session --

namespace {

ImagePixels thumbnail(const ModelPreview& model, int size, bool alpha_test = true) {
    auto view = ripper::three_quarter_top_view();
    view.alpha_test = alpha_test;
    view.background = {0, 0, 0, 0};
    auto img = ripper::render_thumbnail(model, size, view);
    for (size_t i = 3; i < img.px.size(); i += 4)
        if (img.px[i])
            return {img.w, img.h, std::make_shared<const std::vector<uint8_t>>(std::move(img.px)), "mesh"};
    return {};
}

// The AMAT defines slots. The selected model supplies the actual texture.
// Draw the three faces visible from three_quarter_top_view, each with the full UV square.
ImagePixels sample_cube(ModelPreview& model, uint32_t slot) {
    model.meshes.clear();
    auto& mesh = model.meshes.emplace_back();
    mesh.materialIndex = slot;
    for (int axis = 0; axis < 3; ++axis) {
        const auto start = static_cast<uint32_t>(mesh.vertices.size());
        for (int corner = 0; corner < 4; ++corner) {
            GVertex v{};
            v.u = static_cast<float>(corner & 1);
            v.v = static_cast<float>(corner >> 1);
            v.px = axis == 0 ? 0.f : v.u;
            v.py = axis == 1 ? 0.f : axis == 0 ? 1.f - v.u : v.v;
            v.pz = axis == 2 ? 0.f : v.v;
            v.nx = axis == 0 ? -1.f : 0.f;
            v.ny = axis == 1 ? -1.f : 0.f;
            v.nz = axis == 2 ? -1.f : 0.f;
            mesh.vertices.push_back(v);
        }
        for (uint32_t i : {0u, 1u, 2u, 2u, 1u, 3u}) mesh.indices.push_back(start + i);
    }
    return thumbnail(model, 192, false);  // show the entire atlas, including masked texels
}

} // namespace

struct MaterialSession::Impl : std::enable_shared_from_this<MaterialSession::Impl> {
    Env env;
    MaterialState state;   // UI thread
    bool dead = false;     // UI thread
    std::atomic<uint64_t> gen{0};

    struct Job {
        uint64_t gen = 0;
        uint32_t base = 0;
        std::shared_ptr<const std::vector<uint8_t>> bytes;
        std::shared_ptr<CompositeSource> source;
        std::shared_ptr<const MaterialModels> models;
        bool refresh = false;
        int row = -1;
        bool automatic = false;
    };
    std::mutex m;
    std::condition_variable cv;
    std::deque<Job> jobs;
    bool quit = false;
    int in_hand = 0;
    std::thread worker;

    // The UI keeps the lazy source across AMAT selections. Only render() opens or
    // reads it. A job in flight keeps its own reference if the view closes.
    std::string dat_path;
    std::shared_ptr<CompositeSource> source;
    bool refresh_pending = false;

    void refresh() {
        if (!state.base) return;
        if (state.loading) {
            refresh_pending = true;
            return;
        }
        if (!state.doc) return;
        state.models.reset();
        state.usage = "Looking up models...";
        state.preview_row = -1;
        state.previewing = false;
        state.preview = {};
        state.cube = {};
        state.preview_note.clear();
        {
            std::lock_guard<std::mutex> lk(m);
            jobs.push_back({++gen, state.base, {}, source, {}, true});
        }
        cv.notify_all();
        if (env.changed) env.changed();
    }

    void pick(int row, bool automatic) {
        if (!state.models || row < 0 || static_cast<size_t>(row) >= state.models->size()) return;
        if (row == state.preview_row && state.preview.valid()) return;
        state.preview_row = row;
        state.previewing = true;
        state.preview = {};
        state.cube = {};
        state.preview_note = "Rendering...";
        {
            std::lock_guard<std::mutex> lk(m);
            jobs.push_back({++gen, state.base, {}, source, state.models, false, row, automatic});
        }
        cv.notify_all();
    }

    void render(const Job& job) {
        ImagePixels pixels, cube;
        int selected = job.row;
        // Try a few alternatives for the initial view. An explicit choice stays put.
        const int end = std::min(static_cast<int>(job.models->size()), job.row + (job.automatic ? 4 : 1));
        for (int i = job.row; i < end && gen == job.gen; ++i) {
            const auto& use = (*job.models)[static_cast<size_t>(i)];
            if (!use.file_id || (!env.load && !job.source)) continue;
            try {
                auto model = env.load ? env.load(use.file_id) : job.source->model(use.file_id);
                if (!model || gen != job.gen) continue;
                std::erase_if(model->meshes, [&](const ModelMeshCPU& mesh) {
                    if (mesh.materialIndex >= model->materials.size() ||
                        mesh.indices.size() < 3 || mesh.vertices.empty()) return true;
                    const auto id = model->materials[mesh.materialIndex].materialFile;
                    return id != use.material_file_id &&
                           std::ranges::find(use.other_material_ids, id) == use.other_material_ids.end();
                });
                if (model->meshes.empty()) continue;
                auto image = thumbnail(*model, 448);
                if (!image.valid()) continue;
                if (!pixels.valid()) {
                    pixels = image;
                    selected = i;
                }
                // Prefer a textured example over a plain mesh on the first open.
                const auto textured = std::find_if(model->meshes.begin(), model->meshes.end(),
                    [&](const ModelMeshCPU& mesh) {
                        const int t = model->materials[mesh.materialIndex].diffuseTex;
                        return t >= 0 && static_cast<size_t>(t) < model->textures.size() &&
                               !model->textures[t].rgba.empty();
                    });
                if (textured != model->meshes.end()) {
                    cube = sample_cube(*model, textured->materialIndex);
                    if (cube.valid()) {
                        pixels = image;
                        selected = i;
                        break;
                    }
                }
            } catch (const std::exception&) {
                // A single unreadable model does not invalidate the material or its list.
            }
        }
        if (!env.post || gen != job.gen) return;
        env.post([self = weak_from_this(), g = job.gen, pixels, cube, selected] {
            auto s = self.lock();
            if (!s || s->dead || g != s->gen) return;
            s->state.previewing = false;
            s->state.preview = pixels;
            s->state.cube = cube;
            s->state.preview_row = selected;
            s->state.preview_note = pixels.valid() ? "" : "No visible mesh for this material.";
            if (s->env.changed) s->env.changed();
        });
    }

    void run() {
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lk(m);
                cv.wait(lk, [&] { return quit || !jobs.empty(); });
                if (quit) return;
                job = std::move(jobs.back());   // only the newest counts
                jobs.clear();
                ++in_hand;
            }
            if (job.models) render(job);
            else read(job);
            {
                std::lock_guard<std::mutex> lk(m);
                --in_hand;
            }
            cv.notify_all();
        }
    }

    void read(const Job& job) {
        std::shared_ptr<const ex::AmatView> doc;
        std::shared_ptr<const MaterialModels> models;
        std::string why, lookup_error;
        if (!job.refresh && job.gen == gen.load()) {
            try {
                const std::shared_ptr<const nlohmann::json> tpl = env.tpl ? env.tpl() : nullptr;
                if (job.gen != gen.load()) {
                    // Superseded or shutting down while the template loaded: skip the read.
                } else if (!tpl) why = "No struct template is loaded, so the material file cannot be read.";
                else if (!job.bytes) why = "The entry has no bytes.";
                else {
                    auto d = std::make_shared<ex::AmatView>(ex::read_material(*job.bytes, *tpl));
                    if (!d->ok() && d->shaders.empty() && d->chunks.empty()) why = d->error;
                    doc = std::move(d);
                }
            } catch (const std::exception& e) {
                why = e.what();
            }
        }
        if ((doc || job.refresh) && job.base && gen == job.gen && (env.models || job.source)) {
            try {
                auto rows = env.models ? env.models(job.base) : db::material_models(job.base, &lookup_error);
                if (rows) models = std::make_shared<const MaterialModels>(std::move(*rows));
            } catch (const std::exception& e) {
                lookup_error = e.what();
            }
        }
        const std::weak_ptr<Impl> self = weak_from_this();
        const uint64_t g = job.gen;
        if (env.post) {
            env.post([self, g, doc, why, models, lookup_error, refresh = job.refresh] {
                auto s = self.lock();
                if (!s || s->dead || g != s->gen.load()) return;
                if (!refresh) {
                    s->state.loading = false;
                    s->state.doc = doc;
                    s->state.error = why.empty() && doc && !doc->ok() ? doc->error : why;
                    ++s->state.serial;
                    if (s->refresh_pending && doc) {
                        s->refresh_pending = false;
                        s->refresh();
                        return;
                    }
                }
                s->state.models = models;
                if (models) s->state.usage = "Used by " + plural(models->size(), "model", "models");
                else if (!lookup_error.empty()) s->state.usage = lookup_error;
                else if (s->state.base) s->state.usage = "Build index to see models using this material.";
                else s->state.usage = "Open this material in Gw2.dat to see its models.";
                s->pick(0, true);
                if (s->env.changed) s->env.changed();
            });
        }
    }
};

MaterialSession::MaterialSession(Env env) : impl_(std::make_shared<Impl>()) {
    impl_->env = std::move(env);
    impl_->worker = std::thread([i = impl_.get()] { i->run(); });
}

MaterialSession::~MaterialSession() {
    impl_->dead = true;
    ++impl_->gen;   // a job in hand skips whatever it has not started
    {
        std::lock_guard<std::mutex> lk(impl_->m);
        impl_->quit = true;
    }
    impl_->cv.notify_all();
    if (impl_->worker.joinable()) impl_->worker.join();
}

const MaterialState& MaterialSession::state() const { return impl_->state; }

void MaterialSession::open(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes, std::string dat_path) {
    const uint64_t g = ++impl_->gen;
    impl_->state = MaterialState{};
    impl_->refresh_pending = false;
    if (dat_path != impl_->dat_path) {
        impl_->dat_path = std::move(dat_path);
        impl_->source.reset();
        if (!impl_->dat_path.empty() && !impl_->env.load)
            impl_->source = composite_dat_source(impl_->dat_path);
    }
    impl_->state.base = base;
    impl_->state.loading = true;
    impl_->state.serial = g * 2;
    {
        std::lock_guard<std::mutex> lk(impl_->m);
        impl_->jobs.push_back({g, base, std::move(bytes), impl_->source, {}});
    }
    impl_->cv.notify_all();
    if (impl_->env.changed) impl_->env.changed();
}

void MaterialSession::preview(int row) {
    impl_->pick(row, false);
    if (impl_->env.changed) impl_->env.changed();
}

void MaterialSession::refresh_models() { impl_->refresh(); }

void MaterialSession::close() {
    impl_->source.reset();
    impl_->dat_path.clear();
    if (impl_->state.base || impl_->state.loading || impl_->state.doc || !impl_->state.error.empty())
        entry_pending();
}

void MaterialSession::entry_pending() {
    const uint64_t g = ++impl_->gen;
    {
        std::lock_guard<std::mutex> lk(impl_->m);
        impl_->jobs.clear();
    }
    impl_->state = MaterialState{};
    impl_->state.serial = g * 2;
    if (impl_->env.changed) impl_->env.changed();
}

void MaterialSession::drain() {
    std::unique_lock<std::mutex> lk(impl_->m);
    impl_->cv.wait(lk, [&] { return impl_->jobs.empty() && impl_->in_hand == 0; });
}

bool MaterialSession::idle() const {
    std::lock_guard<std::mutex> lk(impl_->m);
    return impl_->jobs.empty() && impl_->in_hand == 0;
}

} // namespace castlemist::ui::shell
