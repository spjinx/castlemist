/// @file
/// @brief The browser's list of materials and the page of one (castlemist/ui/shell_material_list.h).

#include "castlemist/ui/shell_material_list.h"

#include "detail/app_state.h"
#include "detail/entry_picture.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>

#include <nlohmann/json.hpp>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_material.h"

namespace castlemist::ui::shell {
namespace {

namespace ex = castlemist::extract;
using db::MaterialsAnswer;

enum JobKey : int { kLoadJob = 1, kPageJob, kPagePictures };   // the newest of a key counts
constexpr UINT_PTR kStepTimer = 1;
constexpr size_t kPicturesKept = 4000;                // about 25 MB
constexpr size_t kPicturesWanted = 80;                // more than any window shows at once
constexpr size_t kPicturesPerJob = 6;
constexpr size_t kNamesTried = 12;                    // models asked for a name, per row

std::string counted(size_t n, const char* one, const char* many) { return format_count(n) + " " + (n == 1 ? one : many); }

ImagePixels pixels_of(EntryPicture&& p) {
    if (p.picture.px.empty()) return {};
    return {p.picture.w, p.picture.h, std::make_shared<const std::vector<uint8_t>>(std::move(p.picture.px)), {}};
}

std::string token64_name(uint64_t token) {
    const std::string s = castlemist::model::detokenizeName64(token);
    if (!s.empty()) return s;
    char b[24];
    std::snprintf(b, sizeof b, "0x%llX", static_cast<unsigned long long>(token));
    return b;
}

std::string token32_name(uint32_t token) {
    const std::string s = castlemist::model::decodeToken23(token);
    if (!s.empty()) return s;
    char b[16];
    std::snprintf(b, sizeof b, "0x%08X", token);
    return b;
}

/// "Protean Coat  (+3)" is a model of four items. Beside the number of models that wear a
/// material the second number only confuses.
std::string first_name(const std::string& name) {
    const size_t at = name.rfind("  (+");
    return at == std::string::npos || name.back() != ')' ? name : name.substr(0, at);
}

/// The decompressed bytes of a file. Null: no such file.
std::shared_ptr<const std::vector<uint8_t>> file_bytes(Gw2Dat& dat, uint32_t file) {
    uint32_t base = 0, row = 0;
    if (!mft_row_of_file_id(dat, file, base, row)) return nullptr;
    const MftData& e = dat.mft_data_list[row];
    return std::make_shared<const std::vector<uint8_t>>(
        castlemist::cmp::decode_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0));
}

} // namespace

// ---------------------------------------------------------------- the rows --

void MaterialSet::add(const db::MaterialRow& row, const ex::ModelMaterial& material) {
    row_of.emplace(row.look, static_cast<uint32_t>(rows.size()));
    rows.push_back(row);
    for (const ex::ModelMaterialTexture& t : material.textures)
        if (t.file_id) textures_.push_back(t.file_id);
    textures_at_.push_back(static_cast<uint32_t>(textures_.size()));
}

void MaterialSet::set_models(const std::vector<std::pair<uint64_t, uint32_t>>& wearers) {
    models_at_.assign(rows.size() + 1, 0);
    for (const auto& [look, base] : wearers)
        if (const auto it = row_of.find(look); it != row_of.end()) ++models_at_[it->second + 1];
    for (size_t i = 1; i < models_at_.size(); ++i) models_at_[i] += models_at_[i - 1];
    models_.assign(models_at_.back(), 0);
    std::vector<uint32_t> next(models_at_.begin(), models_at_.end() - 1);
    for (const auto& [look, base] : wearers)
        if (const auto it = row_of.find(look); it != row_of.end()) models_[next[it->second]++] = base;
}

MaterialsAnswer load_material_set(MaterialSet& out) {
    out = {};
    ex::ModelMaterial m;
    MaterialsAnswer a = db::load_materials([&](const db::MaterialRow& row, std::span<const uint8_t> data) {
        ex::unpack_material(data, m);
        out.add(row, m);
    });
    if (a != MaterialsAnswer::Ok) return a;
    std::vector<std::pair<uint64_t, uint32_t>> wearers;
    a = db::load_material_wearers([&](uint64_t look, uint32_t base) { wearers.emplace_back(look, base); });
    if (a == MaterialsAnswer::Ok) out.set_models(wearers);
    return a;
}

