/// @file
/// @brief The "Filters" panel over the browser's list (shell_fact_filter.h).

#include "castlemist/ui/shell_fact_filter.h"

#include "castlemist/db/index_db.h"

#include <algorithm>

namespace castlemist::ui::shell {

std::shared_ptr<const db::FactTable> FactSource::table(std::string* why) {
    std::lock_guard<std::mutex> lock(m_);
    const db::ConnectionState s = db::connection_state();
    const db::ChangeToken token = db::change_token(s.connection);
    if (!s.usable || !token.current) {
        table_ = nullptr;
        connection_ = 0;
        if (why) *why = "There is no index yet.";
        return nullptr;
    }
    if (table_ && connection_ == s.connection && version_ == token.version) return table_;
    table_ = db::load_fact_table(why);
    connection_ = s.connection;
    version_ = token.version;
    return table_;
}

FactOutcome apply_facts(const Catalog& c, const FactQuery& q, std::shared_ptr<const db::FactTable> table,
                        std::vector<uint32_t>& view) {
    FactOutcome out;
    out.table = std::move(table);
    if (!q.any()) return out;
    if (!out.table) {
        if (!q.filters.empty()) view.clear();
        return out;
    }
    const db::FactTable& t = *out.table;
    out.stale = !db::facts_ready(t, q.filters);
    if (out.stale) {
        view.clear();
        return out;
    }
    if (!q.filters.empty())
        std::erase_if(view, [&](uint32_t row) {
            const db::FactMatch m = db::fact_match(t, q.filters, c.base_id[row], c.size[row]);
            out.unread += m == db::FactMatch::Unread;
            return m != db::FactMatch::Yes;
        });
    if (q.sort && t.has(db::fact_def(*q.sort).group)) {
        struct Keyed {
            double key;
            uint32_t row;
        };
        std::vector<Keyed> keyed;
        keyed.reserve(view.size());
        for (const uint32_t row : view) {
            const auto v = t.value(*q.sort, c.base_id[row], c.size[row]);
            // Without a value it goes last, whichever way the list runs.
            const double none = q.most_first ? -1 : 1e300;
            keyed.push_back({v.state == db::FactTable::State::Has ? v.number : none, row});
        }
        std::stable_sort(keyed.begin(), keyed.end(), [&](const Keyed& a, const Keyed& b) {
            return q.most_first ? a.key > b.key : a.key < b.key;
        });
        for (size_t i = 0; i < view.size(); ++i) view[i] = keyed[i].row;
        out.column = q.sort;
    }
    return out;
}

bool fact_group_fits(const Catalog& c, int node, db::FactGroup group) {
    if (group == db::FactGroup::Any || node <= 0 || node >= static_cast<int>(c.nodes.size())) return true;
    // Favorites holds files of every kind.
    if (c.nodes[static_cast<size_t>(node)].special == NodeSpecial::Favorites) return true;
    const std::string path = c.path_of_node(node);
    const std::string_view root = std::string_view(path).substr(0, path.find(" / "));
    return root == (group == db::FactGroup::Model ? "Models" : "Textures");
}

std::optional<db::FactFilter> FactPanel::Row::filter() const {
    const db::FactDef& d = db::fact_def(fact);
    if (d.kind == db::FactKind::YesNo) return db::FactFilter{fact, db::FactOp::Is, yes ? 1.0 : 0.0, {}};
    if (d.kind == db::FactKind::Choice) {
        if (text.empty()) return std::nullopt;
        return db::FactFilter{fact, db::FactOp::Is, 0, text};
    }
    const auto n = db::read_fact_number(text);
    if (!n) return std::nullopt;
    return db::FactFilter{fact, op, *n, {}};
}

bool FactPanel::Row::bad() const {
    return db::fact_def(fact).kind == db::FactKind::Number && text.find_first_not_of(' ') != std::string::npos &&
           !db::read_fact_number(text);
}

void FactPanel::set_place(const Catalog* c, int node) {
    offered_.clear();
    for (const db::FactDef& d : db::fact_defs())
        if (!c || fact_group_fits(*c, node, d.group)) offered_.push_back(d.fact);
}

bool FactPanel::fits(db::Fact f) const { return std::find(offered_.begin(), offered_.end(), f) != offered_.end(); }

std::vector<db::Fact> FactPanel::sorts() const {
    std::vector<db::Fact> out;
    for (const db::Fact f : offered_)
        if (db::fact_def(f).kind == db::FactKind::Number) out.push_back(f);
    return out;
}

void FactPanel::add() {
    Row r;
    if (!offered_.empty()) r.fact = offered_.front();
    for (const db::Fact f : offered_)
        if (std::none_of(rows_.begin(), rows_.end(), [&](const Row& x) { return x.fact == f; })) {
            r.fact = f;
            break;
        }
    rows_.push_back(r);
}

void FactPanel::remove(size_t row) {
    if (row < rows_.size()) rows_.erase(rows_.begin() + static_cast<std::ptrdiff_t>(row));
}

void FactPanel::clear() {
    rows_.clear();
    sort.reset();
    most_first = true;
}

void FactPanel::set_fact(size_t row, db::Fact f) {
    if (row >= rows_.size() || rows_[row].fact == f) return;
    // A number stays with its unit: 2,048 pixels are not 2,048 metres.
    rows_[row] = Row{};
    rows_[row].fact = f;
}
void FactPanel::set_op(size_t row, db::FactOp op) {
    if (row < rows_.size()) rows_[row].op = op;
}
void FactPanel::set_text(size_t row, std::string text) {
    if (row < rows_.size()) rows_[row].text = std::move(text);
}
void FactPanel::set_yes(size_t row, bool yes) {
    if (row < rows_.size()) rows_[row].yes = yes;
}

FactQuery FactPanel::query() const {
    FactQuery q;
    for (const Row& r : rows_)
        if (fits(r.fact))
            if (auto f = r.filter()) q.filters.push_back(std::move(*f));
    if (sort && fits(*sort)) q.sort = sort;
    q.most_first = most_first;
    return q;
}

std::string matches_text(size_t count) {
    if (!count) return "No matches";
    return db::fact_number_text(static_cast<double>(count)) + (count == 1 ? " match" : " matches");
}

std::string fact_note(const FactOutcome& o, const FactQuery& q) {
    if (!q.any()) return {};
    if (!o.table) return o.trouble.empty() ? "The index could not be read." : o.trouble;
    if (o.stale) return "Your index does not know this yet. Update it once to use these filters.";
    if (q.sort && !o.column) return "Your index does not know this yet. Update it once to sort by it.";
    return db::unread_text(o.unread, q.filters);
}

} // namespace castlemist::ui::shell
