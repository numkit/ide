#pragma once

#include <guikit/context.hpp>
#include <guikit/style/palette.hpp>
#include <guikit/views/console.hpp>
#include <keel/array.h>
#include <keel/atomic.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/ipc.h>
#include <keel/ring.h>
#include <keel/string.h>
#include <keel/sync.h>
#include <keel/thread.h>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide {

/// Wire framing magic for the `IdeApp <-> Companion Window` IPC channel ('IDEC' in little-endian).
inline constexpr keel::u32 kIdeCompanionMagic = 0x43454449u;

/// Role advertised by a standalone companion process (`numkit_filesystem`, `numkit_workspace`, `numkit_figures`, `numkit_terminal`).
enum class IdeCompanionRole : keel::u8 {
    Unknown = 0u,
    Filesystem = 1u,
    Workspace = 2u,
    Figures = 3u,
    Terminal = 4u,
};

/// Wire message tags exchanged over `IdeCompanionServer` <-> `IdeCompanionClient`.
enum class IdeCompanionMsg : keel::u16 {
    // Client -> Host (`IdeApp`)
    Hello = 1u,
    OpenFile = 2u,
    RunScript = 3u,
    FsMutated = 4u,
    CwdVisited = 5u,
    RequestRestartEngine = 6u,
    MutateSearchPath = 7u,
    TerminalEval = 8u,
    TerminalInterrupt = 9u,
    TerminalClear = 10u,
    TerminalSetAutoPaste = 11u,
    TerminalSetZoom = 12u,
    TerminalRequestResync = 13u,
    FsClipboardChanged = 14u,
    FsPathRelocated = 15u,
    FsPathDeleted = 16u,

    // Host (`IdeApp`) -> Client
    SyncState = 101u,
    ThemeChanged = 102u,
    FsMutatedNotify = 103u,
    RevealFile = 104u,
    FocusWindow = 105u,
    CwdChangedNotify = 106u,
    NavigateFigures = 107u,
    NavigateWorkspace = 108u,
    RecentDirsChanged = 109u,
    UserSearchPathsChanged = 110u,
    SyntaxChanged = 111u,
    TerminalAutoPasteChanged = 112u,
    TerminalTranscriptSync = 113u,
    TerminalZoomChanged = 114u,
    FsClipboardSync = 115u,
    UiScaleChanged = 116u,
};

/// Wire-serializable snapshot of one `guikit::ConsoleLine` for lossless `Terminal` mirroring.
struct IdeCompanionTerminalLine {
    keel::String text{};
    keel::String prompt{};
    keel::String prefix{};
    guikit::ConsoleEntryKind kind = guikit::ConsoleEntryKind::Output;
    guikit::UiVariant prompt_variant = guikit::UiVariant::Primary;
    keel::u32 group_id = 0u;
    bool open_stream = false;
    keel::Array<guikit::TextSpan> spans{};
    keel::Array<guikit::ConsoleLocationSpan> locations{};
};

/// Wire-serializable full or incremental `ConsoleBuffer` sync payload pushed to `numkit_terminal`.
struct IdeCompanionTerminalSync {
    bool full_reset = false;
    bool busy = false;
    bool debug_paused = false;
    bool include_history = false;
    keel::f32 zoom = 1.0f;
    keel::u32 acked_resync_seq = 0u;
    keel::Array<IdeCompanionTerminalLine> lines{};
    keel::Array<keel::String> history{};
};

/// Captures a full or delta transcript snapshot starting at `start_line_index` within `buf`.
[[nodiscard]] IdeCompanionTerminalSync buildTerminalSyncSnapshot(
    const guikit::ConsoleBuffer& buf,
    keel::usize start_line_index,
    bool full_reset,
    bool include_history,
    bool busy,
    bool debug_paused
);

/// Tracks locally echoed command lines submitted from companion `numkit_terminal`
/// so incoming `IdeCompanionTerminalSync` deltas can absorb echoed lines without
/// duplication, flicker, or race conditions.
class IdeCompanionTerminalEchoTracker {
public:
    struct PendingLine {
        keel::String prompt{};
        keel::String text{};
        keel::String prefix{};
        guikit::UiVariant prompt_variant = guikit::UiVariant::Primary;
        bool triggers_eval = false;
        keel::String history_entry{};
    };

    void reset() noexcept;
    void recordLocalSubmit(
        const guikit::ConsoleBuffer& buf,
        keel::StringRef submitted_code,
        keel::usize echoed_line_count
    );

