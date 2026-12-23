/// @file
/// @brief The bone scale card's 3D view and sliders: the open file's scales on the model
///        the game puts it on (ui/anim_docs.slint, BoneScalesView).
///
/// One BonePlayer per AnimDocsViewer. The model comes from the emote player's worker, body
/// search and cache (castlemist/ui/shell_emote_play.h, EmoteAsk::body_only). A slider only
/// changes the values in hand and hands the surface a new still clip
/// (castlemist/ui/shell_bone_play.h): the archive is not read again and nothing is uploaded.
///
/// The surface is laid over the card's placeholder by place_view(), as the emote's is.
/// UI thread throughout.

#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "shell.h"  // generated from ui/shell.slint (AnimDocsView)

#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_bone_play.h"

namespace castlemist::shell {

class App;

class BonePlayer {
public:
    explicit BonePlayer(App& app);
    ~BonePlayer();
    BonePlayer(const BonePlayer&) = delete;
    BonePlayer& operator=(const BonePlayer&) = delete;

    /// A bone scale file is on show.
    void open(uint32_t base, const castlemist::extract::BoneScaleDoc& doc, const std::string& dat_path,
              std::shared_ptr<const nlohmann::json> tpl);
    /// Another entry is on its way: nothing shows, the models read so far stay at hand.
    void close();
    void shutdown();
    /// Keeps the 3D view on its placeholder, or hidden (App::sync_host, every frame).
    void place_view();

    // ---- what the card's callbacks do ----
    void slide_row(int row, int step);
    void reset_row(int row);
    void select_row(int row);
    void slide_value(int which, int step);
    void reset_all();
    void set_before(bool before);
    void set_table(bool table);
    void step_model(int by);
    void copy_json();

    const castlemist::ui::shell::BoneScaleEdit& edit() const { return edit_; }

private:
    /// What the worker opens; replaced whole, under its lock.
    struct Shared {
        std::mutex m;
        std::string dat_path;
        std::shared_ptr<const nlohmann::json> tpl;
    };
    struct Row {
        bool region = false;
        size_t index = 0;
    };
    void find_models();
    void show_model();
    void changed();
    void leave();
    void clear_view();
    void apply();
    void push_rows();
    void push_row(size_t row);
    void push_values();
    void push_state();
    AnimDocBoneEdit row_item(const Row& r) const;
    bool ready() const;

    App& app_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
    std::unique_ptr<castlemist::ui::shell::EmotePlaySession> session_;
    std::unique_ptr<castlemist::ui::ModelSurface> surface_;  ///< made by the first model
    castlemist::ui::shell::BoneScaleEdit edit_;
    castlemist::ui::shell::BoneScaleModels models_;
    std::vector<bool> on_body_;  ///< per bone of the edit
    std::vector<Row> rows_;
    slint::Timer find_timer_;
    uint32_t base_ = 0;          ///< the open file, 0 = none
    uint32_t body_file_ = 0;     ///< the model last put on the surface
    int model_ = 0;              ///< index into models_.files
    int selected_ = -1;          ///< the bone the nine sliders show
    bool before_ = false, table_ = false;
    bool found_ = false;         ///< models_ is this file's answer
    bool used_ = false;          ///< the session holds an archive or a model
    bool leaving_ = false, returning_ = false;

    std::shared_ptr<slint::VectorModel<AnimDocBoneEdit>> row_model_ = std::make_shared<slint::VectorModel<AnimDocBoneEdit>>();
    std::shared_ptr<slint::VectorModel<AnimDocBoneValue>> value_model_ =
        std::make_shared<slint::VectorModel<AnimDocBoneValue>>();
};

} // namespace castlemist::shell
