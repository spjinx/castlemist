/// @file
/// @brief The export for 3D printing's controller (castlemist/ui/shell_print.h).

#include "castlemist/ui/shell_print.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/pose_view.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_tools.h"
#include "detail/app_state.h"
#include "detail/tool_worker.h"

namespace castlemist::ui::shell {

namespace eg = castlemist::exportgltf;
namespace r = castlemist::render;

namespace {

std::string number_text(double v) {
    char b[32];
    std::snprintf(b, sizeof b, v < 100 ? "%.1f" : "%.0f", v);
    std::string s = b;
    if (s.size() > 2 && s.ends_with(".0")) s.resize(s.size() - 2);
    return s;
}

} // namespace

std::shared_ptr<const ModelPreview> print_picture(const eg::PrintMesh& main, const eg::PrintMesh& extra) {
    auto out = std::make_shared<ModelPreview>();
    for (const uint32_t c : {0xC8C8C8u, kSeeThroughColour, kGlowColour}) {
        ModelMaterialCPU m;
        m.index = static_cast<uint32_t>(out->materials.size());
        m.flat = ModelMaterialCPU::Flat::Solid;
        for (int k = 0; k < 3; ++k) m.tint[k] = static_cast<float>(c >> (16 - 8 * k) & 255) / 255;
        out->materials.push_back(std::move(m));
    }
    for (const eg::PrintMesh* from : {&main, &extra})
        for (uint32_t kind = 0; kind < 3; ++kind) {
            ModelMeshCPU mesh;
            mesh.materialIndex = kind;
            std::vector<uint32_t> at(from->points.size(), UINT32_MAX);
            for (size_t i = 0; i < from->triangles.size(); ++i) {
                if ((from->kind.empty() ? 0u : static_cast<uint32_t>(from->kind[i])) != kind) continue;
                uint32_t id[3];
                for (size_t k = 0; k < 3; ++k) {
                    uint32_t& v = at[from->triangles[i][k]];
                    if (v == UINT32_MAX) {
                        v = static_cast<uint32_t>(mesh.vertices.size());
                        const auto& p = from->points[from->triangles[i][k]];
                        GVertex g{};
                        g.px = p[0], g.py = p[1], g.pz = -p[2];   // the game's space: Z down
                        mesh.vertices.push_back(g);
                    }
                    id[k] = v;
                }
                const GVertex &a = mesh.vertices[id[0]], &b = mesh.vertices[id[1]], &c = mesh.vertices[id[2]];
                const float e[3] = {b.px - a.px, b.py - a.py, b.pz - a.pz}, f[3] = {c.px - a.px, c.py - a.py, c.pz - a.pz};
                const float n[3] = {e[2] * f[1] - e[1] * f[2], e[0] * f[2] - e[2] * f[0], e[1] * f[0] - e[0] * f[1]};   // out: Z is turned over
                for (const uint32_t v : id) {
                    GVertex& g = mesh.vertices[v];
                    g.nx += n[0], g.ny += n[1], g.nz += n[2];
                    mesh.indices.push_back(v);
                }
            }
            if (mesh.indices.empty()) continue;
            for (GVertex& g : mesh.vertices) {
                const float l = std::sqrt(g.nx * g.nx + g.ny * g.ny + g.nz * g.nz);
                if (l > 0) g.nx /= l, g.ny /= l, g.nz /= l;
                else g.nz = -1;
            }
            mesh.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
            out->meshes.push_back(std::move(mesh));
        }
    if (out->meshes.empty()) return nullptr;
    out->radius = 0;
    fit_model_bounds(*out);
    return out;
}

std::optional<double> parse_mm(const std::string& text) {
    std::string t;
    for (const char c : text)
        if (c != ' ' && c != '\t') t += c == ',' ? '.' : c;
    if (t.ends_with("mm")) t.resize(t.size() - 2);
    if (t.empty() || t.find_first_not_of("0123456789.") != std::string::npos) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (*end || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::string mm_text(const std::array<double, 3>& s) { return number_text(s[0]) + " x " + number_text(s[1]) + " x " + number_text(s[2]) + " mm"; }

bool print_source_ready() {
    return g_app && g_app->has_loaded_entry && g_app->current_entry().kind == PreviewKind::Model && g_app->current_entry().model;
}

std::optional<PrintSource> print_source_of_viewer() {
    if (!print_source_ready()) return std::nullopt;
    PrintSource s;
    s.name = wide_to_utf8(std::filesystem::path(suggested_save_name(L".stl")).stem().wstring());
    s.model = copy_shown_model();
    const bool game = g_app->bgfx_view_active && gw2bgfxview::has_model();
    s.pose.clip = r::current_animation();
    s.pose.seconds = s.pose.clip < 0 ? 0 : game ? gw2bgfxview::anim_time() : r::anim_time();
    if (const auto* mine = r::hand_pose()) s.pose.by_hand = mine->world();
    s.picked.assign(s.model->meshes.size(), 0);
    for (int i = 0; i < r::submesh_count(); ++i)
        if (r::part_picked(i) && r::part_slot(i) < s.picked.size()) s.picked[r::part_slot(i)] = r::part_shown(i) ? 1 : -1;
    return s;
}

std::optional<PrintSource> print_source_of(const ModelSurface* view, std::string name) {
    if (!view || !view->has_model()) return std::nullopt;
    ModelSurface::Snapshot now = view->snapshot();
    PrintSource s;
    s.name = std::move(name);
    s.model = std::move(now.model);
    s.pose = {now.clip, now.time, now.by_hand ? now.by_hand->world() : castlemist::extract::RigPose{}};
    for (ModelSurface::MeshVertices& m : now.moved) s.moved.emplace_back(m.mesh, std::move(m.vertices));
    return s;
}

std::function<std::optional<std::wstring>(HWND, const std::wstring&)> PrintTool::ask = [](HWND owner, const std::wstring& file) {
    return pick_save_file(owner, L"Save the 3D print", L"3D print (*.stl)\0*.stl\0All files\0*.*\0", L"stl", file);
};

PrintTool::PrintTool(HWND top, PrintSource source) : top_(top), name_(std::move(source.name)), worker_(std::make_unique<ToolWorker>()) {
    if (top_ && (surface_ = ModelSurface::create(top_))) {
        surface_->set_grid(false);
        surface_->set_light({40.0f, 0.45f, 1.35f, 0.4f, true});   // from the side: relief shows
    }
    busy_ = Busy::Reading;
    status_ = "Reading the model...";
    worker_->run([this, source = std::move(source)]() -> ToolWorker::Done {
        auto soup = std::make_shared<eg::PrintSoup>();
        std::string error;
        try {
            *soup = eg::print_soup(*source.model, source.pose, &source.picked, source.moved);
        } catch (const std::exception&) {
            error = "There is not enough memory for this model.";
        }
        return [this, soup, error] {
            busy_ = Busy::No;
            read_ = soup_ = soup;
            veil_ = std::any_of(soup->triangles.begin(), soup->triangles.end(), [](const eg::PrintSoup::Triangle& t) { return t.hint == eg::PrintHint::OverFace; });
            soup_size_ = soup->size(options_);
            options_.height_mm = eg::print_start_height(soup_size_);
            status_ = !error.empty() ? error : soup->empty() ? "There is nothing solid to print here." : "";
            look();
            changed();
        };
    });
}

PrintTool::~PrintTool() { cancel(); }

void PrintTool::changed() {
    if (on_change) on_change();
}

void PrintTool::say(std::string text) {
    status_ = std::move(text);
    changed();
}

void PrintTool::look() {
    size_text_.clear();
    options_ok_ = false;
    if (!soup_ || soup_->empty()) return;
    size_text_ = eg::print_options_error(options_, soup_size_, two_files());
    options_ok_ = size_text_.empty();
    if (!options_ok_) return;
    const double k = options_.height_mm / soup_size_[2];
    size_text_ = mm_text({soup_size_[0] * k, soup_size_[1] * k, options_.height_mm});
    draw();
}

bool PrintTool::has(eg::PrintKind kind) const { return soup_ && soup_->has(kind); }

bool PrintTool::prints(eg::PrintKind kind) const {
    return soup_ && std::any_of(soup_->triangles.begin(), soup_->triangles.end(), [&](const eg::PrintSoup::Triangle& t) {
        return t.kind == kind && eg::print_choice(t, options_) != eg::PrintExtra::LeaveOut;
    });
}

bool PrintTool::two_files() const { return soup_ && eg::print_separates(*soup_, options_); }

int PrintTool::left_out(const Options& o) const {
    const int veiled = o.see_through == eg::PrintExtra::LeaveOut ? 2 : o.see_through == eg::PrintExtra::Auto && veil_ ? 1 : 0;
    return veiled * 2 + (o.glow == eg::PrintExtra::LeaveOut ? 1 : 0);
}

void PrintTool::draw() {
    if (!surface_ || !soup_ || result_) return;
    const int want = static_cast<int>(turn_) * 6 + left_out(options_);
    if (want == (wanted_ >= 0 ? wanted_ : drawn_)) return;
    wanted_ = want;
    worker_->run([this, want, soup = soup_, options = options_]() -> ToolWorker::Done {
        std::shared_ptr<const ModelPreview> model;
        try {
            model = print_picture(eg::print_outline(*soup, options));
        } catch (const std::bad_alloc&) {
        }
        return [this, want, model] {
            if (want != wanted_) return;   // another choice since
            wanted_ = -1;
            if (result_) return;
            const bool keep = picture_ != Picture::None && turn_drawn_ == static_cast<unsigned>(turn_);
            drawn_ = want;
            turn_drawn_ = static_cast<unsigned>(turn_);
            picture_ = model ? Picture::Before : Picture::None;
            surface_->set_model(model, keep);
            changed();
        };
    });
}

void PrintTool::draw_made() {
    if (!surface_ || !result_) return;
    worker_->run([this, made = result_, files = files_]() -> ToolWorker::Done {
        std::shared_ptr<const ModelPreview> model;
        try {
            model = print_picture(files == Files::Separate ? eg::PrintMesh{} : made->mesh, files == Files::Main ? eg::PrintMesh{} : made->extra);
        } catch (const std::bad_alloc&) {
        }
        return [this, made, files, model] {
            if (made != result_ || files != files_ || !model) return;
            const bool keep = picture_ != Picture::None && turn_drawn_ == static_cast<unsigned>(turn_);
            drawn_ = -1;
            turn_drawn_ = static_cast<unsigned>(turn_);
            picture_ = Picture::Finished;
            surface_->set_model(model, keep);
            changed();
        };
    });
}

void PrintTool::show_files(Files files) {
    if (files == files_) return;
    files_ = files;
    draw_made();
    changed();
}

void PrintTool::set_turn(eg::PrintTurn turn) {
    if (busy_ != Busy::No || !read_ || turn == turn_) return;
    turn_ = turn;
    soup_ = turn == eg::PrintTurn::AsShown ? read_ : std::make_shared<const eg::PrintSoup>(eg::turned(*read_, turn));
    soup_size_ = soup_->size(options_);
    Options o = options_;
    o.height_mm = eg::print_start_height(soup_size_);
    set_options(o);
}

void PrintTool::set_options(const Options& o) {
    if (busy_ == Busy::Making || busy_ == Busy::Saving) return;
    const bool other = left_out(o) != left_out(options_);
    options_ = o;
    if (other && soup_) soup_size_ = soup_->size(options_);
    if (busy_ == Busy::No) {
        if (result_) status_.clear();
        result_.reset();
        files_ = Files::Both;
        look();
    }
    changed();
}

std::string PrintTool::left_out_text() const {
    if (!soup_) return {};
    std::string text;
    for (const std::string& s : eg::print_left_out(*soup_, options_)) text += (text.empty() ? "Not printed: " : ", ") + s;
    return text.empty() ? text : text + ".";
}

std::string PrintTool::automatic_text() const {
    std::string text;
    if (soup_)
        for (const std::string& s : eg::print_automatic(*soup_, options_)) text += (text.empty() ? "" : "\n") + s;
    return text;
}

void PrintTool::make() {
    if (busy_ != Busy::No || !options_ok_) return;
    busy_ = Busy::Making;
    result_.reset();
    files_ = Files::Both;
    job_ = std::make_shared<core::JobProgress>();
    worker_->run([this, soup = soup_, options = options_, job = job_]() -> ToolWorker::Done {
        auto made = std::make_shared<eg::PrintResult>(eg::make_print(*soup, options, job.get()));
        job->finish();
        return [this, made] {
            busy_ = Busy::No;
            job_.reset();
            if (made->ok) {
                result_ = made;
                draw_made();
                return say("Ready to save.");
            }
            look();   // the picture may still be an earlier print's
            say(made->error.empty() ? "Cancelled." : made->error);
        };
    });
    say("");
}

void PrintTool::cancel() {
    if (job_) job_->cancel();
}

std::string PrintTool::step_text() const {
    if (!job_) return {};
    if (job_->cancelled()) return "Stopping...";
    const core::JobProgress::State s = job_->state();
    return s.text.empty() ? "Starting" : std::to_string(s.step) + " of " + std::to_string(s.steps) + ": " + s.text;
}

float PrintTool::progress() const { return job_ ? core::job_fraction(job_->state()) : -1.0f; }

std::string PrintTool::result_text() const {
    if (!result_) return {};
    const eg::PrintCheck& c = result_->check;
    char wall[64];
    const bool full = result_->smallest_wall_mm >= 0.95 * options_.wall_mm;   // what the steps of the grid take off
    std::snprintf(wall, sizeof wall, "%.4g mm", full ? options_.wall_mm : std::round(result_->smallest_wall_mm * 100) / 100);
    const double cm3 = c.volume_mm3 / 1000, mb = (84.0 + 50.0 * static_cast<double>(c.triangles)) / 1e6;
    const eg::PrintCheck& e = result_->extra_check;
    std::string extra;
    if (e.triangles) {
        extra = "\nSeparate file: " + number_text(std::max(0.1, e.volume_mm3 / 1000)) + " cm\u00b3, " + (e.pieces == 1 ? "one piece" : std::to_string(e.pieces) + " pieces") +
                ", " + number_text(std::max(0.1, (84.0 + 50.0 * static_cast<double>(e.triangles)) / 1e6)) + " MB";
    }
    return "Size: " + mm_text(c.size_mm) + "\nSmallest wall: " + wall + "\nTriangles: " + format_count(c.triangles) + " (" +
           number_text(std::max(0.1, mb)) + " MB)\nVolume: " + number_text(std::max(0.1, cm3)) + " cm\u00b3\nClosed, " +
           (c.pieces == 1 ? "one piece" : std::to_string(c.pieces) + " pieces") + extra;
}

void PrintTool::save() {
    if (busy_ != Busy::No || !result_) return;
    const std::optional<std::wstring> path = ask(top_, file_safe_name(utf8_to_wide(name_.empty() ? "Model" : name_)) + L".stl");
    if (!path || !result_ || busy_ != Busy::No) return;
    busy_ = Busy::Saving;
    worker_->run([this, made = result_, path = *path]() -> ToolWorker::Done {
        namespace fs = std::filesystem;
        const auto name = [](const std::wstring& p) { return wide_to_utf8(fs::path(p).filename().wstring()); };
        std::string error, saved = name(path);
        bool ok = false;
        try {
            std::error_code ec;
            const bool again = fs::exists(path, ec);   // the user said it may be replaced
            ok = eg::write_stl(made->mesh, wide_to_utf8(path), &error);
            if (ok && !made->extra.triangles.empty()) {
                const std::wstring first = utf8_to_wide(eg::print_second_path(wide_to_utf8(path)));
                std::wstring second = first;
                for (int i = 2; !again && fs::exists(second, ec); ++i) second = (fs::path(first).parent_path() / (fs::path(first).stem().wstring() + L"-" + std::to_wstring(i) + fs::path(first).extension().wstring())).wstring();
                if (eg::write_stl(made->extra, wide_to_utf8(second), &error)) saved += " and " + name(second);
                else ok = false, error = "only " + saved + " was written, the separate file failed (" + error + ")";
            }
        } catch (const std::exception&) {
            ok = false, error = "there is not enough memory";
        }
        return [this, ok, error, saved] {
            busy_ = Busy::No;
            say(ok ? "Saved " + saved + "." : "Not saved: " + error + ".");
        };
    });
    say("Saving...");
}

} // namespace castlemist::ui::shell
