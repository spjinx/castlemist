/// @file
/// @brief The Wiki button's lookup (castlemist/ui/wiki_pages.h).

#include "castlemist/ui/wiki_pages.h"


#include <algorithm>
#include <atomic>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <utility>

#include <nlohmann/json.hpp>

namespace castlemist::ui::shell {
namespace {

using nlohmann::json;
using Words = std::vector<std::string>;

constexpr size_t kLongestName = 200;
constexpr std::string_view kRow = "#achievement";   // an achievement's own row in the page of its group

bool one_of(std::string_view what, std::initializer_list<std::string_view> list) {
    return std::find(list.begin(), list.end(), what) != list.end();
}

/// Has this context the numbers of that kind?
bool numbered(WikiKind kind, std::string_view context) {
    switch (kind) {
    case WikiKind::Item: return context == "Item";
    case WikiKind::Skin: return context == "Skin";
    case WikiKind::Skill: return one_of(context, {"Skill", "Effect"});   // the game counts both as skills
    case WikiKind::Trait: return context == "Trait";
    case WikiKind::Achievement: return context == "Achievement";
    case WikiKind::MapPoint: return context == "Location";
    default: return false;
    }
}

/// The number the wiki can know a thing by, and whose it is: its own, or that of what belongs to it.
struct Known {
    WikiKind kind = WikiKind::None;
    uint32_t number = 0;
};
Known known_number(const WikiThing& t) {
    switch (t.kind) {
    case WikiKind::Item:
    case WikiKind::Skin:
    case WikiKind::Skill:
    case WikiKind::Trait:
    case WikiKind::Achievement:
    case WikiKind::MapPoint: return {t.kind, t.number};
    case WikiKind::Recipe:
    case WikiKind::Outfit:
    case WikiKind::Mini:
    case WikiKind::MountSkin:
    case WikiKind::Glider:
    case WikiKind::Novelty:
    case WikiKind::Book: return {WikiKind::Item, t.other};
    case WikiKind::Title: return {WikiKind::Achievement, t.other};
    default: return {};
    }
}

/// A page, or a part of one, as the wiki answered.
struct Found {
    std::string page, part;   ///< "Slayer", "achievement1"
    Words contexts, names, categories;
    std::vector<uint32_t> numbers;

