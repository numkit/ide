#pragma once

#include <guikit/app/main_window.hpp>
#include <guikit/context.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/panels/current_folder_panel.hpp>
#include <numkit/ide/views/widgets/working_dir_bar.hpp>

namespace numkit::ide {

/// Modal (~82% viewport, expandable to fullscreen) hosting a full-featured project Files browser
/// (`HeaderBar` + `WorkingDirBar` + multi-column `CurrentFolderPanel` + `StatusBar`) so users can
/// browse, create, rename, and open scripts even when all dock sidebars are collapsed.
class FilesPanel {
public:
    using OpenFileCallback = CurrentFolderPanel::OpenFileCallback;
    using RunScriptCallback = CurrentFolderPanel::RunScriptCallback;
    using BrowseVirtualCallback = WorkingDirBar::BrowseVirtualCallback;
    using CwdChangedCallback = WorkingDirBar::CwdChangedCallback;

    FilesPanel();

    /// Opens the Files modal and refreshes the directory listing.
    void open() noexcept;

    /// Opens the Files modal, expands subdirectories, and highlights `full_path`.
    void revealFile(keel::StringRef full_path, keel::StringRef await_root_dir = {}) {
        open();
        m_folder.revealFile(full_path, await_root_dir);
    }

    /// Closes the Files modal and resets fullscreen state.
    void close() noexcept;

    /// Forces reloading the directory tree on the next frame.
    void refresh() noexcept { m_folder.refresh(); }

    /// Renders the Files modal overlay when open, sharing `working_dir_bar` history with the IDE toolbar.
    void render(
        guikit::Context& ui,
        EngineSession& session,
        WorkingDirBar& working_dir_bar,
        guikit::MainWindow* window,
        OpenFileCallback on_open_file,
        RunScriptCallback on_run_script = {},
        BrowseVirtualCallback on_open_virtual_picker = {},
        CwdChangedCallback on_cwd_changed = {},
        keel::FunctionRef<void()> on_fs_mutated = {},
        bool external_modal_busy = false
    );

    [[nodiscard]] bool isOpen() const noexcept { return m_open; }
    [[nodiscard]] bool isFullscreen() const noexcept { return m_fullscreen; }
    void setFullscreen(bool fullscreen) noexcept { m_fullscreen = fullscreen; }

    [[nodiscard]] CurrentFolderPanel& folderView() noexcept { return m_folder; }
    [[nodiscard]] const CurrentFolderPanel& folderView() const noexcept { return m_folder; }

private:
    CurrentFolderPanel m_folder{};
    bool m_open = false;
    bool m_fullscreen = false;
};

} // namespace numkit::ide
