/// @file
/// @brief Watches the folder the game saves its screenshots in for a new picture.
///
/// Only names, times and the new files themselves are read; the pictures that were there before
/// are never opened.
///
/// @warning Not a public header -- internal to `src/ui/` (and its tests).

#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace castlemist::ui {

/// Documents\Guild Wars 2\Screens, wherever Windows keeps this user's Documents. Empty when it does not say.
std::filesystem::path game_screens_folder();

struct NewPicture {
    std::filesystem::path path;
    double time = 0;              ///< when it was taken, as its file says (world::picture_time)
    std::vector<uint8_t> bytes;   ///< the whole file; empty: it was never finished
};

/// @brief A picture file's time, as world::picture_time has it; 0 when it cannot be asked.
double picture_file_time(const std::filesystem::path& file);
/// @brief The whole file, when nobody is writing it any more and its end is there; else empty.
std::vector<uint8_t> read_finished_picture(const std::filesystem::path& file);

class PictureFolder {
public:
    explicit PictureFolder(std::filesystem::path folder);
    ~PictureFolder();
    PictureFolder(const PictureFolder&) = delete;
    PictureFolder& operator=(const PictureFolder&) = delete;

    const std::filesystem::path& path() const { return folder_; }
    /// The folder is there. The game makes it with the first screenshot.
    bool there() const { return watch_ != INVALID_HANDLE_VALUE; }
    /// The pictures that came since the last call and are whole, oldest first. Call it a few times a
    /// second. @p now: seconds, of any clock.
    std::vector<NewPicture> poll(double now);

private:
    using Files = std::map<std::wstring, uint64_t>;   ///< name -> last write
    bool list(Files& out) const;
    void open(bool with_what_is_there);

    std::filesystem::path folder_;
    HANDLE watch_ = INVALID_HANDLE_VALUE;
    Files seen_;
    std::map<std::wstring, double> waiting_;   ///< new and not whole yet -> since when
};
inline constexpr double kPictureGiveUp = 30;   ///< seconds a file may take to be whole

} // namespace castlemist::ui