    bool context(std::initializer_list<std::string_view> list) const {
        return std::any_of(contexts.begin(), contexts.end(), [&](const std::string& c) { return one_of(c, list); });
    }
    bool category(std::initializer_list<std::string_view> list) const {
        return std::any_of(categories.begin(), categories.end(), [&](const std::string& c) { return one_of(c, list); });
    }
    bool category_ends(std::string_view end) const {
        return std::any_of(categories.begin(), categories.end(), [&](const std::string& c) { return c.ends_with(end); });
    }
    bool counts(WikiKind kind) const {
        return std::any_of(contexts.begin(), contexts.end(), [&](const std::string& c) { return numbered(kind, c); });
    }
    bool is(const Known& k) const { return k.number && counts(k.kind) && std::find(numbers.begin(), numbers.end(), k.number) != numbers.end(); }
};

/// Is it about something of this kind?
bool fits(WikiKind kind, const Found& f) {
    switch (kind) {
    case WikiKind::None: return false;
    case WikiKind::Recipe: return f.context({"Item", "Recipe"});
    case WikiKind::Outfit:
    case WikiKind::Mini:
    case WikiKind::Glider:
    case WikiKind::Novelty: return f.context({"Item"});
    // "Raptor" is also a mount, and an item that calls one.
    case WikiKind::MountSkin: return f.context({"Item"}) && (f.category_ends(" skins") || f.category({"Chairs"}));
    case WikiKind::Book: return f.category({"Books", "Lore books", "Plaques"});
    case WikiKind::Creature: return f.context({"NPC"});
    case WikiKind::Map: return f.context({"Location"});
    case WikiKind::Quest: return f.context({"Story"});
    case WikiKind::Story: return f.context({"Story", "Release"}) || f.category({"Personal story"});
    case WikiKind::Title: return f.context({"Achievement", "Achievement category"});
    case WikiKind::Mastery: return f.context({"Mastery"}) || f.category({"Mastery tracks"});
    case WikiKind::Emote: return f.page == "Emote" || f.page == "Finisher";
    default: return f.counts(kind);
    }
}

/// As the wiki writes every page's name.
std::string first_up(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

/// Its words in small letters with a space after each, without the marks: `"Stung by Love" by` is "stung by love by ".
std::string plain_words(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (c >= 'A' && c <= 'Z') out.push_back(static_cast<char>(c - 'A' + 'a'));
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (static_cast<unsigned char>(c) & 0x80)) out.push_back(c);
        else if (c == ' ' && !out.empty() && out.back() != ' ') out.push_back(' ');
    }
    if (!out.empty() && out.back() != ' ') out.push_back(' ');
    return out;
}

bool holds_any(std::string_view s, std::string_view chars) { return s.find_first_of(chars) != s.npos; }
bool has_control(std::string_view s) {
    return std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
}

/// The name as it can be asked for; "" when it cannot.
std::string askable(const WikiThing& t) {
    std::string_view s = t.name;
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
    // "12. The Way In": the game counts the parts of a story, the wiki does not.
    if (t.kind == WikiKind::Quest || t.kind == WikiKind::Story) {
        const size_t digits = std::min(s.find_first_not_of("0123456789"), s.size());
        if (digits && s.substr(digits).starts_with(". ")) s.remove_prefix(digits + 2);
    }
    // These mean something else in a question to the wiki, and no page can have most of them in its name.
    if (s.empty() || s.size() > kLongestName || has_control(s) || holds_any(s, "|[]{}<>") || s.find("::") != s.npos ||
        holds_any(s.substr(0, 1), "~!:") || s.starts_with("\xE2\x89\xA4") || s.starts_with("\xE2\x89\xA5"))
        return {};
    return std::string(s);
}

Words texts_of(const json& printouts, const char* key) {
    Words out;
    const auto it = printouts.find(key);
    if (it == printouts.end() || !it->is_array()) return out;
    for (const json& v : *it) {
        if (v.is_string()) out.push_back(v.get<std::string>());
        else if (v.is_object())
            if (const auto name = v.find("fulltext"); name != v.end() && name->is_string()) {
                std::string s = name->get<std::string>();
                constexpr std::string_view kBefore = "Category:";
                out.push_back(s.starts_with(kBefore) ? s.substr(kBefore.size()) : std::move(s));
            }
    }
    return out;
}

/// The pages of an answer; nullopt when it is none.
std::optional<std::vector<Found>> pages_of(const character::HttpResponse& reply) {
    if (reply.status != 200 || reply.body.size() > kLongestWikiAnswer) return std::nullopt;
    const json j = json::parse(reply.body, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object() || j.contains("error")) return std::nullopt;
    const auto query = j.find("query");
    if (query == j.end() || !query->is_object()) return std::nullopt;
    const auto results = query->find("results");
    if (results == query->end() || !results->is_array()) return std::nullopt;
    std::vector<Found> out;
    for (const json& one : *results) {
        if (!one.is_object()) return std::nullopt;
        for (const auto& entry : one.items()) {
            const json& v = entry.value();
            if (!v.is_object()) return std::nullopt;
            const auto name = v.find("fulltext");
            const auto space = v.find("namespace");
            const auto exists = v.find("exists");
            const auto printouts = v.find("printouts");
            if (name == v.end() || !name->is_string() || printouts == v.end() || !printouts->is_object()) return std::nullopt;
            // The pages of the wiki's users and files are not about the game.
            if (space == v.end() || !space->is_number_integer() || space->get<int64_t>() != 0) continue;
            if (exists == v.end() || !exists->is_string() || exists->get<std::string>() != "1") continue;
            Found f;
            const std::string full = name->get<std::string>();
            const size_t hash = full.find('#');
            f.page = full.substr(0, hash);
            if (hash != full.npos) f.part = full.substr(hash);
            f.contexts = texts_of(*printouts, "c");
            f.names = texts_of(*printouts, "n");
            f.categories = texts_of(*printouts, "k");
            if (const auto ids = printouts->find("i"); ids != printouts->end() && ids->is_array())
                for (const json& id : *ids)
                    if (id.is_number_unsigned() && id.get<uint64_t>() <= UINT32_MAX) f.numbers.push_back(id.get<uint32_t>());
            if (f.category({"Disambiguation articles"}) || wiki_page_url(f.page).empty()) continue;
            out.push_back(std::move(f));
        }
    }
    return out;
}

/// The one page among them, at the achievement's row; "" for none and for several.
std::string only_page(const std::vector<Found>& found) {
    if (found.empty()) return {};
    const std::string& page = found.front().page;
    std::string row;
    for (const Found& f : found) {
        if (f.page != page) return {};
        if (row.empty() && f.context({"Achievement"}) && f.part.starts_with(kRow) && !wiki_page_url(page + f.part).empty()) row = f.part;
    }
    return page + row;
}

std::string page_by_number(const std::vector<Found>& all, const WikiThing& thing) {
    const Known known = known_number(thing);
    std::vector<Found> found;
    for (const Found& f : all)
        if (f.is(known)) found.push_back(f);
    if (std::string page = only_page(found); !page.empty()) return page;
    // Several pages have the number: the one with the name as well.
    const std::string name = askable(thing);
    std::erase_if(found, [&](const Found& f) { return name.empty() || std::find(f.names.begin(), f.names.end(), name) == f.names.end(); });
    return only_page(found);
}

std::string page_by_name(const std::vector<Found>& all, const WikiThing& thing, const std::string& name) {
    const std::string title = first_up(name), words = plain_words(name);
    std::vector<Found> found;
    bool sent_on = false;   // to a part of a long page
    for (const Found& f : all) {
        if (!fits(thing.kind, f)) continue;
        if (f.page != title && std::find(f.names.begin(), f.names.end(), name) == f.names.end()) {
            // The wiki sends the name on to this page. It is the same thing when the page is called
            // that and more ("Lyssa's Regalia Outfit"), or when it lists things of this kind.
            // A strong creature's page has its rank before the name ("Legendary Cairn the Queenslayer").
            const bool ranked = thing.kind == WikiKind::Creature && one_of(f.page, {"Veteran " + title, "Elite " + title, "Champion " + title, "Legendary " + title});
            const bool list = (thing.kind == WikiKind::Mastery && f.category({"Mastery tracks"})) ||
                              (thing.kind == WikiKind::Title && f.category({"Achievement categories"}));
            if (!list && !ranked && (words.empty() || !plain_words(f.page).starts_with(words))) continue;
            sent_on |= list;
        }
        found.push_back(f);
    }
    std::string page = only_page(found);
    if (page.empty()) {   // several have the name: the one that is called just that
        std::erase_if(found, [&](const Found& f) { return f.page != title; });
        page = only_page(found);
    }
    // The wiki has numbers for it, and none of them is this one: another thing with the same name.
    const Known known = known_number(thing);
    if (known.number && std::none_of(found.begin(), found.end(), [&](const Found& f) { return f.is(known); }) &&
        std::any_of(found.begin(), found.end(), [&](const Found& f) { return f.counts(known.kind) && !f.numbers.empty(); }))
        return {};
    // By the name itself the browser gets to the right part.
    return sent_on && !page.empty() && page.find('#') == page.npos ? title : page;
}

std::string key_of(const WikiThing& t) {
    return std::to_string(static_cast<int>(t.kind)) + "|" + std::to_string(t.number) + "|" + std::to_string(t.other) + "|" + askable(t);
}

} // namespace