    [[nodiscard]] bool hasPendingEcho() const noexcept { return !m_pending.empty(); }
    [[nodiscard]] bool hasPendingEval() const noexcept;
    [[nodiscard]] bool isAwaitingResync() const noexcept { return m_targetResyncSeq != 0u; }
    [[nodiscard]] keel::u32 targetResyncSeq() const noexcept { return m_targetResyncSeq; }
    [[nodiscard]] keel::u32 issueResyncSeq() noexcept;

private:
    friend bool applyTerminalSyncToBuffer(
        guikit::ConsoleBuffer& buf,
        const IdeCompanionTerminalSync& sync,
        IdeCompanionTerminalEchoTracker* echo_tracker
    );

    keel::Ring<PendingLine> m_pending{};
    keel::u32 m_nextResyncSeq = 1u;
    keel::u32 m_targetResyncSeq = 0u;
};

/// Applies a full or delta `IdeCompanionTerminalSync` payload to `buf`, preserving multi-line callout groups & streams.
/// Returns `true` iff `echo_tracker` detected an interleaved mismatch and the caller should request a full resync.
bool applyTerminalSyncToBuffer(
    guikit::ConsoleBuffer& buf,
    const IdeCompanionTerminalSync& sync,
    IdeCompanionTerminalEchoTracker* echo_tracker = nullptr
);

/// Snapshot pushed by `IdeApp` to newly connected or resynchronized companion windows.
struct IdeCompanionSyncSnapshot {
    keel::String engine_endpoint{};
    guikit::ThemePreset theme_preset = guikit::ThemePreset::Dark;
    guikit::SyntaxPreset syntax_preset = guikit::SyntaxPreset::Auto;
    bool terminal_auto_execute_paste = false;
    keel::f32 ui_scale = 1.0f;
    keel::String cwd{};
    keel::Array<keel::String> recent_dirs{};
    keel::Array<keel::String> user_search_paths{};
    guikit::FileClipboardData fs_clipboard{};
};

/// Host-side callbacks dispatched on `IdeApp`'s UI thread during `IdeCompanionServer::poll()`.
struct IdeCompanionHostCallbacks {
    keel::Function<void(keel::u64 client_id, IdeCompanionRole role)> on_client_hello{};
    keel::Function<void(keel::StringRef path, keel::u32 line, keel::u32 col)> on_open_file{};
    keel::Function<void(keel::StringRef path)> on_run_script{};
    keel::Function<void(keel::StringRef dir)> on_fs_mutated{};
    keel::Function<void(keel::StringRef dir)> on_cwd_visited{};
    keel::Function<void()> on_request_restart_engine{};
    keel::Function<void(keel::StringRef dir, bool is_add, bool include_subfolders)> on_mutate_search_path{};
    keel::Function<void(keel::StringRef code)> on_terminal_eval{};
    keel::Function<void()> on_terminal_interrupt{};
    keel::Function<void()> on_terminal_clear{};
    keel::Function<void(bool enabled)> on_terminal_set_auto_paste{};
    keel::Function<void(keel::f32 zoom)> on_terminal_set_zoom{};
    keel::Function<void(keel::u64 client_id, keel::u32 resync_seq)> on_terminal_request_resync{};
    keel::Function<void(keel::u64 client_id, const guikit::FileClipboardData& clip)> on_fs_clipboard_changed{};
    keel::Function<void(keel::StringRef old_path, keel::StringRef new_path, bool is_dir)> on_fs_path_relocated{};
    keel::Function<void(keel::StringRef deleted_path, bool is_dir)> on_fs_path_deleted{};
};

/// Non-blocking multi-client IPC server hosted inside `IdeApp` to coordinate standalone
/// `numkit_filesystem`, `numkit_workspace`, `numkit_figures`, and `numkit_terminal` companion OS windows.
class IdeCompanionServer {
public:
    using WakeFn = keel::Function<void()>;

    IdeCompanionServer() = default;
    ~IdeCompanionServer() noexcept;

    IdeCompanionServer(const IdeCompanionServer&) = delete;
    IdeCompanionServer& operator=(const IdeCompanionServer&) = delete;

    /// Binds a unique local IPC listener (`nk-ide-comp-*`). Safe to call repeatedly (idempotent if already open).
    bool start(WakeFn ui_wake = {});

    /// Updates the UI wakeup callback invoked whenever a companion client sends a frame.
    void setWakeCallback(WakeFn ui_wake);

    /// Closes all active client channels and shuts down the listener.
    void stop() noexcept;

    [[nodiscard]] bool isRunning() const noexcept { return m_listener.is_open(); }
    [[nodiscard]] keel::StringRef endpoint() const noexcept { return m_endpoint.as_ref(); }

    /// Signals that a new companion child process was just spawned so `acceptPendingClients()` polls at full rate
    /// until the child connects (avoiding idle kernel syscalls on every frame when no spawn is pending).
    void notifyExpectingClient(keel::u64 boost_duration_ms = 3000ULL) noexcept;

    /// Non-blocking accept + frame drain across all connected companion windows.
    void poll(const IdeCompanionHostCallbacks& cb);