std::vector<uint32_t> list_materials(const MaterialSet& set, const MaterialQuery& q) {
    std::vector<uint32_t> out;
    out.reserve(set.rows.size());
    const auto has_file = [&](uint32_t f) { return f && std::ranges::find(q.files, f) != q.files.end(); };
    const auto has_base = [&](uint32_t b) { return b && std::ranges::binary_search(q.bases, b); };
    for (uint32_t r = 0; r < set.rows.size(); ++r) {
        const db::MaterialRow& m = set.rows[r];
        if (q.shader_base && m.shader_base_id != q.shader_base) continue;
        if (q.searching && !has_file(m.shader_file_id) && !has_base(m.shader_base_id) &&
            !std::ranges::any_of(set.textures(r), has_file) && !std::ranges::any_of(set.models(r), has_base))
            continue;
        out.push_back(r);
    }
    const auto key = [&](uint32_t r) -> int64_t {
        const db::MaterialRow& m = set.rows[r];
        switch (q.column) {
        case MaterialColumn::Shader: return m.shader_file_id;
        case MaterialColumn::Textures: return m.texture_count;
        case MaterialColumn::Settings: return m.setting_count;
        case MaterialColumn::Models: break;
        }
        return m.model_count;
    };
    std::ranges::stable_sort(out, [&](uint32_t a, uint32_t b) { return q.ascending ? key(a) < key(b) : key(a) > key(b); });
    // The most worn ones are armor and bodies, whose textures the game fills in: rows without a picture.
    if (q.column == MaterialColumn::Models)
        std::ranges::stable_partition(out, [&](uint32_t r) { return set.rows[r].main_texture != 0; });
    return out;
}

// ------------------------------------------------------------ one material --

namespace {

/// A model's slot name goes on after the shader's: "diffuse_..." is put in "diffuse". The
/// "_" is an empty letter; what is before it is the role.
uint64_t role_token(uint64_t token) {
    for (int bit = 0; bit < 60; bit += 5)
        if (((token >> bit) & 0x1f) == 0) return token & ((uint64_t{1} << bit) - 1);
    return token;
}

} // namespace

std::vector<MaterialTextureLine> material_texture_lines(const ex::ModelMaterial& m, const ex::AmatView* shader) {
    std::vector<MaterialTextureLine> out;
    std::vector<bool> used(m.textures.size(), false);
    // The slot with this very name, else the next one of its role.
    const auto find = [&](uint64_t token) -> const ex::ModelMaterialTexture* {
        for (const bool whole : {true, false})
            for (size_t i = 0; i < m.textures.size(); ++i)
                if (!used[i] && (whole ? m.textures[i].token == token : role_token(m.textures[i].token) == role_token(token))) {
                    used[i] = true;
                    return &m.textures[i];
                }
        return nullptr;
    };
    // An empty record in the file is not the same as none: the game paints it (armor).
    const auto note = [](bool listed) { return listed ? "Filled in by the game" : "Not filled in"; };
    if (shader)
        for (const ex::AmatViewTextureSlot& s : shader->texture_slots) {
            MaterialTextureLine l;
            l.slot = s.name.empty() ? token64_name(s.token) : s.name;
            l.tip = s.tool_name;
            const ex::ModelMaterialTexture* t = find(s.token);
            if (t) l.file_id = t->file_id;
            if (!l.file_id) l.note = note(t != nullptr);
            out.push_back(std::move(l));
        }
    for (size_t i = 0; i < m.textures.size(); ++i) {
        if (used[i]) continue;
        MaterialTextureLine l;
        l.slot = token64_name(m.textures[i].token);
        l.file_id = m.textures[i].file_id;
        if (!l.file_id) l.note = note(true);
        out.push_back(std::move(l));
    }
    return out;
}

std::string material_value_label(const std::array<float, 4>& v) {
    const auto number = [](float f) {
        char b[32];
        std::snprintf(b, sizeof b, "%.4g", f == 0 ? 0.0 : static_cast<double>(f));   // never "-0"
        return std::string(b);
    };
    if (v[1] == 0 && v[2] == 0 && v[3] == 0) return number(v[0]);
    return number(v[0]) + ", " + number(v[1]) + ", " + number(v[2]) + ", " + number(v[3]);
}