WikiKind wiki_kind_of(uint32_t type) {
    switch (type) {
    case 0: return WikiKind::Achievement;
    case 12: return WikiKind::Recipe;
    case 35: return WikiKind::Item;
    case 51: return WikiKind::Outfit;
    case 52: return WikiKind::MapPoint;
    case 64: return WikiKind::Skill;
    case 66: return WikiKind::Skin;
    case 77: return WikiKind::Trait;
    default: return WikiKind::None;
    }
}

std::vector<WikiQuestion> wiki_questions(const WikiThing& thing) {
    std::vector<WikiQuestion> out;
    if (thing.kind == WikiKind::None) return out;
    if (const uint32_t number = known_number(thing).number) out.push_back({number, {}});
    // The page of the book itself comes before that of the item with its name.
    if (std::string name = askable(thing); !name.empty()) out.insert(thing.kind == WikiKind::Book ? out.begin() : out.end(), {0, std::move(name)});
    return out;
}

std::string wiki_question_url(const WikiQuestion& q) {
    const std::string who = q.number ? "[[Has game id::" + std::to_string(q.number) + "]]"
                                     : "[[Has canonical name::" + q.name + "]] OR [[:" + q.name + "]]";
    return std::string(kWikiAsk) + "?action=ask&format=json&api_version=3&query=" +
           character::url_encode(who + "|?Has context=c|?Has canonical name=n|?Has game id=i|?Category=k|limit=50");
}

