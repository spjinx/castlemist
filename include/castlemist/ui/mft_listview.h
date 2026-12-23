#ifndef GW2_MFT_LISTVIEW_H
#define GW2_MFT_LISTVIEW_H

#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include <windows.h>

#include "castlemist/db/asset_age.h"
#include "castlemist/native/gw2dat.h"

namespace castlemist::mft {

using SelectionCallback = std::function<void(uint32_t mft_index)>;

/// Creates an LVS_OWNERDATA report-view ListView. Because the control never
/// owns per-row data itself (only ever asked for the ~40 rows currently on
/// screen via LVN_GETDISPINFO), this scales to archives with hundreds of
/// thousands of MFT entries with no extra memory or up-front formatting cost.
HWND create(HWND parent, HINSTANCE instance, int control_id);

/// Binds the list to every asset (one row per distinct base_id) in data_gw2.
/// Must be called after the .dat file has finished loading. Selects (and so opens) the
/// first row, or with @p select_first false leaves no row selected and opens nothing.
void set_source(HWND listview, Gw2Dat& data_gw2, bool select_first = true);

/// Restricts the displayed rows to this set of base_ids (e.g. search results).
/// Pass an empty vector to go back to showing every asset. Leaves no row selected and
/// opens nothing: a search never loads an entry by itself, only a click (or a caller's
/// select_base_id / select_row) does.
void set_filter(HWND listview, std::vector<uint32_t> base_ids);

/// Selects and focuses one row, replacing the current selection. Raises the same
/// notification a mouse click would, so the preview follows -- but only when the row
/// was not selected already (a list view reports changes, not requests). No-op if out
/// of range.
void select_row(HWND listview, int row);

/// The row that shows @p base_index (an index into mft_base_id_data_list) in
/// @p display_order (row -> base index, as filtered and sorted), or -1.
int display_row_of(const std::vector<size_t>& display_order, size_t base_index);

/// Selects, focuses and scrolls to the row showing @p base_id, and opens it as a click
/// does: the selection callback runs even when that row was selected already (set_filter
/// lands on row 0, and re-selecting a selected row raises no notification -- why "Open
/// model" used to leave the old preview up). False when the list, as filtered, does not
/// show @p base_id.
bool select_base_id(HWND listview, uint32_t base_id);

/// The callback runs when a row opens: at once for a click (NM_CLICK / NM_DBLCLK, also on
/// a row already selected) and for select_row / select_base_id; for a selection the keyboard
/// moves (arrows, Page Up/Down, Home/End, type-ahead) once it has rested about 70 ms, so
/// holding a key opens only the row it stops on. A filter, a sort or a new source drops a
/// row still waiting.
void set_selection_callback(HWND listview, SelectionCallback callback);

/// Optional provider for the Type/Container columns (filled from a loaded index
/// DB). Return false to leave the cells blank. Pass an empty function to clear.
using MetadataProvider = std::function<bool(uint32_t base_id, std::wstring& type, std::wstring& container)>;
void set_metadata_provider(HWND listview, MetadataProvider provider);

/// Optional provider for the "Uncompressed" column. The MFT's own uncompressed_size
/// field is 0 for every COMPRESSED entry (99.4% of a retail Gw2.dat -- ArenaNet only
/// fills it when comp_flag == 0), so that column reads 0 almost everywhere. When an
/// index DB is loaded it knows the real decompressed size, so hand it in here.
/// Return false to fall back to the MFT field. Also drives that column's sorting.
using SizeProvider = std::function<bool(uint32_t base_id, uint64_t& uncompressed_size)>;
void set_size_provider(HWND listview, SizeProvider provider);

/// Optional provider for the "Name" column: the in-game name of what uses this
/// asset (an item, skin, map, ...), given the row's fileIds. `fetch` is false
/// while sorting -- answer from what is already known, queue no lookups.
/// Return false to leave the cell blank. Also drives that column's sorting.
using NameProvider = std::function<bool(const std::vector<uint32_t>& file_ids, bool fetch, std::wstring& name)>;
void set_name_provider(HWND listview, NameProvider provider);

/// Optional provider for a developer asset path, between API names and guesses.
/// The returned path is used immediately. Return nullptr when the row has no path.
using AssetPathProvider = std::function<const std::wstring*(uint32_t base_id)>;
void set_asset_path_provider(HWND listview, AssetPathProvider provider);

/// A content folder's name: whole ("Gw2.Common.Effect.MTX", the row's tooltip), and as the
/// Name cell shows it behind the asset marker ("Effect.MTX").
struct ContentFolderName {
    std::wstring full;
    std::wstring label;
};

/// Optional provider for the content folder of an object that uses the row's files. Asked
/// last: a folder says less than a game name, an asset path or a guess, so it shows only
/// while the row has none of those (a guess that arrives later replaces it).
/// The returned name is used immediately. Return nullptr when the row has none.
using ContentFolderProvider = std::function<const ContentFolderName*(const std::vector<uint32_t>& file_ids)>;
void set_content_folder_provider(HWND listview, ContentFolderProvider provider);

/// Optional provider for a GUESSED name (name_guess.h), asked only for rows with
/// neither an API name nor an asset path. The list shows it as "~ <text>" in the theme's
/// subtle (grey) colour -- the selected or hot row keeps the control's own text
/// colour -- and sorts guessed rows after named ones. `fetch` as above: false =
/// answer from what is known, start no work. Return false to leave the cell blank.
///
/// `shown` is asked from custom draw, which must not start or load anything: true
/// when the row's Name cell shows a guess, from cached state only.
///
/// Sorting by Name is a snapshot of what is known when the sort is applied: a
/// guess (or name) that arrives later fills its cell in place, and the rows move
/// only when the sort is applied again (click the header).
using GuessProvider = std::function<bool(uint32_t base_id, bool fetch, std::wstring& text)>;
using GuessShownPeek = std::function<bool(uint32_t base_id, const std::vector<uint32_t>& file_ids)>;
void set_guess_provider(HWND listview, GuessProvider provider, GuessShownPeek shown);

/// Optional provider for the "Era" and "First seen" columns (castlemist/db/asset_age.h):
/// the base's age, from an immutable AssetAges built off the UI thread. It is a lookup,
/// never a load: the list asks it while painting (to grey an estimated era) and once per
/// row when sorting by either column. Return false to leave both cells blank.
///  - Era: "~ <era name>" in the subtle (grey) colour while the era is an estimate
///    (AgeEvidence::LowestFileIdEstimate -- the only kind today); blank when unknown.
///    Sorts by era, then lowest fileId; unknown rows last in either direction.
///  - First seen: "baseline" for revision 0 (present when recording started, so not a
///    date), the observation date for a later revision, blank with no history. Sorts by
///    revision, baseline first; unknown rows last in either direction.
/// Like Name, a sort is a snapshot: installing or clearing the provider redraws the cells
/// but moves no row (the selection keeps pointing at the entry on show); clicking the
/// header again sorts by the new data. Pass an empty function to clear (both columns go
/// blank).
using AgeProvider = std::function<bool(uint32_t base_id, castlemist::db::AssetAge& age)>;
void set_age_provider(HWND listview, AgeProvider provider);

/// Redraws the rows on screen, without erasing, for data that changed under the
/// visible cells (names, guesses) when there is no telling which rows. Cheaper than
/// invalidating the whole control, and rows off screen are drawn when they scroll in.
void redraw_visible_rows(HWND listview);

/// Redraws only the rows on screen that show one of @p base_ids (a batch of names or
/// guesses that arrived): nothing at all when none of them is on screen. Returns how
/// many rows it redrew.
size_t redraw_rows_showing(HWND listview, const std::vector<uint32_t>& base_ids);

/// The Name cell of @p base_id's row as this list draws it, from the same providers and
/// in the same tiers (API name, asset path leaf, guess, content folder): the browser shell's
/// list shows the classic list's names this way. @p fetch asks the providers for what
/// they do not have yet (a name request, a guess job), as painting a row does.
/// @p path receives the asset path an AssetPath name came from, or a Folder's whole
/// name. Pending: no name yet, but a name request is out (text is empty).
enum class RowNameTier : uint8_t { Api, AssetPath, Guess, Folder, Blank, Pending };
RowNameTier row_name_of(HWND listview, uint32_t base_id, bool fetch, std::wstring& text, std::wstring* path = nullptr);

/// Called after redraw_visible_rows (@p base_ids null: any row may read differently)
/// and redraw_rows_showing (the base ids that changed), so a second view of the same
/// rows (the browser shell's list) can redraw too. One observer; empty clears it.
using RedrawObserver = std::function<void(HWND listview, const std::vector<uint32_t>* base_ids)>;
void set_redraw_observer(RedrawObserver observer);

/// Called by set_filter with the base ids it was given (empty: every row), after the
/// list has applied them. One observer; empty clears it.
using FilterObserver = std::function<void(HWND listview, const std::vector<uint32_t>& base_ids)>;
void set_filter_observer(FilterObserver observer);

/// Forward WM_NOTIFY messages here from the parent window when
/// notify->hwndFrom is this listview's HWND.
LRESULT handle_notify(HWND listview, NMHDR* notify);

} // namespace castlemist::mft

#endif // GW2_MFT_LISTVIEW_H
