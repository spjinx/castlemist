/// @file
/// @brief What the browser shell (the Slint window, src/shell/) may ask of the
///        classic application: the one door between the two.
/// @ingroup ui
///
/// The classic application state (AppState, every native window, every worker)
/// stays where it is, in the ui layer. The shell never touches it directly: it
/// starts the classic window *embedded* (a child of the shell's window that shows
/// only the preview and info panes), places it, asks it for names, filters and the
/// entry on show, runs its commands, and listens to its events through one sink.
/// See docs/superpowers/plans/2026-12-18-slint-shell.md §3.1.
///
/// Every function here runs on the UI thread, the one that owns the windows.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/ui/shell_viewers.h"
#include "castlemist/ui/sliced.h"

namespace castlemist::ui::shell {

// ----------------------------------------------------------------- events --

enum class EventKind {
    ArchiveInstalled,  ///< a Gw2.dat was opened (text: its path)
    IndexChanged,      ///< an index was opened, refused or closed
    IndexOpening,      ///< an index that may answer is being opened (readable_index); IndexChanged follows
    NamesChanged,      ///< names or guesses arrived (base_ids; all: any visible row)
    EntryOpened,       ///< an entry started loading (mft_index), from any source
    EntryApplied,      ///< its preview is on show, or failed (mft_index)
    StatusText,        ///< the classic status line changed (text)
    Busy,              ///< the classic progress bar was shown (busy true), moved or hidden
    IndexBuild,        ///< an index build started, went on or ended (index_build_state)
    DataBadge,         ///< the data-status badge changed (text)
    FilterResult,      ///< the classic filters produced base_ids (empty: no restriction)
    ThemeChanged,      ///< the palette changed
    CoreClosing,       ///< the classic window is about to go: stop now what still draws or reads (not queued)
    CoreClosed,        ///< the classic window is gone: the shell should end its loop
};

struct Event {
    EventKind kind;
    std::vector<uint32_t> base_ids;
    bool all = false;
    uint32_t mft_index = 0;
    std::wstring text;
    bool busy = false;
    float progress = -1.0f;  ///< Busy: 0..1, or below 0 while the bar has no position
    uint64_t archive_gen = 0;  ///< archive_generation() when the event was raised (notify sets it)
};

using EventSink = std::function<void(const Event&)>;
/// One sink; empty clears it. Events arrive on the UI thread.
void set_event_sink(EventSink sink);
/// Delivers @p e to the sink, if there is one (the classic code calls this), with
/// Event::archive_gen set to the archive generation of that moment.
void notify(const Event& e);
/// New at every archive the classic side installs (0 before the first). The classic
/// side swaps an archive at once, and the ArchiveInstalled event that reports it is
/// handled a turn of the loop later: a base id picked from the rows of one generation
/// is opened only while archive_generation() still names it.
uint64_t archive_generation();
/// Starts the next generation: the classic code calls this as it swaps the archive.
void next_archive_generation();

// ------------------------------------------------------- start and finish --

/// True when a GW2_* headless debug hook is set: those run in the classic window,
/// exactly as before, so the shell steps aside.
bool headless_hook_requested();
/// True when the classic window was asked for: --classic on the command line,
/// CASTLEMIST_SHELL=classic, or "Use the classic window next time".
bool classic_requested();
bool classic_next_time();
void set_classic_next_time(bool on);

/// Process setup (theme, fonts, common controls, OLE, window classes) and the
/// classic window, created as a child of @p shell_window. Null on failure.
HWND start_core(HINSTANCE instance, HWND shell_window);
/// Then its picture and its model view, one per call, so that the window answers in between:
/// true when there was one left to make. Nothing may be opened in it before.
bool start_core_view();
/// Starts what the window will need and other threads can make: call it before the window exists.
void prepare_ahead();
/// It is ready: start_core_view() has nothing to wait for.
bool prepared();
/// What the classic startup does once its window shows: the command line
/// (Gw2.dat, baseId), the index autoload, the data-status check and the setup offer.
/// Gw2.dat and the index are read in the background; @p then runs once the command line's
/// archive is open (at once without one), while the index may still be on its way.
void finish_startup(std::function<void()> then);
/// Asks the classic window to close (it may ask about a running export, or wait
/// for an index job); CoreClosed follows when it does.
void request_close();
/// An index build is going on; the command that starts one would cancel it.
bool index_build_running();
/// What the status bar shows of it.
struct IndexBuildState {
    bool running = false;
    bool can_stop = false;   ///< not in its last moments, and not asked already
    float part = -1.0f;      ///< 0..1 of its time, or below 0 while that cannot be told
};
IndexBuildState index_build_state();
/// Asks it to stop. The index in use stays, and the next build goes on from there.
void stop_index_build();
/// The classic run()'s tail, after the shell's loop ended: joins the workers and
/// returns the exit code (or ends the process when a worker cannot be joined).
int shutdown_core();
/// What the mirrored status controls say now (the events only report changes).
std::wstring status_text();
std::wstring data_badge_text();
bool busy();
/// The classic window and its menu bar (File, View, the windows by subject, Help with the
/// shell's own items), null before start_core.
HWND core_window();
HMENU core_menu();
/// The dark or light title bar for @p top, as the theme says.
void apply_titlebar(HWND top);

// ----------------------------------------------------------------- layout --

/// Moves the classic window over @p r (shell client pixels) and shows it.
void place_core(const RECT& r);
void hide_core();
/// The preview pane's tabs, as the shell numbers them.
enum class PreviewTab : int { Preview = 0, Structure = 1, Hex = 2, Raw = 3 };
void set_preview_tab(PreviewTab tab);
PreviewTab preview_tab();

// ------------------------------------------------------------------ data --

bool archive_loaded();
std::wstring archive_path();
/// Opens the Gw2.dat at @p path as File > Open does (the shell's tours use it): the
/// archive is swapped before this returns, and ArchiveInstalled follows. False, after
/// a message box, when it could not be read.
bool open_archive(const std::wstring& path);
/// Every base id of the open archive, ascending (the catalogue without an index).
/// The archive's base ids; with @p sorted false in the MFT's order, duplicates kept, for a
/// caller that sorts them elsewhere (build_catalog on the catalogue worker).
std::vector<uint32_t> archive_base_ids(bool sorted = true);
std::vector<uint32_t> file_ids_of_base(uint32_t base_id);
/// The base id file id @p file_id maps to, or 0.
uint32_t base_of_file_id(uint32_t file_id);
bool index_open();
/// The connection (db::ConnectionState) of the index the category tree can be read from, 0 without
/// one: already while the classic window still reads its own columns (EventKind::IndexOpening).
uint64_t readable_index();

/// The Name cell of a base id, as the classic list draws it (mft::row_name_of).
struct RowName {
    std::string text;
    bool guess = false;
    bool pending = false;  ///< no name yet, a request is out
    std::string path;      ///< the asset path an asset-path name came from, or the whole folder name
    bool folder = false;   ///< text is only the content folder of something that uses the file
};
RowName row_name(uint32_t base_id, bool fetch);
/// Every base id row_name(base, false) may have a text for, sorted: for all others it has none.
std::vector<uint32_t> named_bases();
/// The same in slices, into @p out; to be dropped when names_epoch() moves.
Sliced list_named_bases(std::vector<uint32_t>& out);
/// Moves when the archive, the content map or the index's words change.
uint64_t names_epoch();
/// The archive had no content map this version can use: it is being built. The status bar says so until
/// it ends: lines about the index leave it alone.
bool renewing_content_map();
/// The name a viewer writes for a file it mentions: @p n's text, or empty when that is only
/// a content folder, which names no file (the list marks it; a viewer's text cannot).
std::string viewer_name(const RowName& n);
/// The same for file id @p file_id, from what is known already; empty when not in the archive.
std::string viewer_name_of_file(uint32_t file_id);
/// Base ids whose game name contains @p text (the classic name search).
std::vector<uint32_t> name_search(const std::string& text);
/// The rows without a name whose "~" guess has @p text, from the words in the index.
std::vector<uint32_t> name_search_guesses(const std::string& text);
/// Both searches in slices, into @p names and @p guesses; to be dropped when names_epoch() moves.
Sliced search_names(std::string text, std::vector<uint32_t>& names, std::vector<uint32_t>& guesses);

/// The Content, Era and Seen filters (0, 1, 2): their choices and the current one.
struct FilterChoices {
    std::vector<std::string> items;
    int current = 0;
    bool available = false;  ///< false while the index (or dating) gives it nothing
};
FilterChoices filter_choices(int which);
/// Choice @p item as the chip labelled @p label writes it: "Era: all" after "Era" is "all".
std::string filter_chip_value(const std::string& label, const std::string& item);
/// Sets one filter and applies all three, as a change in the classic combo does;
/// a FilterResult event follows.
void set_filter_choice(int which, int index);
/// True when one of the three restricts the rows.
bool filters_active();

// ------------------------------------------------------------- selection --

/// Opens an entry in the preview, as a click in the classic list does.
void open_entry(uint32_t mft_index);
bool has_current_entry();
uint32_t current_entry_index();
/// What is on show. A menu notes it before it opens: a pick made for one entry is none for the next.
struct ShownEntry {
    uint64_t archive_gen = 0;
    uint32_t index = 0;
    std::shared_ptr<const void> model;   ///< the model shown, which can change under one entry
    bool operator==(const ShownEntry&) const = default;
};
ShownEntry shown_entry();
/// The facts the viewer registry picks a viewer from, for the entry on show.
EntryFacts current_facts();
/// The data the preview header shows for the entry on show.
struct EntryHeader {
    std::string kind_label;   ///< the format label from the extractor, or ""
    std::string summary;      ///< one line: "1024 x 1024 BC3", "12 meshes", ...
};
EntryHeader current_header();

// --------------------------------------------------------------- commands --

/// Runs a classic menu command, as a click on its menu item does (posted).
bool run_legacy_command(UINT_PTR id);
/// @p title as the command list shows it: an option's "(on / off)" becomes its state now, "(now on)" or
/// "(now off)". Other commands keep their title.
std::string command_title_now(std::string_view id, std::string_view title);
/// Opens the Map Window on the selected map entry (false when it is not a map).
bool open_map_window_for_current();
/// True when the open archive has an MFT row for @p base_id (row = base id - 1).
bool base_exists(uint32_t base_id);
/// The 3D views as last drawn, for the shell's screenshot tour (PrintWindow cannot
/// read a D3D surface): written to @p bmp_path (a 24-bit BMP), with the view's place
/// on the screen in @p screen_rect. False when that view is not on show.
bool save_model_view(const std::string& bmp_path, RECT& screen_rect);
bool save_map_view(const std::string& bmp_path, RECT& screen_rect);
/// The model preview's D3D11 surface, or null when it is not on show.
HWND model_view_window();
/// Shows popup @p menu at screen point (@p x, @p y) with the classic window as its
/// owner; returns the id picked, or 0.
UINT_PTR track_menu(HMENU menu, int x, int y);
/// Checks or unchecks an item of the menu bar's menus.
void check_menu_item(UINT_PTR id, bool on);

// ------------------------------------------- the command-line runner's needs --

/// The open index's file and the loaded struct template's file (empty when none).
std::wstring index_path();
std::string template_path();
/// True when @p path is the open index's file.
bool index_is_file(const std::wstring& path);
/// Closes the open index so that another program (gw2index, run from the command
/// bar) may rewrite its file, and keeps the dating jobs off it meanwhile. False,
/// with nothing changed, when no index is open or Castlemist's own index build runs.
bool begin_external_index_build();
/// After it, always: lets dating at the index again and opens @p path (empty: none
/// to open). False when the index could not be opened.
bool end_external_index_build(const std::wstring& path);
/// Shows a file that is not in the archive in the preview, as File > Open file
/// does. False when it could not be read (a message box said why).
bool open_loose_file(const std::wstring& path);
/// The path of the file the preview shows when it came from disk, not the archive;
/// empty once an archive entry is shown.
std::wstring loose_file_path();
/// The name and the description of a preview a tool made (an NPC's dressed body), which is
/// neither an archive entry nor a file; both empty for any other.
struct MadePreview {
    std::string title, note;
};
MadePreview made_preview();

// ----------------------------------------------------------------- theme --

struct Palette {
    uint32_t bg, panel, band, text, subtle, accent, card, border, hover;  ///< 0xRRGGBB
    bool dark;
};
Palette palette();

} // namespace castlemist::ui::shell