WikiAnswer read_wiki_answer(const character::HttpResponse& reply, const WikiThing& thing, const WikiQuestion& question) {
    const auto all = pages_of(reply);
    if (!all) return {};
    return {true, question.number ? page_by_number(*all, thing) : page_by_name(*all, thing, question.name)};
}

std::string wiki_page_url(std::string_view page) {
    std::string_view row;
    if (const size_t at = page.find(kRow); at != page.npos) {
        row = page.substr(at);
        page = page.substr(0, at);
        if (row.size() == kRow.size() || row.find_first_not_of("0123456789", kRow.size()) != row.npos) return {};
    }
    if (page.empty() || page.size() > 255 || has_control(page) || holds_any(page, "|[]{}<>") || holds_any(page.substr(0, 1), ":/")) return {};
    for (size_t at = 0; at <= page.size();) {   // nothing for a browser to climb up by
        const size_t end = std::min(page.find('/', at), page.size());
        if (one_of(page.substr(at, end - at), {".", ".."})) return {};
        at = end + 1;
    }
    std::string url = kWikiPages;
    for (const char c : page) {
        if (c == ' ') url.push_back('_');
        else if (c == '/' || c == ':') url.push_back(c);
        else url += character::url_encode({&c, 1});
    }
    return url.append(row);
}

std::string wiki_page_name(std::string_view page) { return std::string(page.substr(0, page.find(kRow))); }

std::optional<std::string> find_wiki_page(const WikiThing& thing, const std::function<character::HttpResponse(const std::string&)>& ask,
                                          const std::function<bool()>& stop) {
    for (const WikiQuestion& q : wiki_questions(thing)) {
        if (stop && stop()) return std::nullopt;
        WikiAnswer a = read_wiki_answer(ask(wiki_question_url(q)), thing, q);
        if (!a.read) return std::nullopt;
        if (!a.page.empty()) return std::move(a.page);
    }
    return std::string();
}

// -------------------------------------------------------------- the memory --

std::optional<std::string> WikiMemory::find(const WikiThing& thing, int64_t now) const {
    const auto it = kept_.find(key_of(thing));
    if (it == kept_.end()) return std::nullopt;
    const int64_t age = now - it->second.when;
    // One from the future was written while the clock was wrong.
    if (age < -kDay || age > (it->second.page.empty() ? kNoDays : kPageDays) * kDay) return std::nullopt;
    return it->second.page;
}

void WikiMemory::put(const WikiThing& thing, const std::string& page, int64_t now) {
    kept_[key_of(thing)] = {page, now};
    trim();
}

void WikiMemory::trim() {
    if (kept_.size() <= kMost) return;
    // Some more than needed: else every new answer would sort them all.
    std::vector<std::pair<int64_t, std::string>> by_age;
    by_age.reserve(kept_.size());
    for (const auto& [key, k] : kept_) by_age.emplace_back(k.when, key);
    std::sort(by_age.begin(), by_age.end());
    by_age.resize(kept_.size() - kMost + kMost / 10);
    for (const auto& old : by_age) kept_.erase(old.second);
}

