/// @file
/// @brief The exports of a whole character: its manifest, its pieces, one character, a VRChat avatar, a Unity
///        avatar. The Character Ripper and Character Creation both have them, from here.
/// @ingroup ui
///
/// What goes in a file is decided by castlemist::ripper; who it is, by the Host. No Slint here. UI thread only.

#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/character/manifest.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ui/export_jobs.h"

namespace castlemist::ui {

class ToolWorker;

class CharacterExporter {
public:
    struct Host {
        ExportOwner owner = ExportOwner::Character;             ///< whose line shows the progress, with its Cancel
        std::function<std::string()> nobody;                    ///< why there is no character; "" with one
        std::function<std::string()> not_yet;                   ///< why it has to wait; "" for nothing
        std::function<character::CharacterManifest()> manifest; ///< the character as it is now
        std::function<ripper::AssemblyOptions()> look;          ///< its body, and its weapons as they are held
        std::function<void(const std::string&)> say;            ///< the status line
        std::function<void()> busy_changed;                     ///< can be null
        /// Never write into a folder that is there: characters with one name are not the same one.
        bool own_folders = false;
    };
    explicit CharacterExporter(Host host);
    ~CharacterExporter();
    CharacterExporter(const CharacterExporter&) = delete;
    CharacterExporter& operator=(const CharacterExporter&) = delete;

    /// @name The choices
    /// @{
    bool combine() const { return combine_; }            ///< the character as one file
    void set_combine(bool on) { combine_ = on; }
    bool hide_covered() const { return hide_covered_; }  ///< that file without the body armor covers
    void set_hide_covered(bool on) { hide_covered_ = on; }
    /// @}

    bool busy() const { return busy_; }
    /// Why an export cannot start now ("" when it can): asked before a chooser opens.
    std::string blocker() const;
    /// The character's name as a file name.
    std::wstring file_name() const;
    /// The options every export gives castlemist::ripper. @p vrchat: an avatar has no weapons, and keeps its whole body.
    ripper::AssemblyOptions options(bool vrchat) const;

    void save_manifest(const std::wstring& path);
    /// Every piece as a file of its own. on_pieces when it is done.
    void export_pieces(const std::wstring& folder);
    std::function<void(const character::CharacterManifest&, const ripper::CharacterExportReport&)> on_pieces;
    /// @p target: the .glb when combine() is on, else the folder the character's own folder goes into.
    void export_character(const std::wstring& target);
    /// The avatar (.glb, .fbx by Blender, setup notes) in a folder of its own in @p folder.
    void export_vrchat(const std::wstring& folder);
    /// The avatar with its GW2 moves into the Unity project; questions and the message after it belong to @p owner.
    void export_unity(HWND owner);

private:
    void say(const std::string& text) const { host_.say(text); }
    void set_busy(bool on);
    std::wstring folder_in(const std::wstring& folder, const std::wstring& name) const;

    Host host_;
    bool combine_ = false, hide_covered_ = false, busy_ = false;
    std::shared_ptr<int> life_ = std::make_shared<int>(0);   // what outlives this asks it first
    std::unique_ptr<ToolWorker> worker_;                     // last: its results use everything above
};

/// What of the infusion and the back item is not in the file, each with a space before it.
std::string left_out_note(const ripper::AssemblyReport& report);

} // namespace castlemist::ui
