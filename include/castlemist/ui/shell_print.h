/// @file
/// @brief Export for 3D printing: a model or a character on show as one closed .stl.
/// @ingroup ui
///
/// PrintTool is the controller; the window is src/shell/print_window.cpp over
/// src/shell/ui/print.slint, the work is castlemist/exportgltf/print_export.h. The model is
/// taken as it is when the window opens. Making the body and writing the file run in the
/// background; nothing is saved before the user has seen what it became. The 3D picture shows
/// what goes in first (print_outline), then the finished print.
///
/// UI thread only.

#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/core/job_progress.h"
#include "castlemist/exportgltf/print_export.h"

namespace castlemist::ui {
class ToolWorker;
class ModelSurface;
}

namespace castlemist::ui::shell {

/// What to print, as it is on show.
struct PrintSource {
    std::string name;                                  ///< for the title and the file name
    std::shared_ptr<const ModelPreview> model;
    castlemist::exportgltf::PrintPose pose;
    std::vector<int8_t> picked;                        ///< parts the user showed or hid (print_soup)
    std::vector<std::pair<size_t, std::vector<GVertex>>> moved;
};
/// The model of the main window's 3D view, in its pose. None when it shows something else.
std::optional<PrintSource> print_source_of_viewer();
bool print_source_ready();
/// The model of a tool window's view.
std::optional<PrintSource> print_source_of(const ModelSurface* view, std::string name);

/// "0.8", "0,8", " 0.8 mm" as a number.
std::optional<double> parse_mm(const std::string& text);
/// "62 x 48.5 x 150 mm".
std::string mm_text(const std::array<double, 3>& size);

/// A print as a model the views draw: grey, and in other colours what was made out of see-through
/// (kSeeThroughColour) and glowing parts (kGlowColour). Null for an empty one.
std::shared_ptr<const ModelPreview> print_picture(const castlemist::exportgltf::PrintMesh& main, const castlemist::exportgltf::PrintMesh& extra = {});
inline constexpr uint32_t kSeeThroughColour = 0xE0A03C, kGlowColour = 0x4F9FD8;

class PrintTool {
public:
    using Options = castlemist::exportgltf::PrintOptions;
    enum class Busy { No, Reading, Making, Saving };
    /// What the 3D picture shows. With two files: one of them, or both.
    enum class Picture { None, Before, Finished };
    enum class Files { Both, Main, Separate };

    PrintTool(HWND top, PrintSource source);
    ~PrintTool();
    PrintTool(const PrintTool&) = delete;
    PrintTool& operator=(const PrintTool&) = delete;

    std::function<void()> on_change;
    const std::string& name() const { return name_; }
    Busy busy() const { return busy_; }

    const Options& options() const { return options_; }
    castlemist::exportgltf::PrintTurn turn() const { return turn_; }
    /// Turns the model, and gives it a start height again.
    void set_turn(castlemist::exportgltf::PrintTurn turn);
    /// Other options: what was made with the last ones is dropped. Not while it is busy.
    void set_options(const Options& options);
    /// The model's size at these options, without a stand, or what is wrong with them.
    const std::string& size_text() const { return size_text_; }
    bool options_ok() const { return options_ok_; }
    /// What will not be printed: "Not printed: ..."; "" for nothing.
    std::string left_out_text() const;
    /// What Automatic did to some parts and why, a line each; "" for nothing.
    std::string automatic_text() const;
    /// Whether the model has parts of this kind at all, and whether some are printed.
    bool has(castlemist::exportgltf::PrintKind kind) const;
    bool prints(castlemist::exportgltf::PrintKind kind) const;
    /// Whether these options make a second file.
    bool two_files() const;

    /// The 3D picture; null without a window or a graphics device.
    ModelSurface* surface() const { return surface_.get(); }
    Picture picture() const { return picture_; }
    Files files() const { return files_; }
    void show_files(Files files);

    void make();
    void cancel();
    /// The running step and how far it is (0..1, -1 = not known); poll them.
    std::string step_text() const;
    float progress() const;

    /// What was made; null before, and after other options.
    const castlemist::exportgltf::PrintResult* result() const { return result_.get(); }
    std::string result_text() const;           ///< size, triangles, smallest wall, volume: a line each
    const std::string& status() const { return status_; }

    /// Asks for a file and writes the result there.
    void save();
    /// Asks for the file; the tests put theirs here.
    static std::function<std::optional<std::wstring>(HWND owner, const std::wstring& file)> ask;

private:
    void changed();
    void look();
    void say(std::string text);
    void draw();       ///< the picture of what goes in, unless it is there
    void draw_made();
    int left_out(const Options& options) const;   ///< a number for what @p options leave out

    HWND top_ = nullptr;
    std::string name_, status_, size_text_;
    std::unique_ptr<ToolWorker> worker_;
    std::unique_ptr<ModelSurface> surface_;
    Picture picture_ = Picture::None;
    Files files_ = Files::Both;
    int drawn_ = -1, wanted_ = -1;   ///< which outline is there or being made (draw() names them)
    unsigned turn_drawn_ = 0;        ///< another turn starts the view over
    std::shared_ptr<const castlemist::exportgltf::PrintSoup> read_, soup_;   ///< as shown, and turned
    castlemist::exportgltf::PrintTurn turn_ = castlemist::exportgltf::PrintTurn::AsShown;
    std::array<double, 3> soup_size_{};
    Options options_;
    bool options_ok_ = false;
    bool veil_ = false;              ///< the model has one over its face
    Busy busy_ = Busy::No;
    std::shared_ptr<castlemist::core::JobProgress> job_;
    std::shared_ptr<const castlemist::exportgltf::PrintResult> result_;
};

} // namespace castlemist::ui::shell