std::string WikiMemory::save() const {
    json pages = json::array();
    for (const auto& [key, k] : kept_) pages.push_back(json::array({key, k.page, k.when}));
    json all;
    all["version"] = 1;
    all["pages"] = std::move(pages);
    return all.dump(-1, ' ', false, json::error_handler_t::replace);
}

void WikiMemory::load(std::string_view text) {
    const json j = json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object() || !j.contains("version") || j["version"] != 1) return;
    const auto pages = j.find("pages");
    if (pages == j.end() || !pages->is_array()) return;
    for (const json& p : *pages) {
        if (!p.is_array() || p.size() != 3 || !p[0].is_string() || !p[1].is_string() || !p[2].is_number_integer()) continue;
        std::string page = p[1].get<std::string>();
        if (!page.empty() && wiki_page_url(page).empty()) continue;
        kept_[p[0].get<std::string>()] = {std::move(page), p[2].get<int64_t>()};
    }
    trim();
}

// -------------------------------------------------------------- the lookup --

struct WikiPages::Job {
    WikiThing thing;
    std::optional<std::string> page;   ///< read once done is set
    std::atomic<bool> done{false}, stop{false};
};

WikiPages::WikiPages(WikiHost host) : host_(std::move(host)), on_(host_.read_on()) {}

int WikiPages::join(std::function<void()> changed) {
    windows_[next_].changed = std::move(changed);
    return next_++;
}

void WikiPages::leave(int window) { windows_.erase(window); }

const std::string& WikiPages::page(int window) const {
    static const std::string none;
    const auto it = windows_.find(window);
    return it == windows_.end() ? none : it->second.page;
}

void WikiPages::open(int window) const {
    if (const std::string url = wiki_page_url(page(window)); !url.empty()) host_.open(url);
}

/// Takes its page from the memory, or puts it in line.
void WikiPages::look(Window& w) {
    w.waits = false;
    w.page.clear();
    if (!on_ || wiki_questions(w.thing).empty()) return;
    if (!loaded_) loaded_ = true, memory_.load(host_.load());
    if (const auto kept = memory_.find(w.thing, host_.now())) {
        w.page = *kept;
        return;
    }
    w.waits = true;
    w.picked_at = host_.ticks();
    w.order = ++order_;
}

void WikiPages::look_again(int window, const WikiThing* thing) {
    const auto it = windows_.find(window);
    if (it == windows_.end()) return;
    const std::string before = it->second.page;
    if (thing) it->second.thing = *thing;
    look(it->second);
    if (it->second.page == before) return;
    if (const auto changed = it->second.changed) changed();   // a copy: it may leave
}

void WikiPages::pick(int window, const WikiThing& thing) {
    const auto it = windows_.find(window);
    if (it != windows_.end() && it->second.thing != thing) look_again(window, &thing);
}

void WikiPages::set_on(bool on) {
    if (on == on_) return;
    on_ = on;
    host_.write_on(on);
    if (!on && job_) job_->stop = true;
    pause_ = quiet_until_ = 0;
    std::vector<int> all;
    for (const auto& w : windows_) all.push_back(w.first);
    for (const int w : all) look_again(w, nullptr);
}

bool WikiPages::busy() const {
    return job_ || unsaved_ || saving_ || std::any_of(windows_.begin(), windows_.end(), [](const auto& w) { return w.second.waits; });
}

void WikiPages::tick() {
    if (saving_ && saving_->done) saving_.reset();
    if (job_ && job_->done) take();
    if (unsaved_ && !saving_) {
        unsaved_ = false;
        auto job = std::make_shared<Job>();
        if (host_.run([job, save = host_.save, text = memory_.save()] {
                try {
                    save(text);
                } catch (const std::exception&) {   // it is asked again next time
                }
                job->done = true;
            }))
            saving_ = std::move(job);
    }
    if (!job_) start();
}

