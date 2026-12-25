#pragma once

#include <guikit/app/main_window.hpp>
#include <guikit/context.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/function_ref.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/widgets/filesystem_view.hpp>
#include <numkit/ide/views/widgets/working_dir_bar.hpp>

namespace numkit::ide {

/// Modal (~82% viewport, expandable to fullscreen, with one-click pop-out to standalone `numkit_filesystem` window)
/// hosting the shared `FilesystemView`.
class FilesystemModal {
public:
    using OpenFileCallback = FilesystemTreeWidget::OpenFileCallback;
    using RunScriptCallback = FilesystemTreeWidget::RunScriptCallback;
    using BrowseVirtualCallback = WorkingDirBar::BrowseVirtualCallback;
    using CwdChangedCallback = WorkingDirBar::CwdChangedCallback;
    using PopOutCallback = keel::Function<void(keel::StringRef current_dir, keel::StringRef selected_path)>;

    FilesystemModal();

    /// Opens the Filesystem modal and refreshes the directory listing.
    void open() noexcept;

    /// Opens the Filesystem modal, expands subdirectories, and highlights `full_path`.
    void revealFile(keel::StringRef full_path, keel::StringRef await_root_dir = {}) {
        open();
        m_view.revealFile(full_path, await_root_dir);
    }

    /// Closes the Filesystem modal and resets fullscreen state.
    void close() noexcept;

    /// Forces reloading the directory tree on the next frame.
    void refresh() noexcept { m_view.refresh(); }

    /// Renders the Filesystem modal overlay when open, sharing `working_dir_bar` history with the IDE toolbar.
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
        bool external_modal_busy = false,
        PopOutCallback on_popout = {},
        keel::FunctionRef<void()> on_restart_engine = {},
        bool allow_open_folder_shortcut = true,
        bool allow_virtual_file_transfer = false
    );

    [[nodiscard]] bool isOpen() const noexcept { return m_open; }
    [[nodiscard]] bool isFullscreen() const noexcept { return m_fullscreen; }
    void setFullscreen(bool fullscreen) noexcept { m_fullscreen = fullscreen; }

    [[nodiscard]] FilesystemView& view() noexcept { return m_view; }
    [[nodiscard]] const FilesystemView& view() const noexcept { return m_view; }
    [[nodiscard]] FilesystemTreeWidget& tree() noexcept { return m_view.tree(); }
    [[nodiscard]] const FilesystemTreeWidget& tree() const noexcept { return m_view.tree(); }

private:
    FilesystemView m_view{};
    bool m_open = false;
    bool m_fullscreen = false;
};

} // namespace numkit::ide
