/// @file
/// @brief The problem report of the program: its open files and its view (castlemist/ui/shell_problem.h).

#include "detail/problem_facts.h"

#include "detail/app_state.h"
#include "castlemist/core/text.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_viewers.h"

#include <sstream>

namespace castlemist::ui::shell {

namespace {
namespace fs = std::filesystem;

ReportFiles open_files() {
    ReportFiles f;
    if (!g_app) {
        f.cmap = report::app_folder() / L"content_map.bin";
        return f;
    }
    if (g_app->dat_loaded) f.dat = core::from_ansi(g_app->data_gw2.file_info.file_path);
    f.index = g_app->index_loaded ? db::path() : g_app->rejected_index_path;
    f.cmap = cmap_cache_path();
    f.tpl = core::from_ansi(tpl::source_path());
    return f;
}

void viewer(std::ostringstream& out, bool gpu) {
    out << "Window: " << (gpu ? "GPU" : "software") << '\n';
    if (!g_app) return;
    static const char* modes[] = {"Full", "Plain", "Wireframe", "Shader"};
    out << "3D: " << (g_app->bgfx_view_active ? "Game 1:1" : modes[static_cast<int>(g_app->model_mode)])
        << (render::drawn_in_software() ? " (software)" : " (D3D11)")
        << ", detail " << render::lod_level() << ", cloth " << (render::cloth_enabled() ? "on" : "off")
        << ", skeleton " << (g_app->show_skeleton ? "on" : "off") << '\n';
    out << "Viewer: " << pick_viewer(current_facts()).id;
    if (has_current_entry() && g_app->dat_loaded && g_app->loose_path.empty() &&
        _wcsicmp(fs::path(core::from_ansi(g_app->data_gw2.file_info.file_path)).filename().c_str(), L"Local.dat") != 0) {
        const uint32_t base = current_entry_index() + 1;
        out << ", base " << base;
        const auto ids = file_ids_of_base(base);
        if (!ids.empty()) out << ", file " << ids.front();
    }
    out << '\n';
}
} // namespace

ProblemReport problem_report(bool gpu, unsigned scale) {
    const ReportFiles f = open_files();
    std::ostringstream lines;
    viewer(lines, gpu);
    BrowserFacts facts{.viewer = lines.str()};
    if (g_app && g_app->dat_loaded) {
        facts.archive_open = true;
        facts.archive = db::fingerprint_of(g_app->data_gw2);
        facts.entries = g_app->data_gw2.mft_data_list.size();
        facts.revision = db::bound_archive();
    }
    if (g_app && data_status_rows_archive_generation() == archive_generation()) {
        for (const auto& row : data_status_rows())
            if (row.item == DataItem::Template && row.path == f.tpl.native()) facts.template_state = row.state;
    }
    return make_problem_report(f, scale, &facts);
}

} // namespace castlemist::ui::shell
