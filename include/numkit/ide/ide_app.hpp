#pragma once

#include <guikit/context.hpp>
#include <guikit/app/main_window.hpp>
#include <guikit/surfaces/dock_area.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/process.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_companion.hpp>
#include <numkit/ide/ide_session_state.hpp>
#include <numkit/ide/views/chrome/ide_status_bar.hpp>
#include <numkit/ide/views/chrome/ide_toolbar.hpp>
#include <numkit/ide/views/chrome/title_bar.hpp>
#include <numkit/ide/views/panels/command_panel.hpp>
#include <numkit/ide/views/panels/current_folder_panel.hpp>
#include <numkit/ide/views/panels/figure_panel.hpp>
#include <numkit/ide/views/panels/figures_panel.hpp>
#include <numkit/ide/views/panels/files_panel.hpp>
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
    [[nodiscard]] FilesPanel& filesPanel() noexcept { return m_filesModal; }
    [[nodiscard]] WorkspacePanel& workspacePanel() noexcept { return m_workspace; }
    [[nodiscard]] FiguresPanel& figuresPanel() noexcept { return m_figuresPanel; }
    [[nodiscard]] ScriptEditorPanel& editorPanel() noexcept { return m_editor; }
    [[nodiscard]] InspectorPanel& inspectorPanel() noexcept { return m_inspector; }
    [[nodiscard]] FigurePanel& figurePanel() noexcept { return m_figure; }
    [[nodiscard]] CommandPanel& commandPanel() noexcept { return m_command; }
    [[nodiscard]] FolderPickerDialog& folderPicker() noexcept { return m_folderPicker; }
    [[nodiscard]] guikit::DockLayout& dockLayout() noexcept { return m_layout; }

    [[nodiscard]] bool isDockEdgeOpen(guikit::DockSide side) const noexcept;
    void toggleDockEdge(guikit::DockSide side);

    [[nodiscard]] bool isLeftSidebarOpen() const noexcept { return isDockEdgeOpen(guikit::DockSide::Left); }
    [[nodiscard]] bool isBottomPanelOpen() const noexcept { return isDockEdgeOpen(guikit::DockSide::Bottom); }
    [[nodiscard]] bool isRightSidebarOpen() const noexcept { return isDockEdgeOpen(guikit::DockSide::Right); }
    void toggleLeftSidebar() { toggleDockEdge(guikit::DockSide::Left); }
    void toggleBottomPanel() { toggleDockEdge(guikit::DockSide::Bottom); }
    void toggleRightSidebar() { toggleDockEdge(guikit::DockSide::Right); }

    [[nodiscard]] bool autoOpenPausedFile() const noexcept { return m_autoOpenPausedFile; }
    void setAutoOpenPausedFile(bool enabled) noexcept { m_autoOpenPausedFile = enabled; }

    [[nodiscard]] bool autoOpenFigures() const noexcept { return m_autoOpenFigures; }
    void setAutoOpenFigures(bool enabled) noexcept { m_autoOpenFigures = enabled; }

    [[nodiscard]] IdeSurfaceMode inspectMode() const noexcept { return m_inspectMode; }
    void setInspectMode(IdeSurfaceMode mode) noexcept { m_inspectMode = mode; }

    [[nodiscard]] IdeSurfaceMode figureMode() const noexcept { return m_figureMode; }
    void setFigureMode(IdeSurfaceMode mode) noexcept { m_figureMode = mode; }

    [[nodiscard]] IdeSurfaceMode filesMode() const noexcept { return m_filesMode; }
    void setFilesMode(IdeSurfaceMode mode) noexcept { m_filesMode = mode; }

    [[nodiscard]] bool inspectInSeparateWindow() const noexcept {
        return m_inspectMode == IdeSurfaceMode::SeparateWindow;
    }
    void setInspectInSeparateWindow(bool enabled) noexcept {
        setInspectMode(enabled ? IdeSurfaceMode::SeparateWindow : IdeSurfaceMode::ModalDialog);
    }

    [[nodiscard]] bool figuresInSeparateWindow() const noexcept {
        return m_figureMode == IdeSurfaceMode::SeparateWindow;
    }
    void setFiguresInSeparateWindow(bool enabled) noexcept {
        setFigureMode(enabled ? IdeSurfaceMode::SeparateWindow : IdeSurfaceMode::ModalDialog);
    }

    [[nodiscard]] bool filesInSeparateWindow() const noexcept {
        return m_filesMode == IdeSurfaceMode::SeparateWindow;
    }
    void setFilesInSeparateWindow(bool enabled) noexcept {
        setFilesMode(enabled ? IdeSurfaceMode::SeparateWindow : IdeSurfaceMode::ModalDialog);
    }

    [[nodiscard]] IdeCompanionServer& companionServer() noexcept { return m_companion; }
    [[nodiscard]] const IdeCompanionServer& companionServer() const noexcept { return m_companion; }

    [[nodiscard]] guikit::ThemePreset themePreset() const noexcept { return m_themePreset; }
    void setThemePreset(guikit::ThemePreset preset) noexcept;

    [[nodiscard]] guikit::SyntaxPreset syntaxPreset() const noexcept { return m_syntaxPreset; }
    void setSyntaxPreset(guikit::SyntaxPreset preset) noexcept;

    [[nodiscard]] guikit::EditorScrollbarMode editorScrollbarMode() const noexcept { return m_editor.scrollbarMode(); }
    void setEditorScrollbarMode(guikit::EditorScrollbarMode mode) noexcept { m_editor.setScrollbarMode(mode); }

    /// Captures a complete snapshot of themes, view toggles, working directory, open files, dock layout, and window geometry.
    [[nodiscard]] IdeSessionState captureSessionState(const guikit::MainWindow* window = nullptr) const;

    /// Applies a loaded `IdeSessionState` snapshot (themes, working directory, open files, and dock layout).
    void applySessionState(const IdeSessionState& state);

    /// Configures the destination JSON file path for automatic session persistence (empty disables disk writes).
    void setSessionFilePath(keel::StringRef file_path);
    [[nodiscard]] keel::StringRef sessionFilePath() const noexcept { return m_sessionFilePath.as_ref(); }

    /// Enables session persistence at `custom_path` (or `defaultIdeSessionFilePath()` if empty) and loads it if present.
    bool enableSessionPersistence(keel::StringRef custom_path = {});

    /// Atomically flushes the current `IdeSessionState` to `sessionFilePath()` (returns false if persistence is disabled).
    bool saveSessionState(const guikit::MainWindow* window = nullptr);

    /// Opens `var_name` (or the root `Workspace` overview page when empty) using the active `Inspect Mode`.
    void inspectVariable(keel::StringRef var_name = {}, keel::ArrayRef<InspectStep> path = {});

    /// Launches (or reuses an already-open when `allow_reuse` is true) standalone `numkit_inspector` window.
    /// Falls back to the in-IDE modal if the standalone binary cannot be located.
    bool openInspectorWindow(
        keel::StringRef var_name = {},
        keel::ArrayRef<InspectStep> path = {},
        bool allow_reuse = true
    );

    /// Opens `fig_id` (`-1` = active `gcf` or root `Figures` overview when no figures exist) and optional `axes_id` using `Figure Mode`.
    void openFigure(keel::i32 fig_id = -1, keel::i32 axes_id = -1);

    /// Opens the root `Figures` gallery overview using the user's active `Figure Mode`.
    void openFiguresOverview();

    /// Opens the full-featured Files Browser using the user's active `Files Mode` (`Modal Dialog` or `Separate Window`).
    void openFiles(keel::StringRef reveal_path = {}, keel::StringRef await_root_dir = {});

    /// Launches (or focuses an already-open when `allow_reuse` is true) standalone `numkit_files` OS window.
    /// Falls back to the in-IDE `FilesPanel` modal if the standalone binary cannot be located.
    bool openFilesWindow(
        keel::StringRef initial_dir = {},
        keel::StringRef reveal_path = {},
        bool allow_reuse = true
    );

    /// Opens or focuses `file` in a dedicated editor tab and jumps to 1-based `(line, col)`.
    bool openScriptLocation(keel::StringRef file, keel::u32 line = 0u, keel::u32 col = 1u);

    /// Reveals `file_path` in the docked `Current Folder` panel (or opens the `Files` modal when collapsed/hidden).
    void revealFileInCurrentFolder(keel::StringRef file_path);

    /// Returns true when the unsaved-changes confirmation modal is open for a dirty script tab close request.
    [[nodiscard]] bool isCloseConfirmOpen() const noexcept { return m_closeConfirmOpen; }

    /// Launches (or reuses an already-open when `allow_reuse` is true) standalone `numkit_figure` window.
    /// Falls back to the in-IDE modal if the standalone binary cannot be located.
    bool openFigureWindow(
        keel::i32 fig_id = -1,
        keel::i32 axes_id = -1,
        bool overview = false,
        bool allow_reuse = true
    );

