/// @file
/// @brief A model as one closed body for a 3D printer (.stl, millimetres, Z up).
///
/// A game model is a bag of open sheets that pass through each other. Three steps make a body
/// of it: print_soup() takes the triangles on show out of a ModelPreview, make_print() joins
/// them, thickens what is thin, adds a stand and turns it into one closed surface, and
/// write_stl() writes that. None of them needs a window; make_print() is slow and is made for a
/// worker thread.
///
/// How make_print() works, and what else was tried: docs/research/print-export.md.
/// @ingroup exportgltf

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "castlemist/core/job_progress.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/native/granny_pose.hpp"

namespace castlemist::exportgltf {

/// The pose to print: @ref seconds into clip @ref clip of the model, or -1 for the bind pose.
struct PrintPose {
    int clip = -1;
    float seconds = 0;
    /// The bones as the user bent them (render/pose_view.h), one a joint, in place of the clip's.
    /// The clip still says which parts show.
    std::vector<castlemist::granny::PoseXform> by_hand = {};
};

/// What a part of a model is to a printer.
enum class PrintKind : uint8_t {
    Body,        ///< solid, or cut out of something solid
    SeeThrough,  ///< a veil, glass, a ghost: its shape is where its picture hides something
    Glow,        ///< a flame, an aura: its shape is where its picture is bright
};
/// What a see-through part would hide if it were solid.
enum class PrintHint : uint8_t {
    None,
    OverFace,         ///< a face: it is a veil
    RoundSomething,   ///< what is inside it, such as the sand of an hourglass
};
/// What to do with the parts that are not solid. Auto goes by the part: a veil over a face is left out,
/// glass with something in it gets the separate file, the rest is made solid.
enum class PrintExtra { Auto, LeaveOut, Solid, Separate };

struct PrintOptions;

/// The triangles of a model as they are: open, crossing, some cut by a texture. Right-handed,
/// Z up, in the game's units.
struct PrintSoup {
    /// How much of a part its picture shows, 0..255. Repeats, as the game's do.
    struct Mask {
        int width = 0, height = 0;
        std::vector<uint8_t> cover;
        uint8_t cut = 128;       ///< there is something from here up
        /// With low < full: how much is there also says how thick it gets, from low to full.
        uint8_t low = 0, full = 0;
        bool soft() const { return full > low; }
    };
    struct Triangle {
        std::array<uint32_t, 3> point{};
        int32_t mask = -1;                      ///< into masks; -1 = whole
        PrintKind kind = PrintKind::Body;
        PrintHint hint = PrintHint::None;       ///< only on see-through parts
        bool both_sides = false;                ///< the game draws its back too: a sheet, not the skin of a body
        std::array<std::array<float, 2>, 3> uv{};   ///< for the mask
    };
    std::vector<std::array<float, 3>> points;
    std::vector<Triangle> triangles;
    std::vector<Mask> masks;
    int see_through = 0, glow = 0;              ///< parts of these kinds
    std::vector<std::string> left_out;          ///< always, for the user: "Glow without a clear shape (3)"

