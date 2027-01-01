#pragma once

#include <guikit/context.hpp>
#include <guikit/app/main_window.hpp>
#include <guikit/overlays/folder_picker_modal.hpp>
#include <guikit/surfaces/dock_area.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/fs_watch.h>
#include <keel/process.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <keel/sync.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_companion.hpp>
#include <numkit/ide/ide_host_capabilities.hpp>
#include <numkit/ide/ide_session_state.hpp>
#include <numkit/ide/views/chrome/ide_status_bar.hpp>
#include <numkit/ide/views/chrome/ide_toolbar.hpp>
#include <numkit/ide/views/chrome/title_bar.hpp>
#include <numkit/ide/views/modals/examples_gallery_modal.hpp>
#include <numkit/ide/views/modals/figures_modal.hpp>
#include <numkit/ide/views/modals/filesystem_modal.hpp>
#include <numkit/ide/views/modals/inspector_modal.hpp>
#include <numkit/ide/views/modals/package_manager_modal.hpp>
#include <numkit/ide/views/modals/terminal_modal.hpp>
#include <numkit/ide/views/panels/figures_panel.hpp>
#include <numkit/ide/views/panels/filesystem_panel.hpp>
#include <numkit/ide/views/panels/nk_ui_preview_panel.hpp>
#include <numkit/ide/views/panels/script_editor_panel.hpp>
#include <numkit/ide/views/panels/terminal_panel.hpp>
#include <numkit/ide/views/panels/workspace_panel.hpp>

namespace numkit::ide {

/// Root IDE coordinator composing shell chrome widgets, dialogs, and flat DockArea panels/document tabs.
class IdeApp {
public:
    IdeApp();
    ~IdeApp();

    IdeApp(const IdeApp&) = delete;
    IdeApp& operator=(const IdeApp&) = delete;

    using InProcessEngineStarter = keel::Function<bool(EngineSession& session, EngineSession::WakeFn ui_wake)>;

    /// Configures an in-process engine starter invoked by `startEngine()` and all `"Restart Engine"` UI actions.
    void setInProcessEngineStarter(InProcessEngineStarter starter) {
        m_inProcessStarter = keel::move(starter);
    }

    /// Configures embedded shell mode (hides window TitleBar and forces in-window modals/dialogs without OS child processes).
    void setEmbeddedInHostShell(bool embedded) noexcept;
    [[nodiscard]] bool isEmbeddedInHostShell() const noexcept { return m_embeddedInHostShell; }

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
        keel::StringRef backend_summary = {}
    );

    [[nodiscard]] EngineSession& session() noexcept { return m_session; }
    [[nodiscard]] const EngineSession& session() const noexcept { return m_session; }

    [[nodiscard]] IdeToolbar& toolbar() noexcept { return m_toolbar; }
    [[nodiscard]] const IdeToolbar& toolbar() const noexcept { return m_toolbar; }
    [[nodiscard]] FilesystemPanel& filesystemPanel() noexcept { return m_filesystem; }
    [[nodiscard]] WorkspacePanel& workspacePanel() noexcept { return m_workspace; }
    [[nodiscard]] FiguresPanel& figuresPanel() noexcept { return m_figures; }
    [[nodiscard]] TerminalPanel& terminalPanel() noexcept { return m_terminal; }
    [[nodiscard]] ScriptEditorPanel& editorPanel() noexcept { return m_editor; }
    [[nodiscard]] FilesystemModal& filesystemModal() noexcept { return m_filesystemModal; }
    [[nodiscard]] InspectorModal& inspectorModal() noexcept { return m_inspectorModal; }
    [[nodiscard]] InspectorModal& workspaceModal() noexcept { return m_inspectorModal; }
    [[nodiscard]] FiguresModal& figuresModal() noexcept { return m_figuresModal; }
    [[nodiscard]] TerminalModal& terminalModal() noexcept { return m_terminalModal; }
    [[nodiscard]] PackageManagerModal& packageManagerModal() noexcept { return m_packageManagerModal; }
    [[nodiscard]] ExamplesGalleryModal& examplesGalleryModal() noexcept { return m_examplesGalleryModal; }
    [[nodiscard]] guikit::FolderPickerModal& folderPicker() noexcept { return m_folderPicker; }
    [[nodiscard]] guikit::DockLayout& dockLayout() noexcept { return m_layout; }

