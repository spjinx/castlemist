/// @file
/// @brief Tools > Compare: the model of its window (castlemist/ui/shell_compare.h).

#include "castlemist/ui/shell_compare.h"
#include "castlemist/ui/shell_windows.h"

#include "detail/tool_worker.h"

#include <algorithm>
#include <charconv>
#include <chrono>

namespace castlemist::ui::shell {

namespace ex = castlemist::extract;

namespace {

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::string ids_of(uint32_t base, uint32_t file) {
    return "Base id " + std::to_string(base) + (file ? ", file id " + std::to_string(file) : ", no file id");
}

} // namespace

struct CompareTool::Impl {
    ToolWorker worker;
};

std::vector<CompareTool::Hit> compare_hits(const CompareTool::Host& host, const std::string& typed, std::string& why) {
    std::vector<CompareTool::Hit> out;
    why.clear();
    const std::string text = trimmed(typed);
    if (text.empty()) return out;
    const auto add = [&](uint32_t base, const char* as = "") {
        if (!base || !host.has(base) || out.size() >= CompareTool::kMostHits) return;
        if (std::ranges::any_of(out, [&](const CompareTool::Hit& h) { return h.base == base; })) return;
        const uint32_t file = host.file_of_base(base);
        std::string name = host.name(base);
        if (name.empty()) name = file ? "File " + std::to_string(file) : "Base id " + std::to_string(base);
        out.push_back({base, name, ids_of(base, file) + as});
    };
    if (text.starts_with("[&") || text.starts_with("&")) {
        for (const uint32_t base : host.of_link(text, why)) add(base);
        if (out.empty() && why.empty()) why = "No file for this link.";
        return out;
    }
    uint32_t n = 0;
    const auto [end, bad] = std::from_chars(text.data(), text.data() + text.size(), n);
    if (bad == std::errc() && end == text.data() + text.size()) {
        const uint32_t of_file = host.base_of_file(n);
        add(n, n == of_file ? "" : " (your number is the base id)");
        add(of_file, n == of_file ? "" : " (your number is the file id)");
        if (out.empty()) why = "No file has this number.";
        return out;
    }
    // The names that are shown with these letters come first: a file has many names, the row shows one.
    const auto small = [](std::string s) {
        for (char& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        return s;
    };
    const std::vector<uint32_t> found = host.search(text);
    const std::string wanted = small(text);
    std::vector<uint32_t> ranked[3];
    for (size_t i = 0; i < found.size() && i < 3000 && ranked[0].size() < CompareTool::kMostHits; ++i) {
        const size_t at = small(host.name(found[i])).find(wanted);
        ranked[at == 0 ? 0 : at != std::string::npos ? 1 : 2].push_back(found[i]);
    }
    for (const std::vector<uint32_t>& bases : ranked)
        for (const uint32_t base : bases) add(base);
    if (out.empty()) why = "No name has these letters.";
    return out;
}

CompareTool::CompareTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) { archive_ = host_.archive(); }

CompareTool::~CompareTool() {
    drop_result();
    for (const Slot& s : slots_)
        if (s.stop) *s.stop = true;
}

void CompareTool::tell(unsigned what) {
    if (on_change) on_change(what);
}

// --------------------------------------------------------------- sides --

void CompareTool::find(int side, const std::string& typed) {
    Slot& s = slots_[side];
    s.hits = compare_hits(host_, typed, s.hits_note);
    tell(Hits);
}

void CompareTool::pick(int side, size_t hit) {
    if (hit >= slots_[side].hits.size()) return;
    const uint32_t base = slots_[side].hits[hit].base;
    close_hits(side);
    set(side, base);
}

void CompareTool::close_hits(int side) {
    slots_[side].hits.clear();
    slots_[side].hits_note.clear();
    tell(Hits);
}

void CompareTool::set(int side, uint32_t base) {
    Slot& s = slots_[side];
    if (s.base == base && (s.file || s.loading)) return;
    if (s.stop) *s.stop = true;
    s = Slot{};
    s.base = base;
    if (base) read(side);
    drop_result();
    // The other side may have it already.
    tell(Sides | Hits | Result | Rows | Status);
    compare();
}

void CompareTool::read(int side) {
    Slot& s = slots_[side];
    if (const File& other = slots_[1 - side].file; other && other->base_id == s.base) {
        s.file = other;
        return;
    }
    s.loading = true;
    s.serial = ++serial_;
    s.stop = std::make_shared<std::atomic<bool>>(false);
    stopped_ = false;
    impl_->worker.post(0, host_.dat_path(), [this, serial = s.serial, base = s.base, stop = s.stop, read = host_.read](Gw2Dat* dat) -> ToolWorker::Done {
        const double t = now_ms();
        std::string error;
        File file;   // stopped before its turn: it is told all the same, or the side would wait for ever
        if (!*stop) file = read(dat, base, [stop] { return stop->load(std::memory_order_relaxed); }, error);
        return [this, serial, file, error, ms = now_ms() - t] {
            for (int i = 0; i < 2; ++i) {   // the sides may have been swapped meanwhile
                Slot& slot = slots_[i];
                if (!slot.loading || slot.serial != serial) continue;
                slot.loading = false;
                slot.file = file;
                slot.error = file ? "" : error.empty() ? "Stopped." : error;
                times_.read[i] = ms;
                tell(Sides | Status);
                compare();
                return;
            }
        };
    });
}

void CompareTool::swap() {
    std::swap(slots_[0], slots_[1]);
    std::swap(times_.read[0], times_.read[1]);
    drop_result();
    tell(Sides | Hits | Result | Rows | Status);
    compare();
}

std::string CompareTool::title(int side) const {
    const Slot& s = slots_[side];
    if (!s.base) return {};
    const std::string name = host_.name(s.base);
    if (!name.empty()) return name;
    const uint32_t file = host_.file_of_base(s.base);
    return file ? "File " + std::to_string(file) : "Base id " + std::to_string(s.base);
}

std::string CompareTool::about(int side) const {
    const Slot& s = slots_[side];
    if (!s.base) return {};
    if (!s.error.empty()) return s.error;
    return ids_of(s.base, host_.file_of_base(s.base)) + (s.loading ? ". Reading\u2026" : s.file ? ". " + s.file->label : "");
}

void CompareTool::open_file(int side) {
    if (slots_[side].base) host_.open(slots_[side].base);
}

void CompareTool::refresh() {
    const uint64_t now = host_.archive();
    if (now == archive_) return;
    archive_ = now;
    for (int i = 0; i < 2; ++i) {
        const uint32_t base = slots_[i].base;
        if (slots_[i].stop) *slots_[i].stop = true;
        slots_[i] = Slot{};
        if (base && host_.has(base)) slots_[i].base = base;
    }
    for (int i = 0; i < 2; ++i)
        if (slots_[i].base) read(i);
    drop_result();
    tell(Sides | Hits | Result | Rows | Status);
}

// -------------------------------------------------------------- result --

void CompareTool::drop_result() {
    ++pair_;
    for (auto* p : {&comparing_, &fielding_, &byting_}) {
        if (*p) (*p)->stop = true;
        p->reset();
    }
    result_.reset();
    fields_.reset();
    fields_error_.clear();
    bytes_.reset();
    current_ = -1;
    stopped_ = false;
}

void CompareTool::compare() {
    if (!slots_[0].file || !slots_[1].file || result_ || comparing_) return;
    comparing_ = std::make_shared<ex::CompareProgress>();
    impl_->worker.post(0, {}, [this, pair = pair_, stop = comparing_, a = slots_[0].file, b = slots_[1].file](Gw2Dat*) -> ToolWorker::Done {
        if (stop->stop) return [] {};
        const double t = now_ms();
        const auto made = std::make_shared<const ex::FileCompare>(ex::compare_sides(*a, *b));
        return [this, pair, made, ms = now_ms() - t] {
            if (pair != pair_) return;
            comparing_.reset();
            times_.facts = ms;
            result_ = made;
            tab_ = wanted_ && has_tab(*wanted_) ? *wanted_ : has_tab(Tab::Look) ? Tab::Look : has_tab(Tab::Fields) ? Tab::Fields : Tab::Bytes;
            need();
            tell(Result | Rows | Status);
        };
    });
    tell(Status);
}

/// Starts what the open tab and the line on top wait for.
void CompareTool::need() {
    if (!result_ || stopped_) return;
    const bool ask = result_->words.empty();
    if (tab_ == Tab::Fields || (ask && result_->view == View::Fields)) compare_fields();
    if (tab_ == Tab::Bytes || (ask && result_->view == View::Bytes)) compare_bytes();
}

void CompareTool::compare_fields() {
    if (fields_ || fielding_ || !fields_error_.empty() || !result_->fields) return;
    fielding_ = std::make_shared<ex::CompareProgress>();
    impl_->worker.post(0, {}, [this, pair = pair_, progress = fielding_, a = slots_[0].file, b = slots_[1].file](Gw2Dat*) -> ToolWorker::Done {
        const double t = now_ms();
        std::string error;
        auto made = ex::compare_fields(*a, *b, error, progress.get());
        return [this, pair, progress, made, error, ms = now_ms() - t] {
            if (pair != pair_ || progress != fielding_) return;
            fielding_.reset();
            times_.fields = ms;
            if (made) {
                fields_ = std::make_unique<ex::FieldRows>(made);
                fields_->set_changes_only(changes_only_);
                // Fields nobody knows say little: such files open on their bytes.
                if (!wanted_ && tab_ == Tab::Fields && made->unknown && made->unknown >= made->root.differ) {
                    tab_ = Tab::Bytes;
                    need();
                }
            } else {
                fields_error_ = error.empty() ? "Stopped." : "These files could not be read field by field.";
            }
            tell(Result | Rows | Status);
        };
    });
}

void CompareTool::compare_bytes() {
    if (bytes_ || byting_) return;
    byting_ = std::make_shared<ex::CompareProgress>();
    impl_->worker.post(0, {}, [this, pair = pair_, progress = byting_, a = slots_[0].file, b = slots_[1].file](Gw2Dat*) -> ToolWorker::Done {
        const double t = now_ms();
        auto made = std::make_shared<const ex::ByteCompare>(ex::compare_bytes(*a->bytes, *b->bytes, &progress->stop));
        return [this, pair, progress, made, a, b, ms = now_ms() - t] {
            if (pair != pair_ || progress != byting_) return;
            byting_.reset();
            times_.bytes = ms;
            if (!made->stopped) bytes_ = std::make_unique<ex::ByteRows>(a->bytes, b->bytes, made);
            tell(Result | Rows | Status);
        };
    });
}

std::string CompareTool::words() const {
    if (!result_) return {};
    if (!result_->words.empty()) return result_->words;
    if (result_->view == View::Fields) {
        if (fields_) return ex::field_words(fields_->compare());
        return fielding_ ? "Comparing the fields\u2026" : fields_error_;
    }
    if (bytes_) return ex::byte_words(bytes_->compare());
    return byting_ ? "Comparing the bytes\u2026" : "Stopped.";
}

bool CompareTool::has_tab(Tab t) const {
    if (!result_) return false;
    if (t == Tab::Look) return result_->view == View::Model || result_->view == View::Picture;
    return t == Tab::Bytes || result_->fields;
}

void CompareTool::set_tab(Tab t) {
    if (!has_tab(t)) return;
    wanted_ = t;
    if (t == tab_) return;
    tab_ = t;
    current_ = -1;
    need();
    tell(Result | Rows | Status);
}

std::string CompareTool::fields_note() const {
    if (fields_) return fields_->size() ? "" : "All fields are the same.";
    return fielding_ ? "Comparing the fields\u2026" : fields_error_;
}

std::string CompareTool::bytes_note() const {
    if (bytes_) return "";
    return byting_ ? "Comparing the bytes\u2026" : stopped_ ? "Stopped." : "";
}

void CompareTool::go(bool forward) {
    if (tab_ == Tab::Fields && fields_) {
        const int at = forward ? fields_->next_change(current_) : fields_->previous_change(current_);
        if (at >= 0) current_ = at;
        return tell(Rows | Status);
    }
    if (tab_ == Tab::Bytes && bytes_) {
        const int at = forward ? bytes_->next_change(current_) : bytes_->previous_change(current_ < 0 ? static_cast<int>(bytes_->size()) : current_);
        if (at >= 0) current_ = static_cast<int>(bytes_->row_of(static_cast<size_t>(at)));
        tell(Rows | Status);
    }
}

void CompareTool::pick_row(int row) {
    current_ = row;
    tell(Rows);
}

void CompareTool::toggle(int row) {
    if (!fields_ || row < 0 || static_cast<size_t>(row) >= fields_->size()) return;
    current_ = row;
    fields_->toggle(static_cast<size_t>(row));
    tell(Rows);
}

void CompareTool::set_changes_only(bool on) {
    if (on == changes_only_) return;
    changes_only_ = on;
    current_ = -1;
    if (fields_) fields_->set_changes_only(on);
    tell(Rows);
}

// ---------------------------------------------------------------- work --

std::string CompareTool::step() const {
    if (slots_[0].loading || slots_[1].loading)
        return slots_[0].loading && slots_[1].loading ? "Reading both files" : slots_[0].loading ? "Reading the left file" : "Reading the right file";
    return comparing_ ? "Comparing" : fielding_ ? "Comparing the fields" : byting_ ? "Comparing the bytes" : "";
}

float CompareTool::progress() const {
    return !slots_[0].loading && !slots_[1].loading && !comparing_ && fielding_ ? fielding_->done.load() : -1.0f;
}

void CompareTool::stop() {
    if (!busy()) return;
    stopped_ = true;
    for (Slot& s : slots_)
        if (s.loading) *s.stop = true;
    for (const auto& p : {fielding_, byting_})
        if (p) p->stop = true;
    tell(Status);
}

void CompareTool::again() {
    stopped_ = false;
    fields_error_.clear();
    for (int i = 0; i < 2; ++i)
        if (slots_[i].base && !slots_[i].file && !slots_[i].loading) {
            slots_[i].error.clear();
            read(i);
        }
    compare();
    need();
    tell(Sides | Result | Rows | Status);
}

std::string CompareTool::status() const {
    if (const std::string s = step(); !s.empty()) return s + "\u2026";
    if (stopped_) return "Stopped.";
    if (host_.dat_path().empty()) return needs_dat();
    if (!slots_[0].base || !slots_[1].base) return "Pick a file on both sides.";
    if (!result_) return "";
    if (tab_ == Tab::Fields && fields_) {
        const ex::StructCompare& c = fields_->compare();
        return ex::field_words(c) + (c.cut ? ". Too many to list them all" : "") + (c.too_big ? ". The rest was not compared" : "");
    }
    if (tab_ == Tab::Bytes && bytes_)
        return ex::byte_words(bytes_->compare()) + (bytes_->compare().gave_up ? ". Too large to look for moved parts: compared byte by byte from the start" : "");
    return "";
}

} // namespace castlemist::ui::shell