std::vector<MaterialSettingLine> material_setting_lines(const ex::ModelMaterial& m, const ex::AmatView* shader) {
    std::vector<MaterialSettingLine> out;
    for (const ex::ModelMaterialSetting& s : m.settings) {
        MaterialSettingLine l;
        l.name = token32_name(s.token);
        l.value = material_value_label(s.value);
        if (shader)
            for (const ex::AmatViewToolConstant& k : shader->tool_constants) {
                if (k.token != s.token) continue;
                if (!k.name.empty()) l.name = k.name;
                l.start = material_value_label({k.value[0], k.value[1], k.value[2], k.value[3]});
                l.changed = l.start != l.value;
                break;
            }
        out.push_back(std::move(l));
    }
    return out;
}

MaterialsNotice materials_notice(MaterialsAnswer answer) {
    switch (answer) {
    case MaterialsAnswer::Ok: return {};
    case MaterialsAnswer::NoIndex:
        return {"Materials need an index", "Castlemist finds the materials on models while it makes the index.", true};
    case MaterialsAnswer::OldIndex:
        return {"Your index has no materials yet",
                "It was made by an older Castlemist. Update it to see this list. Everything else keeps working as it is.", true};
    case MaterialsAnswer::Changed: return {"The index changed", "Open it again to see the materials.", false};
    case MaterialsAnswer::Failed: break;
    }
    return {"The materials did not read", "Something went wrong while reading the index.", false};
}

// ----------------------------------------------------------------- the list --

struct MaterialList::Impl {
    std::unordered_map<uint32_t, ImagePixels> pictures;          // by texture file; invalid: it has none
    std::vector<std::pair<uint32_t, size_t>> wanted;             // (texture file, row), the newest last
    bool reading = false;
    uint64_t epoch = 0;
    unsigned picture_gen = 0;
    ToolWorker worker;   // last: gone first
};

MaterialList::Host MaterialList::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.name = [](uint32_t base, bool fetch) { return row_name(base, fetch); };
    h.search = [](std::string text, std::vector<uint32_t>& names, std::vector<uint32_t>& guesses) {
        return search_names(std::move(text), names, guesses);
    };
    h.names_epoch = [] { return names_epoch(); };
    h.base_of_file = [](uint32_t file) { return base_of_file_id(file); };
    h.files_of_base = [](uint32_t base) { return file_ids_of_base(base); };
    h.load = [](MaterialSet& out) { return load_material_set(out); };
    h.record = [](uint64_t look, MaterialsAnswer* why) { return db::material_record(look, why); };
    h.look_of = [](uint32_t model_base, uint32_t slot) {
        uint64_t found = 0;
        db::load_model_looks(model_base, [&](uint32_t s, uint64_t look) {
            if (s == slot) found = look;
        });
        return found;
    };
    h.tpl = [] { return castlemist::tpl::get_or_auto_load(); };
    return h;
}

MaterialList::MaterialList(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) {
        if (id == kStepTimer) step();
    };
}

MaterialList::~MaterialList() = default;

void MaterialList::wait_idle() { impl_->worker.wait_idle(); }
int MaterialList::pending() const { return impl_->worker.pending(); }

void MaterialList::show() {
    if (!set_ && !loading_) load();
}

void MaterialList::load() {
    loading_ = true;
    notice_ = {};
    emit(Status);
    impl_->worker.post(kLoadJob, "", [this, generation = ++load_gen_, read = host_.load](Gw2Dat*) -> ToolWorker::Done {
        auto set = std::make_shared<MaterialSet>();
        MaterialsAnswer a = MaterialsAnswer::Failed;
        try {
            a = read(*set);
        } catch (const std::exception&) {   // out of memory, most likely
        }
        return [this, generation, set, a] {
            if (generation != load_gen_) return;
            loading_ = false;
            notice_ = materials_notice(a);
            set_ = a == MaterialsAnswer::Ok ? set : nullptr;
            list();
        };
    });
}

void MaterialList::index_changed(bool on_show) {
    ++load_gen_;
    loading_ = false;
    set_.reset();
    notice_ = {};
    rows_.clear();
    emit(List | Status);
    if (on_show) load();
    if (page_.look) open(page_.look);
}

void MaterialList::close() {
    ++load_gen_, ++page_gen_, ++impl_->picture_gen;
    loading_ = searching_ = false;
    work_ = {};
    set_.reset();
    notice_ = {};
    rows_.clear();
    query_ = {};
    text_.clear();
    impl_->pictures.clear();
    impl_->wanted.clear();
    page_ = {};
    emit(List | Status | Page);
}

