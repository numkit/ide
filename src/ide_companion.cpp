#include <numkit/ide/ide_companion.hpp>

#include <keel/time.h>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::Result<keel::ipc::Frame> encodeSyncStateFrame(const IdeCompanionSyncSnapshot& snap) {
    keel::ipc::WireWriter w;
    w.write_str(snap.engine_endpoint.as_ref());
    w.write_u8(keel::as<keel::u8>(keel::to_underlying(snap.theme_preset)));
    w.write_str(snap.cwd.as_ref());
    w.write_u32(keel::as<keel::u32>(snap.recent_dirs.size()));
    for (keel::usize i = 0u; i < snap.recent_dirs.size(); ++i) {
        w.write_str(snap.recent_dirs[i].as_ref());
    }
    const keel::u32 sp_cnt = keel::as<keel::u32>(
        (snap.user_search_paths.size() > 512u) ? 512u : snap.user_search_paths.size()
    );
    w.write_u32(sp_cnt);
    for (keel::u32 i = 0u; i < sp_cnt; ++i) {
        w.write_str(snap.user_search_paths[i].as_ref());
    }
    return w.finish_frame(keel::to_underlying(IdeCompanionMsg::SyncState));
}

[[nodiscard]] bool decodeSyncStatePayload(keel::ByteRef payload, IdeCompanionSyncSnapshot& out) {
    keel::ipc::WireReader r(payload);
    const auto ep = r.read_str();
    const auto th = r.read_u8();
    const auto cwd = r.read_str();
    const auto cnt = r.read_u32();
    if (!ep.is_ok() || !th.is_ok() || !cwd.is_ok() || !cnt.is_ok()) {
        return false;
    }
    out.engine_endpoint = keel::String::from(*ep);
    out.theme_preset = (*th < guikit::kThemePresetCount)
        ? keel::from_underlying<guikit::ThemePreset>(*th)
        : guikit::ThemePreset::Dark;
    out.cwd = keel::String::from(*cwd);
    out.recent_dirs.clear();
    const keel::u32 n = (*cnt > 64u) ? 64u : *cnt;
    out.recent_dirs.reserve(n);
    for (keel::u32 i = 0u; i < n; ++i) {
        const auto d = r.read_str();
        if (!d.is_ok()) {
            return false;
        }
        out.recent_dirs.push_back(keel::String::from(*d));
    }
    out.user_search_paths.clear();
    if (const auto sp_cnt = r.read_u32(); sp_cnt.is_ok()) {
        const keel::u32 m = (*sp_cnt > 512u) ? 512u : *sp_cnt;
        out.user_search_paths.reserve(m);
        for (keel::u32 i = 0u; i < m; ++i) {
            const auto p = r.read_str();
            if (!p.is_ok()) {
                return false;
            }
            out.user_search_paths.push_back(keel::String::from(*p));
        }
    }
    return true;
}

} // namespace

// ============================================================================
// IdeCompanionServer
// ============================================================================

IdeCompanionServer::~IdeCompanionServer() noexcept {
    stop();
}

void IdeCompanionServer::onIpcWake(void* user_data) noexcept {
    auto* self = static_cast<IdeCompanionServer*>(user_data);
    if (self != nullptr && self->m_wake) {
        self->m_wake();
    }
}

bool IdeCompanionServer::start(WakeFn ui_wake) {
    if (ui_wake) {
        m_wake = keel::move(ui_wake);
    }
    if (m_listener.is_open()) {
        return true;
    }

    const keel::String ep = keel::ipc::make_unique_endpoint("nk-ide-comp");
    keel::ipc::ChannelOptions opts{};
    opts.magic = kIdeCompanionMagic;
    opts.connect_timeout_ms = 1500ULL;

    auto res = keel::ipc::IpcListener::bind(ep.as_ref(), opts);
    if (!res.is_ok()) {
        return false;
    }
    m_listener = keel::move(res.value());
    m_endpoint = ep.clone();
    m_lastAcceptPollNs = 0ULL;
    notifyExpectingClient(500ULL);
    return true;
}

void IdeCompanionServer::setWakeCallback(WakeFn ui_wake) {
    m_wake = keel::move(ui_wake);
}

