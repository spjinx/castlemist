/// @file
/// @brief The pictures of Tools > Shaders in the game program: the one of the shader picked and
///        the small ones of the list (castlemist/render/shader_picture.h).
/// @ingroup ui
///
/// They are painted one at a time on a worker, with a graphics device of its own: the picked
/// shader's first, then the small ones that were asked for last, which are those on show, then
/// the others of the list. Small ones stay in memory; where they are drawn larger than that, those
/// on show are painted larger, and only the last of these are kept. Nothing is painted while the
/// window is hidden, but for pictures that are being saved. No Slint here. UI thread only.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/extract/exe_shaders.h"
#include "castlemist/render/shader_picture.h"

namespace castlemist::ui::shell {

class ExeShaderPictures {
public:
    using All = std::shared_ptr<const extract::ExeShaders>;
    /// Paints one, on the worker. The tests bring their own.
    using Paint = std::function<render::ShaderPicture(const All& all, const render::ShaderPictureAsk& ask)>;
    /// A render::ShaderPainter, made when it is first needed.
    static Paint painter();

    static constexpr int kSmall = 96;    ///< pixels a side of the small one that every shader keeps
    static constexpr size_t kFineBytes = 24u << 20;   ///< at most for the larger ones of set_side()
    static constexpr int kLarge = 384;   ///< and of the one picked

    /// Without @p paint nothing is ever painted.
    explicit ExeShaderPictures(Paint paint);
    ~ExeShaderPictures();
    ExeShaderPictures(const ExeShaderPictures&) = delete;
    ExeShaderPictures& operator=(const ExeShaderPictures&) = delete;

    std::function<void()> on_picture;             ///< picture() or drawing() is another one
    std::function<void(uint32_t shader)> on_small;   ///< small(shader) is there now

    /// Other shaders: everything painted is let go of.
    void set_shaders(All all);
    /// The list's shaders in its order, for the small ones nobody asked for yet.
    void set_order(std::vector<uint32_t> shaders);
    /// Whether the window can be seen. Starts asleep.
    void set_awake(bool awake);

    /// The one picked; -1 for none. Its shape and view start at the best ones.
    void show(int shader);
    void pick_shape(render::StandInShape shape);
    void pick_view(const std::string& view);
    /// The clock of the one picked, when it moves. Skipped while the last picture is not done.
    void tick(double seconds);

    /// Empty until it is painted.
    const render::ShaderPicture& picture() const { return picture_; }
    /// The shape asked for; Best until one is picked.
    render::StandInShape shape() const { return ask_.shape; }
    /// The shapes to choose from; empty when the shader makes its own.
    std::vector<render::StandInShape> shapes() const;
    /// The first picture of the one picked is on its way.
    bool drawing() const { return shown_ >= 0 && picture_.note.empty() && picture_.rgba.empty() && paint_; }

    /// How many pixels a side the list draws its pictures on. Over kSmall those asked for are painted at least as large.
    void set_side(int side);
    /// A list picture: null while it is not painted, and asked for then. Its rgba is empty when
    /// the shader could not be drawn. It is the small one while a larger one is on its way.
    const render::ShaderPicture* small(uint32_t shader);
    size_t small_count() const { return small_.size(); }
    size_t fine_count() const { return fine_.size(); }
    /// Some that were asked for are not painted yet.
    bool waiting() const { return !wanted_.empty(); }

    /// The picture on show as a PNG file. False, and why, when it could not be written.
    bool save(const std::filesystem::path& file, std::string& why) const;

    /// Pictures being saved, or the last ones that were.
    struct Saving {
        bool running = false;
        size_t total = 0, done = 0;
        size_t written = 0;
        size_t none = 0;             ///< shaders that draw nothing, or could not be drawn
        std::string error;           ///< why it ended early, "" when it did not
    };
    /// Saves a picture of each of @p shaders in @p folder, which is there: the shader's file name
    /// (extract::exe_shader_file_name()) and ".png". What is on show is painted in between.
    void save_all(std::vector<uint32_t> shaders, std::filesystem::path folder);
    /// Ends it after the picture in hand.
    void stop_saving();
    const Saving& saving() const { return saving_; }
    std::function<void()> on_saving;              ///< saving() is another one

private:
    struct Impl;
    void next();
    bool next_small(bool only_wanted);
    void save_next();
    void end_saving(std::string error);
    void paint(const render::ShaderPictureAsk& ask, bool large);
    void keep_small(const render::ShaderPictureAsk& ask, render::ShaderPicture picture);

    Paint paint_;
    All all_;
    int shown_ = -1;
    render::ShaderPictureAsk ask_;                 ///< of the one picked
    render::ShaderPicture picture_;
    bool stale_ = false;                           ///< picture_ is not what ask_ asks for
    bool only_clock_ = false;                      ///< and only because time went by
    int small_since_ = 0;                          ///< small ones painted since the last large one
    std::unordered_map<uint32_t, render::ShaderPicture> small_;
    struct Fine {
        render::ShaderPicture picture;
        uint64_t asked = 0;                        ///< the last time, as fine_asked_ counts them
    };
    std::unordered_map<uint32_t, Fine> fine_;      ///< painted at side_, when that is more than kSmall
    uint64_t fine_asked_ = 0;
    int side_ = kSmall;                            ///< what those asked for are painted at
    struct Wanted {
        uint32_t shader = 0;
        unsigned burst = 0;                        ///< those asked for together: a screen of rows
    };
    std::vector<Wanted> wanted_;                   ///< the last burst comes first, from its first on
    uint64_t wanted_at_ = 0;                       ///< when the last one was asked for
    unsigned burst_ = 0;
    std::vector<uint32_t> order_;
    size_t order_at_ = 0;
    std::vector<uint32_t> to_save_;
    std::filesystem::path save_to_;
    Saving saving_;
    unsigned saving_generation_ = 0;
    bool saved_last_ = false;                      ///< the last one painted was one to save
    unsigned generation_ = 0, shown_generation_ = 0;
    bool awake_ = false, busy_ = false;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
