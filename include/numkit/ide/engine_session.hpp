#pragma once

#include <guikit/views/console.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/ipc.h>
#include <keel/optional.h>
#include <keel/process.h>
#include <keel/result.h>
#include <keel/string.h>
#include <keel/sync.h>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/ide_vfs_sync.hpp>

namespace guikit {
class Context;
} // namespace guikit

namespace numkit::ide {

/// Out-of-process binary IPC client managing `numkit --ide-connect` lifecycle and async frame dispatch.
class EngineSession {
public:
    using WakeFn = keel::Function<void()>;
    using TileCallback = keel::Function<void(keel::u32 req_id, bool ok, VarTileResponse, keel::StringRef err)>;
    using StatsCallback = keel::Function<void(keel::u32 req_id, bool ok, VarStatsResponse, keel::StringRef err)>;
    using InspectCallback = keel::Function<void(keel::u32 req_id, bool ok, InspectPathResponse, keel::StringRef err)>;
    using MutateCallback = keel::Function<void(keel::u32 req_id, MutateVarResponse)>;
    using CompleteCallback = keel::Function<void(keel::u32 req_id, CompleteResponse)>;
    using SyntaxCallback = keel::Function<void(keel::u32 req_id, CheckSyntaxResponse)>;
    using DefinitionCallback = keel::Function<void(keel::u32 req_id, ResolveDefinitionResponse)>;
    using EndpointCallback = keel::Function<void(keel::u32 req_id, bool ok, keel::StringRef endpoint, keel::StringRef err)>;
    using FigureViewCallback = keel::Function<void(keel::u32 req_id, bool ok, FigureViewResponse, keel::StringRef err)>;
    using FigureHitTestCallback = keel::Function<void(keel::u32 req_id, bool ok, FigureHitTestResponse, keel::StringRef err)>;
    using FigureInteractCallback = keel::Function<void(keel::u32 req_id, FigureInteractResponse)>;
    using FigureExportCallback = keel::Function<void(keel::u32 req_id, FigureExportResponse)>;
    using PackagesCatalogCallback = keel::Function<void(keel::u32 req_id, PackagesCatalogResponse)>;
    using PackageOpCallback = keel::Function<void(keel::u32 req_id, PackageOpResponse)>;
    using DataFormatsCallback = keel::Function<void(keel::u32 req_id, DataFormatsResponse)>;
    using SignalWindowCallback = keel::Function<void(keel::u32 req_id, bool ok, GetSignalWindowResponse, keel::StringRef err)>;
    using ImportNodeCallback = keel::Function<void(keel::u32 req_id, ImportInspectedNodeResponse)>;
    using SearchPathMutateDelegate = keel::Function<bool(keel::StringRef dir, bool is_add, bool include_subfolders)>;
    using TerminalSubmitDelegate = keel::Function<bool(keel::StringRef code, keel::usize echoed_line_count)>;
    using TerminalActionDelegate = keel::Function<bool()>;

    EngineSession();
    ~EngineSession();

    EngineSession(const EngineSession&) = delete;
    EngineSession& operator=(const EngineSession&) = delete;

    /// Locates the `numkit` executable via explicit hint, `NUMKIT_EXE`, `<exe_dir>/numkit`, or sibling build paths.
    [[nodiscard]] static keel::String discoverNumkitExecutable(keel::StringRef explicit_hint = {});

    /// Locates the standalone `numkit_workspace` executable via explicit hint, `NUMKIT_WORKSPACE_EXE`,
    /// `NUMKIT_INSPECTOR_EXE`, or `<exe_dir>`.
    [[nodiscard]] static keel::String discoverWorkspaceExecutable(keel::StringRef explicit_hint = {});

    /// Locates the standalone `numkit_figures` executable via explicit hint, `NUMKIT_FIGURES_EXE`,
    /// `NUMKIT_FIGURE_EXE`, or `<exe_dir>`.
    [[nodiscard]] static keel::String discoverFiguresExecutable(keel::StringRef explicit_hint = {});

