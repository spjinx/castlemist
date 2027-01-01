/// @file
/// @brief Export > Simple OBJ (for RefOBJ): the model on show with few faces, as one .obj.
/// @ingroup ui
///
/// SimpleObjTool is the controller; the window is src/shell/simple_obj_window.cpp over
/// src/shell/ui/simple_obj.slint, the work is castlemist/exportgltf/simple_obj.h. The model is
/// taken as it is when the window opens. Every face count typed is made at once in the
/// background and shown with its count, before anything is saved.
///
/// UI thread only.

#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/exportgltf/simple_obj.h"

namespace castlemist::ui {
class ToolWorker;
class ModelSurface;
}

namespace castlemist::ui::shell {

/// The model to simplify, as it is on show.
struct SimpleObjModel {
    std::string name;                            ///< for the title and the file name
    std::shared_ptr<const ModelPreview> model;
    std::vector<int8_t> picked;                  ///< parts the user showed or hid (simple_source)
};
/// The model of the main window's 3D view; none when it shows something else.
std::optional<SimpleObjModel> simple_obj_model_of_viewer();
bool simple_obj_ready();

/// "1000", "1,000", " 1 000 " as a face count; none when it is no number or out of range.
std::optional<int> parse_faces(const std::string& text);

/// A simple mesh as a grey model the 3D views draw, each face flat; null for an empty one.
std::shared_ptr<const ModelPreview> simple_picture(const castlemist::exportgltf::SimpleMesh& mesh);

class SimpleObjTool {
public:
    /// The face counts offered by name: very simple, simple, more detail.
    static constexpr int kChoices[3] = {300, castlemist::exportgltf::kSimpleFaces, 3000};

    SimpleObjTool(HWND top, SimpleObjModel source);
    ~SimpleObjTool();
    SimpleObjTool(const SimpleObjTool&) = delete;
    SimpleObjTool& operator=(const SimpleObjTool&) = delete;

    std::function<void()> on_change;
    const std::string& name() const { return name_; }

    int faces() const { return faces_; }
    /// Makes the model again with at most this many faces.
    void set_faces(int faces);
    bool busy() const { return working_ || saving_; }
    /// What was made for faces(); null while it is made.
    const castlemist::exportgltf::SimpleResult* result() const { return result_.get(); }
    std::string result_text() const;            ///< faces and size, a line each
    std::string note() const;                   ///< what was left out; "" for nothing
    const std::string& status() const { return status_; }

    /// The 3D picture; null without a window or a graphics device.
    ModelSurface* surface() const { return surface_.get(); }
    bool shows_before() const { return before_; }
    bool shows_lines() const { return lines_; }
    void show_before(bool on);                  ///< the model as the game has it, or the simple one
    void show_lines(bool on);                   ///< only the edges

    /// Asks for a file and writes the result there.
    void save();
    /// Asks for the file; the tests put theirs here.
    static std::function<std::optional<std::wstring>(HWND owner, const std::wstring& file)> ask;

private:
    void changed();
    void make();
    void draw();

    HWND top_ = nullptr;
    std::string name_, status_;
    std::unique_ptr<ToolWorker> worker_;
    std::unique_ptr<ModelSurface> surface_;
    std::shared_ptr<const castlemist::exportgltf::SimpleSource> source_;
    std::shared_ptr<const castlemist::exportgltf::SimpleResult> result_;
    std::shared_ptr<std::atomic<bool>> stop_;   ///< of the one being made
    int faces_ = castlemist::exportgltf::kSimpleFaces;
    bool working_ = false, saving_ = false, before_ = false, lines_ = false, drawn_ = false;
};

} // namespace castlemist::ui::shell