    /// Overrides the sandboxed root boundary used in Web / Virtual FS mode (`!host_folder_navigation`).
    /// Pass empty string `{}` to restore the default `$HOME` (`/home/user`) boundary.
    void setVirtualFsRootBoundary(keel::StringRef root_boundary);
    [[nodiscard]] keel::String effectiveVirtualFsRootBoundary() const;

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

    [[nodiscard]] bool changeFolderOnRun() const noexcept { return m_editor.changeFolderOnRun(); }
    void setChangeFolderOnRun(bool enabled) noexcept { m_editor.setChangeFolderOnRun(enabled); }

    [[nodiscard]] bool autoOpenFigures() const noexcept { return m_autoOpenFigures; }
    void setAutoOpenFigures(bool enabled) noexcept { m_autoOpenFigures = enabled; }

    [[nodiscard]] IdeSurfaceMode workspaceMode() const noexcept { return m_workspaceMode; }
    void setWorkspaceMode(IdeSurfaceMode mode) noexcept { m_workspaceMode = mode; }

    [[nodiscard]] IdeSurfaceMode figuresMode() const noexcept { return m_figuresMode; }
    void setFiguresMode(IdeSurfaceMode mode) noexcept { m_figuresMode = mode; }

    [[nodiscard]] IdeSurfaceMode filesystemMode() const noexcept { return m_filesystemMode; }
    void setFilesystemMode(IdeSurfaceMode mode) noexcept { m_filesystemMode = mode; }

    [[nodiscard]] IdeSurfaceMode terminalMode() const noexcept { return m_terminalMode; }
    void setTerminalMode(IdeSurfaceMode mode) noexcept { m_terminalMode = mode; }

    [[nodiscard]] bool workspaceInSeparateWindow() const noexcept {
        return m_workspaceMode == IdeSurfaceMode::SeparateWindow;
    }
    void setWorkspaceInSeparateWindow(bool enabled) noexcept {
        setWorkspaceMode(enabled ? IdeSurfaceMode::SeparateWindow : IdeSurfaceMode::ModalDialog);
    }

    [[nodiscard]] bool figuresInSeparateWindow() const noexcept {
        return m_figuresMode == IdeSurfaceMode::SeparateWindow;
    }
    void setFiguresInSeparateWindow(bool enabled) noexcept {
        setFiguresMode(enabled ? IdeSurfaceMode::SeparateWindow : IdeSurfaceMode::ModalDialog);
    }

    [[nodiscard]] bool filesystemInSeparateWindow() const noexcept {
        return m_filesystemMode == IdeSurfaceMode::SeparateWindow;
    }
    void setFilesystemInSeparateWindow(bool enabled) noexcept {
        setFilesystemMode(enabled ? IdeSurfaceMode::SeparateWindow : IdeSurfaceMode::ModalDialog);
    }

    [[nodiscard]] bool terminalInSeparateWindow() const noexcept {
        return m_terminalMode == IdeSurfaceMode::SeparateWindow;
    }
    void setTerminalInSeparateWindow(bool enabled) noexcept {
        setTerminalMode(enabled ? IdeSurfaceMode::SeparateWindow : IdeSurfaceMode::ModalDialog);
    }

    [[nodiscard]] IdeCompanionServer& companionServer() noexcept { return m_companion; }
    [[nodiscard]] const IdeCompanionServer& companionServer() const noexcept { return m_companion; }
    [[nodiscard]] const IdeHostCapabilities& hostCapabilities() const noexcept { return m_caps; }
    [[nodiscard]] guikit::FileClipboardData& filesystemClipboard() noexcept { return m_fsClipboard; }
    [[nodiscard]] const guikit::FileClipboardData& filesystemClipboard() const noexcept { return m_fsClipboard; }

    [[nodiscard]] guikit::ThemePreset themePreset() const noexcept { return m_themePreset; }
    void setThemePreset(guikit::ThemePreset preset) noexcept;