    /// Locates the standalone `numkit_filesystem` executable via explicit hint, `NUMKIT_FILESYSTEM_EXE`,
    /// `NUMKIT_FILES_EXE`, or `<exe_dir>`.
    [[nodiscard]] static keel::String discoverFilesystemExecutable(keel::StringRef explicit_hint = {});

    /// Locates the standalone `numkit_terminal` executable via explicit hint, `NUMKIT_TERMINAL_EXE`, or `<exe_dir>`.
    [[nodiscard]] static keel::String discoverTerminalExecutable(keel::StringRef explicit_hint = {});

    /// Resolves the effective working directory for running a disk-backed `.m` file:
    /// takes `path_dirname(normalize(script_file))` and walks upward above any `+package`, `@Class`, or `private` directories.
    [[nodiscard]] static keel::String resolveScriptRunDirectory(keel::StringRef script_file);

    /// Spawns a separate `numkit --ide-connect <endpoint>` child process and connects over binary IPC.
    [[nodiscard]] keel::Result<void> start(keel::StringRef numkit_exe_path = {}, WakeFn ui_wake = {});

    /// Connects as an auxiliary IPC client to an already-running `numkit` multi-client endpoint.
    [[nodiscard]] keel::Result<void> connect(keel::StringRef endpoint, WakeFn ui_wake = {});

    /// Starts an owned in-process engine session over a pre-connected `IpcChannel::create_pair()` end,
    /// performing the full workspace/figures/cwd/search-path handshake and sending `ShutdownReq` on `stop()`.
    [[nodiscard]] keel::Result<void> startOwnedChannel(keel::ipc::IpcChannel channel, WakeFn ui_wake = {});

    /// Attaches an already-connected `IpcChannel` (primarily for deterministic channel-pair tests).
    void attachChannel(keel::ipc::IpcChannel channel, WakeFn ui_wake = {});

    /// Gracefully shuts down the remote engine (if owned) or disconnects from an external engine endpoint.
    void stop() noexcept;

    /// Non-blocking UI-thread frame pump; drains all queued IPC frames and fires callbacks.
    void poll();

    // ── Requests ────────────────────────────────────────────────────────────
    keel::u32 eval(
        keel::StringRef code,
        bool silent = false,
        keel::StringRef script_dir = {},
        keel::StringRef script_file = {},
        bool echo_command = true
    );
    keel::u32 evalSection(
        keel::StringRef snippet,
        keel::u32 first_line,
        keel::StringRef context_code,
        keel::StringRef script_dir,
        keel::StringRef script_file,
        keel::StringRef display_command = {}
    );
    void cancelEval();
    keel::u32 refreshWorkspace();
    keel::u32 resetWorkspace();
    /// Configures whether the engine computes statistics in workspace snapshots (`None`, `BasicOnly`, `Full`).
    /// If already connected and the scope changes, sends an updated `GetWorkspaceReq`.
    void setWorkspaceStatsScope(VarStatsScope scope);
    [[nodiscard]] VarStatsScope workspaceStatsScope() const noexcept { return m_workspaceStatsScope; }
    /// Enables or disables opt-in out-of-process engine CPU/GPU/RAM telemetry push events.
    void setTelemetryEnabled(bool enabled);
    [[nodiscard]] bool telemetryEnabled() const noexcept { return m_telemetryEnabled; }
    [[nodiscard]] const EngineTelemetryEvent& telemetry() const noexcept { return m_telemetry; }
    [[nodiscard]] keel::u64 telemetryRevision() const noexcept { return m_telemetryRev; }
    keel::u32 requestTile(const VarTileRequest& req, TileCallback on_done);
    keel::u32 requestStats(const VarStatsRequest& req, StatsCallback on_done);
    keel::u32 requestInspect(const InspectPathRequest& req, InspectCallback on_done);
    keel::u32 mutateVar(const MutateVarRequest& req, MutateCallback on_done = {});
    keel::u32 requestComplete(keel::StringRef prefix, CompleteCallback on_done);
    keel::u32 requestCwd();
    keel::u32 setCwd(keel::StringRef path);

