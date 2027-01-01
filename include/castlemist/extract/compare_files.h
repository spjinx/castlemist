/// @file
/// @brief Two files of the archive side by side: what each is, a table of facts and one line in
///        plain words. The Compare window and `gw2dat_cli compare` both use it.
/// @ingroup extract
///
/// read_compare_side() reads and decodes one file (slow for a model: call it on a worker);
/// compare_sides() is quick but for large textures. Fields and bytes are compared apart, as
/// they take longest: compare_fields() here and compare_bytes() in byte_compare.h. No UI.
/// Tested in tests/test_extract_compare_files.cpp and, on real files, tests/test_compare_dat.cpp.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/extract/byte_compare.h"
#include "castlemist/extract/model_compare.h"
#include "castlemist/extract/picture_diff.h"
#include "castlemist/extract/struct_compare.h"
#include "castlemist/native/gw2dat.h"

struct ModelPreview;

namespace castlemist::extract {

/// How a pair can be looked at.
enum class CompareView : uint8_t { Model, Picture, Fields, Bytes };

/// One file, read and decoded.
struct CompareSide {
    uint32_t base_id = 0, file_id = 0;    ///< the lowest file id; 0 without one
    CompareView view = CompareView::Bytes;
    std::string label;                    ///< "Texture (ATEX)": the browser's Type column
    std::string pack;                     ///< a packfile's four letters, else empty
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    uint64_t stored = 0;                  ///< its size in the archive
    std::shared_ptr<ModelPreview> model;  ///< Model only
    ModelFacts facts;                     ///< Model only
    ComparePicture picture;               ///< Picture only
};

struct CompareReadOptions {
    /// Everything the model view draws. False: only what the facts need.
    bool for_view = false;
    std::function<bool()> stop;   ///< asked now and then
};
/// Null when the file cannot be read (@p error) or was not wanted any more (@p error empty).
std::shared_ptr<const CompareSide> read_compare_side(Gw2Dat& dat, uint32_t base_id, const CompareReadOptions& options, std::string& error);

struct CompareFact {
    std::string name, left, right;
    bool differs = false;
};

struct FileCompare {
    bool same_file = false;    ///< one file on both sides
    bool same_bytes = false;
    bool same_kind = false;
    bool fields = false;       ///< both can be compared field by field
    CompareView view = CompareView::Bytes;   ///< the best way to look at the two
    /// The result in plain words. Empty when it takes the fields or the bytes to say:
    /// then field_words() or byte_words(), as @ref view says.
    std::string words;
    std::vector<CompareFact> facts;
    std::optional<ModelCompare> model;
    std::optional<PictureDiff> picture;
};
FileCompare compare_sides(const CompareSide& left, const CompareSide& right);

/// Null when the compare was stopped (@p error empty) or a file cannot be read as fields.
std::shared_ptr<StructCompare> compare_fields(const CompareSide& left, const CompareSide& right, std::string& error,
                                              CompareProgress* progress = nullptr);

/// "3 of 214 fields differ".
std::string field_words(const StructCompare& c);
/// "2 places differ: 5 bytes changed, 37 only on the right".
std::string byte_words(const ByteCompare& c);

/// "1,234 bytes", "1.2 MB".
std::string size_words(uint64_t bytes);
/// "1,234".
std::string count_words(uint64_t n);

} // namespace castlemist::extract
