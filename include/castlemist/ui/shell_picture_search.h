/// @file
/// @brief Tools > Search by picture: the user's picture and its crop, the textures of the archive that
///        look like it, and what the one picked belongs to.
/// @ingroup ui
///
/// The comparison is castlemist/extract/picture_search.h. Its descriptions of all textures are made
/// once, after a button, and kept in gw2_picture_prints.bin beside the index. The window
/// (src/shell/picture_search_window.cpp) reads the state after each on_change and calls the actions.
/// No Slint here. UI thread only.
///
/// The user's picture stays in memory: nothing here keeps, writes or logs it or its path, and the
/// clipboard is read only by paste().
#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/extract/picture_search.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/shell_bridge.h"

namespace castlemist::ui::shell {

/// The program's own texture decoder. Any thread.
extract::PictureDecoder picture_decoder();
/// The texture in entry @p e of an archive, with @p min_side as PictureDecoder has it. Empty: it is none. Any thread.
extract::PicturePixels read_texture(const std::string& dat_path, const MftData& e, const extract::PictureDecoder& decode, int min_side = 0);
/// @p p, made smaller when a side is longer than @p side.
extract::PicturePixels at_most(extract::PicturePixels p, int side);
/// The user's picture from the bytes of a file (PNG, JPEG, BMP, WebP, ...), at most kPictureKept pixels a side.
/// Empty with @p error set when it is none. Any thread.
extract::PicturePixels read_picture(const std::vector<uint8_t>& file, std::string& error);
inline constexpr int kPictureKept = 4096;

/// The base ids the open index calls pictures, sorted.
std::vector<uint32_t> indexed_pictures();
/// Where the descriptions are kept: beside the open index. Empty without one.
std::filesystem::path picture_prints_file();

/// A file dropped on @p wnd goes to @p dropped, on a later turn of the message loop; of several the first.
void accept_picture_drop(HWND wnd, std::function<void(const std::wstring& file)> dropped);
/// Before @p wnd is destroyed.
void refuse_picture_drop(HWND wnd);

/// How long reading @p bytes of textures takes, about: "about a minute", "2 to 5 minutes".
std::string about_reading(uint64_t bytes);

class PictureSearchTool {
public:
    /// What an on_change tells the window to read again.
    enum Changed : unsigned { Results = 1, Detail = 2, Status = 4, Picture = 8 };

    /// Of the descriptions.
    enum class State {
        NoArchive,   ///< open Gw2.dat first
        NoIndex,     ///< and an index of it
        Reading,     ///< the kept ones
        Ask,         ///< there are none: the button
        Scanning,
        Ready,       ///< maybe not all of them: missing()
    };

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;               ///< "" when none is open
        std::function<uint64_t()> archive;                   ///< moves when another one is opened
        std::function<std::string()> revision;               ///< the archive's, as the index has it
        std::function<uint64_t()> index;                     ///< moves with the index; 0: none that may answer
        std::function<SharedList<MftData>()> entries;        ///< the open archive's
        std::function<std::vector<uint32_t>()> textures;     ///< on a worker
        std::function<std::filesystem::path()> file;         ///< where the descriptions are kept
        std::function<std::vector<uint32_t>(uint32_t base)> file_ids;
        std::function<RowName(uint32_t base, bool fetch)> name;
        /// What uses the files: "Item: Bolt". @p waiting: some of it is still to come.
        std::function<std::vector<std::string>(const std::vector<uint32_t>& files, bool& waiting)> belongs;
        extract::PictureDecoder decode;                      ///< on workers
        std::function<void(uint32_t base)> open;             ///< in the main window's viewer
    };
    static Host app_host();

