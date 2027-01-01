/// @file
/// @brief Pictures of the shaders inside the game's program (castlemist/extract/exe_shaders.h):
///        the game's own compiled code, drawn on a stand-in shape.
/// @ingroup render
///
/// The shader runs as it is, on a graphics device of its own. What the game would give it is made
/// up: a shape, textures by the kind and name of each slot, values by their names. The program's
/// materials say which vertex and pixel shader belong together, and how the result is blended.
/// A few sets of values are tried, and the one that shows the most is kept.
///
/// The device is separate, so a shader that stops the graphics driver costs its own picture and
/// nothing else: the device is made again.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/extract/exe_shaders.h"

namespace castlemist::render {

/// What the shader is drawn on. Best: chosen from what the shader takes.
enum class StandInShape : int { Best = 0, Sphere, Box, Square, Ground, Column, Screen };
/// "Sphere", "Whole screen".
const char* standin_shape_name(StandInShape shape);

enum class ShaderPictureKind : int {
    Varied = 0,   ///< it shows something with structure
    Plain,        ///< one flat colour, and the code cannot do anything else
    Flat,         ///< one flat colour, though its code could do more
    Nothing,      ///< no pixel was drawn
    Failed,       ///< the graphics driver refused it or stopped
};
/// "structure", "flat by nature", "flat", "nothing", "failed".
const char* shader_picture_kind_name(ShaderPictureKind kind);

struct ShaderPictureAsk {
    uint32_t shader = 0;                ///< a place in ExeShaders::shaders
    int size = 128;                     ///< pixels a side, 16 to 1024
    StandInShape shape = StandInShape::Best;
    std::string view;                   ///< one of ShaderPicture::views; "" for the one that shows the most
    double seconds = 0;                 ///< the clock the shader sees
    std::array<float, 3> background{0.12f, 0.13f, 0.15f};
};

struct ShaderPicture {
    int size = 0;
    std::vector<uint8_t> rgba;          ///< size * size * 4, opaque; empty when nothing could be made
    ShaderPictureKind kind = ShaderPictureKind::Failed;
    std::string note;                   ///< what the picture shows, in one or two short sentences
    std::vector<std::string> views;     ///< what else can be looked at: "On screen", "Alpha", "Depth"...
    std::string view;                   ///< the one in rgba
    StandInShape shape = StandInShape::Best;
    bool fixed_shape = false;           ///< its own vertex shader makes the shape: asking for another changes nothing
    int partner = -1;                   ///< the shader of the same material it was drawn with
    std::string pass;                   ///< that material's name for the pass: "base"
    bool moves = false;                 ///< it reads the clock
    size_t varied = 0;                  ///< pixels that differ from the picture's most common colour
    size_t drawn = 0;                   ///< pixels the shader drew at all
};

/// Draws them. One thread at a time; it needs no window.
class ShaderPainter {
public:
    /// @p software: without the graphics card (the tests).
    explicit ShaderPainter(bool software = false);
    ~ShaderPainter();
    ShaderPainter(const ShaderPainter&) = delete;
    ShaderPainter& operator=(const ShaderPainter&) = delete;

    /// Never throws for a bad shader: the picture's note says what went wrong. Asked again for the
    /// same shader and shape, it keeps the values it found the first time, so a clock runs smoothly.
    ShaderPicture paint(const extract::ExeShaders& all, const ShaderPictureAsk& ask);
    /// Forgets what it knows of the shaders: call it when @p all changes.
    void forget();
    /// How often the device had to be made again.
    int restarts() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// "Drawn with vertex shader 21B3B104, pass \"base\"."; "" when there is nothing to say.
std::string shader_picture_partner_line(const extract::ExeShaders& all, uint32_t shader, const ShaderPicture& picture);

/// One picture as a PNG file. False, and why, when it could not be written.
bool save_shader_picture(const ShaderPicture& picture, const std::filesystem::path& file, std::string& why);

struct ShaderPictureSave {
    size_t pictures = 0;                ///< PNG files written
    /// How many shaders of each kind (vertex, pixel, compute) gave each ShaderPictureKind.
    std::array<std::array<size_t, 5>, 3> kinds{};
    int restarts = 0;                   ///< ShaderPainter::restarts
    std::string error;                  ///< "" when all went well
};
/// Draws each of @p which (places in @p all.shaders) at @p size and writes it into @p folder, made
/// when missing, as a PNG named after the shader, with pictures.txt, a table of them.
/// @p step is told how many are done, and stops the work when it returns false.
ShaderPictureSave save_shader_pictures(ShaderPainter& painter, const extract::ExeShaders& all, const std::vector<uint32_t>& which, int size,
                                       const std::filesystem::path& folder, const std::function<bool(size_t done)>& step = {});

} // namespace castlemist::render