    [[nodiscard]] guikit::SyntaxPreset syntaxPreset() const noexcept { return m_syntaxPreset; }
    void setSyntaxPreset(guikit::SyntaxPreset preset) noexcept;

    [[nodiscard]] keel::f32 uiScale() const noexcept { return m_uiScale; }
    void setUiScale(keel::f32 scale) noexcept;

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

    /// Opens any typed `InspectRoot` (or Workspace overview when `root.empty()`) using the active `Workspace Mode`.
    void openInspector(const InspectRoot& root = {}, keel::ArrayRef<InspectStep> path = {});

    /// Launches (or reuses an already-open when `allow_reuse` is true) standalone `numkit_workspace` window for `root`.
    /// Falls back to the in-IDE `InspectorModal` if the standalone binary cannot be located.
    bool openInspectorWindow(
        const InspectRoot& root = {},
        keel::ArrayRef<InspectStep> path = {},
        bool allow_reuse = true
    );

    /// Opens `var_name` (or the root `Workspace` overview page when empty) using the active `Workspace Mode`.
    void openWorkspace(keel::StringRef var_name = {}, keel::ArrayRef<InspectStep> path = {});

    /// Launches (or reuses an already-open when `allow_reuse` is true) standalone `numkit_workspace` window.
    /// Falls back to the in-IDE modal if the standalone binary cannot be located.
    bool openWorkspaceWindow(
        keel::StringRef var_name = {},
        keel::ArrayRef<InspectStep> path = {},
        bool allow_reuse = true
    );

    /// Opens `fig_id` (`-1` = active `gcf` or root `Figures` overview when no figures exist) and optional `axes_id` using `Figures Mode`.
    void openFigures(keel::i32 fig_id = -1, keel::i32 axes_id = -1);

    /// Opens the root `Figures` gallery overview using the user's active `Figures Mode`.
    void openFiguresOverview();

    /// Opens the full-featured `Filesystem` viewer using the user's active `Filesystem Mode` (`Modal Dialog` or `Separate Window`).
    void openFilesystem(keel::StringRef reveal_path = {}, keel::StringRef await_root_dir = {});

    /// Opens the full-featured `Terminal` surface using the user's active `Terminal Mode` (`Modal Dialog` or `Separate Window`).
    void openTerminal();

    /// Launches (or focuses an already-open when `allow_reuse` is true) standalone `numkit_terminal` OS window.
    /// Falls back to the in-IDE `TerminalModal` if the standalone binary cannot be located.
    bool openTerminalWindow(bool allow_reuse = true);

    /// Launches (or focuses an already-open when `allow_reuse` is true) standalone `numkit_filesystem` OS window.
    /// Falls back to the in-IDE `FilesystemModal` if the standalone binary cannot be located.
    bool openFilesystemWindow(
        keel::StringRef initial_dir = {},
        keel::StringRef reveal_path = {},
        bool allow_reuse = true
    );

    /// Opens or focuses `file` in a dedicated editor tab and jumps to 1-based `(line, col)`.
    bool openScriptLocation(keel::StringRef file, keel::u32 line = 0u, keel::u32 col = 1u);

    /// Opens an inspectable data or signal file (`.mat`, `.h5`, `.hdf5`, `.nde`, `.wav`, `.flac`, etc.) inside the Inspector.
    void openDataFile(keel::StringRef file_path, keel::ArrayRef<InspectStep> path = {});

    /// Dispatches file opening via `m_session.isInspectableDataFile(file_path)`: inspectable data/signal files -> Inspector, otherwise Script Editor.
    bool openFile(keel::StringRef file_path, keel::u32 line = 0u, keel::u32 col = 1u);

    /// Reveals `file_path` in the docked `Filesystem` panel (or opens `Filesystem` modal/window when collapsed/hidden).
    void revealFileInFilesystem(keel::StringRef file_path);

    /// Returns true when the unsaved-changes confirmation modal is open for a dirty script tab close request.
    [[nodiscard]] bool isCloseConfirmOpen() const noexcept { return m_closeConfirmOpen; }

    /// Launches (or reuses an already-open when `allow_reuse` is true) standalone `numkit_figures` window.
    /// Falls back to the in-IDE modal if the standalone binary cannot be located.
    bool openFiguresWindow(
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
        RevealInFilesystem,
        SetFolderAsCwd
    };

