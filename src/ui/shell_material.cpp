/// @file
/// @brief The material viewer's rows and session (castlemist/ui/shell_material.h).

#include "castlemist/ui/shell_material.h"

#include <algorithm>
#include <array>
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
#include "castlemist/render/material_preview.h"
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
    s += kDot + plural(doc.shaders.size(), "program", "programs");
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
    out.push_back({"Programs", std::move(stages)});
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
    return "Program #" + std::to_string(index);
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
        out.push_back({MaterialInfoKind::Heading, "Settings from the material", thousands(s.constant_names.size()), ""});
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

constexpr int kPictureSize = 512;
constexpr int kShaderTextureMax = 1024;   // plenty for a picture this size, and quick to upload

const char kGameShaderLabel[] = "Drawn with the game shader";
const char kSimpleLabel[] = "Simple look: color texture only";

ImagePixels thumbnail(const ModelPreview& model, ripper::ThumbnailView view) {
    view.background = {0, 0, 0, 0};
    auto img = ripper::render_thumbnail(model, kPictureSize, view);
    for (size_t i = 3; i < img.px.size(); i += 4)
        if (img.px[i])
            return {img.w, img.h, std::make_shared<const std::vector<uint8_t>>(std::move(img.px)), "mesh"};
    return {};
}

/// The model's parts that use the material. Every model is framed by the same rule: what
/// is drawn fills the picture.
ImagePixels model_picture(const ModelPreview& model) {
    auto view = ripper::three_quarter_top_view();
    view.frame_drawn = true;
    return thumbnail(model, view);
}

/// The diffuse texture of material @p slot alone on a shape. The AMAT defines slots; the
/// selected model supplies the actual texture. Leaves the shape as model's only mesh.
ImagePixels shape_picture(ModelPreview& model, uint32_t slot, ex::PreviewShape shape) {
    model.meshes.clear();
    model.meshes.push_back(ex::preview_shape_mesh(shape));
    model.meshes.back().materialIndex = slot;
    // The shapes stand on +Z: from the front, a little to the side and from above.
    auto view = shape == ex::PreviewShape::Flat ? ripper::view_along({0, 1, 0}, {0, 0, 1})
                                                : ripper::view_along({0.5f, 0.75f, -0.5f}, {0, 0, 1});
    view.alpha_test = false;  // show the entire atlas, including masked texels
    return thumbnail(model, view);
}

ex::PreviewShape preview_shape(MaterialShape shape) {
    switch (shape) {
        case MaterialShape::Box: return ex::PreviewShape::Box;
        case MaterialShape::Flat: return ex::PreviewShape::Flat;
        default: return ex::PreviewShape::Sphere;
    }
}

/// Keeps only the textures the shader samples, at most kShaderTextureMax a side.
void trim_textures(MaterialShader& s) {
    std::set<int> used;
    for (const GameSamplerCPU& b : s.material.samplers) used.insert(b.gameTex);
    for (size_t t = 0; t < s.textures.textures.size(); ++t) {
        ModelTextureCPU& tex = s.textures.textures[t];
        if (!used.contains(static_cast<int>(t))) {
            tex = {};   // the indices of the others must not move
            continue;
        }
        while (std::max(tex.width, tex.height) > kShaderTextureMax &&
               tex.rgba.size() >= static_cast<size_t>(tex.width) * tex.height * 4) {
            const int w = std::max(1, tex.width / 2), h = std::max(1, tex.height / 2);
            std::vector<uint8_t> half(static_cast<size_t>(w) * h * 4);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    for (size_t c = 0; c < 4; ++c) {
                        unsigned sum = 2;
                        for (const int yy : {2 * y, std::min(2 * y + 1, tex.height - 1)})
                            for (const int xx : {2 * x, std::min(2 * x + 1, tex.width - 1)})
                                sum += tex.rgba[(static_cast<size_t>(yy) * tex.width + xx) * 4 + c];
                        half[(static_cast<size_t>(y) * w + x) * 4 + c] = static_cast<uint8_t>(sum / 4);
                    }
            tex.rgba = std::move(half);
            tex.width = w;
            tex.height = h;
        }
    }
}

