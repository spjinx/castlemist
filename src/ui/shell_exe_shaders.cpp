/// @file
/// @brief Tools > Shaders in the game program (castlemist/ui/shell_exe_shaders.h): the window's model.

#include "castlemist/ui/shell_exe_shaders.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <exception>
#include <utility>

#include "castlemist/core/text.h"
#include "castlemist/core/write_atomic.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_web.h"

namespace castlemist::ui::shell {
namespace {

using extract::ExeShader;
using extract::ExeShaderKind;
using extract::ExeShaders;

constexpr UINT_PTR kWatchTimer = 1;
constexpr UINT kWatchMs = 500;
constexpr size_t kFilesAtOnce = 32;
constexpr int kCompareJob = 1;

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string counted(size_t n, const char* one, const char* many) { return format_count(n) + " " + (n == 1 ? one : many); }

std::string kind_word(ExeShaderKind k) {
    return k == ExeShaderKind::Vertex ? "Vertex" : k == ExeShaderKind::Pixel ? "Pixel" : "Compute";
}

std::string all_names(const ExeShader& s) {
    std::string out;
    for (bool textures : {false, true})
        for (const std::string& n : extract::exe_shader_names(s, textures)) out += (out.empty() ? "" : ", ") + n;
    return out;
}

bool less_without_case(const std::string& a, const std::string& b) {
    return std::ranges::lexicographical_compare(a, b, [](unsigned char x, unsigned char y) { return std::tolower(x) < std::tolower(y); });
}

} // namespace

std::vector<uint32_t> list_exe_shaders(const ExeShaders& all, const std::vector<std::vector<ExeMaterial>>& materials, const ExeQuery& q) {
    std::vector<uint32_t> rows;
    if (q.tab == kExePictures) return rows;
    for (uint32_t i = 0; i < all.shaders.size(); ++i)
        if ((q.tab == kExeAll || q.tab == static_cast<int>(all.shaders[i].kind)) && extract::exe_shader_has(all.shaders[i], q.words)) rows.push_back(i);

    const auto by_number = [&](auto&& value) {
        std::ranges::stable_sort(rows, [&](uint32_t a, uint32_t b) { return q.ascending ? value(a) < value(b) : value(a) > value(b); });
    };
    const auto by_text = [&](auto&& value) {
        std::vector<std::pair<std::string, uint32_t>> keys;
        for (uint32_t r : rows) keys.emplace_back(value(all.shaders[r]), r);
        std::ranges::stable_sort(keys, [&](const auto& a, const auto& b) {
            if (a.first.empty() != b.first.empty()) return b.first.empty();   // those without come last
            return q.ascending ? less_without_case(a.first, b.first) : less_without_case(b.first, a.first);
        });
        for (size_t i = 0; i < rows.size(); ++i) rows[i] = keys[i].second;
    };
    switch (q.column) {
        case ExeColumn::Kind: by_number([&](uint32_t r) { return static_cast<int>(all.shaders[r].kind); }); break;
        case ExeColumn::Id: by_text([](const ExeShader& s) { return s.id; }); break;
        case ExeColumn::Use: by_text([](const ExeShader& s) { return extract::exe_shader_use(s); }); break;
        case ExeColumn::Names: by_text(all_names); break;
        case ExeColumn::Size: by_number([&](uint32_t r) { return all.shaders[r].code().size(); }); break;
        case ExeColumn::Times: by_number([&](uint32_t r) { return all.shaders[r].places.size(); }); break;
        case ExeColumn::Materials: by_number([&](uint32_t r) { return r < materials.size() ? materials[r].size() : size_t(0); }); break;
    }
    return rows;
}

struct ExeShaderTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>> stop_save = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<size_t>> saved = std::make_shared<std::atomic<size_t>>(0);
    std::shared_ptr<const extract::ExeShaderMatcher> matcher;   ///< of all_, which it points to
    std::vector<uint32_t> files;                                ///< the shader files to look at
    std::vector<std::vector<ExeMaterial>> found;                ///< what they gave so far
    ToolWorker worker;
    ~Impl() { *stop = *stop_save = true; }
};