    /// Pre-seeds the initial working directory (applied immediately to `cwd()` and sent on `start()` if still valid).
    void setInitialCwd(keel::StringRef path);

    /// Synchronizes only the mirrored local `cwd()` (normalizing `path` and bumping `cwdRevision()` only when changed, without sending `SetCwdReq`).
    void syncCwdLocal(keel::StringRef path);

    /// Replaces the persisted user search-path list and applies it to the running engine when connected.
    void setConfiguredSearchPaths(keel::ArrayRef<keel::String> paths);
    /// Synchronizes only the mirrored persisted search-path list (without sending `ModifySearchPathReq`).
    void syncConfiguredSearchPathsLocal(keel::ArrayRef<keel::String> paths);
    /// Optional delegate intercepting `addSearchPath` / `removeSearchPath` (used by `numkit_filesystem` companion).
    void setSearchPathMutateDelegate(SearchPathMutateDelegate fn) { m_searchPathMutateDelegate = keel::move(fn); }

    /// Optional delegates intercepting Terminal REPL submit/interrupt/clear actions (used by `numkit_terminal` companion).
    void setTerminalReplDelegates(
        TerminalSubmitDelegate on_submit,
        TerminalActionDelegate on_interrupt,
        TerminalActionDelegate on_clear
    );
    [[nodiscard]] bool hasTerminalReplDelegate() const noexcept { return static_cast<bool>(m_terminalSubmitDelegate); }
    void setExternalExecState(bool busy, bool debug_paused) noexcept;
    void clearExternalExecState() noexcept;
    void submitTerminalCommand(keel::StringRef code, keel::usize echoed_line_count = 0u);
    void interruptTerminalExecution();
    void clearTerminalTranscript();
    [[nodiscard]] keel::ArrayRef<keel::String> configuredSearchPaths() const noexcept { return m_userSearchPaths.as_ref(); }
    [[nodiscard]] keel::u64 configuredSearchPathRevision() const noexcept { return m_userSearchPathRev; }
    [[nodiscard]] keel::ArrayRef<keel::String> searchPaths() const noexcept { return m_searchPaths.as_ref(); }
    [[nodiscard]] keel::u64 searchPathRevision() const noexcept { return m_searchPathRev; }
    [[nodiscard]] bool isDirOnSearchPath(keel::StringRef dir) const;
    [[nodiscard]] bool hasSubtreeOnSearchPath(keel::StringRef dir) const;
    keel::u32 requestSearchPaths();
    keel::u32 addSearchPath(keel::StringRef dir, bool include_subfolders = false);
    keel::u32 removeSearchPath(keel::StringRef dir, bool include_subfolders = false);
    keel::u32 checkSyntax(keel::StringRef code, SyntaxCallback on_done, keel::StringRef script_file = {});
    keel::u32 resolveDefinition(const ResolveDefinitionRequest& req, DefinitionCallback on_done);
    keel::u32 debugStart(const DebugStartRequest& req);
    keel::u32 debugStep(const DebugStepRequest& req);
    keel::u32 debugSelectFrame(keel::u32 depth);
    bool syncBreakpoints(keel::ArrayRef<WireBreakpoint> breakpoints, bool stop_on_error);
    keel::u32 requestClientEndpoint(EndpointCallback on_done = {});
    keel::u32 requestFigureList();
    keel::u32 awaitFreshFigureList();
    keel::u32 queryFigureView(const FigureViewRequest& req, FigureViewCallback on_done);
    keel::u32 figureHitTest(const FigureHitTestRequest& req, FigureHitTestCallback on_done);
    keel::u32 figureInteract(const FigureInteractRequest& req, FigureInteractCallback on_done = {});
    keel::u32 figureExport(const FigureExportRequest& req, FigureExportCallback on_done);
    keel::u32 requestPackagesCatalog(bool include_resources, PackagesCatalogCallback on_done);
    keel::u32 executePackageOp(
        const PackageOpRequest& req,
        PackageOpCallback on_done,
        bool include_packages_vfs_sync = false
    );
    keel::u32 requestDataFormats(DataFormatsCallback on_done = {});
    [[nodiscard]] keel::ArrayRef<WireDataFormatInfo> dataFormats() const noexcept { return m_dataFormats.as_ref(); }
    [[nodiscard]] keel::u64 dataFormatsRevision() const noexcept { return m_dataFormatsRev; }
    [[nodiscard]] keel::Optional<const WireDataFormatInfo&> findDataFormatByExtension(keel::StringRef path_or_ext) const noexcept;
    [[nodiscard]] bool isInspectableDataFile(keel::StringRef path_or_ext) const noexcept;
    /// Builds a semicolon-separated wildcard dialog pattern (e.g. `"*.mat;*.h5;*.hdf5;*.nde"`)
    /// from the dynamic `dataFormats()` registry, optionally filtered by `category`.
    [[nodiscard]] keel::String buildDataFormatsWildcardPattern(
        keel::Optional<WireDataFormatCategory> category = {}
    ) const;
    keel::u32 requestSignalWindow(const GetSignalWindowRequest& req, SignalWindowCallback on_done);
    keel::u32 importInspectedNode(const ImportInspectedNodeRequest& req, ImportNodeCallback on_done = {});
    void sendNkUiEvent(const WireNkUiEvent& ev);
    void sendUiWidgetEvent(const WireUiWidgetEvent& ev);
    void sendHostFileDialogResponse(const HostFileDialogResponse& resp);
    [[nodiscard]] bool consumePendingEditorOpenFile(keel::String& out_path);
    void servicePendingHostFileDialogs(guikit::Context& ui);

