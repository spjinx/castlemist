/// @file
/// @brief The add-ons' controller: castlemist/ui/shell_addons.h.

#include "castlemist/ui/shell_addons.h"

#include "detail/tool_worker.h"

#include "castlemist/exportgltf/simple_obj.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/ui/model_surface.h"

#include <windows.h>

#include <algorithm>
#include <utility>

namespace castlemist::ui::shell {
namespace fs = std::filesystem;

namespace {

constexpr int kTextColumns = 110, kCellColumnsMost = 60;

/// How many characters @p utf8 has, at most @p most.
int length_of(const std::string& utf8, int most) {
    int n = 0;
    for (const char c : utf8)
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80 && ++n >= most) break;
    return n;
}

AddonPart made_part(addon::Part&& from) {
    AddonPart p;
    p.kind = from.kind;
    p.name = std::move(from.name);
    switch (p.kind) {
    case addon::Part::Kind::Text: {
        TextOptions options;
        options.detect = false;
        options.line_numbers = false;
        std::string end = p.name.size() > 3 ? p.name.substr(p.name.size() - 3) : "";
        std::ranges::transform(end, end.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
        options.lang = end == ".md" ? TextLang::Documentation : TextLang::Plain;
        p.text = TextDocument::build(from.text, options);
        p.rows = text_layout(*p.text, kTextColumns);
        p.note = p.text->note();
        break;
    }
    case addon::Part::Kind::Table:
        p.table = std::move(from.table);
        for (size_t c = 0; c < p.table.columns.size(); ++c) {
            int w = std::max(3, length_of(p.table.columns[c], kCellColumnsMost));
            for (size_t r = 0; r < std::min<size_t>(p.table.rows.size(), 5000); ++r) w = std::max(w, length_of(p.table.rows[r][c], kCellColumnsMost));
            p.widths.push_back(w);
        }
        if (p.table.cut) p.note = "The table is too large: some of it was left out.";
        break;
    case addon::Part::Kind::Picture: p.picture = std::move(from.picture); break;
    case addon::Part::Kind::Model:
        p.model = addon_model(from.model);
        p.note = std::move(from.model.note);
        break;
    }
    return p;
}

} // namespace

const char* const kAddonWarning =
    "An add-on is somebody else's program and can do everything on this PC that you can do: switch it on only if you trust the person who made it.";

std::shared_ptr<const ModelPreview> addon_model(const addon::Model& from) {
    auto out = std::make_shared<ModelPreview>();
    for (const addon::Picture& p : from.pictures) {
        ModelTextureCPU t;
        t.width = static_cast<int>(p.width), t.height = static_cast<int>(p.height);
        t.mipCount = 1;
        t.fmt = "PNG", t.channels = "RGBA";
        t.rgba = p.rgba;
        out->textures.push_back(std::move(t));
    }
    for (const addon::Model::Material& m : from.materials) {
        ModelMaterialCPU to;
        to.index = static_cast<uint32_t>(out->materials.size());
        to.materialName = m.name;
        std::copy(m.colour.begin(), m.colour.end(), to.tint);
        const bool drawn = m.picture >= 0 && static_cast<size_t>(m.picture) < from.pictures.size() && !from.pictures[static_cast<size_t>(m.picture)].rgba.empty();
        if (drawn) to.diffuseTex = m.picture;
        else to.flat = ModelMaterialCPU::Flat::Solid;
        out->materials.push_back(std::move(to));
    }
    ModelMaterialCPU grey;   // for a mesh without a material
    grey.index = static_cast<uint32_t>(out->materials.size());
    grey.flat = ModelMaterialCPU::Flat::Solid;
    grey.tint[0] = grey.tint[1] = grey.tint[2] = 0.78f;
    out->materials.push_back(std::move(grey));

    constexpr auto k = static_cast<float>(exportgltf::kGameUnitsPerMetre);
    for (const addon::Model::Mesh& m : from.meshes) {
        if (m.indices.size() < 3) continue;
        ModelMeshCPU to;
        to.meshName = to.meshLabel = m.name;
        to.materialIndex = m.material >= 0 ? static_cast<uint32_t>(m.material) : grey.index;
        to.vertices.reserve(m.points.size());
        // Metres with Y up to the game's space, which is the other-handed one, so the triangles turn
        // too. A model's front (+Z) looks at the camera a view starts with.
        for (const addon::Model::Point& p : m.points) {
            GVertex v{};
            v.px = p.at[0] * k, v.py = -p.at[2] * k, v.pz = -p.at[1] * k;
            v.nx = p.normal[0], v.ny = -p.normal[2], v.nz = -p.normal[1];
            v.u = p.uv[0], v.v = p.uv[1];
            for (auto& uv : v.uv1) uv[0] = v.u, uv[1] = v.v;
            to.vertices.push_back(v);
        }
        to.indices.reserve(m.indices.size());
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) to.indices.insert(to.indices.end(), {m.indices[i], m.indices[i + 2], m.indices[i + 1]});
        to.vertexCount = static_cast<uint32_t>(to.vertices.size());
        out->meshes.push_back(std::move(to));
    }
    if (out->meshes.empty()) return nullptr;
    out->radius = 0;
    fit_model_bounds(*out);
    return out;
}

