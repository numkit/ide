#pragma once

#include <guikit/app/main_window.hpp>
#include <guikit/context.hpp>
#include <guikit/core/sizing.hpp>
#include <guikit/style/state_color.hpp>
#include <guikit/overlays/folder_picker_modal.hpp>
#include <keel/core.h>
#include <keel/fs_watch.h>
#include <keel/function.h>
#include <keel/function_ref.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/widgets/filesystem_tree_widget.hpp>
#include <numkit/ide/views/widgets/working_dir_bar.hpp>

namespace numkit::ide {

/// Host-supplied chrome and action callbacks for `FilesystemView` (shared between `FilesystemModal` & `numkit_filesystem`).
struct FilesystemViewOptions {
    bool show_title_bar = true;
    bool bind_to_window = false;
    bool show_popout_button = false;
    bool show_fullscreen_button = false;
    bool show_close_button = false;
    bool is_fullscreen = false;
    bool show_disconnected_banner = true;
    bool external_modal_busy = false;
    bool allow_open_folder_shortcut = true;
    bool allow_virtual_file_transfer = false;
    keel::StringRef window_metrics_text{};
    guikit::AxisSize width{guikit::SizeMode::Stretch};
    guikit::AxisSize height{guikit::SizeMode::Stretch};
    guikit::Border border{.width = 0.0f, .radius = 0.0f};
    WorkingDirBar* external_working_dir_bar = nullptr;
    guikit::MainWindow* window = nullptr;
    FilesystemTreeWidget::OpenFileCallback on_open_file{};
    FilesystemTreeWidget::RunScriptCallback on_run_script{};
    WorkingDirBar::BrowseVirtualCallback on_open_virtual_picker{};
    WorkingDirBar::CwdChangedCallback on_cwd_changed{};
    keel::FunctionRef<void()> on_fs_mutated{};
    keel::Function<void(keel::StringRef current_dir, keel::StringRef selected_path)> on_popout{};
    keel::Function<void()> on_toggle_fullscreen{};
    keel::Function<void()> on_close{};
    keel::FunctionRef<void()> on_restart_engine{};
};

/// Shared project Filesystem browser surface (zero host coupling: runs inside both `FilesystemModal` and `numkit_filesystem`).
class FilesystemView {
public:
    FilesystemView();

    FilesystemView(const FilesystemView&) = delete;
    FilesystemView& operator=(const FilesystemView&) = delete;

    /// Forces reloading the directory tree on the next frame.
    void refresh() noexcept { m_tree.refresh(); }

    /// Enables or disables the view-owned reactive `FilesystemWatcher` (disable when host owns a shared watcher).
    void setInternalWatcherEnabled(bool enabled) noexcept;

    /// Sets the thread-safe UI wake callback forwarded to the view-owned `FilesystemWatcher`.
    void setWatcherWakeCallback(keel::CoalescedFileWatcher::WakeFn wake) { m_watcher.set_wake_callback(keel::move(wake)); }

    /// Clears any pending watcher dirty flag after local mutations already refreshed the tree.
    void clearWatcherDirty() noexcept { m_watcher.clear_dirty(); }

    /// Expands subdirectories and highlights `full_path` (optionally awaiting async `await_root_dir` CWD sync).
    void revealFile(keel::StringRef full_path, keel::StringRef await_root_dir = {}) {
        m_tree.revealFile(full_path, await_root_dir);
    }

    /// Renders the complete Filesystem window/card: CSD HeaderBar, WorkingDirBar AddressBar row, multi-column tree, and StatusBar.
    void render(
        guikit::Context& ui,
        EngineSession& session,
        const FilesystemViewOptions& opts = {}
    );

    [[nodiscard]] bool isModalBusy() const noexcept {
        return m_tree.isSubModalOpen() || m_ownedFolderPicker.IsOpen();
    }

    [[nodiscard]] keel::String buildWindowTitle(const EngineSession& session) const;

    [[nodiscard]] FilesystemTreeWidget& tree() noexcept { return m_tree; }
    [[nodiscard]] const FilesystemTreeWidget& tree() const noexcept { return m_tree; }

    [[nodiscard]] WorkingDirBar& ownedWorkingDirBar() noexcept { return m_ownedWdBar; }
    [[nodiscard]] const WorkingDirBar& ownedWorkingDirBar() const noexcept { return m_ownedWdBar; }

private:
    FilesystemTreeWidget m_tree{};
    WorkingDirBar m_ownedWdBar{};
    guikit::FolderPickerModal m_ownedFolderPicker{};
    keel::CoalescedFileWatcher m_watcher{};
    bool m_internalWatcherEnabled = true;
};

} // namespace numkit::ide