    /// Returns the number of currently connected companion channels (optionally filtered by `role`).
    [[nodiscard]] keel::usize clientCount() const noexcept { return m_clients.size(); }
    [[nodiscard]] bool hasConnectedRole(IdeCompanionRole role) const noexcept;

    /// Sends a full state snapshot to a specific `client_id` (or broadcasts to all when `client_id == 0`).
    void sendSyncState(keel::u64 client_id, const IdeCompanionSyncSnapshot& snap);

    /// Broadcasts a new `numkit` engine client endpoint (e.g. after `Restart Engine Process`) to all companions.
    void broadcastEngineEndpoint(
        keel::StringRef engine_endpoint,
        guikit::ThemePreset theme_preset,
        keel::StringRef cwd,
        keel::ArrayRef<keel::String> recent_dirs,
        keel::ArrayRef<keel::String> user_search_paths = {},
        guikit::SyntaxPreset syntax_preset = guikit::SyntaxPreset::Auto,
        bool terminal_auto_execute_paste = false,
        const guikit::FileClipboardData& fs_clipboard = {},
        keel::f32 ui_scale = 1.0f
    );

    /// Broadcasts a live UI theme change to all open companion windows.
    void broadcastTheme(guikit::ThemePreset preset);

    /// Broadcasts a live UI shell scale (`[0.75, 2.0]`) to all open companion windows.
    void broadcastUiScale(keel::f32 scale);

    /// Broadcasts a live editor/terminal syntax palette change to all open companion windows.
    void broadcastSyntax(guikit::SyntaxPreset preset);

    /// Broadcasts the `Auto-Execute Terminal Paste` toggle to open companion windows.
    void broadcastTerminalAutoPaste(bool enabled, keel::u64 exclude_client_id = 0u);

    /// Broadcasts a lightweight Terminal zoom factor (`[0.5, 3.0]`) without resending transcript lines.
    void broadcastTerminalZoom(keel::f32 zoom, keel::u64 exclude_client_id = 0u);

    /// Sends a `ConsoleBuffer` sync payload to `client_id` (or all connected `Terminal` companions when `client_id == 0`).
    void sendTerminalSync(keel::u64 client_id, const IdeCompanionTerminalSync& sync);

    /// Broadcasts a filesystem mutation notification so open `Filesystem` windows reload their directory tree.
    void broadcastFsMutated(keel::StringRef dir = {}, keel::u64 exclude_client_id = 0u);

    /// Broadcasts the shared `guikit::FileClipboardData` state (`Copy` / `Cut`) to open `Filesystem` windows.
    void broadcastFsClipboard(const guikit::FileClipboardData& clip, keel::u64 exclude_client_id = 0u);

    /// Broadcasts an offline/local working-directory change so companion windows stay synchronized even without engine.
    void broadcastCwdChanged(keel::StringRef dir, keel::u64 exclude_client_id = 0u);

    /// Broadcasts the updated MRU working-directory history list to open companion windows.
    void broadcastRecentDirs(keel::ArrayRef<keel::String> recent_dirs, keel::u64 exclude_client_id = 0u);

    /// Broadcasts the persisted user search-path list to open companion windows.
    void broadcastUserSearchPaths(keel::ArrayRef<keel::String> paths, keel::u64 exclude_client_id = 0u);

    /// Reuses an existing connected `numkit_filesystem` companion window: brings it to the foreground and optionally
    /// switches directory / reveals `reveal_file`. Returns `false` if no `Filesystem` companion is connected.
    bool focusFilesystemWindow(keel::StringRef reveal_file = {}, keel::StringRef await_root_dir = {});

    /// Reuses an existing connected `numkit_figures` companion window: navigates it to `(fig_id, axes_id)` or the
    /// root `Figures` gallery (`overview == true`) and brings it to the foreground.
    bool focusFiguresWindow(keel::i32 fig_id = -1, keel::i32 axes_id = -1, bool overview = false);

    /// Reuses an existing connected `numkit_workspace` companion window: navigates it to `(root, encoded_path)`
    /// (or root `Workspace` when `root.empty()`) and brings it to the foreground.
    bool focusWorkspaceWindow(const InspectRoot& root = {}, keel::StringRef encoded_path = {});

    /// Reuses an existing connected `numkit_terminal` companion window and brings it to the foreground.
    bool focusTerminalWindow();

private:
    struct ClientSlot {
        keel::u64 id = 0u;
        IdeCompanionRole role = IdeCompanionRole::Unknown;
        keel::ipc::IpcChannel channel{};
    };

    static void onIpcWake(void* user_data) noexcept;
    void triggerWake() noexcept;
    void acceptLoop();
    void acceptPendingClients(bool force = false);
    void sendFrameToAll(const keel::ipc::Frame& frame, keel::u64 exclude_client_id = 0u);

