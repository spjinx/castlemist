/// @file
/// @brief The browser's list of materials and the page of one of them, below the Slint surface.
/// @ingroup ui
///
/// A material is a record in a model file: it names one shader (an AMAT file) and fills in
/// its textures and settings (castlemist/extract/model_materials.h). The index keeps each
/// different one once (castlemist::db, materials and model_looks), so a row here is one
/// material however many models wear it.
///
/// UI thread throughout, except what Host says a worker calls. The index and the archive are
/// read on a worker of its own (detail/tool_worker.h).

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/db/index_db.h"
#include "castlemist/extract/material_view.h"
#include "castlemist/extract/model_materials.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_image.h"
#include "castlemist/ui/sliced.h"

struct Gw2Dat;

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- the rows --

/// Every different material of the index, with the models and textures of each.
struct MaterialSet {
    std::vector<db::MaterialRow> rows;   ///< the most worn first
    std::unordered_map<uint64_t, uint32_t> row_of;
    /// The models that wear row r (base ids), and the texture files it names.
    std::span<const uint32_t> models(size_t r) const { return part(models_, models_at_, r); }
    std::span<const uint32_t> textures(size_t r) const { return part(textures_, textures_at_, r); }

    void add(const db::MaterialRow& row, const extract::ModelMaterial& material);
    /// After the last row: (look, model base id), sorted by look.
    void set_models(const std::vector<std::pair<uint64_t, uint32_t>>& wearers);

private:
    static std::span<const uint32_t> part(const std::vector<uint32_t>& v, const std::vector<uint32_t>& at, size_t r) {
        if (r + 1 >= at.size()) return {};
        return std::span(v).subspan(at[r], at[r + 1] - at[r]);
    }
    std::vector<uint32_t> models_, textures_;
    std::vector<uint32_t> models_at_, textures_at_{0};
};
/// Fills @p out from the open index. Call on a worker.
db::MaterialsAnswer load_material_set(MaterialSet& out);

enum class MaterialColumn : int { Shader = 1, Textures = 2, Settings = 3, Models = 4 };

struct MaterialQuery {
    uint32_t shader_base = 0;         ///< only the materials of this shader; 0: of any
    bool searching = false;           ///< only what the next two find
    std::vector<uint32_t> files;      ///< a shader or a texture with one of these file ids
    std::vector<uint32_t> bases;      ///< a shader or a model with one of these base ids, sorted
    MaterialColumn column = MaterialColumn::Models;
    bool ascending = false;
};
/// The rows of @p set that @p query keeps, in its order. Rows that tie stay as they are in the set.
/// By MaterialColumn::Models those with a picture (a main texture) come before those without.
std::vector<uint32_t> list_materials(const MaterialSet& set, const MaterialQuery& query);

// ------------------------------------------------------------ one material --

/// A texture slot of a material: what the shader calls it, and the file put in it.
struct MaterialTextureLine {
    std::string slot;        ///< "diffuse"
    std::string tip;         ///< the slot's name in ArenaNet's tool, when the file has it
    uint32_t file_id = 0;    ///< 0: no file
    std::string note;        ///< what stands in place of a file
};
/// The slots of @p shader in its order, then what @p m fills in that the shader does not ask
/// for. @p shader null: the material's own list.
std::vector<MaterialTextureLine> material_texture_lines(const extract::ModelMaterial& m, const extract::AmatView* shader);

/// A setting of a material beside the value its shader starts with.
struct MaterialSettingLine {
    std::string name, value;
    std::string start;       ///< "" when the shader file has none
    bool changed = false;    ///< it has one, and it is another
};
std::vector<MaterialSettingLine> material_setting_lines(const extract::ModelMaterial& m, const extract::AmatView* shader);
/// "0.5, 1, 0, 0"; one number when the other three are 0.
std::string material_value_label(const std::array<float, 4>& v);

/// Why there is no list, in plain words, and whether updating the index helps.
struct MaterialsNotice {
    std::string title, text;
    bool update = false;
};
MaterialsNotice materials_notice(db::MaterialsAnswer answer);

// ----------------------------------------------------------------- the list --

class MaterialList {
public:
    /// What an on_change tells the shell to read again.
    enum Changed : unsigned { List = 1, Status = 2, Page = 4, PagePictures = 8, Names = 16 };