void MaterialList::names_changed() {
    if (page_.look && !page_.loading && page_.error.empty()) title_page();
    emit(Names);
}

void MaterialList::title_page() {
    std::vector<uint32_t> bases;
    for (const auto& m : page_.models) bases.push_back(m.base_id);
    const Named n = name_of(bases, true);
    page_.title = n.text.empty() ? "Material" : "Material on " + n.text;
    page_.guess = n.guess;
}

// The search is of ids, or of the names of the models that wear a material.
void MaterialList::list() {
    work_ = {};   // before what it writes to
    found_names_.clear();
    found_guesses_.clear();
    searching_ = false;
    query_.searching = !text_.empty();
    query_.files.clear();
    query_.bases.clear();
    if (set_ && !text_.empty()) {
        if (!is_id_query(text_)) {
            searching_ = true;
            impl_->epoch = host_.names_epoch();
            work_ = host_.search(text_, found_names_, found_guesses_);
            impl_->worker.set_timer(kStepTimer, 1);
            return emit(Status);
        }
        std::string digits;
        for (char ch : text_)
            if (ch != ' ') digits += ch;
        const unsigned long long v = std::strtoull(digits.c_str(), nullptr, 10);
        if (v && v <= 0xffffffffull) {
            // A file id or a base id: both, and every file id of the same file.
            const auto id = static_cast<uint32_t>(v);
            query_.files.push_back(id);
            query_.bases.push_back(id);
            if (const uint32_t base = host_.base_of_file(id)) {
                query_.bases.push_back(base);
                for (uint32_t f : host_.files_of_base(base)) query_.files.push_back(f);
            }
            std::ranges::sort(query_.bases);
        }
    }
    rows_ = set_ ? list_materials(*set_, query_) : std::vector<uint32_t>{};
    emit(List | Status);
}

void MaterialList::step() {
    if (!searching_) return;
    if (host_.names_epoch() != impl_->epoch) return list();   // what it reads was replaced: from the start
    try {
        if (work_.run_for(std::chrono::milliseconds(10))) return impl_->worker.set_timer(kStepTimer, 1);
    } catch (const std::exception&) {   // out of memory: what was found is listed
    }
    work_ = {};
    searching_ = false;
    query_.bases = std::move(found_names_);
    query_.bases.insert(query_.bases.end(), found_guesses_.begin(), found_guesses_.end());
    std::ranges::sort(query_.bases);
    found_names_.clear();
    found_guesses_.clear();
    rows_ = set_ ? list_materials(*set_, query_) : std::vector<uint32_t>{};
    emit(List | Status);
}

void MaterialList::search(const std::string& text) {
    std::string t = text;
    while (!t.empty() && t.front() == ' ') t.erase(t.begin());
    while (!t.empty() && t.back() == ' ') t.pop_back();
    if (t == text_) return;
    text_ = std::move(t);
    list();
}

void MaterialList::sort_by(MaterialColumn column) {
    query_.ascending = query_.column == column ? !query_.ascending : column == MaterialColumn::Shader;   // the most first
    query_.column = column;
    if (searching_) return emit(Status);   // the search lists them so when it ends
    rows_ = set_ ? list_materials(*set_, query_) : std::vector<uint32_t>{};
    emit(List | Status);
}

void MaterialList::only_shader(uint32_t shader_base) {
    if (query_.shader_base == shader_base) return;
    query_.shader_base = shader_base;
    list();
}

MaterialList::Named MaterialList::name_of(std::span<const uint32_t> models, bool fetch) const {
    Named best;
    for (size_t i = 0; i < models.size() && i < kNamesTried; ++i) {
        const RowName n = host_.name(models[i], fetch);
        if (n.text.empty() || n.folder) continue;
        if (!n.guess) return {first_name(n.text), false};
        if (best.text.empty()) best = {first_name(n.text), true};
    }
    if (best.text.empty() && !models.empty()) {
        const std::vector<uint32_t> files = host_.files_of_base(models.front());
        best.text = files.empty() ? "base " + std::to_string(models.front()) : "model " + std::to_string(files.front());
    }
    return best;
}

