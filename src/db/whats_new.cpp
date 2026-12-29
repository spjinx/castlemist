#include "castlemist/db/whats_new.h"

#include "castlemist/db/entry_kind.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iterator>
#include <map>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace castlemist::db {
namespace {

constexpr uint32_t kItem = 35;  // castlemist::cmap::CONTENT_TYPE_ITEM; format is not below this layer

struct Kinds {
    NewsCategory category = NewsCategory::Other;
    std::string label;
};

// @p type is ChangeFacts' "type|container|magic".
Kinds kind_of(const std::string& type) {
    if (type.empty()) return {};
    CatalogInput in;
    const size_t a = type.find('|');
    const size_t b = a == std::string::npos ? a : type.find('|', a + 1);
    in.type = type.substr(0, a);
    if (a != std::string::npos) in.container = type.substr(a + 1, b - a - 1);
    if (b != std::string::npos) in.magic = type.substr(b + 1);
    // Plain words for what an update is mostly made of; the tree's own label for the rest.
    static const std::map<std::string, Kinds> plain = {
        {"MODL", {NewsCategory::Models, "Model"}},       {"hvkC", {NewsCategory::Other, "Collision shape"}},
        {"mapc", {NewsCategory::Maps, "Map"}},           {"mpsd", {NewsCategory::Maps, "Map shadows"}},
        {"PIMG", {NewsCategory::Maps, "World map tiles"}}, {"ASND", {NewsCategory::Sounds, "Sound"}},
        {"ABNK", {NewsCategory::Sounds, "Sound bank"}},  {"AMSP", {NewsCategory::Sounds, "Sound script"}},
        {"cntc", {NewsCategory::Other, "Game content"}},
    };
    if (const auto it = plain.find(in.container); it != plain.end()) return it->second;
    if (in.type == "texture" || in.type == "dds")
        return {NewsCategory::Textures, in.magic == "ATEU" || in.magic == "CTEU" ? "Interface picture"
                                        : in.magic == "ATEP" ? "Map picture" : "Texture"};
    const Kind k = classify(in);
    Kinds out;
    out.label = kind_label(k);
    switch (kind_def(k).tone) {
    case kTextures: out.category = NewsCategory::Textures; break;
    case kAudio: out.category = NewsCategory::Sounds; break;
    case kMaps: out.category = NewsCategory::Maps; break;
    case kText: out.category = NewsCategory::Text; break;
    default: break;
    }
    return out;
}

} // namespace

const char* change_name(Change c) {
    static constexpr const char* names[] = {"new", "changed", "gone"};
    return names[static_cast<size_t>(c)];
}

const char* news_category_name(NewsCategory c) {
    static constexpr const char* names[] = {"Skins", "Items", "Models", "Textures", "Maps", "Sounds", "Text", "Other"};
    return names[static_cast<size_t>(c)];
}

size_t WhatsNew::count(NewsCategory c) const {
    const auto& row = counts[static_cast<size_t>(c)];
    return row[0] + row[1] + row[2];
}

size_t WhatsNew::count(Change c) const {
    size_t n = 0;
    for (const auto& row : counts) n += row[static_cast<size_t>(c)];
    return n;
}

void add_file_news(const std::vector<FileEvent>& events, const std::vector<ChangeFacts>& facts, WhatsNew& out) {
    std::unordered_map<uint32_t, const ChangeFacts*> fact_of;
    for (const ChangeFacts& f : facts) fact_of.emplace(f.file_id, &f);

    // By the entry each id leads to now; the removed ids by the entry they led to.
    std::map<uint32_t, std::vector<const FileEvent*>> now;
    std::map<uint32_t, std::vector<const FileEvent*>> removed;
    std::unordered_set<uint32_t> followed;
    for (const FileEvent& e : events) {
        if (e.kind == FileEventKind::Removed) {
            removed[e.prev_base_id].push_back(&e);
        } else {
            now[e.new_base_id].push_back(&e);
            if (e.kind != FileEventKind::Added) followed.insert(e.prev_base_id);
        }
    }

    const auto emit = [&](Change change, const FileEvent& e) {
        NewsEntry n;
        n.change = change;
        n.file_id = e.file_id;
        n.base_id = e.new_base_id;
        n.old_base_id = e.prev_base_id;
        if (const auto it = fact_of.find(e.file_id); it != fact_of.end()) {
            const ChangeFacts& f = *it->second;
            const Kinds before = kind_of(f.old_type), after = kind_of(f.new_type);
            n.category = change == Change::Gone ? before.category : after.category;
            n.kind = after.label;
            n.old_kind = before.label;
            n.size = f.new_size;
            n.old_size = f.old_size;
            n.old_offset = f.old_offset;
            n.old_stored = f.old_stored;
            n.old_crc = f.old_crc;
            n.old_flag = f.old_flag;
        }
        out.entries.push_back(std::move(n));
    };
    for (const auto& [base, ids] : now) {
        const FileEvent* kept = nullptr;    // the lowest id whose content is another now
        const FileEvent* placed = nullptr;  // ... that has the same bytes, or the same crc and size
        const FileEvent* added = nullptr;
        bool all_reused = true;
        for (const FileEvent* e : ids) {
            const FileEvent*& slot = e->kind == FileEventKind::Added ? added
                                     : e->kind == FileEventKind::Relocated ? placed : kept;
            if (!slot || e->file_id < slot->file_id) slot = e;
            if (e->kind == FileEventKind::Added && !e->suspected_reuse) all_reused = false;
        }
        if (kept) {
            emit(Change::Changed, *kept);
        } else if (placed) {
            // A small file of the same size looks unchanged, but it has a new second id. In the
            // update of 2026-12-08 that was so for 1,493 files, and each had other bytes.
            if (added && !all_reused) emit(Change::Changed, *placed);
            else ++out.moved;
        } else if (added) {
            if (all_reused) ++out.copies;
            else emit(Change::New, *added);
        }
    }
    for (const auto& [base, ids] : removed) {
        if (followed.contains(base)) continue;
        const auto alive = [&](const FileEvent* e) {
            const auto it = fact_of.find(e->file_id);
            return it != fact_of.end() && it->second->base_alive;
        };
        if (std::ranges::any_of(ids, alive)) continue;
        emit(Change::Gone, **std::ranges::min_element(ids, {}, &FileEvent::file_id));
    }
}