    // ── Session State Queries (UI thread) ───────────────────────────────────
    [[nodiscard]] bool isConnected() const noexcept { return m_connected; }
    [[nodiscard]] bool isBusy() const noexcept { return m_busy || (m_externalExecOverride && m_externalBusy); }
    [[nodiscard]] bool isDebugPaused() const noexcept {
        return m_connected && !isBusy() && (m_debugState.paused || (m_externalExecOverride && m_externalDebugPaused));
    }
    [[nodiscard]] bool isDebugSessionActive() const noexcept {
        return m_connected && (m_debugInFlight || m_debugState.paused || (m_externalExecOverride && m_externalDebugPaused));
    }
    [[nodiscard]] keel::u64 workspaceGeneration() const noexcept { return m_workspaceGen; }
    [[nodiscard]] keel::u64 evalCompletionGeneration() const noexcept { return m_evalDoneGen; }
    [[nodiscard]] keel::u64 dataFileWatcherGeneration() const noexcept { return m_dataFileWatchGen; }
    void notifyDataFilesChanged() noexcept { ++m_dataFileWatchGen; }
    /// Returns the active content generation for `root`: `workspaceGeneration()` for `WorkspaceVar`,
    /// or a stat-validated file content generation for `DataFile` (immune to unrelated workspace mutations).
    [[nodiscard]] keel::u64 inspectTargetGeneration(const InspectRoot& root) const;
    [[nodiscard]] keel::u64 transcriptRevision() const noexcept { return m_console.Revision(); }
    [[nodiscard]] keel::u64 cwdRevision() const noexcept { return m_cwdRev; }
    [[nodiscard]] keel::u64 debugRevision() const noexcept { return m_debugRev; }
    [[nodiscard]] keel::u64 evalErrorRevision() const noexcept { return m_evalErrorRev; }
    [[nodiscard]] guikit::ConsoleBuffer& consoleBuffer() noexcept { return m_console; }
    [[nodiscard]] const guikit::ConsoleBuffer& consoleBuffer() const noexcept { return m_console; }
    [[nodiscard]] keel::String transcript() const { return m_console.ExportPlainText(); }
    [[nodiscard]] keel::StringRef cwd() const noexcept { return m_cwd.as_ref(); }
    [[nodiscard]] keel::StringRef lastError() const noexcept { return m_lastError.as_ref(); }
    [[nodiscard]] keel::StringRef executablePath() const noexcept { return m_exePath.as_ref(); }
    [[nodiscard]] keel::StringRef clientEndpoint() const noexcept { return m_clientEndpoint.as_ref(); }
    [[nodiscard]] const DebugStateResponse& debugState() const noexcept { return m_debugState; }
    [[nodiscard]] const EvalResponse& lastEvalResponse() const noexcept { return m_lastEvalResp; }
    [[nodiscard]] keel::StringRef lastEvalScriptFile() const noexcept { return m_lastEvalScriptFile.as_ref(); }
    [[nodiscard]] const EvalResponse& lastScriptErrorResponse() const noexcept { return m_lastScriptErrorResp; }
    [[nodiscard]] keel::StringRef lastScriptErrorFile() const noexcept { return m_lastScriptErrorFile.as_ref(); }
    [[nodiscard]] keel::u64 scriptErrorSeq() const noexcept { return m_scriptErrorSeq; }
    [[nodiscard]] keel::ArrayRef<WorkspaceVarEntry> workspace() const noexcept { return m_workspace; }
    [[nodiscard]] keel::ArrayRef<WireFigureSummary> figures() const noexcept { return m_figures; }
    [[nodiscard]] keel::i32 currentFigureId() const noexcept { return m_currentFigureId; }
    [[nodiscard]] bool isFigureListReady() const noexcept { return m_connected && m_figureListLoaded; }
    struct PushedFigureViewEntry {
        keel::i32 fig_node_id = -1;
        keel::u64 fig_generation = 0u;
        keel::u64 push_seq = 0u;
        keel::Arc<FigureViewResponse> view{};
    };