MaterialList::Row MaterialList::row(size_t at) {
    Row out;
    if (!set_ || at >= rows_.size()) return out;
    const uint32_t r = rows_[at];
    const db::MaterialRow& m = set_->rows[r];
    Named n = name_of(set_->models(r), true);
    if (n.text.starts_with("model ")) n.text[0] = 'M';
    out.name = std::move(n.text);
    out.guess = n.guess;
    if (m.model_count > 1) out.more = "+" + format_count(m.model_count - 1);
    out.shader = std::to_string(m.shader_file_id);
    out.textures = std::to_string(m.texture_count);
    out.settings = m.setting_count < 0 ? "?" : std::to_string(m.setting_count);
    out.models = format_count(m.model_count);
    if (m.main_texture) {
        const auto it = impl_->pictures.find(m.main_texture);
        if (it != impl_->pictures.end()) out.picture = it->second;
        else want_picture(m.main_texture, at);
    }
    return out;
}

uint64_t MaterialList::look_at(size_t at) const { return set_ && at < rows_.size() ? set_->rows[rows_[at]].look : 0; }

int MaterialList::row_of_look(uint64_t look) const {
    if (!set_) return -1;
    const auto it = set_->row_of.find(look);
    if (it == set_->row_of.end()) return -1;
    const auto at = std::ranges::find(rows_, it->second);
    return at == rows_.end() ? -1 : static_cast<int>(at - rows_.begin());
}

std::string MaterialList::status() const {
    if (loading_) return "Reading the materials...";
    if (!set_) return {};
    if (searching_) return "Searching...";
    if (rows_.size() == total()) return counted(total(), "material", "materials");
    return format_count(rows_.size()) + " of " + counted(total(), "material", "materials");
}

std::string MaterialList::shader_filter() const {
    if (!query_.shader_base) return {};
    const std::vector<uint32_t> files = host_.files_of_base(query_.shader_base);
    return "Shader " + std::to_string(files.empty() ? query_.shader_base : files.front());
}

std::string MaterialList::empty_text() const {
    if (loading_ || !set_) return {};
    if (searching_) return "Searching...";
    if (!text_.empty()) return "No material matches.";
    return query_.shader_base ? "No model has a material with this shader." : "This index has no materials.";
}

// ------------------------------------------------------------- the pictures --

void MaterialList::want_picture(uint32_t file, size_t row) {
    auto& w = impl_->wanted;
    std::erase_if(w, [&](const auto& x) { return x.first == file && x.second == row; });
    w.emplace_back(file, row);
    if (w.size() > kPicturesWanted) w.erase(w.begin());   // it scrolled past: its row asks again
    read_pictures();
}

void MaterialList::set_picture_sides(int row, int page) {
    if (std::exchange(row_side_, row) != row) {
        ++impl_->picture_gen;
        impl_->pictures.clear();
        impl_->wanted.clear();
    }
    if (std::exchange(page_side_, page) != page) read_page_pictures();
}

// The newest rows asked for first, a few at a time, so the rows on show come before those that
// were scrolled past.
void MaterialList::read_pictures() {
    if (impl_->reading || impl_->wanted.empty()) return;
    std::vector<uint32_t> files;
    for (size_t i = impl_->wanted.size(); i-- > 0 && files.size() < kPicturesPerJob;)
        if (std::ranges::find(files, impl_->wanted[i].first) == files.end()) files.push_back(impl_->wanted[i].first);
    impl_->reading = true;
    impl_->worker.post(0, host_.dat_path(), [this, files, side = row_side_, generation = impl_->picture_gen](Gw2Dat* dat) -> ToolWorker::Done {
        auto got = std::make_shared<std::vector<std::pair<uint32_t, ImagePixels>>>();
        for (uint32_t f : files) {
            ImagePixels p;
            try {
                if (dat) p = pixels_of(draw_file_picture(*dat, f, false, side));
            } catch (const std::exception&) {   // its row stays without one
            }
            got->emplace_back(f, std::move(p));
        }
        return [this, got, generation] {
            impl_->reading = false;
            if (generation == impl_->picture_gen) {
                if (impl_->pictures.size() > kPicturesKept) impl_->pictures.clear();
                std::vector<size_t> rows;
                for (auto& [f, p] : *got) {
                    std::erase_if(impl_->wanted, [&, file = f](const auto& x) {
                        if (x.first == file) rows.push_back(x.second);
                        return x.first == file;
                    });
                    impl_->pictures[f] = std::move(p);
                }
                for (size_t r : rows)
                    if (on_row && r < rows_.size()) on_row(r);
            }
            read_pictures();
        };
    });
}