std::string addon_table_text(const addon::Table& table) {
    std::string out;
    const auto line = [&out](const std::vector<std::string>& cells) {
        for (size_t i = 0; i < cells.size(); ++i) {
            if (i) out += '\t';
            for (const char c : cells[i]) out += c == '\t' || c == '\n' ? ' ' : c;
        }
        out += "\r\n";
    };
    line(table.columns);
    for (const auto& row : table.rows) line(row);
    return out;
}

// ----------------------------------------------------------------- tool --

AddonTool::Host AddonTool::app_host() {
    Host h;
    h.folder = default_addons_folder();
    h.switches = default_addon_switches_file();
    return h;
}

AddonTool::AddonTool(Host host) : host_(std::move(host)), worker_(std::make_unique<ToolWorker>()) {}

AddonTool::~AddonTool() {
    // What runs ends now, and its folder is deleted, before Castlemist can be gone.
    if (stop_) *stop_ = true;
    worker_->wait_idle();
}

void AddonTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

const addon::Listed* AddonTool::find(const std::string& id) const {
    const auto it = std::ranges::find(list_, id, &addon::Listed::id);
    return it == list_.end() ? nullptr : &*it;
}

fs::path AddonTool::folder_of(const std::string& id) const {
    const addon::Listed* one = find(id);
    return one ? one->folder : fs::path();
}

void AddonTool::took(std::vector<addon::Listed> list) {
    list_ = std::move(list);
    looked_ = true;
}

void AddonTool::look() {
    ++looking_;
    worker_->post(0, "", [this, gen = ++look_gen_, folder = host_.folder, file = host_.switches](Gw2Dat*) -> ToolWorker::Done {
        auto list = std::make_shared<std::vector<addon::Listed>>(addon::list_addons(folder, addon::Switches(file)));
        return [this, gen, list] {
            --looking_;
            if (gen == look_gen_) took(std::move(*list));
            emit(Rows);
        };
    });
    emit(Rows);
}

std::vector<AddonTool::Row> AddonTool::rows() const {
    std::vector<Row> out;
    for (const addon::Listed& a : list_) {
        Row r;
        r.id = r.name = a.id;
        r.on = a.state == addon::State::On;
        r.can_switch = a.state != addon::State::Broken;
        r.trouble = a.why;
        if (a.manifest) {
            const addon::Manifest& m = *a.manifest;
            r.name = m.name + (m.version.empty() ? "" : " " + m.version);
            r.by = m.author.empty() ? "It does not say who made it" : "By " + m.author;
            r.about = m.about;
            r.files = "For: " + addon::files_text(m);
        }
        if (const auto e = errors_.find(a.id); e != errors_.end() && r.trouble.empty()) r.trouble = e->second;
        out.push_back(std::move(r));
    }
    return out;
}

void AddonTool::switch_on(const std::string& id) {
    const addon::Listed* shown = find(id);
    if (!shown || !shown->manifest || shown->state == addon::State::Broken) return;
    ++looking_;
    worker_->post(0, "", [this, gen = ++look_gen_, was = *shown, folder = host_.folder, file = host_.switches](Gw2Dat*) -> ToolWorker::Done {
        std::string error;
        addon::Switches switches(file);
        const std::string print = addon::fingerprint(was.folder, error);
        const addon::Listed now = addon::look_at(was.folder, nullptr);
        const auto same = [](const addon::Manifest& a, const addon::Manifest& b) {
            return a.name == b.name && a.version == b.version && a.author == b.author && a.about == b.about && a.files == b.files;
        };
        if (print.empty()) {
        } else if (!now.manifest || !same(*now.manifest, *was.manifest)) {
            error = "Its files changed just now. Look at it again, then switch it on.";
        } else {
            switches.set(was.id, print, error);
        }
        auto list = std::make_shared<std::vector<addon::Listed>>(addon::list_addons(folder, switches));
        return [this, gen, list, id = was.id, error] {
            --looking_;
            errors_.erase(id);
            if (!error.empty()) errors_[id] = "It could not be switched on: " + error;
            if (gen == look_gen_) took(std::move(*list));
            emit(Rows);
        };
    });
    emit(Rows);
}