void add_content_news(const ContentChanges& content, WhatsNew& out) {
    out.content_known = content.compared;
    std::unordered_map<uint32_t, const std::string*> user_of;
    for (const ContentEvent& e : content.events) {
        NewsEntry n;
        n.change = e.kind == FileEventKind::Added ? Change::New
                   : e.kind == FileEventKind::Removed ? Change::Gone : Change::Changed;
        const ContentRow& r = n.change == Change::Gone ? e.before : e.now;
        n.category = r.type == kItem ? NewsCategory::Items : NewsCategory::Skins;
        n.content_type = r.type;
        n.content_id = r.id;
        n.name = e.now.name;
        n.old_name = e.before.name;
        n.files = e.now.files;
        n.old_files = e.before.files;
        out.entries.push_back(std::move(n));
        if (!e.before.name.empty())
            for (uint32_t f : e.before.files)
                if (f) user_of.emplace(f, &e.before.name);
    }
    for (NewsEntry& n : out.entries) {
        if (n.is_content() || n.change != Change::Gone) continue;
        if (const auto it = user_of.find(n.file_id); it != user_of.end()) n.old_name = *it->second;
    }
}

namespace {
bool read_whats_new(const ArchiveHistory& history, int revision, WhatsNew& out, std::string& error) {
    const auto revisions = history.revisions(error);
    if (!error.empty()) return false;
    if (revision < 1 || static_cast<size_t>(revision) >= revisions.size()) {
        error = revisions.size() < 2 ? nothing_to_compare(revisions)
                                     : "the history has no update " + std::to_string(revision);
        return false;
    }
    const ArchiveRevision& at = revisions[static_cast<size_t>(revision)];
    out.revision = revision;
    out.seen_utc = at.observed_at_utc;
    out.before_utc = revisions[static_cast<size_t>(revision) - 1].observed_at_utc;

    auto events = history.events_since(revision - 1, error);
    if (!error.empty()) return false;
    std::erase_if(events, [&](const FileEvent& e) { return e.revision != revision; });
    const auto facts = history.facts_of(revision, error);
    if (!error.empty()) return false;
    const auto content = history.content_changes(at.revision, error);
    if (!error.empty()) return false;
    add_file_news(events, facts, out);
    add_content_news(content, out);
    if (const auto since = std::ranges::find(revisions, content.since, &ArchiveRevision::revision);
        since != revisions.end())
        out.content_since_utc = since->observed_at_utc;

    std::ranges::stable_sort(out.entries, {}, [](const NewsEntry& n) {
        return std::tuple(n.category, n.change, n.content_type, n.is_content() ? n.content_id : n.file_id);
    });
    for (const NewsEntry& n : out.entries)
        ++out.counts[static_cast<size_t>(n.category)][static_cast<size_t>(n.change)];
    return true;
}
} // namespace

bool load_whats_new(const ArchiveHistory& history, int revision, WhatsNew& out, std::string& error) {
    out = {};
    if (read_whats_new(history, revision, out, error)) return true;
    out = {};   // nothing half read
    return false;
}

std::string nothing_to_compare(const std::vector<ArchiveRevision>& revisions) {
    if (revisions.empty())
        return "Castlemist has not looked at your game yet. Open Gw2.dat and build its index first.";
    if (revisions.size() == 1)
        return "Castlemist has seen one version of the game so far (" + utc_day(revisions.front().observed_at_utc) +
               "). After the next game update, update the index: then this list shows what is new.";
    return {};
}

std::string content_note(const WhatsNew& news) {
    if (!news.content_known) return "Items and skins are not compared here: they were not written down before this update.";
    if (news.content_since_utc != news.before_utc && news.content_since_utc != 0)
        return "Items and skins are compared with the game of " + utc_day(news.content_since_utc) + ".";
    return {};
}

std::string utc_day(int64_t utc_seconds) {
    if (utc_seconds <= 0) return {};
    using namespace std::chrono;
    const year_month_day d{floor<days>(sys_seconds{seconds{utc_seconds}})};
    char text[32];
    std::snprintf(text, sizeof text, "%04d-%02u-%02u", static_cast<int>(d.year()), static_cast<unsigned>(d.month()),
                  static_cast<unsigned>(d.day()));
    return text;
}

} // namespace castlemist::db