void IdeCompanionServer::notifyExpectingClient(keel::u64 boost_duration_ms) noexcept {
    const keel::u64 now_ns = keel::monotonic_ns();
    const keel::u64 target_ns = now_ns + boost_duration_ms * 1000000ULL;
    if (target_ns > m_fastAcceptUntilNs) {
        m_fastAcceptUntilNs = target_ns;
    }
}

void IdeCompanionServer::stop() noexcept {
    for (keel::usize i = 0u; i < m_clients.size(); ++i) {
        m_clients[i].channel.set_wake_callback(nullptr, nullptr);
        m_clients[i].channel.close();
    }
    m_clients.clear();
    m_listener.close();
    m_endpoint.clear();
    m_lastAcceptPollNs = 0ULL;
    m_fastAcceptUntilNs = 0ULL;
}

void IdeCompanionServer::acceptPendingClients(bool force) {
    if (!m_listener.is_open()) {
        return;
    }
    const keel::u64 now_ns = keel::monotonic_ns();
    constexpr keel::u64 kIdleAcceptIntervalNs = 120ULL * 1000000ULL;
    if (!force &&
        m_lastAcceptPollNs != 0ULL &&
        now_ns > m_fastAcceptUntilNs &&
        (now_ns - m_lastAcceptPollNs) < kIdleAcceptIntervalNs) {
        return;
    }
    m_lastAcceptPollNs = now_ns;

    for (keel::u32 guard = 0u; guard < 16u; ++guard) {
        auto acc = m_listener.accept_timeout(0ULL);
        if (!acc.is_ok()) {
            break;
        }
        ClientSlot slot{};
        slot.id = m_nextClientId++;
        slot.role = IdeCompanionRole::Unknown;
        slot.channel = keel::move(acc.value());
        slot.channel.set_wake_callback(&IdeCompanionServer::onIpcWake, this);
        m_clients.push_back(keel::move(slot));
    }
}

bool IdeCompanionServer::hasConnectedRole(IdeCompanionRole role) const noexcept {
    for (keel::usize i = 0u; i < m_clients.size(); ++i) {
        if (m_clients[i].role == role && m_clients[i].channel.is_open()) {
            return true;
        }
    }
    return false;
}

void IdeCompanionServer::poll(const IdeCompanionHostCallbacks& cb) {
    acceptPendingClients();

    keel::usize idx = 0u;
    while (idx < m_clients.size()) {
        ClientSlot& slot = m_clients[idx];
        if (!slot.channel.is_open()) {
            slot.channel.set_wake_callback(nullptr, nullptr);
            m_clients.swap_remove(idx);
            continue;
        }

        bool disconnected = false;
        for (keel::u32 budget = 0u; budget < 64u; ++budget) {
            auto rr = slot.channel.try_recv();
            if (!rr.is_ok()) {
                disconnected = true;
                break;
            }
            if (!rr.value().has_value()) {
                break;
            }

            const keel::ipc::Frame& frame = *rr.value();
            const IdeCompanionMsg tag = keel::from_underlying<IdeCompanionMsg>(frame.msg_type);
            keel::ipc::WireReader r(frame.bytes());
            const keel::u64 cid = slot.id;

            switch (tag) {
                case IdeCompanionMsg::Hello: {
                    if (const auto raw_role = r.read_u8(); raw_role.is_ok() && *raw_role <= 3u) {
                        slot.role = keel::from_underlying<IdeCompanionRole>(*raw_role);
                    }
                    if (cb.on_client_hello) {
                        cb.on_client_hello(cid, slot.role);
                    }
                    break;
                }
                case IdeCompanionMsg::OpenFile: {
                    const auto path = r.read_str();
                    const auto line = r.read_u32();
                    const auto col = r.read_u32();
                    if (path.is_ok() && line.is_ok() && col.is_ok() && cb.on_open_file) {
                        cb.on_open_file(*path, *line, *col);
                    }
                    break;
                }
                case IdeCompanionMsg::RunScript: {
                    if (const auto path = r.read_str(); path.is_ok() && cb.on_run_script) {
                        cb.on_run_script(*path);
                    }
                    break;
                }
                case IdeCompanionMsg::FsMutated: {
                    if (const auto dir = r.read_str(); dir.is_ok()) {
                        const keel::String dir_copy = keel::String::from(*dir);
                        broadcastFsMutated(dir_copy.as_ref(), cid);
                        if (cb.on_fs_mutated) {
                            cb.on_fs_mutated(dir_copy.as_ref());
                        }
                    }
                    break;
                }
                case IdeCompanionMsg::CwdVisited: {
                    if (const auto dir = r.read_str(); dir.is_ok()) {
                        const keel::String dir_copy = keel::String::from(*dir);
                        broadcastCwdChanged(dir_copy.as_ref(), cid);
                        if (cb.on_cwd_visited) {
                            cb.on_cwd_visited(dir_copy.as_ref());
                        }
                    }
                    break;
                }
                case IdeCompanionMsg::RequestRestartEngine: {
                    if (cb.on_request_restart_engine) {
                        cb.on_request_restart_engine();
                    }
                    break;
                }
                case IdeCompanionMsg::MutateSearchPath: {
                    const auto dir = r.read_str();
                    const auto is_add = r.read_u8();
                    const auto inc_sub = r.read_u8();
                    if (dir.is_ok() && is_add.is_ok() && inc_sub.is_ok() && cb.on_mutate_search_path) {
                        cb.on_mutate_search_path(*dir, *is_add != 0u, *inc_sub != 0u);
                    }
                    break;
                }
                default:
                    break;
            }

            // Callback may have mutated state; re-verify index bounds
            if (idx >= m_clients.size() || m_clients[idx].id != cid) {
                break;
            }
        }

        if (idx < m_clients.size() && disconnected) {
            m_clients[idx].channel.set_wake_callback(nullptr, nullptr);
            m_clients[idx].channel.close();
            m_clients.swap_remove(idx);
        } else {
            ++idx;
        }
    }
}