    [[nodiscard]] const PushedFigureViewEntry* findPushedFigureView(keel::i32 fig_id) const noexcept;
    [[nodiscard]] keel::u64 pushedFigureViewRevision() const noexcept { return m_pushedFigureViewRev; }
    [[nodiscard]] keel::u64 figureSceneGeneration() const noexcept { return m_figureSceneGen; }
    [[nodiscard]] keel::u64 figureListRevision() const noexcept { return m_figureListRev; }
    /// Monotonic raise counter from the worker's `GraphicsScene`.
    /// @return Current figure-raise serial number.
    [[nodiscard]] keel::u64 figureRaiseSerial() const noexcept { return m_figureRaiseSerial; }
    /// Node ID of the most recently raised visible figure.
    /// @return Raised Figure node ID, or `-1` if none.
    [[nodiscard]] keel::i32 raisedFigureId() const noexcept { return m_raisedFigureId; }
    /// Whether the most recent visible figure raise requested force-showing a closed viewer (`shg`).
    /// @return True if the last figure raise should surface even when auto-open is disabled.
    [[nodiscard]] bool raisedFigureForceShow() const noexcept { return m_raisedForceShow; }

    /// Returns true if `path` contains a `.numkit` directory segment.
    [[nodiscard]] static bool isPackageTreePath(keel::StringRef path) noexcept;
    /// Returns true when the connected engine runs inside an isolated sandbox VFS (e.g. Web Worker).
    [[nodiscard]] bool usesIsolatedWorkerVfs() const noexcept { return m_isolatedWorkerVfs; }
    /// Enables or disables incremental VFS delta sync over NKIP (primarily for Web Worker or isolated-directory tests).
    void setIsolatedWorkerVfs(bool enabled, keel::StringRef sandbox_root = {});
    /// Captures and pushes any local VFS deltas to the isolated worker immediately.
    void syncLocalVfsToWorker(bool include_packages = false);
    /// Notifies the session that the local VFS tree changed (pushes deltas if connected and bumps `vfsRevision()`).
    void notifyLocalVfsMutated(bool include_packages = false, keel::StringRef mutated_path_hint = {});
    [[nodiscard]] const WireNkUiTree& nkUiTree() const noexcept { return m_nkUiTree; }
    [[nodiscard]] keel::u64 nkUiTreeRevision() const noexcept { return m_nkUiTreeRev; }
    [[nodiscard]] bool isNkUiActive() const noexcept { return m_connected && m_nkUiTree.active; }
    [[nodiscard]] keel::u64 vfsRevision() const noexcept { return m_vfsRev; }

