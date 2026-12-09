/// @file
/// @brief The file list's Era / First seen cells, sort keys and filters (detail/asset_age_view.h).

#include "detail/asset_age_view.h"

#include <algorithm>
#include <chrono>
#include <cwchar>
#include <utility>

namespace castlemist::ui {
std::wstring utf8_to_wide(const std::string& s);  // app_state.h; no window state
}

namespace castlemist::ui::age {

namespace {

// Era names are UTF-8 (asset_age.h); the list and the combos are wide.
std::wstring widen(const std::string& s) { return castlemist::ui::utf8_to_wide(s); }

bool era_known(const AssetAge& a, size_t era_count) {
    return a.era >= 0 && static_cast<size_t>(a.era) < era_count;
}

const ArchiveRevision* find_revision(const std::vector<ArchiveRevision>& revisions, int index) {
    for (const ArchiveRevision& r : revisions)
        if (r.index == index) return &r;
    return nullptr;
}

} // namespace

bool era_is_estimate(const AssetAge& a) {
    return a.era >= 0 && a.evidence == castlemist::db::AgeEvidence::LowestFileIdEstimate;
}

std::wstring era_cell(const AssetAge& a, const std::vector<ReleaseEra>& eras) {
    if (!era_known(a, eras.size())) return {};
    std::wstring name = widen(eras[static_cast<size_t>(a.era)].name);
    return era_is_estimate(a) ? L"~ " + name : name;
}

std::wstring utc_date(int64_t utc_seconds) {
    if (utc_seconds <= 0) return {};
    // Days since 1970-01-01 to a proleptic Gregorian date (H. Hinnant's civil_from_days):
    // pure arithmetic, so no locale, time zone or CRT gmtime variant is involved.
    const int64_t days = utc_seconds / 86400;
    const int64_t z = days + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    const int64_t d = doy - (153 * mp + 2) / 5 + 1;
    const int64_t m = mp < 10 ? mp + 3 : mp - 9;
    const int64_t y = yoe + era * 400 + (m <= 2 ? 1 : 0);
    if (y > 9999) return {};
    wchar_t buf[16];
    swprintf(buf, 16, L"%04lld-%02lld-%02lld", static_cast<long long>(y), static_cast<long long>(m),
             static_cast<long long>(d));
    return buf;
}

std::wstring first_seen_cell(const AssetAge& a) {
    if (a.first_observed_revision < 0) return {};
    if (a.first_observed_revision == 0) return L"baseline";
    std::wstring date = utc_date(a.first_observed_utc);
    if (!date.empty()) return date;
    return L"revision " + std::to_wstring(a.first_observed_revision);
}

uint64_t era_sort_key(const AssetAge& a) {
    if (a.era < 0) return kUnknownKey;
    return (static_cast<uint64_t>(static_cast<uint32_t>(a.era)) << 32) | a.min_file_id;
}

uint64_t first_seen_sort_key(const AssetAge& a) {
    if (a.first_observed_revision < 0) return kUnknownKey;
    return static_cast<uint64_t>(a.first_observed_revision);
}

void sort_by_age(std::vector<size_t>& order, const std::function<uint32_t(size_t)>& base_id_of,
                 const AgeLookup& get, AgeColumn column, bool ascending) {
    if (!get) return;
    // (key, base index) pairs: the provider runs once per row here, never in the
    // comparator, and the comparator touches only this one contiguous buffer.
    std::vector<std::pair<uint64_t, size_t>> keyed;
    keyed.reserve(order.size());
    AssetAge a;
    for (size_t base_index : order) {
        a = AssetAge{};
        uint64_t key = kUnknownKey;
        if (get(base_id_of(base_index), a))
            key = column == AgeColumn::Era ? era_sort_key(a) : first_seen_sort_key(a);
        keyed.emplace_back(key, base_index);
    }
    std::sort(keyed.begin(), keyed.end(), [ascending](const auto& x, const auto& y) {
        const bool xu = x.first == kUnknownKey, yu = y.first == kUnknownKey;
        if (xu != yu) return yu;                       // unknown last, either direction
        if (!xu && x.first != y.first) return ascending ? x.first < y.first : x.first > y.first;
        return x.second < y.second;                    // ties and unknowns: base-index order
    });
    for (size_t i = 0; i < keyed.size(); ++i) order[i] = keyed[i].second;
}

std::vector<std::wstring> era_filter_labels(const std::vector<ReleaseEra>& eras) {
    std::vector<std::wstring> out;
    out.reserve(eras.size() + 2);
    out.push_back(L"Era: all");
    for (const ReleaseEra& e : eras) out.push_back(L"~ " + widen(e.name));
    out.push_back(L"Era: unknown");
    return out;
}

int era_filter_value(int item, size_t era_count) {
    if (item <= 0) return kEraAll;
    if (static_cast<size_t>(item) <= era_count) return item - 1;
    if (static_cast<size_t>(item) == era_count + 1) return kEraUnknown;
    return kEraAll;
}

std::vector<std::wstring> seen_filter_labels() {
    // Distinct in their first words: the closed combo can be ~150 px wide.
    return {L"Seen: any", L"New this update", L"New + reused bytes"};
}

SeenFilter seen_filter_value(int item) {
    switch (item) {
    case 1: return SeenFilter::NewInLatest;
    case 2: return SeenFilter::NewInLatestWithReuse;
    default: return SeenFilter::Any;
    }
}

std::vector<uint32_t> filter_by_age(const std::vector<uint32_t>& candidates, const AgeFilter& filter,
                                    const AgeLookup& get, const std::vector<uint32_t>& new_sorted) {
    if (!filter.active()) return candidates;
    std::vector<uint32_t> out;
    if (filter.seen != SeenFilter::Any && new_sorted.empty()) return out;
    AssetAge a;
    for (uint32_t base_id : candidates) {
        if (filter.seen != SeenFilter::Any && !std::binary_search(new_sorted.begin(), new_sorted.end(), base_id))
            continue;
        if (filter.era != kEraAll) {
            a = AssetAge{};
            const bool have = get && get(base_id, a);
            const int era = have ? a.era : kEraUnknown;
            if (filter.era == kEraUnknown ? era >= 0 : era != filter.era) continue;
        }
        out.push_back(base_id);
    }
    return out;
}

std::vector<uint32_t> query_then_filter_by_age(const RowQuery& query, int cap, const AgeFilter& filter,
                                               const AgeLookup& get, const std::vector<uint32_t>& new_sorted) {
    if (!query) return {};
    if (!filter.active()) return query(cap);
    // The age predicate first, the cap after: capping the query would drop every match
    // past its first cap rows.
    std::vector<uint32_t> out = filter_by_age(query(-1), filter, get, new_sorted);
    if (cap >= 0 && out.size() > static_cast<size_t>(cap)) out.resize(static_cast<size_t>(cap));
    return out;
}

AgeControls age_controls(AgeState state, int built_revision) {
    AgeControls c;
    switch (state) {
    case AgeState::NoIndex:
        c.era_placeholder = L"Era: needs an index";
        c.seen_placeholder = L"Seen: needs an index";
        break;
    case AgeState::Building:
        c.era_placeholder = L"Era: working...";
        c.seen_placeholder = L"Seen: working...";
        break;
    case AgeState::Failed:
        c.era_placeholder = L"Era: unavailable";
        c.seen_placeholder = L"Seen: unavailable";
        break;
    case AgeState::Ready:
        c.era_enabled = true;
        c.seen_enabled = built_revision >= 1;
        if (built_revision < 0) c.seen_placeholder = L"Seen: no history";
        else if (built_revision == 0) c.seen_placeholder = L"Seen: baseline only";
        break;
    }
    return c;
}

std::wstring details_text(bool have, const AssetAge& a, const std::vector<ReleaseEra>& eras,
                          const std::vector<ArchiveRevision>& revisions, int built_revision,
                          const std::wstring& unavailable) {
    std::wstring t = L"\r\n--- Release dating ---\r\n";
    if (!unavailable.empty()) return t + unavailable + L"\r\n";
    if (!have) return t + L"Not in the index's dating data.\r\n";

    if (era_known(a, eras.size())) {
        t += L"Era: " + widen(eras[static_cast<size_t>(a.era)].name);
        if (era_is_estimate(a)) t += L" (estimated from lowest fileId " + std::to_wstring(a.min_file_id) + L")";
    } else {
        t += a.min_file_id == 0 ? L"Era: unknown (no fileId routes to it)" : L"Era: unknown";
    }
    t += L"\r\n";

    if (built_revision < 0) {
        // No history for this index (none, unreadable, or it was not recorded).
        t += L"First seen: unknown (no observation history for this index)\r\n";
        t += L"Last changed: unknown\r\n";
        return t;
    }
    if (a.min_file_id == 0) {
        // The base is in the index but no fileId routes to it: the history tracks fileIds.
        t += L"First seen: none (no fileId routes to it)\r\n";
        t += L"Last changed: none (no fileId routes to it)\r\n";
        return t;
    }
    // First seen is the lowest fileId's observation; Last changed covers every fileId.
    const std::wstring lowest = L"lowest fileId " + std::to_wstring(a.min_file_id);
    if (a.first_observed_revision < 0) {
        t += L"First seen: unknown (" + lowest + L")\r\n";
    } else if (a.first_observed_revision == 0) {
        t += L"First seen: baseline (" + lowest +
             L" already present when this install started recording; true age unknown)\r\n";
    } else {
        std::wstring date = utc_date(a.first_observed_utc);
        t += L"First seen: " + (date.empty() ? std::wstring(L"?") : date) + L" (revision " +
             std::to_wstring(a.first_observed_revision) + L", " + lowest + L")\r\n";
    }

    if (a.last_changed_revision < 0) {
        t += L"Last changed: not since the baseline\r\n";
    } else {
        const ArchiveRevision* r = find_revision(revisions, a.last_changed_revision);
        std::wstring date = r ? utc_date(r->observed_at_utc) : std::wstring();
        t += L"Last changed: " + (date.empty() ? std::wstring(L"?") : date) + L" (revision " +
             std::to_wstring(a.last_changed_revision) + L")\r\n";
    }
    return t;
}

AssetAgesResult run_asset_age_job(const std::filesystem::path& index_db, int64_t now_utc,
                                  const std::string& expected_revision, const std::atomic<bool>* cancel) {
    AssetAgesResult r;
    r.index_path = index_db.wstring();
    auto cancelled = [&](const char* where) {
        if (!cancel || !cancel->load()) return false;
        r.ages.reset();
        r.cancelled = true;
        r.error = std::string("cancelled ") + where;
        return true;
    };
    try {
        if (cancelled("before reading the index")) return r;
        std::string err;
        std::unique_ptr<castlemist::db::ArchiveHistory> history =
            castlemist::db::ArchiveHistory::open(castlemist::db::ArchiveHistory::default_path(index_db), err);
        if (!history) {
            r.history_error = err.empty() ? "could not open the observation history" : err;
        } else {
            err.clear();
            // On failure keep the store: what it recorded before still dates the earlier
            // revisions.
            // The expected revision is checked on the snapshot record() copies from.
            if (!history->record(index_db, now_utc, err, nullptr, expected_revision))
                r.history_error = err.empty() ? "could not record this index in the history" : err;
        }
        if (cancelled("after recording the index")) return r;
        auto ages = std::make_shared<castlemist::db::AssetAges>();
        err.clear();
        if (!ages->build(index_db, history.get(), err, expected_revision)) {
            r.error = err.empty() ? "the dating data could not be built" : err;
            return r;
        }
        // build() keeps era estimates when the history cannot be read; it says why.
        if (!err.empty() && r.history_error.empty()) r.history_error = err;
        // The revisions give "Last changed" its dates; the ages refer to them by index.
        if (history) r.revisions = history->revisions();
        history.reset();  // close its file now: nothing below reads it
        if (cancelled("after building the dating data")) return r;
        r.built_revision = ages->built_revision();
        const int built = r.built_revision;
        if (built >= 1) {
            r.new_in_built = ages->bases_added_in(built, false);
            r.new_in_built_reuse = ages->bases_added_in(built, true);
            // The filters binary-search these; the contract says ascending, make sure.
            if (!std::is_sorted(r.new_in_built.begin(), r.new_in_built.end()))
                std::sort(r.new_in_built.begin(), r.new_in_built.end());
            if (!std::is_sorted(r.new_in_built_reuse.begin(), r.new_in_built_reuse.end()))
                std::sort(r.new_in_built_reuse.begin(), r.new_in_built_reuse.end());
        }
        r.ages = std::move(ages);
    } catch (const std::exception& e) {
        r.ages.reset();
        r.error = e.what();
    } catch (...) {
        r.ages.reset();
        r.error = "unexpected error";
    }
    return r;
}

std::wstring job_status_text(const AssetAgesResult& r) {
    if (!r.ages) {
        std::wstring why = widen(r.error);
        if (!why.empty() && why.back() != L'.') why += L'.';
        return L"Release dating unavailable: " + why + L" The Era and First seen columns stay blank.";
    }
    std::wstring t = L"Release dating: " + std::to_wstring(r.ages->size()) +
                     L" assets, eras estimated from the lowest fileId; ";
    if (r.revisions.empty()) {
        t += L"no observation history.";
    } else {
        t += std::to_wstring(r.revisions.size()) +
             (r.revisions.size() == 1 ? L" recorded revision" : L" recorded revisions");
        if (r.built_revision < 0)
            t += L", this index not among them (First seen and \"new this update\" are unavailable)";
        else if (r.built_revision == 0)
            t += L"; this index is the baseline (\"new this update\" needs the next one)";
        else if (static_cast<size_t>(r.built_revision) + 1 < r.revisions.size())
            t += L"; this index is revision " + std::to_wstring(r.built_revision) + L", not the newest";
        t += L".";
    }
    if (!r.history_error.empty()) {
        t += L" History: " + widen(r.history_error);
        if (t.back() != L'.') t += L'.';
    }
    return t;
}

bool FileGate::enter_reader(const std::atomic<bool>& cancel) {
    std::unique_lock<std::mutex> lock(mu_);
    while (publishing_) {
        if (cancel.load()) return false;
        // Polls the flag: whoever sets it need not know this gate.
        cv_.wait_for(lock, std::chrono::milliseconds(25));
    }
    if (cancel.load()) return false;
    ++readers_;
    return true;
}

void FileGate::leave_reader() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (readers_ > 0) --readers_;
    }
    cv_.notify_all();
}

void FileGate::begin_publish() {
    std::lock_guard<std::mutex> lock(mu_);
    publishing_ = true;
}

bool FileGate::wait_no_readers(const std::atomic<bool>* cancel, unsigned timeout_ms) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    std::unique_lock<std::mutex> lock(mu_);
    while (readers_ > 0) {
        if (cancel && cancel->load()) return false;
        if (std::chrono::steady_clock::now() >= until) return false;
        cv_.wait_for(lock, std::chrono::milliseconds(25));
    }
    return true;
}

void FileGate::end_publish() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        publishing_ = false;
    }
    cv_.notify_all();
}

int FileGate::readers() const {
    std::lock_guard<std::mutex> lock(mu_);
    return readers_;
}

bool FileGate::publishing() const {
    std::lock_guard<std::mutex> lock(mu_);
    return publishing_;
}

} // namespace castlemist::ui::age