void IdeCompanionServer::sendFrameToAll(const keel::ipc::Frame& frame, keel::u64 exclude_client_id) {
    for (keel::usize i = 0u; i < m_clients.size(); ++i) {
        if (m_clients[i].id == exclude_client_id || !m_clients[i].channel.is_open()) {
            continue;
        }
        keel::discard(m_clients[i].channel.send(frame));
    }
}

void IdeCompanionServer::sendSyncState(keel::u64 client_id, const IdeCompanionSyncSnapshot& snap) {
    const auto fr = encodeSyncStateFrame(snap);
    if (!fr.is_ok()) {
        return;
    }
    if (client_id == 0u) {
        sendFrameToAll(fr.value());
        return;
    }
    for (keel::usize i = 0u; i < m_clients.size(); ++i) {
        if (m_clients[i].id == client_id && m_clients[i].channel.is_open()) {
            keel::discard(m_clients[i].channel.send(fr.value()));
            break;
        }
    }
}

void IdeCompanionServer::broadcastEngineEndpoint(
    keel::StringRef engine_endpoint,
    guikit::ThemePreset theme_preset,
    keel::StringRef cwd,
    keel::ArrayRef<keel::String> recent_dirs,
    keel::ArrayRef<keel::String> user_search_paths
) {
    if (m_clients.empty()) {
        return;
    }
    IdeCompanionSyncSnapshot snap;
    snap.engine_endpoint = keel::String::from(engine_endpoint);
    snap.theme_preset = theme_preset;
    snap.cwd = keel::String::from(cwd);
    snap.recent_dirs.reserve(recent_dirs.size());
    for (keel::usize i = 0u; i < recent_dirs.size(); ++i) {
        snap.recent_dirs.push_back(recent_dirs[i].clone());
    }
    snap.user_search_paths.reserve(user_search_paths.size());
    for (keel::usize i = 0u; i < user_search_paths.size(); ++i) {
        snap.user_search_paths.push_back(user_search_paths[i].clone());
    }
    sendSyncState(0u, snap);
}

void IdeCompanionServer::broadcastTheme(guikit::ThemePreset preset) {
    if (m_clients.empty()) {
        return;
    }
    keel::ipc::WireWriter w;
    w.write_u8(keel::as<keel::u8>(keel::to_underlying(preset)));
    if (const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::ThemeChanged)); fr.is_ok()) {
        sendFrameToAll(fr.value());
    }
}

void IdeCompanionServer::broadcastFsMutated(keel::StringRef dir, keel::u64 exclude_client_id) {
    if (m_clients.empty()) {
        return;
    }
    keel::ipc::WireWriter w;
    w.write_str(dir);
    if (const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::FsMutatedNotify)); fr.is_ok()) {
        sendFrameToAll(fr.value(), exclude_client_id);
    }
}

