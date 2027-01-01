/// @file
/// @brief What an add-on left in its answer folder: texts, tables, pictures and models.
/// @ingroup addon
///
/// An answer is a file directly in the answer folder with one of six endings: .txt, .md, .csv,
/// .json, .png, .glb. There is no list of files to read, so there is no path in an answer that
/// could lead anywhere. Everything is untrusted: sizes are limited, every offset is checked, and
/// nothing an answer names (a link, a picture's address) is opened.

#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::addon {

inline constexpr size_t kPartsMost = 32;
inline constexpr uint64_t kTextMost = 8ull << 20, kTableMost = 16ull << 20, kPictureMost = 64ull << 20, kModelMost = 128ull << 20;
inline constexpr size_t kRowsMost = 100'000, kColumnsMost = 64, kCellMost = 2000;
inline constexpr uint32_t kPictureSideMost = 8192;
inline constexpr size_t kPointsMost = 2'000'000;

struct Table {
    std::vector<std::string> columns;
    std::vector<std::vector<std::string>> rows;   ///< each as long as `columns`
    bool cut = false;                             ///< rows, columns or text past the limits were left out
};

struct Picture {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> rgba;   ///< width * height * 4, top row first
};

/// The triangles of a .glb in its own space (metres, Y up), its nodes applied.
struct Model {
    struct Point {
        float at[3] = {0, 0, 0};
        float normal[3] = {0, 0, 0};   ///< of length 1; made from the triangles when the file has none
        float uv[2] = {0, 0};
    };
    struct Mesh {
        std::string name;
        std::vector<Point> points;
        std::vector<uint32_t> indices;   ///< three for each triangle, all below points.size()
        int material = -1;               ///< into `materials`
    };
    struct Material {
        std::string name;
        std::array<float, 4> colour{1, 1, 1, 1};
        int picture = -1;                ///< into `pictures`
    };
    std::vector<Mesh> meshes;
    std::vector<Material> materials;
    std::vector<Picture> pictures;       ///< one that did not read is empty
    std::string note;                    ///< what was left out, or ""
};

struct Part {
    enum class Kind { Text, Table, Picture, Model };
    Kind kind = Kind::Text;
    std::string name;     ///< the file's name
    std::string text;     ///< valid UTF-8 with '\n' line ends
    Table table;
    Picture picture;
    Model model;
};

struct Answer {
    std::vector<Part> parts;            ///< by file name
    std::vector<std::string> notes;     ///< files that were left out, and why
};
Answer read_answer(const std::filesystem::path& folder);

/// @name Its readers
/// @{
/// @p bytes as valid UTF-8 with '\n' line ends, without control characters.
std::string clean_text(std::string_view bytes);
/// RFC 4180: commas, quotes doubled inside quotes. The first row has the names of the columns.
Table read_csv(std::string_view bytes);
/// {"columns": [...], "rows": [[...], ...]} or a list of objects.
std::optional<Table> read_json_table(std::string_view bytes, std::string& why);
std::optional<Picture> read_png(const std::vector<uint8_t>& bytes, std::string& why);
/// glTF 2.0 in one .glb file: triangles, normals, first UV set, base colour with its picture. No
/// skin, no animation, no extension the file says it needs.
std::optional<Model> read_glb(const std::vector<uint8_t>& bytes, std::string& why);
/// @}

} // namespace castlemist::addon
