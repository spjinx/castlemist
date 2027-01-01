/// @file
/// @brief The Wiki button of the details: does the thing picked have a page on
///        wiki.guildwars2.com, and which.
/// @ingroup ui
///
/// Something picked is looked up a moment later, on a worker, one request at a time. A request
/// holds the thing's game number or its name, and nothing else: no key, no cookie, no name of
/// this program (docs/using/tools/settings.md has it in plain words). The answer is kept in a
/// small file. Without an answer there is no button, and nobody is told.
///
/// The wiki files a page's number, name and context ("Item", "Skin", "NPC") with Semantic
/// MediaWiki. Every context has numbers of its own, so a number counts only with a context that
/// fits. A name counts only when one page of the right kind has it.
///
/// The answer is not trusted: the address opened is made here from the page's name.

#pragma once

#include "castlemist/character/http.h"
#include "castlemist/ui/wiki_thing.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace castlemist::ui::shell {

/// Pages are asked for and opened here, and nowhere else.
inline constexpr const char* kWikiAsk = "https://wiki.guildwars2.com/api.php";
inline constexpr const char* kWikiPages = "https://wiki.guildwars2.com/wiki/";
inline constexpr size_t kLongestWikiAnswer = 256 * 1024;

// ---- pure: tested in tests/test_ui_wiki_pages.cpp

struct WikiQuestion {
    uint32_t number = 0;   ///< 0: by name
    std::string name;
    bool operator==(const WikiQuestion&) const = default;
};
/// What to ask for a thing, in this order, until one finds its page. None when there is nothing
/// to go by.
std::vector<WikiQuestion> wiki_questions(const WikiThing& thing);
std::string wiki_question_url(const WikiQuestion& question);

struct WikiAnswer {
    bool read = false;   ///< it was an answer; else it says nothing about the page
    std::string page;    ///< "Sunrise", "Slayer#achievement1"; "" when none fits
};
WikiAnswer read_wiki_answer(const character::HttpResponse& reply, const WikiThing& thing, const WikiQuestion& question);

/// The page's address, always under kWikiPages; "" for what cannot be a page's name.
std::string wiki_page_url(std::string_view page);
/// What the button's tip calls it: the name without the place on the page.
std::string wiki_page_name(std::string_view page);

/// Asks one question after the other. nullopt when the wiki did not answer, or @p stop said so.
std::optional<std::string> find_wiki_page(const WikiThing& thing,
                                          const std::function<character::HttpResponse(const std::string& url)>& ask,
                                          const std::function<bool()>& stop = {});

/// The answers so far. A "no" is asked again after some weeks, a page after half a year.
class WikiMemory {
public:
    static constexpr size_t kMost = 3000;   ///< the oldest go first
    static constexpr int64_t kDay = 24 * 60 * 60;
    static constexpr int64_t kNoDays = 21, kPageDays = 180;

    /// The page, "" for none; nullopt: not known, or too long ago.
    std::optional<std::string> find(const WikiThing& thing, int64_t now) const;
    void put(const WikiThing& thing, const std::string& page, int64_t now);
    size_t size() const { return kept_.size(); }
    std::string save() const;
    /// What save() wrote. Anything odd in it is left out.
    void load(std::string_view text);

private:
    struct Kept {
        std::string page;
        int64_t when = 0;
    };
    void trim();
    std::unordered_map<std::string, Kept> kept_;
};

// ---- the lookup

struct WikiHost {
    std::function<uint64_t()> ticks;   ///< milliseconds, for the waits
    std::function<int64_t()> now;      ///< Unix seconds
    std::function<bool()> read_on;
    std::function<void(bool)> write_on;
    std::function<bool()> may_ask;     ///< asked right before every request
    std::function<character::HttpResponse(const std::string& url)> ask;   ///< inside @p run
    std::function<bool(std::function<void()>)> run;                       ///< on another thread, later
    std::function<std::string()> load;                                    ///< the kept answers; "" for none
    std::function<void(const std::string& text)> save;                    ///< inside @p run
    std::function<void(const std::string& url)> open;
};
/// The program's own. With CASTLEMIST_WIKI_ANSWERS=<file> the answers come from that file: nothing
/// is asked, saved or opened, and the switch starts on.
WikiHost app_wiki_host();
/// The request itself: over https to kWikiAsk only, without cookies, sign-in or redirects, as "Mozilla/5.0".
character::HttpResponse ask_wiki(const std::string& url);
/// Answers from the file of CASTLEMIST_WIKI_ANSWERS; false when it is not set.
bool use_recorded_wiki(WikiHost& host);
/// The start of @p file, empty when it is larger than @p most bytes or not there.
std::string read_wiki_file(const std::filesystem::path& file, uintmax_t most);

/// One for the program; UI thread only. Windows tell it what they have picked.
class WikiPages {
public:
    static constexpr uint64_t kWaitMs = 300;            ///< after the last pick
    static constexpr uint64_t kPauseMs = 60 * 1000;     ///< without a request after one that failed
    static constexpr uint64_t kLongestPauseMs = 32 * kPauseMs;

    explicit WikiPages(WikiHost host);

    /// A window's place. @p changed runs when its page() is another one.
    int join(std::function<void()> changed);
    void leave(int window);

    /// What the window shows now. The same thing again changes nothing.
    void pick(int window, const WikiThing& thing);
    /// The page of what is picked; "" for no button.
    const std::string& page(int window) const;
    void open(int window) const;

    bool on() const { return on_; }
    void set_on(bool on);

    /// Several times a second while busy().
    void tick();
    bool busy() const;

private:
    struct Job;
    struct Window {
        std::function<void()> changed;
        WikiThing thing;
        std::string page;
        uint64_t picked_at = 0, order = 0;
        bool waits = false;   ///< to be asked
    };
    void look(Window& w);
    void look_again(int window, const WikiThing* thing);
    void take();
    void start();

    WikiHost host_;
    WikiMemory memory_;
    std::unordered_map<int, Window> windows_;
    std::shared_ptr<Job> job_, saving_;
    int next_ = 1;
    uint64_t order_ = 0, quiet_until_ = 0, pause_ = 0;
    bool on_ = true, loaded_ = false, unsaved_ = false;
};

/// The program's one, made at the first call.
WikiPages& wiki_pages();

} // namespace castlemist::ui::shell