void IdeCompanionServer::broadcastCwdChanged(keel::StringRef dir, keel::u64 exclude_client_id) {
    if (m_clients.empty() || dir.empty()) {
        return;
    }
    keel::ipc::WireWriter w;
    w.write_str(dir);
    if (const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::CwdChangedNotify)); fr.is_ok()) {
        sendFrameToAll(fr.value(), exclude_client_id);
    }
}

void IdeCompanionServer::broadcastRecentDirs(keel::ArrayRef<keel::String> recent_dirs, keel::u64 exclude_client_id) {
    if (m_clients.empty()) {
        return;
    }
    keel::ipc::WireWriter w;
    const keel::u32 cnt = keel::as<keel::u32>((recent_dirs.size() > 64u) ? 64u : recent_dirs.size());
    w.write_u32(cnt);
    for (keel::u32 i = 0u; i < cnt; ++i) {
        w.write_str(recent_dirs[i].as_ref());
    }
    if (const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::RecentDirsChanged)); fr.is_ok()) {
        sendFrameToAll(fr.value(), exclude_client_id);
    }
}

void IdeCompanionServer::broadcastUserSearchPaths(keel::ArrayRef<keel::String> paths, keel::u64 exclude_client_id) {
    if (m_clients.empty()) {
        return;
    }
    keel::ipc::WireWriter w;
    const keel::u32 cnt = keel::as<keel::u32>((paths.size() > 512u) ? 512u : paths.size());
    w.write_u32(cnt);
    for (keel::u32 i = 0u; i < cnt; ++i) {
        w.write_str(paths[i].as_ref());
    }
    if (const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::UserSearchPathsChanged)); fr.is_ok()) {
        sendFrameToAll(fr.value(), exclude_client_id);
    }
}

bool IdeCompanionServer::focusFilesWindow(keel::StringRef reveal_file, keel::StringRef await_root_dir) {
    acceptPendingClients(/*force=*/true);

    for (keel::usize i = m_clients.size(); i > 0u; --i) {
        ClientSlot& slot = m_clients[i - 1u];
        if (slot.role != IdeCompanionRole::Files || !slot.channel.is_open()) {
            continue;
        }

        if (!reveal_file.empty()) {
            keel::ipc::WireWriter rw;
            rw.write_str(reveal_file);
            rw.write_str(await_root_dir);
            if (const auto rf = rw.finish_frame(keel::to_underlying(IdeCompanionMsg::RevealFile)); rf.is_ok()) {
                if (slot.channel.send(rf.value()).is_err()) {
                    continue;
                }
            }
        } else if (!await_root_dir.empty()) {
            keel::ipc::WireWriter cw;
            cw.write_str(await_root_dir);
            if (const auto cf = cw.finish_frame(keel::to_underlying(IdeCompanionMsg::CwdChangedNotify)); cf.is_ok()) {
                if (slot.channel.send(cf.value()).is_err()) {
                    continue;
                }
            }
        }

        if (slot.channel.send(keel::to_underlying(IdeCompanionMsg::FocusWindow)).is_err()) {
            continue;
        }
        return true;
    }
    return false;
}

bool IdeCompanionServer::focusFigureWindow(keel::i32 fig_id, keel::i32 axes_id, bool overview) {
    acceptPendingClients(/*force=*/true);

    for (keel::usize i = m_clients.size(); i > 0u; --i) {
        ClientSlot& slot = m_clients[i - 1u];
        if (slot.role != IdeCompanionRole::Figure || !slot.channel.is_open()) {
            continue;
        }

        keel::ipc::WireWriter nw;
        nw.write_i32(fig_id);
        nw.write_i32(axes_id);
        nw.write_u8(overview ? 1u : 0u);
        if (const auto nf = nw.finish_frame(keel::to_underlying(IdeCompanionMsg::NavigateFigure)); nf.is_ok()) {
            if (slot.channel.send(nf.value()).is_err()) {
                continue;
            }
        }

        if (slot.channel.send(keel::to_underlying(IdeCompanionMsg::FocusWindow)).is_err()) {
            continue;
        }
        return true;
    }
    return false;
}