/// More than one colour: a shader that needs what only the game has can leave the
/// picture blank.
bool shows_something(const std::vector<uint8_t>& rgba) {
    for (size_t i = 4; i + 3 < rgba.size(); i += 4)
        for (size_t c = 0; c < 3; ++c)
            if (std::abs(rgba[i + c] - rgba[c]) > 3) return true;
    return false;
}

} // namespace

bool material_shader_usable(const MaterialShader& shader, bool from_model) {
    if (!shader.material.ok) return false;
    return std::ranges::none_of(shader.material.samplers, [&](const GameSamplerCPU& s) {
        if (s.engineRole || s.gameTex >= 0) return false;   // the renderer stands in for the engine's own
        return !from_model || s.role == "diffuse";
    });
}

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
        bool bare = false;   // no model uses it: the shader alone
        std::shared_ptr<const MaterialModels> known;   // read(): the models, no need to ask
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

    // The shapes the game shader drew (UI thread), by PreviewShape: made when first
    // shown, kept until the shader changes. Tried and invalid: it could not.
    struct Drawn {
        bool tried = false;
        ImagePixels pixels;
    };
    std::array<Drawn, 3> drawn;

    const ImagePixels& shader_picture(ex::PreviewShape shape) {
        Drawn& d = drawn[static_cast<size_t>(shape)];
        if (d.tried) return d.pixels;
        d.tried = true;
        std::vector<uint8_t> rgba;
        const std::array<float, 3> back = env.backdrop ? env.backdrop() : std::array<float, 3>{0.17f, 0.18f, 0.20f};
        const bool ok = env.draw ? env.draw(*state.shader, shape, kPictureSize, rgba)
                                 : render::render_material_preview(state.shader->material, state.shader->textures,
                                                                   kPictureSize, rgba, shape, back);
        if (ok && shows_something(rgba))
            d.pixels = {kPictureSize, kPictureSize, std::make_shared<const std::vector<uint8_t>>(std::move(rgba)), "shader"};
        return d.pixels;
    }

    void clear_pictures() {
        state.preview = state.sphere = state.cube = state.flat = {};
        state.preview_note.clear();
        state.shader.reset();
        state.shading = false;
        state.picture_slot = -1;
        drawn = {};
    }

    // Decides the one picture on show. UI thread, before every env.changed().
    void compose() {
        state.has_models = state.models && !state.models->empty();
        state.shown = state.shape;
        if (!state.has_models && state.shader && state.shown == MaterialShape::Model) state.shown = MaterialShape::Sphere;
        state.can_preview = state.has_models || state.shader;
        MaterialPicture p;
        if (state.shown == MaterialShape::Model) {
            p.pixels = state.preview;
        } else {
            if (state.shader) p.pixels = shader_picture(preview_shape(state.shown));
            p.game_shader = p.pixels.valid();
            if (!p.game_shader && !state.shading)
                p.pixels = state.shown == MaterialShape::Sphere ? state.sphere
                           : state.shown == MaterialShape::Box  ? state.cube
                                                                : state.flat;
        }
        if (p.pixels.valid()) p.label = p.game_shader ? kGameShaderLabel : kSimpleLabel;
        else if (state.previewing || state.shading) p.note = "Drawing...";
        else if (state.has_models)
            p.note = state.shown == MaterialShape::Model || !state.preview.valid()
                         ? state.preview_note
                         : env.of_material ? "This material has no color texture."
                                           : "The material on this model has no color texture.";
        else if (state.shader) p.note = "This shader cannot be drawn without a model.";
        else if (state.models) p.note = "No model uses this shader, so there are no textures to show it with.";
        else if (state.doc) p.note = "The picture needs a model that uses this shader.";
        state.picture = std::move(p);
    }

    // Another entry: everything goes but the shape picked.
    void reset_state() {
        const MaterialShape shape = state.shape;
        state = MaterialState{};
        state.shape = shape;
        drawn = {};
    }

    void changed() {
        compose();
        if (env.changed) env.changed();
    }

    void refresh() {
        if (!state.base) return;
        if (state.loading) {
            refresh_pending = true;
            return;
        }
        if (!state.doc) return;
        state.models.reset();
        state.materials.reset();
        state.usage = "Looking up models...";
        state.preview_row = -1;
        state.previewing = false;
        clear_pictures();
        {
            std::lock_guard<std::mutex> lk(m);
            jobs.push_back({++gen, state.base, {}, source, {}, true});
        }
        cv.notify_all();
        changed();
    }

    void pick(int row, bool automatic) {
        if (!state.models || row < 0 || static_cast<size_t>(row) >= state.models->size()) return;
        if (row == state.preview_row && state.preview.valid()) return;
        state.preview_row = row;
        state.previewing = true;
        clear_pictures();
        {
            std::lock_guard<std::mutex> lk(m);
            jobs.push_back({++gen, state.base, {}, source, state.models, false, row, automatic});
        }
        cv.notify_all();
    }

    // No model to show it on: see whether the material's own shader can do without one.
    void pick_bare() {
        if (!state.doc || !state.base || !(env.shader || source)) return;
        state.shading = true;
        {
            std::lock_guard<std::mutex> lk(m);
            Job job;
            job.gen = ++gen;
            job.base = state.base;
            job.source = source;
            job.bare = true;
            jobs.push_back(std::move(job));
        }
        cv.notify_all();
    }

    // The worker's second step: the game shaders of the material the pictures show, with
    // the textures @p model already decoded. Nothing to show for it is no error.
    void load_shader(const Job& job, uint32_t model_file, uint32_t index, ModelPreview* model) {
        std::shared_ptr<MaterialShader> shader;
        try {
            if (env.shader) {
                shader = env.shader(model_file, index, job.base);
            } else if (job.source) {
                shader = std::make_shared<MaterialShader>();
                if (model) shader->textures.textures = std::move(model->textures);
                shader->material = job.source->game_material(model_file, index, job.base, shader->textures);
            }
            if (shader && !material_shader_usable(*shader, model_file != 0)) shader.reset();
            if (shader) trim_textures(*shader);
        } catch (const std::exception&) {
            shader.reset();
        }
        if (!env.post || gen != job.gen) return;
        env.post([self = weak_from_this(), g = job.gen, shader] {
            auto s = self.lock();
            if (!s || s->dead || g != s->gen) return;
            s->state.shading = false;
            s->state.shader = shader;
            s->drawn = {};
            s->changed();
        });
    }

    void render(const Job& job) {
        ImagePixels pixels, sphere, cube, flat;
        std::shared_ptr<ModelPreview> shown;   // the model on show, and the material it shows
        uint32_t shown_index = 0;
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
                    if (use.slot >= 0) return model->materials[mesh.materialIndex].index != static_cast<uint32_t>(use.slot);
                    const auto id = model->materials[mesh.materialIndex].materialFile;
                    return id != use.material_file_id &&
                           std::ranges::find(use.other_material_ids, id) == use.other_material_ids.end();
                });
                if (model->meshes.empty()) continue;
                auto image = model_picture(*model);
                if (!image.valid()) continue;
                // Prefer a textured example over a plain mesh on the first open.
                const auto textured = std::find_if(model->meshes.begin(), model->meshes.end(),
                    [&](const ModelMeshCPU& mesh) {
                        const int t = model->materials[mesh.materialIndex].diffuseTex;
                        return t >= 0 && static_cast<size_t>(t) < model->textures.size() &&
                               !model->textures[t].rgba.empty();
                    });
                const bool has_texture = textured != model->meshes.end();
                if (!pixels.valid() || has_texture) {
                    const uint32_t slot = (has_texture ? textured : model->meshes.begin())->materialIndex;
                    pixels = image;
                    selected = i;
                    shown = model;
                    shown_index = model->materials[slot].index;
                    if (has_texture) {
                        sphere = shape_picture(*model, slot, ex::PreviewShape::Sphere);
                        cube = shape_picture(*model, slot, ex::PreviewShape::Box);
                        flat = shape_picture(*model, slot, ex::PreviewShape::Flat);
                    }
                }
                if (has_texture) break;
            } catch (const std::exception&) {
                // A single unreadable model does not invalidate the material or its list.
            }
        }
        if (!env.post || gen != job.gen) return;
        const bool shading = shown && (env.shader || job.source);
        env.post([self = weak_from_this(), g = job.gen, pixels, sphere, cube, flat, selected, shading,
                  slot = shown ? static_cast<int>(shown_index) : -1] {
            auto s = self.lock();
            if (!s || s->dead || g != s->gen) return;
            s->state.previewing = false;
            s->state.preview = pixels;
            s->state.sphere = sphere;
            s->state.cube = cube;
            s->state.flat = flat;
            s->state.shading = shading;
            s->state.preview_row = selected;
            s->state.picture_slot = slot;
            s->state.preview_note = pixels.valid() ? "" : s->env.of_material ? "No visible part wears this material." : "No visible part uses this shader.";
            s->changed();
        });
        if (shading) load_shader(job, (*job.models)[static_cast<size_t>(selected)].file_id, shown_index, shown.get());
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
            if (job.bare) load_shader(job, 0, 0, nullptr);
            else if (job.models) render(job);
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
        std::shared_ptr<const MaterialModels> models = job.known;
        std::optional<size_t> materials;
        std::string why, lookup_error;
        if (!job.refresh && job.gen == gen.load()) {
            try {
                const std::shared_ptr<const nlohmann::json> tpl = env.tpl ? env.tpl() : nullptr;
                if (job.gen != gen.load()) {
                    // Superseded or shutting down while the template loaded: skip the read.
                } else if (!tpl) why = "No struct template is loaded, so the shader file cannot be read.";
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
        if (!models && (doc || job.refresh) && job.base && gen == job.gen && (env.models || job.source)) {
            try {
                size_t n = 0;
                if (env.materials) materials = env.materials(job.base);
                else if (!env.models && db::count_materials(n, job.base) == db::MaterialsAnswer::Ok) materials = n;
                auto rows = env.models ? env.models(job.base) : db::material_models(job.base, &lookup_error);
                if (rows) models = std::make_shared<const MaterialModels>(std::move(*rows));
            } catch (const std::exception& e) {
                lookup_error = e.what();
            }
        }
        const std::weak_ptr<Impl> self = weak_from_this();
        const uint64_t g = job.gen;
        if (env.post) {
            env.post([self, g, doc, why, models, materials, lookup_error, refresh = job.refresh] {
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
                s->state.materials = materials;
                const std::string on = models ? plural(models->size(), "model", "models") : std::string();
                if (models) s->state.usage = "Used by " + (materials ? plural(*materials, "material", "materials") + " on " + on : on);
                else if (!lookup_error.empty()) s->state.usage = lookup_error;
                else if (s->state.base) s->state.usage = "To see the materials and models that use this shader, choose File > Update the Index.";
                else s->state.usage = "Open this shader in Gw2.dat to see the models that use it.";
                if (models && !models->empty()) s->pick(0, true);
                else s->pick_bare();
                s->changed();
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

void MaterialSession::open(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes, std::string dat_path,
                           std::shared_ptr<const MaterialModels> models) {
    const uint64_t g = ++impl_->gen;
    impl_->reset_state();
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
        Impl::Job job;
        job.gen = g;
        job.base = base;
        job.bytes = std::move(bytes);
        job.source = impl_->source;
        job.known = std::move(models);
        impl_->jobs.push_back(std::move(job));
    }
    impl_->cv.notify_all();
    impl_->changed();
}

void MaterialSession::preview(int row) {
    impl_->pick(row, false);
    impl_->changed();
}

void MaterialSession::set_shape(MaterialShape shape) {
    impl_->state.shape = shape;
    impl_->changed();
}

void MaterialSession::backdrop_changed() {
    impl_->drawn = {};
    if (impl_->state.shader) impl_->changed();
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
    impl_->reset_state();
    impl_->state.serial = g * 2;
    impl_->changed();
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