    void clearTranscript() noexcept {
        m_console.Clear();
    }

    void appendTranscriptLine(keel::StringRef line);

private:
    static void onIpcWake(void* user_data) noexcept;
    void triggerWake() noexcept;
    void failAllPendingRequests(keel::StringRef reason);
    void handleDisconnect(keel::StringRef reason);
    void recordCompletedEvalOutcome(EvalResponse resp, keel::String cur_script_file);
    void sendTelemetrySubscription();
    void handleFrame(const keel::ipc::Frame& frame);
    [[nodiscard]] keel::u32 nextReqId() noexcept { return m_nextReqId++; }

    struct PendingTile {
        keel::u32 req_id = 0u;
        TileCallback cb{};
    };
    struct PendingStats {
        keel::u32 req_id = 0u;
        StatsCallback cb{};
    };
    struct PendingInspect {
        keel::u32 req_id = 0u;
        InspectCallback cb{};
    };
    struct PendingMutate {
        keel::u32 req_id = 0u;
        MutateCallback cb{};
    };
    struct PendingComplete {
        keel::u32 req_id = 0u;
        CompleteCallback cb{};
    };
    struct PendingSyntax {
        keel::u32 req_id = 0u;
        SyntaxCallback cb{};
    };
    struct PendingDefinition {
        keel::u32 req_id = 0u;
        DefinitionCallback cb{};
    };
    struct PendingEndpoint {
        keel::u32 req_id = 0u;
        EndpointCallback cb{};
    };
    struct PendingFigureView {
        keel::u32 req_id = 0u;
        FigureViewCallback cb{};
    };
    struct PendingFigureHitTest {
        keel::u32 req_id = 0u;
        FigureHitTestCallback cb{};
    };
    struct PendingFigureInteract {
        keel::u32 req_id = 0u;
        FigureInteractCallback cb{};
    };
    struct PendingFigureExport {
        keel::u32 req_id = 0u;
        FigureExportCallback cb{};
    };
    struct PendingPackagesCatalog {
        keel::u32 req_id = 0u;
        PackagesCatalogCallback cb{};
    };
    struct PendingPackageOp {
        keel::u32 req_id = 0u;
        PackageOpCallback cb{};
    };
    struct PendingDataFormats {
        keel::u32 req_id = 0u;
        DataFormatsCallback cb{};
    };
    struct PendingSignalWindow {
        keel::u32 req_id = 0u;
        SignalWindowCallback cb{};
    };
    struct PendingImportNode {
        keel::u32 req_id = 0u;
        ImportNodeCallback cb{};
    };

    keel::ipc::IpcChannel m_channel{};
    keel::ChildProcess m_child{};
    mutable keel::Mutex m_wakeMutex{};
    WakeFn m_wake{};
    bool m_ownsEngine = false;
    bool m_hasStartedOnce = false;
    bool m_connected = false;
    bool m_busy = false;
    bool m_debugInFlight = false;
    bool m_externalExecOverride = false;
    bool m_externalBusy = false;
    bool m_externalDebugPaused = false;
    keel::u32 m_nextReqId = 1u;
    keel::u32 m_activeEvalReqId = 0u;
    keel::u64 m_workspaceGen = 0u;
    VarStatsScope m_workspaceStatsScope = VarStatsScope::BasicOnly;
    bool m_telemetryEnabled = false;
    keel::u32 m_lastTelemetryReqId = 0u;
    EngineTelemetryEvent m_telemetry{};
    keel::u64 m_telemetryRev = 0u;
    keel::u64 m_cwdRev = 0u;
    struct DataFileStatProbeEntry {
        keel::String norm_path{};
        keel::u64 last_probe_token = 0u;
        keel::u64 file_size = 0u;
        keel::i64 mtime_ns = 0;
        bool has_stat = false;
        keel::u64 content_gen = 1u;
    };