    void applyPendingTabAction();
    void importFilesIntoDirectory(guikit::Context& ui, keel::StringRef target_dir = {});
    void handleDroppedHostFiles(guikit::Context& ui);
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
    void spawnWorkspaceWithEndpoint(
        keel::StringRef workspace_exe,
        keel::StringRef endpoint,
        const InspectRoot& root,
        keel::ArrayRef<InspectStep> path
    );
    void spawnFiguresWithEndpoint(
        keel::StringRef figures_exe,
        keel::StringRef endpoint,
        keel::i32 fig_id,
        keel::i32 axes_id,
        bool overview
    );
    void spawnFilesystemWithEndpoint(
        keel::StringRef filesystem_exe,
        keel::StringRef engine_endpoint,
        keel::StringRef initial_dir,
        keel::StringRef reveal_path
    );
    void spawnTerminalWithEndpoint(
        keel::StringRef terminal_exe,
        keel::StringRef engine_endpoint,
        keel::StringRef initial_dir
    );
    void syncObservedCwdChanges();
    void syncCompanionTerminals();
    void pushTerminalFullSnapshotToClient(keel::u64 client_id, keel::u32 acked_resync_seq = 0u);
    void setTerminalAutoExecuteOnPaste(bool enabled, keel::u64 exclude_client_id = 0u);
    void reapFinishedCompanions() noexcept;
    void autoOpenNewFigures();
    void syncDocumentTabsToLayout();
    void syncActiveScriptWithFocusAndLayout(guikit::Context& ui);
    void syncWorkspaceStatsScope() noexcept;
    void autoOpenPausedDebugFile();
    void triggerUiWake() noexcept;
    [[nodiscard]] IdeSurfaceMode effectiveWorkspaceMode() const noexcept {
        return m_caps.companion_windows ? m_workspaceMode : IdeSurfaceMode::ModalDialog;
    }
    [[nodiscard]] IdeSurfaceMode effectiveFiguresMode() const noexcept {
        return m_caps.companion_windows ? m_figuresMode : IdeSurfaceMode::ModalDialog;
    }
    [[nodiscard]] IdeSurfaceMode effectiveFilesystemMode() const noexcept {
        return m_caps.companion_windows ? m_filesystemMode : IdeSurfaceMode::ModalDialog;
    }
    [[nodiscard]] IdeSurfaceMode effectiveTerminalMode() const noexcept {
        return m_caps.companion_windows ? m_terminalMode : IdeSurfaceMode::ModalDialog;
    }
    [[nodiscard]] keel::u64 computeSessionDirtyHash() const noexcept;

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    EngineSession m_session{};
    IdeCompanionServer m_companion{};
    keel::CoalescedFileWatcher m_fsWatcher{};
    guikit::FileClipboardData m_fsClipboard{};
    mutable keel::Mutex m_wakeMutex{};
    EngineSession::WakeFn m_savedWake{};
    InProcessEngineStarter m_inProcessStarter{};
    bool m_embeddedInHostShell = false;
    keel::String m_exeHint{};
    keel::Array<keel::ChildProcess> m_workspaceChildren{};
    keel::Array<keel::ChildProcess> m_figuresChildren{};
    keel::Array<keel::ChildProcess> m_filesystemChildren{};
    keel::Array<keel::ChildProcess> m_terminalChildren{};
    guikit::MainWindow* m_activeWindow = nullptr;
    keel::u64 m_lastObservedCwdRev = 0u;
    keel::u64 m_lastObservedTelemetryRev = 0u;
    keel::u64 m_lastBroadcastRecentDirsRev = 0u;
    keel::u64 m_lastBroadcastSearchPathsRev = 0u;
    bool m_termSyncInitialized = false;
    keel::u64 m_termSyncedRevision = 0u;
    keel::u64 m_termSyncedClearEpoch = 0u;
    keel::u64 m_termSyncedEndOrdinal = 0u;
    keel::usize m_termSyncedHistorySize = 0u;
    bool m_termLastTailOpenStream = false;
    bool m_termSyncedBusy = false;
    bool m_termSyncedDebugPaused = false;
    keel::f32 m_termSyncedZoom = 1.0f;
    bool m_hasPendingFilesystemNav = false;
    keel::String m_pendingFilesystemRevealPath{};
    keel::String m_pendingFilesystemRevealDir{};
    bool m_hasPendingFiguresNav = false;
    bool m_figuresSpawnPending = false;
    keel::i32 m_pendingFigId = -1;
    keel::i32 m_pendingAxesId = -1;
    bool m_pendingFigOverview = false;
    bool m_hasPendingWorkspaceNav = false;
    InspectRoot m_pendingWorkspaceRoot{};
    keel::String m_pendingWorkspacePath{};
    keel::Optional<InspectRoot> m_pendingOfflineInspectRoot{};
    keel::Array<InspectStep> m_pendingOfflineInspectPath{};

