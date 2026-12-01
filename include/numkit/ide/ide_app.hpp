#pragma once

#include <guikit/context.hpp>
#include <guikit/core/main_window.hpp>
#include <guikit/surfaces/dock_area.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/chrome/ide_status_bar.hpp>
#include <numkit/ide/views/chrome/ide_toolbar.hpp>
#include <numkit/ide/views/chrome/title_bar.hpp>
#include <numkit/ide/views/panels/command_panel.hpp>
#include <numkit/ide/views/panels/current_folder_panel.hpp>
#include <numkit/ide/views/panels/inspector_panel.hpp>
#include <numkit/ide/views/panels/script_editor_panel.hpp>
#include <numkit/ide/views/panels/workspace_panel.hpp>
#include <numkit/ide/views/widgets/folder_picker_dialog.hpp>

namespace numkit::ide {

/// Root IDE coordinator composing shell chrome widgets, dialogs, and flat DockArea panels/document tabs.
class IdeApp {
public:
    IdeApp();
    ~IdeApp();

    IdeApp(const IdeApp&) = delete;
    IdeApp& operator=(const IdeApp&) = delete;

    /// Discovers/spawns `numkit --ide-connect` using `explicit_exe` hint and `ui_wake` callback.
    [[nodiscard]] bool startEngine(
        keel::StringRef explicit_exe = {},
        EngineSession::WakeFn ui_wake = {}
    );

    /// Resets the DockLayout to the default IDE workspace layout.
    void resetLayout();

    /// Renders the complete IDE frame (TitleBar, IdeToolbar, DockArea, IdeStatusBar, Modals) and pumps IPC frames.
    void render(
        guikit::Context& ui,
        guikit::MainWindow* window = nullptr,
        keel::StringRef backend_summary = "Headless"
    );

    [[nodiscard]] EngineSession& session() noexcept { return m_session; }
    [[nodiscard]] const EngineSession& session() const noexcept { return m_session; }

    [[nodiscard]] IdeToolbar& toolbar() noexcept { return m_toolbar; }
    [[nodiscard]] const IdeToolbar& toolbar() const noexcept { return m_toolbar; }
    [[nodiscard]] CurrentFolderPanel& folderPanel() noexcept { return m_folder; }
    [[nodiscard]] WorkspacePanel& workspacePanel() noexcept { return m_workspace; }
    [[nodiscard]] ScriptEditorPanel& editorPanel() noexcept { return m_editor; }
    [[nodiscard]] InspectorPanel& inspectorPanel() noexcept { return m_inspector; }
    [[nodiscard]] CommandPanel& commandPanel() noexcept { return m_command; }
    [[nodiscard]] FolderPickerDialog& folderPicker() noexcept { return m_folderPicker; }
    [[nodiscard]] guikit::DockLayout& dockLayout() noexcept { return m_layout; }

    [[nodiscard]] bool autoOpenPausedFile() const noexcept { return m_autoOpenPausedFile; }
    void setAutoOpenPausedFile(bool enabled) noexcept { m_autoOpenPausedFile = enabled; }

private:
    void syncDocumentTabsToLayout();
    void autoOpenPausedDebugFile();

    EngineSession m_session{};
    EngineSession::WakeFn m_savedWake{};
    keel::String m_exeHint{};

    guikit::DockLayout m_layout{};
    keel::Array<keel::String> m_trackedDocIds{};
    keel::Array<keel::String> m_trackedVarIds{};
    bool m_showFiles = true;
    bool m_showWorkspace = true;
    bool m_showCommand = true;
    bool m_darkTheme = true;
    bool m_autoOpenPausedFile = true;
    keel::u64 m_lastAutoOpenedDebugRev = 0u;

    TitleBar m_titleBar{};
    IdeToolbar m_toolbar{};
    IdeStatusBar m_statusBar{};
    FolderPickerDialog m_folderPicker{};

    CurrentFolderPanel m_folder{};
    WorkspacePanel m_workspace{};
    ScriptEditorPanel m_editor{};
    InspectorPanel m_inspector{};
    CommandPanel m_command{};
};

} // namespace numkit::ide