// ----------------------------------------------------------------- the page --

std::string MaterialList::model_label(uint32_t base, uint32_t file) const {
    const std::string id = file ? "Model " + std::to_string(file) : "Base " + std::to_string(base);
    const RowName n = host_.name(base, true);
    return n.text.empty() || n.folder ? id : (n.guess ? "~ " : "") + n.text + "  (" + id + ")";
}

void MaterialList::open(uint64_t look) {
    if (!look) return;
    read_page([look] { return look; });
}

void MaterialList::open_slot(uint32_t model_base, uint32_t slot) {
    read_page([find = host_.look_of, model_base, slot] { return find(model_base, slot); });
}

void MaterialList::close_page() {
    if (!page_.look && !page_.loading && page_.error.empty()) return;
    ++page_gen_;
    page_ = {};
    emit(Page);
}

void MaterialList::read_page(std::function<uint64_t()> find) {
    const unsigned generation = ++page_gen_;
    page_ = {};
    page_.loading = true;
    emit(Page);
    impl_->worker.post(kPageJob, host_.dat_path(), [this, generation, find = std::move(find), record = host_.record,
                                                    tpl = host_.tpl](Gw2Dat* dat) -> ToolWorker::Done {
        auto page = std::make_shared<PageData>();
        try {
            page->look = find();
            MaterialsAnswer why = db::materials_state();
            std::optional<db::MaterialRecord> r;
            if (page->look) r = record(page->look, &why);
            if (r) {
                fill_page(*page, *r, dat, tpl ? tpl() : nullptr);
            } else {
                const MaterialsNotice n = materials_notice(why);
                page->error = n.title.empty() ? "The index does not have this material." : n.title + ". " + n.text;
            }
        } catch (const std::exception& e) {
            page->error = e.what();
        }
        return [this, generation, page] {
            if (generation != page_gen_) return;
            page_ = std::move(*page);
            title_page();
            page_.line = "Worn by " + counted(page_.models.size(), "model", "models");
            page_.pictures.resize(page_.textures.size());
            emit(Page | PagePictures);
            read_page_pictures();
        };
    });
}

void MaterialList::fill_page(PageData& page, const db::MaterialRecord& r, Gw2Dat* dat,
                             const std::shared_ptr<const nlohmann::json>& tpl) {
    ex::ModelMaterial m;
    m.shader_file_id = page.shader_file = r.row.shader_file_id;
    page.shader_base = r.row.shader_base_id;
    ex::unpack_material(r.data, m);
    ex::AmatView shader;
    if (dat) page.shader_bytes = file_bytes(*dat, page.shader_file);
    if (page.shader_bytes && tpl) shader = ex::read_material(*page.shader_bytes, *tpl);
    const bool read = page.shader_bytes && tpl && shader.ok();
    page.shader_line = read ? material_summary(shader)
                            : page.shader_bytes || !dat ? "Its file could not be read." : "It is not in your Gw2.dat.";
    page.textures = material_texture_lines(m, read ? &shader : nullptr);
    page.settings = material_setting_lines(m, read ? &shader : nullptr);
    page.has_starts = std::ranges::any_of(page.settings, [](const MaterialSettingLine& s) { return !s.start.empty(); });
    if (!m.settings_read) page.settings_note = "Its settings could not be read.";
    else if (m.settings.empty()) page.settings_note = "None: it uses the shader as it is.";
    page.models = r.models;
}

void MaterialList::read_page_pictures() {
    std::vector<uint32_t> files;
    for (const MaterialTextureLine& l : page_.textures) files.push_back(l.file_id);
    if (files.empty()) return;
    impl_->worker.post(kPagePictures, host_.dat_path(), [this, generation = page_gen_, side = page_side_, files](Gw2Dat* dat) -> ToolWorker::Done {
        auto got = std::make_shared<std::vector<ImagePixels>>(files.size());
        for (size_t i = 0; i < files.size(); ++i) {
            try {
                if (dat && files[i]) (*got)[i] = pixels_of(draw_file_picture(*dat, files[i], false, side));
            } catch (const std::exception&) {   // the slot stays without one
            }
        }
        return [this, generation, got] {
            if (generation != page_gen_) return;
            page_.pictures = std::move(*got);
            emit(PagePictures);
        };
    });
}

} // namespace castlemist::ui::shell