void WikiPages::take() {
    const std::shared_ptr<Job> job = std::exchange(job_, nullptr);
    if (!job->page) {
        if (job->stop) return;
        // No internet, or a wiki that is too busy: quiet for a while, longer each time.
        pause_ = std::min(pause_ ? pause_ * 2 : kPauseMs, kLongestPauseMs);
        quiet_until_ = host_.ticks() + pause_;
        return;
    }
    pause_ = 0;
    memory_.put(job->thing, *job->page, host_.now());
    unsaved_ = true;
    std::vector<int> same;
    for (const auto& [id, w] : windows_)
        if (w.thing == job->thing) same.push_back(id);
    for (const int w : same) look_again(w, nullptr);
}

void WikiPages::start() {
    const uint64_t now = host_.ticks();
    Window* next = nullptr;
    for (auto& [id, w] : windows_) {
        if (!w.waits) continue;
        // During the quiet time nothing is put off for later: the next pick is the next try.
        if (now < quiet_until_) w.waits = false;
        else if (now - w.picked_at >= kWaitMs && (!next || w.order > next->order)) next = &w;
    }
    if (!next) return;
    next->waits = false;
    if (!host_.may_ask()) return;
    auto job = std::make_shared<Job>();
    job->thing = next->thing;
    if (host_.run([job, ask = host_.ask] {
            try {
                job->page = find_wiki_page(job->thing, ask, [&] { return job->stop.load(); });
            } catch (const std::exception&) {
                job->page.reset();
            }
            job->done = true;
        }))
        job_ = std::move(job);
}

// ------------------------------------------------------------- the program --

std::string read_wiki_file(const std::filesystem::path& file, uintmax_t most) {
    std::error_code ec;
    if (const uintmax_t size = std::filesystem::file_size(file, ec); ec || size > most) return {};
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

character::HttpResponse ask_wiki(const std::string& url) {
    if (!url.starts_with(std::string(kWikiAsk) + "?")) return {};
    character::HttpRules rules;
    rules.agent = "Mozilla/5.0";   // says neither who asks nor with what
    rules.timeout_ms = 5000;
    rules.total_ms = 10000;
    rules.max_body = kLongestWikiAnswer;
    rules.anonymous = true;
    return character::WinHttpClient(rules).get(url, {});
}

namespace {

/// CASTLEMIST_WIKI_ANSWERS: {"30703": [...], "Research Journal": [...]}, each the "results" of one
/// answer. What is not in it has no page.
void use_recorded(WikiHost& h, const std::filesystem::path& file) {
    auto answers = std::make_shared<std::unordered_map<std::string, std::string>>();
    const json j = json::parse(read_wiki_file(file, 16 * 1024 * 1024), nullptr, /*allow_exceptions=*/false);
    if (j.is_object())
        for (const auto& entry : j.items()) {
            const std::string& asked = entry.key();
            WikiQuestion q;
            if (!asked.empty() && asked.size() < 10 && asked.find_first_not_of("0123456789") == asked.npos) q.number = static_cast<uint32_t>(std::stoul(asked));
            else q.name = asked;
            json body;
            body["query"]["results"] = entry.value();
            (*answers)[wiki_question_url(q)] = body.dump();
        }
    h.read_on = [] { return true; };
    h.write_on = [](bool) {};
    h.may_ask = [] { return true; };
    h.ask = [answers](const std::string& url) {
        const auto it = answers->find(url);
        return character::HttpResponse{200, it == answers->end() ? R"({"query":{"results":[]}})" : it->second, ""};
    };
    h.run = [](const std::function<void()>& work) { return work(), true; };
    h.load = [] { return std::string(); };
    h.save = [](const std::string&) {};
    h.open = [](const std::string&) {};
}

} // namespace

bool use_recorded_wiki(WikiHost& h) {
    const wchar_t* file = _wgetenv(L"CASTLEMIST_WIKI_ANSWERS");
    if (!file || !*file) return false;
    use_recorded(h, file);
    return true;
}

} // namespace castlemist::ui::shell
