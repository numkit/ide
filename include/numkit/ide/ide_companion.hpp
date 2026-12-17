#pragma once

#include <guikit/style/palette.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/ipc.h>
#include <keel/string.h>

namespace numkit::ide {

/// Wire framing magic for the `IdeApp <-> Companion Window` IPC channel ('IDEC' in little-endian).
inline constexpr keel::u32 kIdeCompanionMagic = 0x43454449u;

/// Role advertised by a standalone companion process (`numkit_files`, `numkit_inspector`, `numkit_figure`).
enum class IdeCompanionRole : keel::u8 {
    Unknown = 0u,
    Files = 1u,
    Inspector = 2u,
    Figure = 3u,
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

    // Host (`IdeApp`) -> Client
    SyncState = 101u,
    ThemeChanged = 102u,
    FsMutatedNotify = 103u,
    RevealFile = 104u,
    FocusWindow = 105u,
    CwdChangedNotify = 106u,
    NavigateFigure = 107u,
    NavigateInspector = 108u,
    RecentDirsChanged = 109u,
    UserSearchPathsChanged = 110u,
};

/// Snapshot pushed by `IdeApp` to newly connected or resynchronized companion windows.
struct IdeCompanionSyncSnapshot {
    keel::String engine_endpoint{};
    guikit::ThemePreset theme_preset = guikit::ThemePreset::Dark;
    keel::String cwd{};
    keel::Array<keel::String> recent_dirs{};
    keel::Array<keel::String> user_search_paths{};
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
};

/// Non-blocking multi-client IPC server hosted inside `IdeApp` to coordinate standalone
/// `numkit_files`, `numkit_inspector`, and `numkit_figure` companion OS windows.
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
        keel::ArrayRef<keel::String> user_search_paths = {}
    );

    /// Broadcasts a live UI theme change to all open companion windows.
    void broadcastTheme(guikit::ThemePreset preset);

    /// Broadcasts a filesystem mutation notification so open `Files` windows reload their directory tree.
    void broadcastFsMutated(keel::StringRef dir = {}, keel::u64 exclude_client_id = 0u);

    /// Broadcasts an offline/local working-directory change so companion windows stay synchronized even without engine.
    void broadcastCwdChanged(keel::StringRef dir, keel::u64 exclude_client_id = 0u);

    /// Broadcasts the updated MRU working-directory history list to open companion windows.
    void broadcastRecentDirs(keel::ArrayRef<keel::String> recent_dirs, keel::u64 exclude_client_id = 0u);

    /// Broadcasts the persisted user search-path list to open companion windows.
    void broadcastUserSearchPaths(keel::ArrayRef<keel::String> paths, keel::u64 exclude_client_id = 0u);

    /// Reuses an existing connected `numkit_files` companion window: brings it to the foreground and optionally
    /// switches directory / reveals `reveal_file`. Returns `false` if no `Files` companion is connected.
    bool focusFilesWindow(keel::StringRef reveal_file = {}, keel::StringRef await_root_dir = {});

    /// Reuses an existing connected `numkit_figure` companion window: navigates it to `(fig_id, axes_id)` or the
    /// root `Figures` gallery (`overview == true`) and brings it to the foreground.
    bool focusFigureWindow(keel::i32 fig_id = -1, keel::i32 axes_id = -1, bool overview = false);

    /// Reuses an existing connected `numkit_inspector` companion window: navigates it to `(var_name, encoded_path)`
    /// (or root `Workspace` when `var_name` is empty) and brings it to the foreground.
    bool focusInspectorWindow(keel::StringRef var_name = {}, keel::StringRef encoded_path = {});

private:
    struct ClientSlot {
        keel::u64 id = 0u;
        IdeCompanionRole role = IdeCompanionRole::Unknown;
        keel::ipc::IpcChannel channel{};
    };

    static void onIpcWake(void* user_data) noexcept;
    void acceptPendingClients(bool force = false);
    void sendFrameToAll(const keel::ipc::Frame& frame, keel::u64 exclude_client_id = 0u);

    keel::ipc::IpcListener m_listener{};
    keel::String m_endpoint{};
    WakeFn m_wake{};
    keel::u64 m_nextClientId = 1u;
    keel::u64 m_lastAcceptPollNs = 0ULL;
    keel::u64 m_fastAcceptUntilNs = 0ULL;
    keel::Array<ClientSlot> m_clients{};
};

/// Client-side callbacks dispatched on a standalone companion window's UI thread during `IdeCompanionClient::poll()`.
struct IdeCompanionClientCallbacks {
    keel::Function<void(const IdeCompanionSyncSnapshot& snap)> on_sync_state{};
    keel::Function<void(guikit::ThemePreset preset)> on_theme_changed{};
    keel::Function<void(keel::StringRef dir)> on_fs_mutated{};
    keel::Function<void(keel::StringRef full_path, keel::StringRef await_root_dir)> on_reveal_file{};
    keel::Function<void()> on_focus_window{};
    keel::Function<void(keel::StringRef dir)> on_cwd_changed{};
    keel::Function<void(keel::i32 fig_id, keel::i32 axes_id, bool overview)> on_navigate_figure{};
    keel::Function<void(keel::StringRef var_name, keel::StringRef encoded_path)> on_navigate_inspector{};
    keel::Function<void(keel::ArrayRef<keel::String> recent_dirs)> on_recent_dirs_changed{};
    keel::Function<void(keel::ArrayRef<keel::String> paths)> on_user_search_paths_changed{};
};

/// Non-blocking IPC client embedded inside `numkit_files`, `numkit_inspector`, and `numkit_figure`
/// when launched from `IdeApp` via `--ide-connect <endpoint>`.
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
    bool sendCwdVisited(keel::StringRef dir);
    bool sendRequestRestartEngine();
    bool sendMutateSearchPath(keel::StringRef dir, bool is_add, bool include_subfolders);

private:
    static void onIpcWake(void* user_data) noexcept;

    keel::ipc::IpcChannel m_channel{};
    WakeFn m_wake{};
    bool m_connected = false;
};

} // namespace numkit::ide