    keel::ipc::IpcListener m_listener{};
    keel::String m_endpoint{};
    keel::Mutex m_wakeMutex{};
    WakeFn m_wake{};
    keel::Mutex m_pendingAcceptMutex{};
    keel::Array<keel::ipc::IpcChannel> m_pendingAccepted{};
    keel::Atomic<bool> m_acceptRunning{false};
    keel::Thread m_acceptThread{};
    keel::u64 m_nextClientId = 1u;
    keel::u64 m_lastAcceptPollNs = 0ULL;
    keel::u64 m_fastAcceptUntilNs = 0ULL;
    keel::Array<ClientSlot> m_clients{};
};

/// Client-side callbacks dispatched on a standalone companion window's UI thread during `IdeCompanionClient::poll()`.
struct IdeCompanionClientCallbacks {
    keel::Function<void(const IdeCompanionSyncSnapshot& snap)> on_sync_state{};
    keel::Function<void(guikit::ThemePreset preset)> on_theme_changed{};
    keel::Function<void(keel::f32 scale)> on_ui_scale_changed{};
    keel::Function<void(guikit::SyntaxPreset preset)> on_syntax_changed{};
    keel::Function<void(bool enabled)> on_terminal_auto_paste_changed{};
    keel::Function<void(keel::f32 zoom)> on_terminal_zoom_changed{};
    keel::Function<void(const IdeCompanionTerminalSync& sync)> on_terminal_sync{};
    keel::Function<void(keel::StringRef dir)> on_fs_mutated{};
    keel::Function<void(const guikit::FileClipboardData& clip)> on_fs_clipboard_sync{};
    keel::Function<void(keel::StringRef full_path, keel::StringRef await_root_dir)> on_reveal_file{};
    keel::Function<void()> on_focus_window{};
    keel::Function<void(keel::StringRef dir)> on_cwd_changed{};
    keel::Function<void(keel::i32 fig_id, keel::i32 axes_id, bool overview)> on_navigate_figures{};
    keel::Function<void(const InspectRoot& root, keel::StringRef encoded_path)> on_navigate_workspace{};
    keel::Function<void(keel::ArrayRef<keel::String> recent_dirs)> on_recent_dirs_changed{};
    keel::Function<void(keel::ArrayRef<keel::String> paths)> on_user_search_paths_changed{};
};

/// Non-blocking IPC client embedded inside `numkit_filesystem`, `numkit_workspace`, `numkit_figures`, and
/// `numkit_terminal` when launched from `IdeApp` via `--ide-connect <endpoint>`.
class IdeCompanionClient {
public:
    using WakeFn = keel::Function<void()>;

    IdeCompanionClient() = default;
    ~IdeCompanionClient() noexcept;

    IdeCompanionClient(const IdeCompanionClient&) = delete;
    IdeCompanionClient& operator=(const IdeCompanionClient&) = delete;

    /// Connects to `IdeCompanionServer` at `endpoint` and immediately sends `Hello(role)`.
    bool connect(keel::StringRef endpoint, IdeCompanionRole role, WakeFn ui_wake = {});

    void disconnect() noexcept;
    [[nodiscard]] bool isConnected() const noexcept { return m_connected && m_channel.is_open(); }

    /// Drains incoming frames from `IdeApp` without blocking.
    void poll(const IdeCompanionClientCallbacks& cb);

    bool sendOpenFile(keel::StringRef path, keel::u32 line = 0u, keel::u32 col = 1u);
    bool sendRunScript(keel::StringRef path);
    bool sendFsMutated(keel::StringRef dir = {});
    bool sendFsClipboardChanged(const guikit::FileClipboardData& clip);
    bool sendFsPathRelocated(keel::StringRef old_path, keel::StringRef new_path, bool is_dir);
    bool sendFsPathDeleted(keel::StringRef deleted_path, bool is_dir);
    bool sendCwdVisited(keel::StringRef dir);
    bool sendRequestRestartEngine();
    bool sendMutateSearchPath(keel::StringRef dir, bool is_add, bool include_subfolders);
    bool sendTerminalEval(keel::StringRef code);
    bool sendTerminalInterrupt();
    bool sendTerminalClear();
    bool sendTerminalSetAutoPaste(bool enabled);
    bool sendTerminalSetZoom(keel::f32 zoom);
    bool sendTerminalRequestResync(keel::u32 resync_seq = 1u);

private:
    static void onIpcWake(void* user_data) noexcept;
    void triggerWake() noexcept;

    keel::ipc::IpcChannel m_channel{};
    keel::Mutex m_wakeMutex{};
    WakeFn m_wake{};
    bool m_connected = false;
};

} // namespace numkit::ide
