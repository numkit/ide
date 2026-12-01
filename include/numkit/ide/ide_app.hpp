#pragma once

#include <guikit/context.hpp>
#include <guikit/core/main_window.hpp>
#include <guikit/surfaces/dock_area.hpp>
#include <keel/core.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/command_panel.hpp>
#include <numkit/ide/views/current_folder_panel.hpp>
#include <numkit/ide/views/inspector_panel.hpp>
#include <numkit/ide/views/script_editor_panel.hpp>
#include <numkit/ide/views/workspace_panel.hpp>

namespace numkit::ide {

/// Root IDE coordinator owning the out-of-process engine session and docked views.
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

    /// Resets the DockLayout to the default 3-pane Workspace / Inspector / Command layout.
    void resetLayout();

    /// Renders the complete IDE frame (MenuBar, DockArea, StatusBar) and pumps incoming IPC frames.
    void render(
        guikit::Context& ui,
        guikit::MainWindow* window = nullptr,
        keel::StringRef backend_summary = "Headless"
    );

    [[nodiscard]] EngineSession& session() noexcept { return m_session; }
    [[nodiscard]] const EngineSession& session() const noexcept { return m_session; }

    [[nodiscard]] CurrentFolderPanel& folderPanel() noexcept { return m_folder; }
    [[nodiscard]] WorkspacePanel& workspacePanel() noexcept { return m_workspace; }
    [[nodiscard]] ScriptEditorPanel& editorPanel() noexcept { return m_editor; }
    [[nodiscard]] InspectorPanel& inspectorPanel() noexcept { return m_inspector; }
    [[nodiscard]] CommandPanel& commandPanel() noexcept { return m_command; }
    [[nodiscard]] guikit::DockLayout& dockLayout() noexcept { return m_layout; }

private:
    EngineSession m_session{};
    EngineSession::WakeFn m_savedWake{};
    keel::String m_exeHint{};

    guikit::DockLayout m_layout{};
    bool m_showFiles = true;
    bool m_showWorkspace = true;
    bool m_showEditor = true;
    bool m_showInspector = true;
    bool m_showCommand = true;
    bool m_darkTheme = true;

    CurrentFolderPanel m_folder{};
    WorkspacePanel m_workspace{};
    ScriptEditorPanel m_editor{};
    InspectorPanel m_inspector{};
    CommandPanel m_command{};
};

} // namespace numkit::ide
