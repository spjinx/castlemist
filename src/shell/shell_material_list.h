/// @file
/// @brief The materials on models in the main window (ui/materials_browser.slint): the list the
///        tree's "Materials" branch shows in place of the files, and the page of one material,
///        which covers the preview.
///
/// Over castlemist/ui/shell_material_list.h. The picture on the page is the shader viewer's
/// (castlemist/ui/shell_material.h, MaterialSession), in this material's own textures.
/// UI thread throughout.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (MaterialsView and its structs)

#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_material.h"
#include "castlemist/ui/shell_material_list.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;

class MaterialBrowser {
public:
    explicit MaterialBrowser(App& app);
    ~MaterialBrowser();

    /// The branch the tree shows now, and what the search box holds.
    void branch(cm::NodeSpecial special);
    bool listing() const { return special_ == cm::NodeSpecial::Materials; }
    void search(const std::string& text);
    /// "92,127 materials"
    std::string status() const { return list_.status(); }

    void close_page();
    void index_changed();
    /// An index update started or ended.
    void index_build_changed();
    void archive_closed();   ///< the entry on show went with its archive
    void names_changed();
    void apply_palette();
    void rescaled();   ///< the window went to a screen of another scale: the pictures are read again
    /// Another entry is on its way: the page gives it its place.
    void entry_opened(uint32_t base);
    /// The entry under the page was asked for: it is on show already, Back returns to the page.
    void show_covered();
    void shutdown();

    /// Opens the page of the material in @p slot of a model, or lists a shader's materials.
    void open_slot(uint32_t model_base, uint32_t slot);
    void show_shader(uint32_t shader_base);

    bool page_on() const { return page_on_; }
    /// Back: from the page to what it covers, or from an entry the page led to back to the page.
    bool can_back() const;
    bool back();

    // ---- for the tour ----
    cm::MaterialList& list() { return list_; }
    void open_row(int row);
    void set_shape(cm::MaterialShape shape);
    bool settled() const;

private:
    class Rows;
    void wire();
    void changed(unsigned c);
    void show_list();
    void show_page();
    void show_picture();
    void go(uint32_t base);   ///< a link of the page

    App& app_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::shared_ptr<Rows> rows_;
    cm::NodeSpecial special_ = cm::NodeSpecial::None;
    bool page_on_ = false;
    uint64_t pictured_ = 0;                          ///< the material the session draws
    uint64_t return_to_ = 0;                         ///< Back opens this page over the entry on its way
    /// An entry a page led to, and that page.
    struct Left {
        uint32_t base = 0;
        uint64_t look = 0;
        bool covered = false;   ///< it was under the page all the time
    };
    void leave(uint32_t base, bool covered);
    std::vector<Left> left_;
    std::shared_ptr<const std::vector<uint8_t>> picture_seen_;
    slint::Timer rest_;
    std::unique_ptr<cm::MaterialSession> session_;
    cm::MaterialList list_;                          // last: its results use the rest
};

} // namespace castlemist::shell
