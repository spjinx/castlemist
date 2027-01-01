/// @file
/// @brief Export Picture as PNG, and the names the save dialogs start with.

#include "detail/app_state.h"
#include "detail/popup_host.h"
#include "detail/tool_worker.h"
#include "detail/unity_export.h"

#include "castlemist/exportgltf/vrchat_export.h"
#include "castlemist/ui/shell_font.h"
#include "castlemist/ui/shell_image.h"

#include <filesystem>

namespace castlemist::ui {

std::wstring suggested_save_name(const std::wstring& extension) {
    std::string stem;
    if (!g_app->made_title.empty()) {
        stem = g_app->made_title;
    } else if (!g_app->loose_path.empty()) {
        stem = wide_to_utf8(std::filesystem::path(g_app->loose_path).stem().wstring());
    } else {
        const uint32_t base = g_app->current_mft_index + 1;
        const shell::RowName name = shell::row_name(base, false);
        if (!name.guess && !name.pending) stem = shell::viewer_name(name);
        // "Queensdale  (+17)": one of the names of a file that has several.
        if (const size_t more = stem.rfind("  (+"); more != std::string::npos && stem.ends_with(")")) stem.resize(more);
        if (stem.empty()) {
            const std::vector<uint32_t> files = get_by_file_id(g_app->data_gw2, base);
            stem = std::to_string(files.empty() ? base : files.front());
        }
    }
    std::wstring name = utf8_to_wide(exportgltf::safe_file_name(stem));
    if (name.size() > 80) name.resize(name[79] >= 0xD800 && name[79] <= 0xDBFF ? 79 : 80);
    return name + extension;
}

std::wstring decompressed_extension(const std::vector<uint8_t>& data) {
    const auto starts = [&](std::string_view magic) {
        return data.size() >= magic.size() && std::equal(magic.begin(), magic.end(), data.begin(),
                                                         [](char a, uint8_t b) { return static_cast<uint8_t>(a) == b; });
    };
    if (starts("DDS ")) return L".dds";
    if (starts("\x89PNG")) return L".png";
    if (starts("\xFF\xD8\xFF")) return L".jpg";
    if (starts("RIFF") && data.size() >= 12 && std::equal(data.begin() + 8, data.begin() + 12, "WEBP")) return L".webp";
    return L".bin";
}

void set_saved_status(const std::wstring& path) {
    SetWindowTextW(g_app->hwnd_status_label, (L"Saved " + path).c_str());
}

void do_export_png(HWND hwnd) {
    // A copy: an entry still loading can take this one's place while the dialog is open.
    auto entry = std::make_shared<shell::ImageEntry>(shell::image_entry());
    if (entry->paged)
        return popup_notice(hwnd, L"This map is too big to save in one step. Click Save picture above it and pick a size.",
                            L"castlemist", MB_ICONINFORMATION);
    if (!entry->is_image) return popup_notice(hwnd, L"Select a texture first.", L"castlemist", MB_ICONINFORMATION);
    if (!entry->decodable)
        return popup_notice(hwnd, L"This kind of texture can't be saved as PNG. Use Export Decompressed instead.", L"castlemist",
                            MB_ICONINFORMATION);

    wchar_t path[MAX_PATH] = L"";
    wcscpy_s(path, suggested_save_name(L".png").c_str());
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"PNG Image (*.png)\0*.png\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"png";
    ofn.Flags = OFN_OVERWRITEPROMPT;
    if (!ask_save_path(ofn)) return;

    SetWindowTextW(g_app->hwnd_status_label, L"Saving the picture...");
    const ExportJob job = begin_export_job(ExportOwner::Main, "PNG export: " + wide_to_utf8(std::filesystem::path(path).filename().wstring()), false);
    job->next("Saving the picture");
    unity_worker().run([hwnd, entry, job, path = std::wstring(path)]() -> ToolWorker::Done {
        shell::ImagePixels pixels;
        std::string why;
        bool ok = shell::image_decode(entry->raw, pixels, why);
        if (ok && pixels.water) {   // as the viewer shows it, solid
            auto shown = std::make_shared<std::vector<uint8_t>>(*pixels.rgba);
            shell::image_apply_water(shown->data(), shown->size() / 4);
            pixels.rgba = std::move(shown);
        }
        ok = ok && shell::font_save_png(pixels, path, why);
        job->finish();
        return [hwnd, ok, why, path] {
            if (!g_app) return;
            if (ok) return set_saved_status(path);
            SetWindowTextW(g_app->hwnd_status_label, L"The picture was not saved.");
            popup_notice(hwnd, (L"The picture was not saved: " + utf8_to_wide(why)).c_str(), L"castlemist", MB_ICONERROR);
        };
    });
}

} // namespace castlemist::ui
