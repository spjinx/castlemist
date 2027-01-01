/// @file
/// @brief Tools > Shaders in the game program: the shaders and pictures inside Gw2-64.exe behind
///        the shell's window -- the list, its search and order, the one picked, and saving.
/// @ingroup ui
///
/// The program beside the open Gw2.dat, or one the user picks, is read when the window opens
/// (castlemist/extract/exe_shaders.h); it is never run or changed. Then the archive's shader
/// files are searched for the very same shaders, a few files at a time. Reading, searching and
/// saving run on workers. The window (src/shell/exe_shaders_window.cpp) reads the state after
/// each on_change and calls the actions. No Slint here. UI thread only.
#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/extract/exe_shaders.h"
#include "castlemist/ui/shell_exe_pictures.h"
#include "castlemist/ui/shell_image.h"

namespace castlemist::ui::shell {

enum class ExeColumn : int { Kind = 0, Id = 1, Use = 2, Names = 3, Size = 4, Times = 5, Materials = 6 };

/// The tabs: every shader, one kind of them (extract::ExeShaderKind), or the pictures.
inline constexpr int kExeAll = -1;
inline constexpr int kExePictures = 3;

/// A shader file (AMAT) of the archive with the very same shader.
struct ExeMaterial {
    uint32_t base = 0;
    int shader = 0;       ///< its number in that file
};

struct ExeQuery {
    int tab = kExeAll;
    std::vector<std::string> words;   ///< extract::exe_shader_words()
    ExeColumn column = ExeColumn::Kind;
    bool ascending = true;
};
/// The places in @p all.shaders the query leaves, in its order. Shaders without a value in the
/// column come last both ways. @p materials: by shader; empty while they are not known.
std::vector<uint32_t> list_exe_shaders(const extract::ExeShaders& all, const std::vector<std::vector<ExeMaterial>>& materials, const ExeQuery& query);

class ExeShaderTool {
public:
    /// What an on_change tells the window to read again.
    enum Changed : unsigned { Rows = 1, Detail = 2, Status = 4, Top = 8 };

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::filesystem::path()> program;   ///< the file to read; empty: none was found
        std::function<void(const std::filesystem::path&)> keep_program;   ///< the user picked this one
        /// The base ids of the archive's shader files; nullopt while its list is not ready.
        std::function<std::optional<std::vector<uint32_t>>()> materials;
        std::function<void(uint32_t base, int shader)> open_material;     ///< in the main window's viewer
        /// The packfile template, for the passes of the program's materials. Runs on a worker.
        std::function<std::shared_ptr<const nlohmann::json>()> packfile;
        ExeShaderPictures::Paint paint;                                   ///< none: no pictures of the shaders
    };
    /// Everything but materials and open_material, which the shell's window has.
    static Host app_host();

    struct Row {
        std::string kind, id, use, names, size, times, materials;
        int tone = 0;
    };
    struct Tab {
        int id = kExeAll;
        std::string label;
        size_t count = 0;       ///< what the search leaves
    };
    struct Picked {
        bool any = false, is_picture = false;
        int shader = -1;        ///< a place in shaders()->shaders
        std::string title, facts;
        std::string use;        ///< "Likely use: Water, Fog"; "" without a guess
        std::string why;        ///< "From the names: Water: wtrprmp. Fog: FogColorFar."
        std::string passes;     ///< "Passes in the game's own shader files: base, blend."
        std::string places;     ///< "3 times in the program, 1 of them in its built-in shader files."
        std::string materials;  ///< what the archive's shader files say
        std::vector<ExeMaterial> files;   ///< the first of them
        ImagePixels picture;
    };
    static constexpr size_t kFilesShown = 12;

    explicit ExeShaderTool(Host host);
    ~ExeShaderTool();
    ExeShaderTool(const ExeShaderTool&) = delete;
    ExeShaderTool& operator=(const ExeShaderTool&) = delete;

    std::function<void(unsigned changed)> on_change;

    /// Reads the program, again when it was read before.
    void start();
    /// Reads this file instead, and remembers it once it has shaders.
    void choose(const std::filesystem::path& program);

    /// Null until the first reading ends.
    std::shared_ptr<const extract::ExeShaders> shaders() const { return all_; }
    const std::vector<Tab>& tabs() const { return tabs_; }
    int tab() const { return query_.tab; }
    void pick_tab(int tab);
    const std::string& typed() const { return typed_; }
    void search(const std::string& typed);
    ExeColumn column() const { return query_.column; }
    bool ascending() const { return query_.ascending; }
    void sort_by(ExeColumn column);

    size_t row_count() const;
    Row row(size_t at) const;
    int picked_row() const { return picked_row_; }
    void pick(int row);
    const Picked& picked() const { return picked_; }
    void open_material(size_t file);
    /// The shader the picked one is drawn with, listed under All if need be.
    void pick_partner();

    /// How the shaders look: the picked one, and the small ones of the list.
    ExeShaderPictures& pictures() { return *pictures_; }
    /// The shader in a row; -1 for a picture of the program.
    int shader_at(size_t row) const;
    /// Its row; -1 when it is not listed.
    int row_of(uint32_t shader) const;
    void save_picture(const std::filesystem::path& file);

    /// The name a file of the one picked gets: "pixel_3F2A91BC", "picture_1".
    std::string file_name() const;
    /// The one picked: a shader's code or text, or the picture.
    void save_picked(const std::filesystem::path& file, bool text);
    /// Every row on show into a folder of its own in @p folder: the files, then a picture of
    /// each shader beside its files.
    void save_all(const std::filesystem::path& folder);
    void stop_saving();
    /// "Save all 1,147..."; "" with nothing to save.
    std::string save_all_label() const;
    /// Says @p text on the status line until something else happens.
    void say(std::string text);

    std::string status() const;
    std::string empty_text() const;
    /// The program did not read: empty_text() says why.
    bool failed() const { return all_ && !all_->ok(); }
    bool reading() const { return reading_; }
    bool comparing() const { return comparing_; }
    bool saving() const { return saving_; }
    /// How far the work is, 0 to 1; below 0: not known.
    float progress() const;
    /// How long the last of each took, in milliseconds (the tour's log).
    struct Times {
        double read = 0, compare = 0;
    };
    const Times& times() const { return times_; }

private:
    struct Impl;
    void emit(unsigned changed);
    void read(std::filesystem::path program, bool keep);
    void compare();
    void compare_next();
    void list();
    void show_picked();
    void tell_materials();
    void timer();
    void pictures_saved();

    Host host_;
    std::shared_ptr<const extract::ExeShaders> all_;
    std::string program_;                               ///< its file name
    std::vector<std::vector<ExeMaterial>> materials_;   ///< by shader; empty while not known
    ExeQuery query_;
    std::string typed_, note_;
    std::vector<uint32_t> rows_;                        ///< shaders, or pictures on their tab
    std::vector<Tab> tabs_;
    int picked_row_ = -1;
    int64_t picked_at_ = -1;                            ///< the shader, or the picture
    Picked picked_;
    Times times_;
    uint64_t archive_ = 0;
    unsigned read_gen_ = 0, compare_gen_ = 0;
    size_t compared_ = 0, saved_ = 0, to_save_ = 0;
    size_t files_saved_ = 0, shaders_saved_ = 0;        ///< by the last save_all()
    std::filesystem::path save_folder_;
    double compare_started_ = 0;
    bool reading_ = false, comparing_ = false, saving_ = false, compared_all_ = false;
    std::unique_ptr<ExeShaderPictures> pictures_;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