    guikit::DockLayout m_layout{};
    keel::Array<keel::String> m_trackedDocIds{};
    PendingTabAction m_pendingTabAction = PendingTabAction::None;
    keel::String m_pendingTabActionDockId{};
    keel::String m_pendingTabActionFilePath{};
    bool m_closeConfirmOpen = false;
    bool m_pendingConfirmedClose = false;
    keel::Array<keel::String> m_closeConfirmCandidateIds{};
    keel::String m_closeConfirmAnchorId{};
    bool m_showFilesystem = true;
    bool m_showWorkspace = true;
    bool m_showFigures = true;
    bool m_showTerminal = true;
    bool m_showNkUiPreview = false;
    keel::u64 m_lastNkUiRev = 0u;
    IdeHostCapabilities m_caps = IdeHostCapabilities::defaults();
    bool m_autoOpenFigures = false;
    IdeSurfaceMode m_workspaceMode = IdeSurfaceMode::ModalDialog;
    IdeSurfaceMode m_figuresMode = IdeSurfaceMode::ModalDialog;
    IdeSurfaceMode m_filesystemMode = IdeSurfaceMode::ModalDialog;
    IdeSurfaceMode m_terminalMode = IdeSurfaceMode::ModalDialog;
    guikit::ThemePreset m_themePreset = guikit::ThemePreset::Dark;
    guikit::SyntaxPreset m_syntaxPreset = guikit::SyntaxPreset::Auto;
    bool m_themeInitialized = false;
    bool m_syntaxInitialized = false;
    bool m_pendingThemeApply = false;
    bool m_pendingSyntaxApply = false;
    keel::f32 m_uiScale = 1.0f;
    bool m_uiScaleInitialized = false;
    bool m_pendingUiScaleApply = false;
    bool m_autoOpenPausedFile = true;
    keel::u64 m_lastAutoOpenedDebugRev = 0u;
    keel::u64 m_lastFigureListRev = 0u;
    keel::u64 m_lastObservedFigPushRev = 0u;
    keel::u64 m_lastObservedFigSceneGen = 0u;
    keel::u64 m_lastObservedVfsRev = 0u;
    keel::usize m_lastKnownFigureCount = 0u;
    keel::u64 m_lastHandledRaiseSerial = 0u;

    keel::String m_sessionFilePath{};
    keel::String m_explicitVfsRootBoundary{};
    bool m_hasExplicitVfsRootBoundary = false;
    bool m_hasCompletedInitialVfsClamp = false;
    bool m_lastSyncedShowHiddenFiles = false;
    keel::u64 m_lastClampedCwdRev = 0u;
    keel::String m_lastClampedBoundary{};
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
    guikit::FolderPickerModal m_folderPicker{};

    FilesystemPanel m_filesystem{};
    WorkspacePanel m_workspace{};
    FiguresPanel m_figures{};
    NkUiPreviewPanel m_nkUiPreview{};
    TerminalPanel m_terminal{};
    ScriptEditorPanel m_editor{};
    FilesystemModal m_filesystemModal{};
    InspectorModal m_inspectorModal{};
    FiguresModal m_figuresModal{};
    TerminalModal m_terminalModal{};
    ExamplesGalleryModal m_examplesGalleryModal{};
    PackageManagerModal m_packageManagerModal{};
};

} // namespace numkit::ide
