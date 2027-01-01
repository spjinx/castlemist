#include "castlemist/ui/char_export.h"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <set>
#include <utility>

#include "castlemist/character/manifest_json.h"
#include "castlemist/ripper/vrchat.h"
#include "castlemist/ui/shell_tools.h"
#include "detail/app_state.h"
#include "detail/tool_worker.h"
#include "detail/unity_export.h"

namespace castlemist::ui {
namespace {

namespace ch = castlemist::character;
namespace rp = castlemist::ripper;

std::string after(const std::string& note) { return note.empty() ? note : " " + note; }

} // namespace

std::string left_out_note(const rp::AssemblyReport& r) {
    std::string out;
    for (const std::string& n : r.infusion_notes) out += after(n);
    return out + after(r.back_note);
}

CharacterExporter::CharacterExporter(Host host) : host_(std::move(host)), worker_(std::make_unique<ToolWorker>()) {}
CharacterExporter::~CharacterExporter() = default;

void CharacterExporter::set_busy(bool on) {
    busy_ = on;
    if (host_.busy_changed) host_.busy_changed();
}

std::string CharacterExporter::blocker() const {
    if (std::string why = host_.nobody(); !why.empty()) return why;
    if (!g_app || !g_app->dat_loaded) return "Open Gw2.dat first (File > Open) - the models and textures come from it.";
    if (busy_) return "Wait for the work in progress to finish.";
    return host_.not_yet ? host_.not_yet() : std::string();
}

std::wstring CharacterExporter::file_name() const {
    return host_.nobody().empty() ? shell::file_safe_name(utf8_to_wide(host_.manifest().name)) : std::wstring();
}

rp::AssemblyOptions CharacterExporter::options(bool vrchat) const {
    rp::AssemblyOptions opt = host_.look();
    if (vrchat) opt.weapons = rp::WeaponPlacement::None;   // an avatar, not a loadout
    opt.hide_covered_body = !vrchat && hide_covered_;
    return opt;
}

// The character's own folder.
std::wstring CharacterExporter::folder_in(const std::wstring& folder, const std::wstring& name) const {
    const std::filesystem::path base = std::filesystem::path(folder) / name;
    std::filesystem::path out = base;
    std::error_code ec;
    for (int n = 2; host_.own_folders && std::filesystem::exists(out, ec); ++n) out = base.wstring() + L" " + std::to_wstring(n);
    return out.wstring();
}

void CharacterExporter::save_manifest(const std::wstring& path) {
    if (const std::string why = host_.nobody(); !why.empty()) return say(why);
    if (const std::string why = host_.not_yet ? host_.not_yet() : std::string(); !why.empty()) return say(why);
    std::ofstream out(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    out << ch::manifest_to_json(host_.manifest()).dump(2) << '\n';
    out.close();
    say((out ? "Saved " : "Could not write ") + wide_to_utf8(path));
}

void CharacterExporter::export_pieces(const std::wstring& folder) {
    if (const std::string why = blocker(); !why.empty()) return say(why);
    const std::string dir = wide_to_utf8(folder);
    ch::CharacterManifest manifest = host_.manifest();
    set_busy(true);
    say("Exporting " + std::to_string(manifest.pieces.size()) + " pieces to " + dir + "...");
    const ExportJob job = begin_export_job(host_.owner, "Pieces export: " + manifest.name, true);
    job->next("Saving the pieces");
    worker_->run([this, manifest = std::move(manifest), dat_path = g_app->data_gw2.file_info.file_path, dir, job,
                  keep_far = model_export_far_copies()]() mutable -> ToolWorker::Done {
        rp::CharacterExportReport report;
        try {
            report = rp::export_character(manifest, dat_path, dir, job.get(), keep_far);
        } catch (const std::exception& e) {   // never let a bad texture or full disk take the app down
            report.error = std::string("Export failed: ") + e.what();
        }
        const bool cancelled = job->cancelled() && !report.error.empty();
        job->finish();
        return [this, dir, cancelled, manifest = std::move(manifest), report = std::move(report)] {
            set_busy(false);
            if (cancelled) return say("Export cancelled. The pieces saved so far are in " + dir + ".");
            if (!report.error.empty()) return say(report.error);
            if (on_pieces) on_pieces(manifest, report);
            say("Exported " + std::to_string(report.exported()) + " of " + std::to_string(report.pieces.size()) + " pieces to " + dir +
                " (details: export_report.json)." + after(report.note));
        };
    });
}

// The character as body.glb + one file per piece (default), or as one combined .glb.
void CharacterExporter::export_character(const std::wstring& target) {
    if (const std::string why = blocker(); !why.empty()) return say(why);
    const bool combined = combine_;
    // Separate: the character's own subfolder (body.glb, 01_Coat_...).
    const std::string out = wide_to_utf8(combined ? target : folder_in(target, file_name()));
    ch::CharacterManifest manifest = host_.manifest();
    rp::AssemblyOptions opt = options(false);
    set_busy(true);
    say("Assembling " + manifest.name + "...");
    const ExportJob job = begin_export_job(host_.owner, "Character export: " + manifest.name, true);
    job->next("Building the character");
    opt.cancel = job->cancel_flag();   // the worker holds the job
    worker_->run([this, manifest = std::move(manifest), dat_path = g_app->data_gw2.file_info.file_path, out, combined, opt,
                  job]() -> ToolWorker::Done {
        rp::AssemblyReport report;
        try {
            report = combined ? rp::assemble_character(manifest, dat_path, out, opt)
                              : rp::assemble_character_separate(manifest, dat_path, out, opt);
        } catch (const std::exception& e) {
            report.error = std::string("Assembly failed: ") + e.what();
        }
        const bool cancelled = job->cancelled() && !report.ok;
        job->finish();
        return [this, out, combined, cancelled, report = std::move(report)] {
            set_busy(false);
            if (cancelled) return say(combined ? "Export cancelled. No file was saved." : "Export cancelled. The folder is not complete: " + out);
            if (!report.ok) return say(report.error);
            size_t used = 0;
            std::set<std::string> files;
            for (const auto& p : report.parts) {
                used += p.status == "used";
                if (!p.file.empty()) files.insert(p.file);
            }
            say("Saved " + out + " (" + std::to_string(used) + " parts" +
                (files.empty() ? std::string() : " in " + std::to_string(files.size()) + " files") + ", " +
                std::to_string(report.joints) + " joints)." + left_out_note(report));
        };
    });
}

void CharacterExporter::export_vrchat(const std::wstring& folder) {
    if (const std::string why = blocker(); !why.empty()) return say(why);
    const std::string out = wide_to_utf8(folder_in(folder, file_name() + L" (VRChat)"));
    ch::CharacterManifest manifest = host_.manifest();
    const rp::AssemblyOptions opt = options(true);
    set_busy(true);
    say("Building the VRChat avatar of " + manifest.name + " (Blender runs in the background)...");
    const ExportJob job = begin_export_job(host_.owner, "VRChat export: " + manifest.name, true);
    worker_->run([this, manifest = std::move(manifest), dat_path = g_app->data_gw2.file_info.file_path, out, opt, job]() -> ToolWorker::Done {
        rp::VrchatReport report;
        try {
            rp::VrchatOptions vrc;
            vrc.progress = job.get();
            vrc.cancel = job->cancel_flag();
            report = rp::export_vrchat(manifest, dat_path, out, opt, vrc);
        } catch (const std::exception& e) {
            report.error = std::string("VRChat export failed: ") + e.what();
        }
        const bool cancelled = job->cancelled() && report.fbx.empty();
        job->finish();
        return [this, out, cancelled, report = std::move(report)] {
            set_busy(false);
            if (cancelled) return say("Export cancelled. The folder is not complete: " + out);
            if (!report.ok) return say(report.error);
            const std::string left_out = left_out_note(report.assembly);
            if (!report.fbx.empty()) say("Saved " + report.fbx + " - see the VRChat setup notes beside it." + left_out);
            else say("Saved " + report.glb + " - no .fbx: " + report.blender + left_out);
        };
    });
}

void CharacterExporter::export_unity(HWND owner) {
    if (const std::string why = blocker(); !why.empty()) return say(why);
    export_unity_avatar(owner, host_.manifest(), options(true), g_app->data_gw2.file_info.file_path,
                        [this, life = std::weak_ptr<int>(life_)](bool busy, const std::string& status) {
                            if (life.expired()) return;
                            set_busy(busy);
                            say(status);
                        }, host_.owner);
}

} // namespace castlemist::ui