bool IdeCompanionServer::focusInspectorWindow(keel::StringRef var_name, keel::StringRef encoded_path) {
    acceptPendingClients(/*force=*/true);

    for (keel::usize i = m_clients.size(); i > 0u; --i) {
        ClientSlot& slot = m_clients[i - 1u];
        if (slot.role != IdeCompanionRole::Inspector || !slot.channel.is_open()) {
            continue;
        }

        keel::ipc::WireWriter nw;
        nw.write_str(var_name);
        nw.write_str(encoded_path);
        if (const auto nf = nw.finish_frame(keel::to_underlying(IdeCompanionMsg::NavigateInspector)); nf.is_ok()) {
            if (slot.channel.send(nf.value()).is_err()) {
                continue;
            }
        }

        if (slot.channel.send(keel::to_underlying(IdeCompanionMsg::FocusWindow)).is_err()) {
            continue;
        }
        return true;
    }
    return false;
}

// ============================================================================
// IdeCompanionClient
// ============================================================================

IdeCompanionClient::~IdeCompanionClient() noexcept {
    disconnect();
}

void IdeCompanionClient::onIpcWake(void* user_data) noexcept {
    auto* self = static_cast<IdeCompanionClient*>(user_data);
    if (self != nullptr && self->m_wake) {
        self->m_wake();
    }
}

bool IdeCompanionClient::connect(keel::StringRef endpoint, IdeCompanionRole role, WakeFn ui_wake) {
    disconnect();
    if (endpoint.empty()) {
        return false;
    }
    m_wake = keel::move(ui_wake);

    keel::ipc::ChannelOptions opts{};
    opts.magic = kIdeCompanionMagic;
    opts.connect_timeout_ms = 4000ULL;

    auto res = keel::ipc::IpcChannel::connect(endpoint, opts);
    if (!res.is_ok()) {
        return false;
    }

    m_channel = keel::move(res.value());
    m_channel.set_wake_callback(&IdeCompanionClient::onIpcWake, this);
    m_connected = true;

    keel::ipc::WireWriter w;
    w.write_u8(keel::as<keel::u8>(keel::to_underlying(role)));
    if (const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::Hello)); fr.is_ok()) {
        if (m_channel.send(fr.value()).is_err()) {
            disconnect();
            return false;
        }
    }
    return true;
}

void IdeCompanionClient::disconnect() noexcept {
    if (m_channel.is_open()) {
        m_channel.set_wake_callback(nullptr, nullptr);
        m_channel.close();
    }
    m_connected = false;
}