ExeShaderTool::Host ExeShaderTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.program = []() -> std::filesystem::path {
        if (g_app && g_app->dat_loaded)
            if (auto p = extract::game_program_beside(core::from_ansi(g_app->data_gw2.file_info.file_path)); !p.empty()) return p;
        std::error_code ec;
        const std::filesystem::path kept = read_ui_pref_string(L"GameProgram");
        return !kept.empty() && std::filesystem::is_regular_file(kept, ec) ? kept : std::filesystem::path();
    };
    h.keep_program = [](const std::filesystem::path& p) { write_ui_pref_string(L"GameProgram", p.wstring()); };
    h.packfile = [] { return castlemist::tpl::get_or_auto_load(); };
    h.paint = ExeShaderPictures::painter();
    return h;
}

ExeShaderTool::ExeShaderTool(Host host) : host_(std::move(host)), pictures_(std::make_unique<ExeShaderPictures>(host_.paint)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR) { timer(); };
    pictures_->on_saving = [this] { pictures_saved(); };
}

ExeShaderTool::~ExeShaderTool() = default;

void ExeShaderTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

// -------------------------------------------------------------- the program --

void ExeShaderTool::start() { read(host_.program(), false); }
void ExeShaderTool::choose(const std::filesystem::path& program) { read(program, true); }