    bool empty() const { return triangles.empty(); }
    /// Width, depth and height of all of it, without what the pictures cut away.
    std::array<double, 3> size() const;
    /// The same of what @p options print.
    std::array<double, 3> size(const PrintOptions& options) const;
    bool has(PrintKind kind) const;
};
/// What becomes of a triangle with @p options: never Auto, and Solid for a Body.
PrintExtra print_choice(const PrintSoup::Triangle& t, const PrintOptions& options);
/// Whether @p options make a separate file of something.
bool print_separates(const PrintSoup& soup, const PrintOptions& options);
/// What PrintExtra::Auto did and why, for the user: a sentence each.
std::vector<std::string> print_automatic(const PrintSoup& soup, const PrintOptions& options);
/// All that is not printed with @p options, for the user.
std::vector<std::string> print_left_out(const PrintSoup& soup, const PrintOptions& options);

/// What of @p model a printer can make, in @p pose, and the shapes the pictures of its see-through and
/// glowing parts show at that moment. Left out: glow without a clear shape, meshes the view does not
/// draw (far copies, skin under armor), and what a texture cuts away.
/// @param picked one entry a mesh: 1 = the user wants it, -1 = the user has hidden it, 0 = as
///               @p pose has it. Meshes past the end, and null: 0.
/// @param moved other vertices for some meshes (index, vertices): face sliders.
PrintSoup print_soup(const ModelPreview& model, const PrintPose& pose = {}, const std::vector<int8_t>* picked = nullptr,
                     const std::vector<std::pair<size_t, std::vector<GVertex>>>& moved = {});

/// Which way up it is printed.
enum class PrintTurn {
    AsShown,
    Upright,     ///< its longest side goes up: a sword that lies
    OtherEnd,    ///< the same, with the other end down
};
/// @p soup turned that way.
PrintSoup turned(PrintSoup soup, PrintTurn turn);

enum class PrintStand { None, Round, Square };
/// What happens to pieces that touch nothing.
enum class PrintLoose {
    Join,   ///< a pin to the nearest piece
    Drop,
    Keep,
};

struct PrintOptions {
    double height_mm = 150;        ///< of the model itself; a stand comes on top of it
    double wall_mm = 0.8;          ///< nothing is made thinner, but for a sharp edge
    double detail_mm = 0;          ///< the finest thing it shows; 0 = from the wall and the size
    PrintStand stand = PrintStand::None;
    double stand_height_mm = 3;
    double stand_size_mm = 0;      ///< across; 0 = as wide as the feet need
    PrintLoose loose = PrintLoose::Join;
    PrintExtra see_through = PrintExtra::Auto;
    PrintExtra glow = PrintExtra::Solid;   ///< Auto is the same
    double gap_mm = 0.1;           ///< between the main file and the separate one
    int threads = 0;               ///< 0 = most of the processor
};
/// Start values: a resin printer, and one that melts filament (0.4 mm nozzle).
inline constexpr double kPrintWallResin = 0.8;
inline constexpr double kPrintWallFilament = 1.2;
/// How long the longest side may be.
inline constexpr double kPrintMinSide = 10, kPrintMaxSide = 1000;

/// The height that makes the longest side of a soup of this size 150 mm.
double print_start_height(const std::array<double, 3>& soup_size);
/// Why @p options cannot be used with a soup of this size, or "". @p separates: print_separates().
std::string print_options_error(const PrintOptions& options, const std::array<double, 3>& soup_size, bool separates = false);
/// The detail make_print() works at for these.
double print_detail(const PrintOptions& options, const std::array<double, 3>& soup_size);

struct PrintMesh {
    std::vector<std::array<float, 3>> points;
    std::vector<std::array<uint32_t, 3>> triangles;   ///< counter-clockwise from outside
    std::vector<PrintKind> kind;                      ///< a triangle each, or empty: all Body. Not in the file
};

/// A mesh measured as a slicer does: points at the same place are one point.
struct PrintCheck {
    size_t triangles = 0;
    size_t bad_edges = 0;       ///< edges without exactly two triangles
    size_t turned_edges = 0;    ///< edges whose two triangles face opposite ways
    size_t flat_triangles = 0;  ///< triangles without an area
    int pieces = 0;
    int inside_out = 0;         ///< pieces whose volume is not above zero
    int rooms = 0;              ///< in the separate file: hollows a part of the main body lies in
    double volume_mm3 = 0;
    std::array<double, 3> size_mm{};
    /// Closed, all triangles facing out, nothing flat.
    bool closed() const { return triangles && !bad_edges && !turned_edges && !flat_triangles && !inside_out; }
};
PrintCheck check_print(const PrintMesh& mesh);

struct PrintResult {
    bool ok = false;
    std::string error;               ///< "" and not ok: cancelled
    PrintMesh mesh;                  ///< millimetres, the lowest point at z = 0, centred
    PrintCheck check;
    PrintMesh extra;                 ///< the second file, in the same place and size as the first; or empty
    PrintCheck extra_check;
    double gap_mm = 0;               ///< between the two, as made: fine detail may ask for more than was set
    double detail_mm = 0;
    /// Measured all over the finished body; never above the wall asked for. An edge or a tip that
    /// reaches less than half a wall beyond a full wall counts as that wall.
    double smallest_wall_mm = 0;
    double thickened = 0;            ///< the part of the surface that was too thin, 0..1
    double contact_mm2 = 0;          ///< how much of the model stands in the stand
    int pins = 0;                    ///< loose pieces that were joined
    int dropped = 0;                 ///< loose pieces left out
    int crumbs = 0;                  ///< specks too small to print, always left out
    std::vector<std::string> notes;  ///< whole sentences for the user: what to know before printing
    size_t peak_bytes = 0;           ///< about the most memory its own data took
    double seconds = 0;
};
/// What make_print() starts from, for a picture before it: the sheets as they are, without a
/// thickness, cut coarsely, in millimetres and in the place of the finished print. Quick.
PrintMesh print_outline(const PrintSoup& soup, const PrintOptions& options);

/// Makes the body. Slow (seconds): for a worker thread. @p progress: its steps and Cancel.
PrintResult make_print(const PrintSoup& soup, const PrintOptions& options, core::JobProgress* progress = nullptr);

/// The bytes of a binary .stl, and one read back (points at the same place joined).
std::vector<uint8_t> stl_bytes(const PrintMesh& mesh);
bool read_stl(const std::vector<uint8_t>& bytes, PrintMesh& out);
/// Writes the file whole or not at all. @p path is UTF-8.
bool write_stl(const PrintMesh& mesh, const std::string& path, std::string* error = nullptr);
/// Where the separate parts go: "sword.stl" gets "sword-separate.stl" beside it.
std::string print_second_path(const std::string& path);

} // namespace castlemist::exportgltf
