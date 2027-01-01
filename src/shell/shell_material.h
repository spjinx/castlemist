/// @file
/// @brief The shell's shader viewer (ui/amat_view.slint): a shader file's (AMAT's) facts,
///        techniques and programs, with each program's disassembly in the text viewer.
///
/// One MaterialViewer per App. It owns the loading session (castlemist/ui/shell_material.h,
/// MaterialSession: one worker thread), turns the file into the rows the AmatView global
/// shows, and puts the picked shader's disassembly in a slot of its own of the window's
/// text viewer (PaneViewers::texts()), which makes it on its worker.
///
/// UI thread throughout; the session's results arrive on it through
/// slint::invoke_from_event_loop.

#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (AmatView and its structs)

#include "castlemist/ui/shell_material.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;

class MaterialViewer {
public:
    explicit MaterialViewer(App& app);
    ~MaterialViewer();

    /// Another entry started loading: let go of the one on show.
    void entry_opened();
    void close();
    void index_changed();
    /// The theme changed.
    void apply_palette();
    /// The classic pane applied an entry: open it here if it is a shader file.
    void entry_applied(uint32_t base);
    /// The loop is ending: stop the worker.
    void shutdown();

    // ---- what the AmatView callbacks do (also driven by the tour) ----
    void show_overview();
    /// Shows the shader on row @p row of the (filtered) list.
    void click_row(int row);
    /// Shows shader @p index, clearing a filter that hides it.
    void open_shader(int index);
    void set_filter(const std::string& text);
    void set_shape(cm::MaterialShape shape);
    /// Opens the page of the material the picture wears.
    void open_borrowed();

    // ---- state, for the tour ----
    const cm::MaterialState* state() const;
    /// Nothing is loading, and the disassembly on show (if any) has landed.
    bool settled() const;
    int shader() const { return shader_; }
    const std::vector<int>& rows() const { return rows_; }

private:
    void wire();
    void sync();
    void rebuild_list();
    void show_shader(int index);

    App& app_;
    std::unique_ptr<cm::MaterialSession> session_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    int text_slot_ = -1;

    std::shared_ptr<slint::VectorModel<AmatFactItem>> facts_ = std::make_shared<slint::VectorModel<AmatFactItem>>();
    std::shared_ptr<slint::VectorModel<AmatChipItem>> slots_ = std::make_shared<slint::VectorModel<AmatChipItem>>();
    std::shared_ptr<slint::VectorModel<AmatTreeItem>> tree_ = std::make_shared<slint::VectorModel<AmatTreeItem>>();
    std::shared_ptr<slint::VectorModel<AmatShaderItem>> shaders_ = std::make_shared<slint::VectorModel<AmatShaderItem>>();
    std::shared_ptr<slint::VectorModel<AmatInfoItem>> left_ = std::make_shared<slint::VectorModel<AmatInfoItem>>();
    std::shared_ptr<slint::VectorModel<AmatInfoItem>> right_ = std::make_shared<slint::VectorModel<AmatInfoItem>>();

    uint64_t serial_seen_ = ~0ull;
    std::shared_ptr<const cm::MaterialModels> models_seen_;
    std::shared_ptr<const std::vector<uint8_t>> picture_seen_;
    std::vector<cm::MaterialShaderRow> all_rows_;   ///< every shader's row
    std::vector<int> rows_;                         ///< the shaders the filter keeps
    std::string filter_;
    int shader_ = -1;                               ///< the shader on show; -1 the overview
    slint::Timer rest_;
    int pending_ = -1;                              ///< the shader the rest timer opens
    slint::Timer note_timer_;                       ///< waits for the listing to say where it came from
    std::shared_ptr<std::atomic<int>> note_flag_;   ///< 0 not yet, else 1 + ShaderListingStatus
};

/// CASTLEMIST_SHELL_TOUR_AMAT=<dir>: opens a shader file, photographs its overview and a
/// vertex and a pixel program, the materials on models and one of them, writes what the viewer listed into <dir>/tour.txt, and
/// closes the application (shell_material_tour.cpp).
std::shared_ptr<void> make_material_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