    keel::u64 m_userSearchPathRev = 0u;
    keel::u64 m_searchPathRev = 0u;
    keel::u64 m_debugRev = 0u;
    keel::u64 m_vfsRev = 0u;
    keel::u64 m_evalDoneGen = 1u;
    keel::u64 m_dataFileWatchGen = 1u;
    mutable keel::Array<DataFileStatProbeEntry> m_dataFileProbes{};
    bool m_isolatedWorkerVfs = false;
    bool m_pendingPackageVfsSync = false;
    VfsSyncTracker m_vfsTracker{};
    keel::u64 m_evalErrorRev = 0u;
    keel::u64 m_scriptErrorSeq = 0u;
    keel::u64 m_figureSceneGen = 0u;
    keel::u64 m_figureListRev = 0u;
    keel::u64 m_figureRaiseSerial = 0u;
    keel::i32 m_raisedFigureId = -1;
    bool m_raisedForceShow = false;
    keel::u64 m_pushedFigureViewRev = 0u;
    keel::u64 m_receivedPushSeq = 0u;
    keel::u64 m_pendingAckPushSeq = 0u;
    keel::i32 m_currentFigureId = -1;
    bool m_figureListLoaded = false;
    keel::u32 m_awaitFigureListReqId = 0u;

    guikit::ConsoleBuffer m_console{};
    keel::String m_exePath{};
    keel::String m_clientEndpoint{};
    keel::String m_cwd{};
    keel::Array<keel::String> m_userSearchPaths{};
    keel::Array<keel::String> m_searchPaths{};
    SearchPathMutateDelegate m_searchPathMutateDelegate{};
    TerminalSubmitDelegate m_terminalSubmitDelegate{};
    TerminalActionDelegate m_terminalInterruptDelegate{};
    TerminalActionDelegate m_terminalClearDelegate{};
    keel::String m_lastError{};
    keel::String m_pendingEvalScriptFile{};
    keel::String m_lastEvalScriptFile{};
    EvalResponse m_lastEvalResp{};
    keel::String m_lastScriptErrorFile{};
    EvalResponse m_lastScriptErrorResp{};
    DebugStateResponse m_debugState{};
    keel::Array<WorkspaceVarEntry> m_workspace{};
    keel::Array<WireFigureSummary> m_figures{};
    keel::Array<PushedFigureViewEntry> m_pushedFigureViews{};
    WireNkUiTree m_nkUiTree{};
    keel::u64 m_nkUiTreeRev = 0u;
    keel::Array<WireDataFormatInfo> m_dataFormats{};
    keel::u64 m_dataFormatsRev = 0u;

    keel::Array<PendingTile> m_pendingTiles{};
    keel::Array<PendingStats> m_pendingStats{};
    keel::Array<PendingInspect> m_pendingInspects{};
    keel::Array<PendingMutate> m_pendingMutates{};
    keel::Array<PendingComplete> m_pendingCompletes{};
    keel::Array<PendingSyntax> m_pendingSyntax{};
    keel::Array<PendingDefinition> m_pendingDefinitions{};
    keel::Array<PendingEndpoint> m_pendingEndpoints{};
    keel::Array<PendingFigureView> m_pendingFigureViews{};
    keel::Array<PendingFigureHitTest> m_pendingFigureHitTests{};
    keel::Array<PendingFigureInteract> m_pendingFigureInteracts{};
    keel::Array<PendingFigureExport> m_pendingFigureExports{};
    keel::Array<PendingPackagesCatalog> m_pendingPackagesCatalogs{};
    keel::Array<PendingPackageOp> m_pendingPackageOps{};
    keel::Array<PendingDataFormats> m_pendingDataFormats{};
    keel::Array<PendingSignalWindow> m_pendingSignalWindows{};
    keel::Array<PendingImportNode> m_pendingImportNodes{};
    keel::Array<keel::String> m_pendingEditorOpenFiles{};
    keel::Array<HostFileDialogEvent> m_pendingHostFileDialogs{};
    bool m_hostFileDialogActive = false;
};

} // namespace numkit::ide
