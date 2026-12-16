#pragma once

#include <guikit/app/main_window.hpp>
#include <guikit/context.hpp>
#include <guikit/core/sizing.hpp>
#include <guikit/style/state_color.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/function_ref.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/panels/current_folder_panel.hpp>
#include <numkit/ide/views/widgets/folder_picker_dialog.hpp>
#include <numkit/ide/views/widgets/working_dir_bar.hpp>

namespace numkit::ide {

/// Host-supplied chrome and action callbacks for `FilesView` (shared between `FilesPanel` modal & `numkit_files`).
struct FilesViewOptions {
    bool show_title_bar = true;
    bool bind_to_window = false;
    bool show_popout_button = false;
    bool show_fullscreen_button = false;
    bool show_close_button = false;
    bool is_fullscreen = false;
    bool show_disconnected_banner = true;
    guikit::AxisSize width{guikit::SizeMode::Stretch};
    guikit::AxisSize height{guikit::SizeMode::Stretch};
    guikit::Border border{.width = 0.0f, .radius = 0.0f};
    WorkingDirBar* external_working_dir_bar = nullptr;
    guikit::MainWindow* window = nullptr;
    CurrentFolderPanel::OpenFileCallback on_open_file{};
    CurrentFolderPanel::RunScriptCallback on_run_script{};
    WorkingDirBar::BrowseVirtualCallback on_open_virtual_picker{};
    WorkingDirBar::CwdChangedCallback on_cwd_changed{};
    keel::FunctionRef<void()> on_fs_mutated{};
    keel::Function<void(keel::StringRef current_dir, keel::StringRef selected_path)> on_popout{};
    keel::Function<void()> on_toggle_fullscreen{};
    keel::Function<void()> on_close{};
    keel::FunctionRef<void()> on_restart_engine{};
};

/// Shared project Files browser surface (zero host coupling: runs inside both `FilesPanel` modal and `numkit_files`).
class FilesView {
public:
    FilesView();

    FilesView(const FilesView&) = delete;
    FilesView& operator=(const FilesView&) = delete;

    /// Forces reloading the directory tree on the next frame.
    void refresh() noexcept { m_folder.refresh(); }

    /// Expands subdirectories and highlights `full_path` (optionally awaiting async `await_root_dir` CWD sync).
    void revealFile(keel::StringRef full_path, keel::StringRef await_root_dir = {}) {
        m_folder.revealFile(full_path, await_root_dir);
    }

    /// Renders the complete Files window/card: CSD HeaderBar, WorkingDirBar AddressBar row, multi-column tree, and StatusBar.
    void render(
        guikit::Context& ui,
        EngineSession& session,
        const FilesViewOptions& opts = {}
    );

    [[nodiscard]] bool isModalBusy() const noexcept {
        return m_folder.isSubModalOpen() || m_ownedFolderPicker.isOpen();
    }

    [[nodiscard]] keel::String buildWindowTitle(const EngineSession& session) const;

    [[nodiscard]] CurrentFolderPanel& folderView() noexcept { return m_folder; }
    [[nodiscard]] const CurrentFolderPanel& folderView() const noexcept { return m_folder; }
    [[nodiscard]] CurrentFolderPanel& folderPanel() noexcept { return m_folder; }
    [[nodiscard]] const CurrentFolderPanel& folderPanel() const noexcept { return m_folder; }

    [[nodiscard]] WorkingDirBar& ownedWorkingDirBar() noexcept { return m_ownedWdBar; }
    [[nodiscard]] const WorkingDirBar& ownedWorkingDirBar() const noexcept { return m_ownedWdBar; }

private:
    CurrentFolderPanel m_folder{};
    WorkingDirBar m_ownedWdBar{};
    FolderPickerDialog m_ownedFolderPicker{};
};

} // namespace numkit::ide