void ExeShaderTool::read(std::filesystem::path program, bool keep) {
    if (saving_) stop_saving();
    reading_ = true;
    note_.clear();
    archive_ = host_.archive();
    emit(Rows | Status);
    impl_->worker.run([this, program = std::move(program), keep, generation = ++read_gen_, packfile = host_.packfile,
                       dat = !host_.dat_path().empty()]() -> ToolWorker::Done {
        const double t = now_ms();
        auto all = std::make_shared<ExeShaders>();
        if (program.empty()) {
            all->error = dat ? "Gw2-64.exe is not beside the open Gw2.dat. Choose it to see its shaders."
                             : "Choose the game's program file, Gw2-64.exe, to see its shaders.";
        } else {
            try {
                const auto tpl = packfile ? packfile() : nullptr;
                *all = extract::read_exe_shaders(program, tpl.get());
            } catch (const std::exception&) {   // no memory for it
                all->error = "This file could not be read.";
            }
        }
        auto matcher = std::make_shared<extract::ExeShaderMatcher>(*all);
        return [this, all, matcher, keep, program, generation, ms = now_ms() - t] {
            if (generation != read_gen_) return;
            reading_ = false;
            times_.read = ms;
            const std::string was = picked_.is_picture || picked_at_ < 0 || !all_ ? "" : all_->shaders[static_cast<size_t>(picked_at_)].id;
            all_ = all;
            impl_->matcher = matcher;
            pictures_->set_shaders(all->ok() ? all : nullptr);
            program_ = wide_to_utf8(program.filename().wstring());
            materials_.clear();
            compared_all_ = false;   // before show_picked(): there are no answers for it now
            picked_at_ = -1;
            for (size_t i = 0; i < all->shaders.size() && !was.empty(); ++i)
                if (all->shaders[i].id == was) picked_at_ = static_cast<int64_t>(i);
            if (keep && all->ok() && host_.keep_program) host_.keep_program(program);
            list();
            show_picked();
            compare();
            emit(Rows | Status | Top);
        };
    });
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

// Another archive was opened, or the list of its files is ready now.
void ExeShaderTool::timer() {
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (reading_ || saving_) {
        if (saving_ && saved_ != impl_->saved->load()) {
            saved_ = impl_->saved->load();
            emit(Status);
        }
        return;
    }
    if (host_.archive() != archive_) return start();
    if (all_ && all_->ok() && !comparing_ && !compared_all_) compare();
}

// ------------------------------------------------- the archive's shader files --

void ExeShaderTool::compare() {
    ++compare_gen_;
    comparing_ = compared_all_ = false;
    if (!all_ || !all_->ok() || !host_.materials) return;
    auto files = host_.materials();
    if (!files) return;   // the timer asks again
    impl_->files = std::move(*files);
    impl_->found.assign(all_->shaders.size(), {});
    compared_ = 0;
    comparing_ = true;
    compare_started_ = now_ms();
    compare_next();
    emit(Status);
}

// A few files at a time, so that the rest of the window's work comes in between.
void ExeShaderTool::compare_next() {
    const size_t from = compared_, to = std::min(from + kFilesAtOnce, impl_->files.size());
    std::vector<uint32_t> files(impl_->files.begin() + static_cast<std::ptrdiff_t>(from), impl_->files.begin() + static_cast<std::ptrdiff_t>(to));
    impl_->worker.post(kCompareJob, host_.dat_path(), [this, files = std::move(files), all = all_, matcher = impl_->matcher, stop = impl_->stop,
                                                       generation = compare_gen_, to](Gw2Dat* dat) -> ToolWorker::Done {
        auto hits = std::make_shared<std::vector<std::pair<uint32_t, ExeMaterial>>>();
        for (const uint32_t base : files) {
            uint32_t row = 0;
            if (*stop || !dat) break;
            if (!mft_row_of_base_id(*dat, base, row)) continue;
            try {
                for (const auto& h : matcher->find(read_entry(dat->file_info.file_path, dat->mft_data_list[row])))
                    hits->push_back({h.shader, {base, h.number}});
            } catch (const std::exception&) {   // a damaged file has no shaders to compare
            }
        }
        return [this, hits, generation, to] {
            if (generation != compare_gen_) return;
            for (const auto& [shader, file] : *hits) impl_->found[shader].push_back(file);
            compared_ = to;
            if (compared_ < impl_->files.size()) {
                compare_next();
                return emit(Status);
            }
            comparing_ = false;
            compared_all_ = true;
            times_.compare = now_ms() - compare_started_;
            materials_ = std::move(impl_->found);
            if (query_.column == ExeColumn::Materials) list();
            tell_materials();
            emit(Rows | Detail | Status);
        };
    });
}

// ----------------------------------------------------------------- the list --

void ExeShaderTool::list() {
    rows_.clear();
    tabs_.clear();
    if (!all_) return;
    ExeQuery q = query_;
    q.column = ExeColumn::Kind;
    for (const auto& [id, label] : {std::pair(kExeAll, "All shaders"), std::pair(0, "Vertex"), std::pair(1, "Pixel"), std::pair(2, "Compute")}) {
        q.tab = id;
        tabs_.push_back({id, label, list_exe_shaders(*all_, materials_, q).size()});
    }
    if (!all_->pictures.empty()) tabs_.push_back({kExePictures, "Pictures", all_->pictures.size()});
    else if (query_.tab == kExePictures) query_.tab = kExeAll;
    if (query_.tab == kExePictures)
        for (uint32_t i = 0; i < all_->pictures.size(); ++i) rows_.push_back(i);
    else rows_ = list_exe_shaders(*all_, materials_, query_);
    if (query_.tab != kExePictures) pictures_->set_order(rows_);

    picked_row_ = -1;
    if (picked_.is_picture == (query_.tab == kExePictures))
        for (size_t i = 0; i < rows_.size() && picked_at_ >= 0; ++i)
            if (rows_[i] == picked_at_) picked_row_ = static_cast<int>(i);
}

void ExeShaderTool::pick_tab(int tab) {
    if (tab == query_.tab) return;
    query_.tab = tab;
    note_.clear();
    list();
    emit(Rows | Status | Top);
}

void ExeShaderTool::search(const std::string& typed) {
    typed_ = typed;
    query_.words = extract::exe_shader_words(typed);
    note_.clear();
    list();
    emit(Rows | Status | Top);
}

void ExeShaderTool::sort_by(ExeColumn column) {
    // Numbers start with the largest, texts with A.
    const bool number = column == ExeColumn::Size || column == ExeColumn::Times || column == ExeColumn::Materials;
    query_.ascending = column == query_.column ? !query_.ascending : !number;
    query_.column = column;
    list();
    emit(Rows | Top);
}

size_t ExeShaderTool::row_count() const { return rows_.size(); }

ExeShaderTool::Row ExeShaderTool::row(size_t at) const {
    Row r;
    if (at >= rows_.size()) return r;
    if (query_.tab == kExePictures) {
        const extract::ExePicture& p = all_->pictures[rows_[at]];
        r.kind = "Picture";
        r.tone = kTextures;
        r.id = std::to_string(rows_[at] + 1);
        r.names = std::to_string(p.width) + " x " + std::to_string(p.height);
        r.size = format_size(p.png.size());
        r.times = "1";
        return r;
    }
    const ExeShader& s = all_->shaders[rows_[at]];
    r.kind = kind_word(s.kind);
    r.tone = s.kind == ExeShaderKind::Vertex ? kModels : s.kind == ExeShaderKind::Pixel ? kTextures : kAudio;
    r.id = s.id;
    r.use = extract::exe_shader_use(s);
    r.names = all_names(s);
    r.size = format_size(s.code().size());
    r.times = format_count(s.places.size());
    if (rows_[at] < materials_.size() && !materials_[rows_[at]].empty()) r.materials = format_count(materials_[rows_[at]].size());
    return r;
}

// ----------------------------------------------------------- the one picked --

void ExeShaderTool::pick(int row) {
    picked_row_ = row >= 0 && static_cast<size_t>(row) < rows_.size() ? row : -1;
    picked_at_ = picked_row_ < 0 ? -1 : static_cast<int64_t>(rows_[static_cast<size_t>(picked_row_)]);
    picked_.is_picture = query_.tab == kExePictures;
    note_.clear();
    show_picked();
    emit(Detail | Status);
}

void ExeShaderTool::show_picked() {
    const bool is_picture = picked_.is_picture;
    picked_ = {};
    pictures_->show(is_picture ? -1 : static_cast<int>(picked_at_));
    if (picked_at_ < 0 || !all_) return;
    const size_t at = static_cast<size_t>(picked_at_);
    picked_.any = true;
    picked_.is_picture = is_picture;
    if (is_picture) {
        const extract::ExePicture& p = all_->pictures[at];
        picked_.title = "Picture " + std::to_string(at + 1);
        picked_.facts = "PNG, " + std::to_string(p.width) + " x " + std::to_string(p.height) + ", " + format_size(p.png.size());
        std::string why;
        if (!web_decode_image(p.png.data(), p.png.size(), picked_.picture, why)) picked_.places = "This picture could not be drawn: " + why;
        return;
    }
    const ExeShader& s = all_->shaders[at];
    picked_.shader = static_cast<int>(at);
    picked_.title = kind_word(s.kind) + " shader " + s.id;
    picked_.facts = s.view.profile;
    if (s.view.instructions >= 0) picked_.facts += (picked_.facts.empty() ? "" : ", ") + counted(static_cast<size_t>(s.view.instructions), "instruction", "instructions");
    picked_.facts += (picked_.facts.empty() ? "" : ", ") + format_size(s.code().size());
    if (const std::string use = extract::exe_shader_use(s); !use.empty()) picked_.use = "Likely use: " + use;
    const bool own = !s.uses.empty();
    for (const extract::ShaderUse& u : own ? s.uses : s.pass_uses) {
        constexpr size_t shown = 3;
        picked_.why += (picked_.why.empty() ? own ? "From its names: " : "From the names in the game's own shader files: " : ". ") + u.label + ": ";
        for (size_t i = 0; i < u.names.size() && i < shown; ++i) picked_.why += (i ? ", " : "") + u.names[i];
        if (u.names.size() > shown) picked_.why += " and " + std::to_string(u.names.size() - shown) + " more";
    }
    if (!picked_.why.empty()) picked_.why += ".";
    if (const std::string passes = extract::exe_pass_names(s, 8); !passes.empty()) picked_.passes = "Passes in the game's own shader files: " + passes + ".";
    const size_t n = s.places.size(), in = s.in_materials;
    picked_.places = (n == 1 ? "Once" : format_count(n) + " times") + std::string(" in the program");
    if (in == n) picked_.places += n == 1 ? ", in one of its built-in shader files." : ", all in its built-in shader files.";
    else picked_.places += in ? ", " + format_count(in) + " of them in its built-in shader files." : ".";
    tell_materials();
}

void ExeShaderTool::tell_materials() {
    picked_.files.clear();
    picked_.materials.clear();
    if (picked_.shader < 0) return;
    if (!compared_all_) return;   // status() says that they are being looked at
    const auto& files = materials_[static_cast<size_t>(picked_.shader)];
    if (files.empty()) {
        picked_.materials = "No shader file in your Gw2.dat has the same code.";
        return;
    }
    picked_.files.assign(files.begin(), files.begin() + static_cast<std::ptrdiff_t>(std::min(files.size(), kFilesShown)));
    picked_.materials = "The very same code is in " + counted(files.size(), "shader file", "shader files") + " of your Gw2.dat";
    picked_.materials += files.size() > kFilesShown ? ". The first " + std::to_string(kFilesShown) + ":" : ":";
}

void ExeShaderTool::open_material(size_t file) {
    // Only while the ids are of the archive that is open: another one is compared again in a moment.
    if (file < picked_.files.size() && host_.archive() == archive_) host_.open_material(picked_.files[file].base, picked_.files[file].shader);
}

int ExeShaderTool::shader_at(size_t row) const {
    return query_.tab != kExePictures && row < rows_.size() ? static_cast<int>(rows_[row]) : -1;
}

int ExeShaderTool::row_of(uint32_t shader) const {
    if (query_.tab == kExePictures) return -1;
    const auto it = std::ranges::find(rows_, shader);
    return it == rows_.end() ? -1 : static_cast<int>(it - rows_.begin());
}

void ExeShaderTool::pick_partner() {
    const int partner = pictures_->picture().partner;
    if (picked_.shader < 0 || partner < 0) return;
    if (row_of(static_cast<uint32_t>(partner)) < 0) {
        query_.tab = kExeAll;
        query_.words.clear();
        typed_.clear();
        list();
    }
    pick(row_of(static_cast<uint32_t>(partner)));
    emit(Rows | Top);
}

void ExeShaderTool::save_picture(const std::filesystem::path& file) {
    std::string why;
    const std::string name = wide_to_utf8(file.filename().wstring());
    say(pictures_->save(file, why) ? "Saved " + name + "." : name + " could not be saved: " + why);
}

// ------------------------------------------------------------------- saving --

std::string ExeShaderTool::file_name() const {
    if (!picked_.any) return {};
    return picked_.is_picture ? "picture_" + std::to_string(picked_at_ + 1) : extract::exe_shader_file_name(all_->shaders[static_cast<size_t>(picked_at_)]);
}

void ExeShaderTool::save_picked(const std::filesystem::path& file, bool text) {
    if (!picked_.any) return;
    const size_t at = static_cast<size_t>(picked_at_);
    std::string why;
    bool ok = false;
    if (picked_.is_picture) {
        const auto& png = all_->pictures[at].png;
        ok = core::write_atomic(file, png.data(), png.size(), why);
    } else if (text) {
        ok = core::write_atomic(file, extract::exe_shader_text(all_->shaders[at]), why);
    } else {
        const auto code = all_->shaders[at].code();
        ok = core::write_atomic(file, code.data(), code.size(), why);
    }
    const std::string name = wide_to_utf8(file.filename().wstring());
    say(ok ? "Saved " + name + "." : name + " could not be saved: " + why);
}

std::string ExeShaderTool::save_all_label() const {
    if (!all_ || !all_->ok() || rows_.empty()) return {};
    return rows_.size() == 1 ? "Save the one listed..." : "Save all " + format_count(rows_.size()) + "...";
}

void ExeShaderTool::save_all(const std::filesystem::path& folder) {
    if (save_all_label().empty() || saving_) return;
    saving_ = true;
    files_saved_ = shaders_saved_ = 0;
    save_folder_ = folder / L"gw2-exe-shaders";
    *impl_->stop_save = false;
    saved_ = 0;
    *impl_->saved = 0;
    note_.clear();
    const bool pictures = query_.tab == kExePictures;
    to_save_ = rows_.size();
    impl_->worker.run([this, all = all_, rows = pictures ? std::vector<uint32_t>() : rows_, pictures, dir = save_folder_,
                       stop = impl_->stop_save, saved = impl_->saved]() -> ToolWorker::Done {
        extract::ExeShaderSave r;
        try {
            r = extract::save_exe_shaders(*all, rows, pictures, dir, [&](size_t done) {
                *saved = done;
                return !*stop;
            });
        } catch (const std::exception& e) {
            r.error = std::string("Saving stopped: ") + e.what();
        }
        return [this, r, dir, rows] {
            files_saved_ = r.files;
            shaders_saved_ = r.shaders;
            // The program was read again meanwhile: these pictures would be of other shaders.
            if (r.error.empty() && !rows.empty() && host_.paint && !*impl_->stop_save) {
                saved_ = 0;
                pictures_->save_all(rows, dir);
                if (pictures_->saving().running) return emit(Status);
            }
            saving_ = false;
            const std::string what = r.pictures ? counted(r.pictures, "picture", "pictures")
                                                : counted(r.shaders, "shader", "shaders") + " (" + counted(r.files, "file", "files") + ")";
            say(r.error.empty() ? "Saved " + what + " in " + wide_to_utf8(dir.wstring()) : r.error + " Saved " + what + ".");
        };
    });
    emit(Status);
}

void ExeShaderTool::stop_saving() {
    *impl_->stop_save = true;   // while the files are written
    pictures_->stop_saving();   // and after
}

// Another picture was saved, or the last one.
void ExeShaderTool::pictures_saved() {
    const ExeShaderPictures::Saving& s = pictures_->saving();
    saved_ = s.done;
    if (s.running) return emit(Status);
    saving_ = false;
    std::string text = (s.error.empty() ? "" : s.error + " ") + "Saved " + counted(shaders_saved_, "shader", "shaders") + " (" +
                       counted(files_saved_, "file", "files") + ") and " + counted(s.written, "picture", "pictures") + " in " +
                       wide_to_utf8(save_folder_.wstring()) + ".";
    if (s.none) text += " " + counted(s.none, "shader has", "shaders have") + " no picture of " + (s.none == 1 ? "its" : "their") + " own.";
    say(std::move(text));
}

void ExeShaderTool::say(std::string text) {
    note_ = std::move(text);
    emit(Status);
}

// ------------------------------------------------------------------- states --

std::string ExeShaderTool::status() const {
    if (reading_) return "Reading the game's program...";
    if (saving_) return (pictures_->saving().running ? "Saving the pictures: " : "Saving ") + format_count(saved_) + " of " + format_count(to_save_) + "...";
    if (!note_.empty()) return note_;
    if (!all_ || !all_->ok()) return "";
    if (comparing_) return "Comparing with the shader files of your Gw2.dat: " + format_count(compared_) + " of " + format_count(impl_->files.size()) + "...";
    std::string s = counted(all_->shaders.size(), "different shader", "different shaders") + " in " + program_ + ", " +
                    counted(all_->found, "copy", "copies") + " in all.";
    if (all_->other) s += " " + format_count(all_->other) + (all_->other == 1 ? " more is" : " more are") + " for OpenGL or Vulkan and not listed.";
    return s;
}

std::string ExeShaderTool::empty_text() const {
    if (reading_ || !all_) return "Reading...";
    if (!all_->ok()) return all_->error;
    return "No shader matches.";
}

float ExeShaderTool::progress() const {
    if (saving_ && to_save_) return static_cast<float>(saved_) / static_cast<float>(to_save_);
    if (comparing_ && !reading_ && !impl_->files.empty()) return static_cast<float>(compared_) / static_cast<float>(impl_->files.size());
    return -1;
}

} // namespace castlemist::ui::shell