void AddonTool::switch_off(const std::string& id) {
    if (run_.running && run_.id == id) stop();
    ++looking_;
    worker_->post(0, "", [this, gen = ++look_gen_, id, folder = host_.folder, file = host_.switches](Gw2Dat*) -> ToolWorker::Done {
        std::string error;
        addon::Switches switches(file);
        switches.set(id, "", error);
        auto list = std::make_shared<std::vector<addon::Listed>>(addon::list_addons(folder, switches));
        return [this, gen, list, id, error] {
            --looking_;
            errors_.erase(id);
            if (!error.empty()) errors_[id] = "It could not be switched off: " + error;
            if (gen == look_gen_) took(std::move(*list));
            emit(Rows);
        };
    });
    emit(Rows);
}

bool AddonTool::any_on() const {
    return std::ranges::any_of(list_, [](const addon::Listed& a) { return a.state == addon::State::On; });
}

std::vector<AddonTool::Offer> AddonTool::offers(const addon::FileFacts& file) const {
    std::vector<Offer> out;
    for (const addon::Listed& a : list_)
        if (a.state == addon::State::On && a.manifest && addon::fits(*a.manifest, file)) out.push_back({a.id, a.manifest->name});
    return out;
}

void AddonTool::start(const std::string& id, AddonFile file) {
    const addon::Listed* a = find(id);
    if (!a || a->state != addon::State::On || !a->manifest || !file.bytes) return;
    if (stop_) *stop_ = true;
    stop_ = std::make_shared<std::atomic<bool>>(false);
    run_ = {};
    run_.id = id;
    run_.name = a->manifest->name;
    run_.author = a->manifest->author;
    run_.file = file.title;
    run_.running = true;
    started_ = std::chrono::steady_clock::now();
    worker_->run([this, gen = ++run_gen_, id, folder = a->folder, stop = stop_, file = std::move(file), host = host_]() -> ToolWorker::Done {
        // Read again: only a fingerprint the user said yes to starts anything.
        const std::string on_with = addon::Switches(host.switches).on_with(id);
        addon::Outcome o;
        auto parts = std::make_shared<std::vector<AddonPart>>();
        if (on_with.empty()) {
            o.error = "The add-on is switched off.";
            o.changed = true;
        } else {
            addon::Request request;
            request.bytes = *file.bytes;
            request.base_id = file.base_id;
            request.file_ids = file.file_ids;
            try {
                o = addon::run(folder, on_with, request, host.limits, stop.get(), host.temp);
                for (addon::Part& p : o.answer.parts) parts->push_back(made_part(std::move(p)));
            } catch (const std::exception&) {
                o = {};
                o.error = "Its answer could not be read: there is not enough memory.";
                parts->clear();
            }
            o.answer.parts.clear();
        }
        return [this, gen, id, parts, o = std::move(o)] {
            errors_.erase(id);
            if (!o.ok && !o.stopped) errors_[id] = "Last time: " + o.error;
            if (gen == run_gen_) {
                run_.running = false;
                run_.error = o.ok ? "" : o.error;
                run_.said = o.ok ? "" : o.said;
                run_.seconds = o.seconds;
                run_.parts = std::move(*parts);
                for (const std::string& n : o.answer.notes) run_.notes += (run_.notes.empty() ? "" : " ") + n;
            }
            emit(gen == run_gen_ ? Rows | Answer : Rows);
            if (o.changed) look();   // it is off now, and the list says why
        };
    });
    emit(Answer);
}

void AddonTool::stop() {
    if (stop_) *stop_ = true;
}

double AddonTool::running_for() const {
    return run_.running ? std::chrono::duration<double>(std::chrono::steady_clock::now() - started_).count() : run_.seconds;
}

void AddonTool::wait_idle() { worker_->wait_idle(); }

} // namespace castlemist::ui::shell
