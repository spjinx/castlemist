/// @file
/// @brief The model behind Tools > Dialogs: what people in the game say aloud, as a list by kind and
///        place, the search in it, and the one picked as a script.
///
/// The dialogs and their words come from castlemist/format/talks.h. A worker reads; everything else
/// runs on the UI thread. The window itself is src/shell/talks_window.cpp.
#pragma once

#include "castlemist/format/talks.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/shell_content_tree.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

/// All dialogs with their words. Never changes once made.
struct TalkBook {
    talk::Talks talks;
    talk::Words words;
    std::vector<talk::Facts> facts;       ///< by place in talks.list, as the rest
    std::vector<uint32_t> place;          ///< in `places`
    std::vector<std::string> keys;        ///< what the search looks in, in lower case
    std::vector<uint32_t> order;          ///< those with a line to read first
    std::vector<std::string> places;      ///< the one with the most dialogs first; "" (not known) last
    size_t readable = 0;                  ///< dialogs with a line to read
    size_t lines = 0, open_lines = 0;
};
std::shared_ptr<const TalkBook> make_talk_book(talk::Talks talks, talk::Words words, const std::function<bool()>& stop = {});

struct TalkQuery {
    LinkSearch search;       ///< its words in lower case
    bool readable = false;   ///< only those with a line to read
    int kind = -1;           ///< a talk::Kind; -1: all
    int place = -1;          ///< in TalkBook::places; -1: all
};
/// What to show. A number finds the dialog of that number first, then those that say the text of that
/// number; the link of a text finds those that say it.
std::vector<uint32_t> view_talks(const TalkBook& book, const TalkQuery& query);

/// One row of the left side.
struct TalkGroup {
    std::string label;
    size_t count = 0;        ///< with the other choices as they are; the search does not count
    bool head = false;       ///< only a caption
    bool current = false;
    int kind = -1, place = -1;   ///< what a click sets; the other one stays
    bool by_place = false;
};
std::vector<TalkGroup> talk_groups(const TalkBook& book, const TalkQuery& query);

class TalkTool {
public:
    enum Changed : unsigned { Rows = 1, Status = 2, Detail = 4, Side = 8, Top = 16 };   ///< Top: to the row picked

    /// What the tool asks of the app. The tests use a made-up one.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::unique_ptr<ContentTreeSource>()> source;
        std::function<void(const cschema::ContentObjectId&)> open_object;   ///< the shell's window has these two
        std::function<void(uint32_t text)> open_spoken;
    };
    static Host app_host();

    struct Row {
        std::string title;       ///< the first line that can be read, else who speaks
        std::string about;       ///< who speaks, where, how many lines
        bool locked = false;     ///< no line can be read
        bool nameless = false;   ///< nor is it known who speaks: the title only says so
        uint32_t id = 0;
    };
    struct Picked {
        bool any = false;
        uint32_t id = 0;
        std::string title, line;       ///< who speaks; "Dialog 19516 · Story · Jade > City"
        std::string note;              ///< how much of it is locked
        std::vector<talk::Say> says;
    };

    explicit TalkTool(Host host);
    ~TalkTool();
    TalkTool(const TalkTool&) = delete;
    TalkTool& operator=(const TalkTool&) = delete;

    std::function<void(unsigned changed)> on_change;

    void start();
    void search(const std::string& typed);
    void only_readable(bool on);
    bool readable_only() const { return query_.readable; }
    const std::vector<TalkGroup>& groups() const { return groups_; }
    void pick_group(int at);

    size_t row_count() const { return rows_.size(); }
    Row row(size_t at) const;
    void pick(int row);
    int picked_row() const { return picked_row_; }
    /// What the star is of; nothing while nothing is picked.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks a favorite again, as soon as the list is read (favorite_things.h). The search and the
    /// filters go when they leave it out.
    void show_favorite(const std::string& kind, int64_t id);
    const std::string& typed() const { return typed_; }
    const Picked& picked() const { return picked_; }
    /// The whole dialog, to copy.
    std::string text() const { return talk::script_text(picked_.says); }
    void open_object() const;
    /// Finds a line of the one picked in Spoken lines, where it can be heard.
    void hear(int say) const;

    std::string status() const;
    std::string empty_text() const;
    bool busy() const { return reading_; }
    float progress() const;
    double read_ms() const { return read_ms_; }   ///< the last time (the tour's log)

private:
    struct Impl;
    void emit(unsigned changed);
    void read();
    void list();
    bool show_waiting();
    void open_row(int row);
    void timer(uintptr_t id);

    Host host_;
    std::shared_ptr<const TalkBook> book_;
    TalkQuery query_;
    std::string typed_, error_;
    FavoriteWait wait_;
    std::vector<TalkGroup> groups_;
    std::vector<uint32_t> rows_;       ///< in the book
    int picked_row_ = -1;
    int64_t picked_at_ = -1;           ///< in the book
    Picked picked_;
    uint64_t archive_ = 0;
    unsigned generation_ = 0;
    size_t packs_total_ = 0;
    double read_ms_ = 0;
    bool reading_ = false;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