    explicit PictureSearchTool(Host host);
    ~PictureSearchTool();
    PictureSearchTool(const PictureSearchTool&) = delete;
    PictureSearchTool& operator=(const PictureSearchTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(size_t card)> on_card;   ///< that card has its name or its picture now

    /// Reads the kept descriptions of the open archive.
    void start();

    // ---- the descriptions
    State state() const { return state_; }
    /// Reads the textures that have none yet.
    void scan();
    /// Keeps what was read so far.
    void stop();
    float progress() const;                      ///< 0..1 of the reading; -1 otherwise
    size_t missing() const { return missing_; }  ///< textures without a description
    /// About them: how long it takes, how many are missing. "" when all is there.
    std::string prints_line() const;

    // ---- the picture
    void open_file(const std::wstring& path);
    void paste(HWND owner);
    /// The bytes of a picture file.
    void open_bytes(std::vector<uint8_t> bytes);
    /// Looks for textures like the one of @p base; opens nothing.
    void like(uint32_t base);
    void close_picture();
    bool has_picture() const { return !picture_->rgba.empty(); }
    bool reading_picture() const { return reading_picture_; }
    const extract::PicturePixels& picture() const { return *picture_; }
    unsigned picture_version() const { return picture_version_; }   ///< moves with it
    std::string picture_line() const;            ///< "1920 x 1080, the box is 64 x 64"; or why there is none
    const extract::CropBox& crop() const { return crop_; }
    void set_crop(const extract::CropBox& box);  ///< searches again a moment later

    // ---- the results
    struct Card {
        std::string name, size, alike, files;    ///< "File 65999", "256 x 256, DXT5", "96 %", "3 files"
        bool guess = false;
        bool same = false;                       ///< most likely the same picture, not only like it
    };
    bool searching() const { return searching_; }
    /// The one line above the results, which says so when nothing is like the picture.
    std::string answer_line() const;
    size_t count() const { return answer_.groups.size(); }
    size_t same_count() const { return answer_.sure; }   ///< the first ones
    Card card(size_t at);
    /// The card's picture; null while it is not drawn, or when it has none.
    /// All are read at most @p side pixels wide and high (picture_side.h); another side than before reads them again.
    const ripper::ImageRgba* small_picture(size_t at, int side);

    struct File {
        uint32_t base = 0;
        std::string id, size;                    ///< "File 65999", "256 x 256, DXT5"
    };
    struct Picked {
        int card = -1;
        std::string title, line;
        std::vector<std::string> belongs;
        std::vector<File> files;
    };
    const Picked& picked() const { return picked_; }
    void pick(int card);
    /// Opens the picked card's file @p at in the main window.
    void open(size_t at = 0);

    /// The one line about what goes on.
    std::string status() const;
    const extract::PictureAnswer& answer() const { return answer_; }
    const extract::PicturePrints* prints() const { return prints_.get(); }

private:
    struct Impl;
    void emit(unsigned changed);
    void clear();
    void take_picture(std::function<extract::PicturePixels(std::string& error)> read, bool archive);
    void search();
    void clear_answer();
    void timer(UINT_PTR id);
    void draw_more();
    void show_picked();
    void took(std::shared_ptr<extract::PicturePrints> prints, size_t missing, uint64_t bytes);
    RowName name_of(size_t card, bool fetch);
    const extract::PicturePrints::Row& row(const extract::PictureHit& h) const { return prints_->rows[h.row]; }
    std::string file_label(uint32_t base) const;
    bool same_archive() const { return host_.archive() == archive_ && host_.index() == index_; }

    Host host_;
    State state_ = State::NoArchive;
    std::shared_ptr<const extract::PicturePrints> prints_ = std::make_shared<extract::PicturePrints>();
    size_t missing_ = 0;
    uint64_t missing_bytes_ = 0;
    std::string scan_error_;
    uint64_t archive_ = 0, index_ = 0;

    std::shared_ptr<const extract::PicturePixels> picture_ = std::make_shared<extract::PicturePixels>();
    extract::CropBox crop_;
    unsigned picture_version_ = 1;
    std::string picture_error_;
    bool reading_picture_ = false, searching_ = false;
    uint32_t like_ = 0;                          ///< the archive's own texture that is shown

    extract::PictureAnswer answer_;
    Picked picked_;
    int name_tries_ = 0;
    bool names_wanted_ = false;
    struct Small {
        ripper::ImageRgba picture;
        std::list<uint32_t>::iterator place;
    };
    int small_side_ = 0;
    std::unordered_map<uint32_t, Small> small_;  ///< by base id
    std::list<uint32_t> small_order_;            ///< the last used first
    std::vector<size_t> wanted_;                 ///< cards asked for, the newest last
    bool drawing_ = false;
    unsigned generation_ = 0, picture_generation_ = 0, search_generation_ = 0;
    std::unique_ptr<Impl> impl_;                 // last: its results use the rest
};

} // namespace castlemist::ui::shell
