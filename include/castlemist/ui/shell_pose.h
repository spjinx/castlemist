/// @file
/// @brief The pose maker: the model on show bent joint by joint, and the poses the user keeps.
/// @ingroup ui
///
/// PoseTool is the controller; the window is src/shell/pose_window.cpp over src/shell/ui/pose.slint,
/// a small panel beside the 3D view. The pose itself, the dots and the rings belong to that view
/// (castlemist/render/pose_view.h), so a pose stays when the panel closes.
///
/// UI thread only.

#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "castlemist/extract/pose_edit.h"
#include "castlemist/render/pose_view.h"

namespace castlemist::ui::shell {

/// The 3D view a pose is made in.
struct PoseView {
    /// Runs @p what with the view current, and draws again after it when it @p edits. False, and
    /// nothing was run: nothing is on show, or an edit while a picture is being taken.
    std::function<bool(const std::function<void()>& what, bool edits)> run;
    std::function<void()> prepare;        ///< before a pose starts: a look that can show the dots
    std::function<std::string()> name;    ///< what is on show, for the saved file
};
/// The model viewer's own model.
PoseView viewer_pose();
/// It has bones to bend. It reads the rig once a model.
bool viewer_pose_ok();
/// A pose made in the viewer goes with it to Game 1:1.
void carry_pose_to_game_view();

/// Where poses are kept: "poses" in the user's folder.
std::filesystem::path poses_folder();

class PoseTool {
public:
    PoseTool(PoseView view, std::filesystem::path folder);
    ~PoseTool();   ///< the dots go, the pose stays
    PoseTool(const PoseTool&) = delete;
    PoseTool& operator=(const PoseTool&) = delete;

    std::function<void()> on_change;
    /// Looks whether the pose changed in the view (a drag, a clip that plays). Call it a few times a second.
    void poll();

    struct Slider {
        bool on = false;               ///< the joint goes that way at all
        int value = 0, low = 0, high = 0;   ///< degrees
        bool operator==(const Slider&) const = default;
    };
    struct State {
        bool ok = false;               ///< there is something to bend
        bool posing = false;
        bool can_bring_back = false;   ///< a clip took the pose's place
        bool can_undo = false, can_redo = false, changed = false;
        bool limits = true, feet_stay = true;
        bool sides = false, fingers = false, more = false, feet = false;   ///< what this rig has
        castlemist::render::PoseDots dots;
        std::string joint;             ///< "": none is picked
        std::array<Slider, 3> sliders; ///< bend, side, turn
        bool operator==(const State&) const = default;
    };
    const State& state() const { return state_; }
    const std::string& status() const { return status_; }

    void start();                      ///< from the moment on show
    void bring_back();
    void undo();
    void redo();
    void set_slider(int axis, int degrees);
    void reset_joint();
    void reset_all();
    enum class Mirror { LeftToRight, RightToLeft, Flip };
    void mirror(Mirror how);
    void set_limits(bool on);
    void set_feet_stay(bool on);
    void set_dots(castlemist::render::PoseDots dots);
    enum class Hands { Both, Left, Right };
    void set_hand(Hands which, castlemist::extract::HandShape shape);

    /// @name The poses the user kept
    /// @{
    struct Saved {
        std::string name, model;
        std::filesystem::path file;
        bool operator==(const Saved&) const = default;
    };
    const std::vector<Saved>& saved() const { return saved_; }
    enum class Kept { Yes, No, Ask };  ///< Ask: there is one of that name. Nothing was written.
    Kept save(const std::string& name, bool replace = false);
    void load(int row);
    const std::filesystem::path& folder() const { return folder_; }
    /// @}

private:
    using Editor = castlemist::extract::PoseEditor;
    void look();                       ///< fills state_ from the view
    void edit(const std::function<bool(Editor&)>& change, const char* unchanged = nullptr);
    void read_folder();
    void say(std::string text);

    PoseView view_;
    std::filesystem::path folder_;
    State state_;
    std::string status_;
    std::vector<Saved> saved_;
    unsigned long long read_at_ = 0;   ///< when the folder last changed, 0 without one
    int polls_ = 0;
    int slid_axis_ = -1;               ///< the slider undo has a step for
    std::string slid_joint_;
    unsigned slid_version_ = 0;
};

} // namespace castlemist::ui::shell