private:
    enum class PendingTabAction : keel::u8 {
        None = 0u,
        CloseSingle,
        CloseOthers,
        CloseToRight,
        CloseSaved,
        CloseAll,
        RevealInCurrentFolder,
        SetFolderAsCwd
    };

    void applyPendingTabAction();
    void closeDocumentsByIds(keel::ArrayRef<keel::String> close_ids, keel::StringRef anchor_id);
    void requestCloseDocuments(keel::Array<keel::String>&& candidate_ids, keel::StringRef anchor_id);
    void renderCloseConfirmModal(guikit::Context& ui, guikit::MainWindow* window);
    void configureBuiltinPanelDefaults();
    void reopenBuiltinPanel(keel::StringRef id);
    void healCorruptedToolPaneTabs();
    void dockDocumentTabId(keel::StringRef id, bool activate);
    void applyPendingTheme(guikit::Context& ui, guikit::MainWindow* window);
    void ensureCompanionServerStarted();
    void allowWindowForegroundTransfer() noexcept;
    void pollCompanionServer(guikit::Context& ui, guikit::MainWindow* window);
    [[nodiscard]] IdeCompanionSyncSnapshot buildCompanionSnapshot(keel::StringRef engine_ep) const;
    void pushCompanionStateToClient(keel::u64 client_id);
    void spawnInspectorWithEndpoint(
        keel::StringRef inspector_exe,
        keel::StringRef endpoint,
        keel::StringRef var_name,
        keel::ArrayRef<InspectStep> path
    );
    void spawnFigureWithEndpoint(
        keel::StringRef figure_exe,
        keel::StringRef endpoint,
        keel::i32 fig_id,
        keel::i32 axes_id,
        bool overview
    );
    void spawnFilesWithEndpoint(
        keel::StringRef files_exe,
        keel::StringRef engine_endpoint,
        keel::StringRef initial_dir,
        keel::StringRef reveal_path
    );
    void reapFinishedInspectors() noexcept;
    void autoOpenNewFigures();
    void syncDocumentTabsToLayout();
    void syncWorkspaceStatsScope() noexcept;
    void autoOpenPausedDebugFile();
    [[nodiscard]] keel::u64 computeSessionDirtyHash() const noexcept;

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    EngineSession m_session{};
    IdeCompanionServer m_companion{};
    EngineSession::WakeFn m_savedWake{};
    keel::String m_exeHint{};
    keel::Array<keel::ChildProcess> m_inspectorChildren{};
    keel::Array<keel::ChildProcess> m_figureChildren{};
    keel::Array<keel::ChildProcess> m_filesChildren{};
    guikit::MainWindow* m_activeWindow = nullptr;
    keel::u64 m_lastBroadcastRecentDirsRev = 0u;
    keel::u64 m_lastBroadcastSearchPathsRev = 0u;
    bool m_hasPendingFilesNav = false;
    keel::String m_pendingFilesRevealPath{};
    keel::String m_pendingFilesRevealDir{};
    bool m_hasPendingFigureNav = false;
    keel::i32 m_pendingFigId = -1;
    keel::i32 m_pendingAxesId = -1;
    bool m_pendingFigOverview = false;
    bool m_hasPendingInspectorNav = false;
    keel::String m_pendingInspectorVar{};
    keel::String m_pendingInspectorPath{};

    guikit::DockLayout m_layout{};
    keel::Array<keel::String> m_trackedDocIds{};
    PendingTabAction m_pendingTabAction = PendingTabAction::None;
    keel::String m_pendingTabActionDockId{};
    keel::String m_pendingTabActionFilePath{};
    bool m_closeConfirmOpen = false;
    bool m_pendingConfirmedClose = false;
    keel::Array<keel::String> m_closeConfirmCandidateIds{};
    keel::String m_closeConfirmAnchorId{};
    bool m_showFiles = true;
    bool m_showWorkspace = true;
    bool m_showFigures = true;
    bool m_showCommand = true;
    bool m_autoOpenFigures = false;
    IdeSurfaceMode m_inspectMode = IdeSurfaceMode::ModalDialog;
    IdeSurfaceMode m_figureMode = IdeSurfaceMode::ModalDialog;
    IdeSurfaceMode m_filesMode = IdeSurfaceMode::ModalDialog;
    guikit::ThemePreset m_themePreset = guikit::ThemePreset::Dark;
    guikit::SyntaxPreset m_syntaxPreset = guikit::SyntaxPreset::Auto;
    bool m_themeInitialized = false;
    bool m_syntaxInitialized = false;
    bool m_pendingThemeApply = false;
    bool m_pendingSyntaxApply = false;
    bool m_autoOpenPausedFile = true;
    keel::u64 m_lastAutoOpenedDebugRev = 0u;
    keel::u64 m_lastFigureListRev = 0u;
    keel::usize m_lastKnownFigureCount = 0u;

    keel::String m_sessionFilePath{};
    keel::i32 m_lastWindowWidth = 1440;
    keel::i32 m_lastWindowHeight = 860;
    bool m_lastWindowMaximized = false;
    bool m_hasSessionHashBaseline = false;
    bool m_sessionSavePending = false;
    keel::u64 m_lastSavedSessionHash = 0u;
    keel::u64 m_pendingSessionHash = 0u;
    keel::f64 m_lastSessionDirtySec = 0.0;

    TitleBar m_titleBar{};
    IdeToolbar m_toolbar{};
    IdeStatusBar m_statusBar{};
    FolderPickerDialog m_folderPicker{};

    CurrentFolderPanel m_folder{};
    FilesPanel m_filesModal{};
    WorkspacePanel m_workspace{};
    FiguresPanel m_figuresPanel{};
    ScriptEditorPanel m_editor{};
    InspectorPanel m_inspector{};
    FigurePanel m_figure{};
    CommandPanel m_command{};
};

} // namespace numkit::ide