void IdeCompanionClient::poll(const IdeCompanionClientCallbacks& cb) {
    if (!m_connected || !m_channel.is_open()) {
        m_connected = false;
        return;
    }

    for (keel::u32 budget = 0u; budget < 64u; ++budget) {
        auto rr = m_channel.try_recv();
        if (!rr.is_ok()) {
            disconnect();
            return;
        }
        if (!rr.value().has_value()) {
            break;
        }

        const keel::ipc::Frame& frame = *rr.value();
        const IdeCompanionMsg tag = keel::from_underlying<IdeCompanionMsg>(frame.msg_type);
        keel::ipc::WireReader r(frame.bytes());

        switch (tag) {
            case IdeCompanionMsg::SyncState: {
                IdeCompanionSyncSnapshot snap;
                if (decodeSyncStatePayload(frame.bytes(), snap) && cb.on_sync_state) {
                    cb.on_sync_state(snap);
                }
                break;
            }
            case IdeCompanionMsg::ThemeChanged: {
                if (const auto th = r.read_u8(); th.is_ok() && *th < guikit::kThemePresetCount && cb.on_theme_changed) {
                    cb.on_theme_changed(keel::from_underlying<guikit::ThemePreset>(*th));
                }
                break;
            }
            case IdeCompanionMsg::FsMutatedNotify: {
                if (const auto dir = r.read_str(); dir.is_ok() && cb.on_fs_mutated) {
                    cb.on_fs_mutated(*dir);
                }
                break;
            }
            case IdeCompanionMsg::RevealFile: {
                const auto fp = r.read_str();
                const auto root = r.read_str();
                if (fp.is_ok() && root.is_ok() && cb.on_reveal_file) {
                    cb.on_reveal_file(*fp, *root);
                }
                break;
            }
            case IdeCompanionMsg::FocusWindow: {
                if (cb.on_focus_window) {
                    cb.on_focus_window();
                }
                break;
            }
            case IdeCompanionMsg::CwdChangedNotify: {
                if (const auto dir = r.read_str(); dir.is_ok() && cb.on_cwd_changed) {
                    cb.on_cwd_changed(*dir);
                }
                break;
            }
            case IdeCompanionMsg::NavigateFigure: {
                const auto fid = r.read_i32();
                const auto aid = r.read_i32();
                const auto ov = r.read_u8();
                if (fid.is_ok() && aid.is_ok() && ov.is_ok() && cb.on_navigate_figure) {
                    cb.on_navigate_figure(*fid, *aid, *ov != 0u);
                }
                break;
            }
            case IdeCompanionMsg::NavigateInspector: {
                const auto vn = r.read_str();
                const auto ep = r.read_str();
                if (vn.is_ok() && ep.is_ok() && cb.on_navigate_inspector) {
                    cb.on_navigate_inspector(*vn, *ep);
                }
                break;
            }
            case IdeCompanionMsg::RecentDirsChanged: {
                if (const auto cnt = r.read_u32(); cnt.is_ok()) {
                    const keel::u32 n = (*cnt > 64u) ? 64u : *cnt;
                    keel::Array<keel::String> dirs;
                    dirs.reserve(n);
                    bool ok = true;
                    for (keel::u32 i = 0u; i < n; ++i) {
                        const auto d = r.read_str();
                        if (!d.is_ok()) {
                            ok = false;
                            break;
                        }
                        dirs.push_back(keel::String::from(*d));
                    }
                    if (ok && cb.on_recent_dirs_changed) {
                        cb.on_recent_dirs_changed(dirs.as_ref());
                    }
                }
                break;
            }
            case IdeCompanionMsg::UserSearchPathsChanged: {
                if (const auto cnt = r.read_u32(); cnt.is_ok()) {
                    const keel::u32 n = (*cnt > 512u) ? 512u : *cnt;
                    keel::Array<keel::String> paths;
                    paths.reserve(n);
                    bool ok = true;
                    for (keel::u32 i = 0u; i < n; ++i) {
                        const auto p = r.read_str();
                        if (!p.is_ok()) {
                            ok = false;
                            break;
                        }
                        paths.push_back(keel::String::from(*p));
                    }
                    if (ok && cb.on_user_search_paths_changed) {
                        cb.on_user_search_paths_changed(paths.as_ref());
                    }
                }
                break;
            }
            default:
                break;
        }
    }
}

bool IdeCompanionClient::sendOpenFile(keel::StringRef path, keel::u32 line, keel::u32 col) {
    if (!isConnected() || path.empty()) return false;
    keel::ipc::WireWriter w;
    w.write_str(path);
    w.write_u32(line);
    w.write_u32(col);
    const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::OpenFile));
    return fr.is_ok() && m_channel.send(fr.value()).is_ok();
}

bool IdeCompanionClient::sendRunScript(keel::StringRef path) {
    if (!isConnected() || path.empty()) return false;
    keel::ipc::WireWriter w;
    w.write_str(path);
    const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::RunScript));
    return fr.is_ok() && m_channel.send(fr.value()).is_ok();
}

bool IdeCompanionClient::sendFsMutated(keel::StringRef dir) {
    if (!isConnected()) return false;
    keel::ipc::WireWriter w;
    w.write_str(dir);
    const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::FsMutated));
    return fr.is_ok() && m_channel.send(fr.value()).is_ok();
}

bool IdeCompanionClient::sendCwdVisited(keel::StringRef dir) {
    if (!isConnected() || dir.empty()) return false;
    keel::ipc::WireWriter w;
    w.write_str(dir);
    const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::CwdVisited));
    return fr.is_ok() && m_channel.send(fr.value()).is_ok();
}

bool IdeCompanionClient::sendRequestRestartEngine() {
    if (!isConnected()) return false;
    return m_channel.send(keel::to_underlying(IdeCompanionMsg::RequestRestartEngine)).is_ok();
}

bool IdeCompanionClient::sendMutateSearchPath(keel::StringRef dir, bool is_add, bool include_subfolders) {
    if (!isConnected() || dir.empty()) return false;
    keel::ipc::WireWriter w;
    w.write_str(dir);
    w.write_u8(is_add ? 1u : 0u);
    w.write_u8(include_subfolders ? 1u : 0u);
    const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::MutateSearchPath));
    return fr.is_ok() && m_channel.send(fr.value()).is_ok();
}

} // namespace numkit::ide
