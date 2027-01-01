/// @file
/// @brief Which textures of the archive look like a picture the user has.
/// @ingroup extract
///
/// Every texture gets a small description once (PicturePrint): its colours on a grid of 8 x 8, and
/// for one with see-through parts also what is left of it there. describe_archive() makes them, in
/// a pass that can be stopped and goes on where it was; they are kept in one file (PicturePrints)
/// with the archive row each was made from, so after a game update only new and changed files are
/// read. find_picture() compares a picture with all of them in memory, well under a second.
///
/// The comparison allows for another size, a darker picture, an unknown colour behind see-through
/// parts, a crop that is a little off, and a part that is covered (a frame, a number). How it was
/// chosen, how often it finds the right file and what it cannot do: docs/research/gw2-picture-search.md.
///
/// Normal maps and one-channel masks are left out: they are no pictures anybody has.

#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "castlemist/format/picture_compare.h"
#include "castlemist/native/gw2dat.h"

namespace castlemist::extract {

inline constexpr int kPrintSide = 8;
inline constexpr int kPrintCells = kPrintSide * kPrintSide;
inline constexpr int kPrintColours = kPrintCells * 3;   ///< all red cells, then green, then blue

/// @brief What is kept of a picture.
struct PicturePrint {
    std::array<uint8_t, kPrintColours> rgb{};    ///< the mean of each cell, alpha ignored
    bool see_through = false;                    ///< a part of it is empty; then also:
    std::array<uint8_t, kPrintColours> over{};   ///< what it adds over a background (colour times alpha)
    std::array<uint8_t, kPrintCells> empty{};    ///< how much of the background is seen there
    bool one_colour = false;                     ///< nothing to know it by
};
/// @p p of any size and shape; RGBA.
PicturePrint describe_picture(const img::PictureView& p);

/// @brief What came of one texture.
enum class PrintState : uint8_t {
    Ready,
    OneColour,   ///< every picture of one colour looks like every other
    LeftOut,     ///< a normal map or a mask
    Unreadable,
};

/// @brief All the descriptions of an archive.
struct PicturePrints {
    static constexpr uint32_t kNone = UINT32_MAX;
    struct Row {
        uint32_t base = 0;
        uint32_t size = 0, crc = 0;         ///< the archive's row the texture was read from
        uint64_t offset = 0;
        uint32_t at = kNone;                ///< its place in @ref colours, times kPrintColours
        uint32_t empty_at = kNone;          ///< its place in @ref see_through, times (kPrintColours + kPrintCells)
        uint16_t flag = 0;                  ///< of the archive's row: how it is packed
        uint16_t width = 0, height = 0;
        PrintState state = PrintState::Unreadable;
        std::array<char, 5> format{};       ///< "DXT5", "PNG"
        bool made_from(const MftData& e) const { return offset == e.offset && size == e.size && crc == e.crc && flag == e.compression_flag; }
        bool operator==(const Row&) const = default;
    };
    std::string archive;                    ///< its revision when they were last written (db::ArchiveIdentity)
    std::vector<Row> rows;                  ///< by base id
    std::vector<uint8_t> colours, see_through;

    const Row* find(uint32_t base) const;
    void add(Row row, const PicturePrint& print);   ///< in any order; sort() after the last
    void sort();
    size_t ready() const { return colours.size() / kPrintColours; }
};

inline constexpr uint32_t kPicturePrintsVersion = 1;
bool save_picture_prints(const PicturePrints& p, const std::filesystem::path& file, std::string& error);
/// False when there is no such file, or it is damaged or of another version. Any archive's: keep_current() next.
bool load_picture_prints(PicturePrints& p, const std::filesystem::path& file);

/// Drops what @p entries does not have any more, or not as it was. Returns the entries of @p textures
/// (base ids) that have no description yet, in the order they lie in the archive.
std::vector<uint32_t> keep_current(PicturePrints& p, std::span<const MftData> entries, std::span<const uint32_t> textures);

/// @brief A texture unpacked to RGBA by the program's own decoder.
struct PicturePixels {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
    img::PictureView view() const { return {width, height, rgba.data()}; }
};
/// Decodes a whole file. With @p min_side the smallest stored size whose longer side has at least
/// that many pixels is enough. False: it is no picture.
using PictureDecoder = std::function<bool(std::vector<uint8_t> bytes, int min_side, PicturePixels& out)>;

struct DescribeInput {
    std::string dat_path;
    SharedList<MftData> entries;
    std::vector<uint32_t> todo;        ///< base ids, from keep_current()
    PictureDecoder decode;             ///< called on several threads at once
};
/// The pass over the archive, on @p threads threads of the lowest priority (0: a third of the
/// processor, at most 8). @p progress is told the files done and all, from any of them. True when all
/// of @p in.todo is in @p out. False when @p stop was set (@p out then has what was done) or the
/// archive could not be opened (@p error says why).
bool describe_archive(const DescribeInput& in, PicturePrints& out, const std::atomic<bool>& stop, std::string& error,
                      const std::function<void(size_t done, size_t all)>& progress = {}, int threads = 0);

/// The same in slices, writing @p file after each: a program that ends in the middle loses little. @p out goes
/// into it too when there was nothing left to read. @p unsaved: why the file could not be written, or "".
bool describe_and_keep(DescribeInput in, PicturePrints& out, const std::filesystem::path& file, const std::atomic<bool>& stop,
                       std::string& error, std::string& unsaved, const std::function<void(size_t done, size_t all)>& progress = {});

/// @brief A part of a picture, in parts of its size (0 to 1). Any two corners.
struct CropBox {
    double x0 = 0, y0 = 0, x1 = 1, y1 = 1;
    bool operator==(const CropBox&) const = default;
};
/// The pixels in @p box, at least one; the box is kept inside the picture.
PicturePixels crop_picture(const img::PictureView& p, const CropBox& box);

/// @brief One texture that looks like the picture.
struct PictureHit {
    uint32_t row = 0;        ///< in PicturePrints::rows
    float distance = 0;      ///< in steps of brightness (0 to 255), most of it over the half that agrees best; 0: the same
};
inline constexpr float kLikePicture = 13.0f;   ///< more distance is no find

/// @brief The same picture in one or more files.
struct PictureGroup {
    float distance = 0;                  ///< of its best file
    bool sure = false;                   ///< most likely the same picture: next to nothing of what there is to see is left unexplained
    std::vector<PictureHit> files;       ///< the largest first
};
struct PictureAnswer {
    enum class State {
        Found,        ///< at least something looks like it
        Nothing,
        OneColour,    ///< the picture shows one colour: nothing to look for
        NoPrints,     ///< there are no descriptions
        Stopped,
    };
    State state = State::NoPrints;
    std::vector<PictureGroup> groups;    ///< the sure ones first, then the nearest
    size_t sure = 0;                     ///< so many of them, the first
    bool plain = false;                  ///< there is so little to see that many textures would do
    size_t compared = 0;                 ///< textures
};
/// Any thread; uses several. @p most: groups at most.
PictureAnswer find_picture(const PicturePrints& prints, const img::PictureView& picture, size_t most = 60,
                           const std::atomic<bool>* stop = nullptr);

/// How alike, for a person: 100 is the same; a sure one has 88 or more, another 85 or less.
int alike_percent(bool sure, float distance);

} // namespace castlemist::extract