    /// What the list asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;                       ///< "" when no archive is open
        std::function<RowName(uint32_t base, bool fetch)> name;
        std::function<Sliced(std::string text, std::vector<uint32_t>& names, std::vector<uint32_t>& guesses)> search;
        std::function<uint64_t()> names_epoch;                       ///< moves when what search() reads does
        std::function<uint32_t(uint32_t file)> base_of_file;         ///< 0: no such file
        std::function<std::vector<uint32_t>(uint32_t base)> files_of_base;
        // On the worker:
        std::function<db::MaterialsAnswer(MaterialSet&)> load;
        std::function<std::optional<db::MaterialRecord>(uint64_t look, db::MaterialsAnswer* why)> record;
        std::function<uint64_t(uint32_t model_base, uint32_t slot)> look_of;   ///< 0: none
        std::function<std::shared_ptr<const nlohmann::json>()> tpl;
    };
    static Host app_host();

    struct Row {
        std::string name;          ///< the best known model that wears it
        bool guess = false;
        std::string more;          ///< "+12": how many others
        std::string shader, textures, settings, models;
        ImagePixels picture;       ///< its main texture; not valid until read, or when it has none
    };

    /// A material on its page.
    struct PageData {
        uint64_t look = 0;
        bool loading = false;
        std::string error;
        std::string title;         ///< "Material on Skullpile"
        bool guess = false;
        std::string line;          ///< "Worn by 12 models"
        uint32_t shader_file = 0, shader_base = 0;
        std::string shader_line;   ///< "4 techniques · 169 programs · 8 samplers"
        std::vector<MaterialTextureLine> textures;
        std::vector<ImagePixels> pictures;   ///< of the textures, as they are read
        std::string settings_note;           ///< in place of settings, or beside them
        std::vector<MaterialSettingLine> settings;
        bool has_starts = false;             ///< the shader file has start values for some
        std::vector<db::MaterialRecord::Wearer> models;
        std::shared_ptr<const std::vector<uint8_t>> shader_bytes;   ///< the shader file, for the picture
    };

    explicit MaterialList(Host host);
    ~MaterialList();
    MaterialList(const MaterialList&) = delete;
    MaterialList& operator=(const MaterialList&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(size_t row)> on_row;      ///< its picture came

    /// The branch is on show: reads the list unless it has it.
    void show();
    bool loading() const { return loading_; }
    bool ready() const { return set_ != nullptr; }
    /// The index changed, or another archive was opened: what is on show is read again.
    void index_changed(bool on_show);
    void close();                                ///< the archive went: lets go of everything
    /// Names came: on_change(Names), for the rows on show to ask again.
    void names_changed();

    void search(const std::string& text);
    void sort_by(MaterialColumn column);
    /// Only the materials of this shader file; 0: every one.
    void only_shader(uint32_t shader_base);
    const MaterialQuery& query() const { return query_; }

    size_t count() const { return rows_.size(); }
    size_t total() const { return set_ ? set_->rows.size() : 0; }
    Row row(size_t at);
    uint64_t look_at(size_t at) const;
    int row_of_look(uint64_t look) const;        ///< -1: not in the list as it is
    std::string status() const;                  ///< "92,127 materials", "37 of 92,127 materials"
    std::string shader_filter() const;           ///< "Shader 12345", "" without the filter
    std::string empty_text() const;
    const MaterialsNotice& notice() const { return notice_; }

    /// Opens a material's page. on_change(Page) follows, twice: loading, then read.
    void open(uint64_t look);
    /// The one in @p slot of a model (GameMaterial::index).
    void open_slot(uint32_t model_base, uint32_t slot);
    void close_page();
    const PageData& page() const { return page_; }
    /// "Model 12345", or its name with it.
    std::string model_label(uint32_t base, uint32_t file) const;

    /// Waits for the worker, for the tests; results still come through the message loop.
    void wait_idle();
    /// How large the pictures of the rows and of the page are read, at most (picture_side.h); others than before are
    /// read again. The caller asks for the rows on show again.
    void set_picture_sides(int row, int page);
    int pending() const;

private:
    struct Impl;
    struct Named {
        std::string text;
        bool guess = false;
    };
    void load();
    void list();
    void step();
    int row_side_ = 40, page_side_ = 56;   ///< of the pictures, pixels
    void want_picture(uint32_t file, size_t row);
    void read_pictures();
    void read_page(std::function<uint64_t()> find);
    void read_page_pictures();
    void title_page();
    static void fill_page(PageData& page, const db::MaterialRecord& r, Gw2Dat* dat,   // worker
                          const std::shared_ptr<const nlohmann::json>& tpl);
    Named name_of(std::span<const uint32_t> models, bool fetch) const;
    void emit(unsigned c) {
        if (on_change) on_change(c);
    }

    Host host_;
    std::unique_ptr<Impl> impl_;
    std::shared_ptr<const MaterialSet> set_;
    std::vector<uint32_t> rows_;
    MaterialQuery query_;
    std::string text_;
    Sliced work_;                      ///< a search by name, in slices
    std::vector<uint32_t> found_names_, found_guesses_;
    MaterialsNotice notice_;
    bool loading_ = false, searching_ = false;
    unsigned load_gen_ = 0, page_gen_ = 0;
    PageData page_;
};

} // namespace castlemist::ui::shell
