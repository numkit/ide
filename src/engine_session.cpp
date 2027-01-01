#include <numkit/ide/engine_session.hpp>

#include <guikit/backend/system_dialogs.hpp>

#include <keel/algo.h>
#include <keel/env.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/hash.h>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::String detectMatlabFileEntryName(keel::StringRef src) {
    keel::usize i = 0u;
    const keel::usize n = src.size();
    if (src.starts_with("\xEF\xBB\xBF")) {
        i = 3u;
    }

    auto isSpace = [](char c) noexcept {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
    };
    auto isIdentStart = [](char c) noexcept {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    };
    auto isIdentChar = [&](char c) noexcept {
        return isIdentStart(c) || (c >= '0' && c <= '9');
    };
    auto readLine = [&]() -> keel::String {
        keel::String line;
        while (i < n && src[i] != '\n') line.push_back(src[i++]);
        if (i < n) ++i;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return line;
    };

    auto stripLineComment = [](keel::StringRef line, bool& has_cont) -> keel::StringRef {
        has_cont = false;
        const keel::usize pct = line.find('%');
        const keel::usize ell = line.find("...");
        if (ell != keel::kInvalidIndex && (pct == keel::kInvalidIndex || ell < pct)) {
            has_cont = true;
            return line.substr(0u, ell).trim();
        }
        if (pct != keel::kInvalidIndex) {
            return line.substr(0u, pct).trim();
        }
        return line.trim();
    };

    keel::String header;
    bool is_func = false;
    bool is_class = false;
    keel::i32 blk_depth = 0;

    while (i < n) {
        const keel::String raw = readLine();
        const keel::StringRef trimmed = raw.as_ref().trim();
        if (trimmed == "%{") {
            ++blk_depth;
            continue;
        }
        if (trimmed == "%}") {
            if (blk_depth > 0) --blk_depth;
            continue;
        }
        if (blk_depth > 0) continue;

        bool has_cont = false;
        const keel::StringRef code = stripLineComment(trimmed, has_cont);
        if (code.empty()) continue;

        auto hasKw = [&](keel::StringRef kw) -> bool {
            return code.starts_with(kw) &&
                   (code.size() == kw.size() || isSpace(code[kw.size()]) || code[kw.size()] == '(');
        };
        if (hasKw("function")) {
            is_func = true;
        } else if (hasKw("classdef")) {
            is_class = true;
        } else {
            return {};
        }

        header.assign(code);
        while (has_cont && i < n) {
            const keel::String more = readLine();
            const keel::StringRef part = stripLineComment(more.as_ref(), has_cont);
            if (!part.empty()) {
                header.push_back(' ');
                header.append(part);
            }
        }
        break;
    }

    if (!is_func && !is_class) return {};

    keel::usize pos = 8u;
    if (is_func) {
        keel::usize eq = header.find('=');
        if (eq != keel::kInvalidIndex) {
            const keel::usize lp = header.find('(');
            if (lp != keel::kInvalidIndex && lp < eq) eq = keel::kInvalidIndex;
        }
        if (eq != keel::kInvalidIndex) pos = eq + 1u;
    } else {
        while (pos < header.size() && isSpace(header[pos])) ++pos;
        if (pos < header.size() && header[pos] == '(') {
            keel::i32 depth = 0;
            while (pos < header.size()) {
                if (header[pos] == '(') ++depth;
                else if (header[pos] == ')' && --depth == 0) {
                    ++pos;
                    break;
                }
                ++pos;
            }
        }
    }

    while (pos < header.size() && isSpace(header[pos])) ++pos;
    if (pos >= header.size() || !isIdentStart(header[pos])) return {};
    keel::usize end = pos;
    while (end < header.size() && isIdentChar(header[end])) ++end;
    return keel::String::from(header.substr(pos, end - pos));
}

void seedDefaultDataFormats(keel::Array<WireDataFormatInfo>& out) {
    out.clear();
    struct BuiltinFmt {
        keel::StringRef ext;
        keel::StringRef badge;
        keel::StringRef label;
        WireDataFormatCategory cat;
    };
    static constexpr BuiltinFmt kDefaults[] = {
        {"mat",  "MAT",  "MAT Data",   WireDataFormatCategory::Container},
        {"h5",   "H5",   "HDF5 Data",  WireDataFormatCategory::Container},
        {"hdf5", "H5",   "HDF5 Data",  WireDataFormatCategory::Container},
        {"nde",  "NDE",  "NDE Data",   WireDataFormatCategory::Container},
        {"wav",  "WAV",  "WAV Audio",  WireDataFormatCategory::Signal},
        {"flac", "FLAC", "FLAC Audio", WireDataFormatCategory::Signal},
        {"mp3",  "MP3",  "MP3 Audio",  WireDataFormatCategory::Signal},
        {"aiff", "AIFF", "AIFF Audio", WireDataFormatCategory::Signal},
        {"aif",  "AIFF", "AIFF Audio", WireDataFormatCategory::Signal},
        {"au",   "AU",   "AU Audio",   WireDataFormatCategory::Signal},
        {"w64",  "W64",  "W64 Audio",  WireDataFormatCategory::Signal},
        {"rf64", "RF64", "RF64 Audio", WireDataFormatCategory::Signal},
    };
    constexpr keel::usize kCount = sizeof(kDefaults) / sizeof(kDefaults[0]);
    out.reserve(kCount);
    for (keel::usize i = 0u; i < kCount; ++i) {
        out.push_back(WireDataFormatInfo{
            .extension = keel::String::from(kDefaults[i].ext),
            .badge = keel::String::from(kDefaults[i].badge),
            .type_label = keel::String::from(kDefaults[i].label),
            .category = kDefaults[i].cat
        });
    }
}

[[nodiscard]] keel::StringRef extractExtNoDot(keel::StringRef path_or_ext) noexcept {
    if (path_or_ext.empty()) {
        return {};
    }
    keel::StringRef ext = keel::path_extension(path_or_ext);
    if (ext.empty()) {
        ext = path_or_ext;
    }
    if (!ext.empty() && ext[0u] == '.') {
        ext = ext.substr(1u);
    }
    return ext;
}

} // namespace

EngineSession::EngineSession() {
    seedDefaultDataFormats(m_dataFormats);
}

EngineSession::~EngineSession() {
    stop();
}

void EngineSession::triggerWake() noexcept {
    keel::LockGuard<keel::Mutex> wg(m_wakeMutex);
    if (m_wake) {
        m_wake();
    }
}

void EngineSession::onIpcWake(void* user_data) noexcept {
    auto* self = static_cast<EngineSession*>(user_data);
    if (self != nullptr) {
        self->triggerWake();
    }
}

keel::String EngineSession::discoverNumkitExecutable(keel::StringRef explicit_hint) {
    if (!explicit_hint.empty() && keel::fs_exists(explicit_hint)) {
        return keel::String::from(explicit_hint);
    }

    if (const auto env_exe = keel::env_get("NUMKIT_EXE"); env_exe.has_value() && keel::fs_exists(env_exe->as_ref())) {
        return env_exe->clone();
    }

    const keel::String exe_name = keel::format("numkit{}", keel::process_exe_extension());

    if (const auto exe_dir = keel::fs_exe_dir(); exe_dir.is_ok()) {
        keel::String same_dir = keel::path_join(*exe_dir, exe_name);
        if (keel::fs_exists(same_dir)) {
            return same_dir;
        }

        const keel::String rel_candidates[] = {
            keel::path_join(*exe_dir, "..", "bundle/build/bin/Release"),
            keel::path_join(*exe_dir, "..", "..", "bundle/build/bin/Release"),
            keel::path_join(*exe_dir, "../../..", "bundle/build/bin/Release"),
            keel::path_join(*exe_dir, "..", "bundle/build/bin/Debug"),
            keel::path_join(*exe_dir, "..", "..", "bundle/build/bin/Debug"),
            keel::path_join(*exe_dir, "../../..", "bundle/build/bin/Debug"),
            keel::path_join(*exe_dir, "..", "bundle/build/bin"),
            keel::path_join(*exe_dir, "..", "..", "bundle/build/bin"),
            keel::path_join(*exe_dir, "../../..", "bundle/build/bin"),
            keel::path_join(*exe_dir, "..", "numkit", "build/Release"),
            keel::path_join(*exe_dir, "..", "..", "numkit/build/Release"),
            keel::path_join(*exe_dir, "../../..", "numkit/build/Release"),
            keel::path_join(*exe_dir, "..", "numkit", "build/Debug"),
            keel::path_join(*exe_dir, "..", "..", "numkit/build/Debug"),
            keel::path_join(*exe_dir, "../../..", "numkit/build/Debug"),
            keel::path_join(*exe_dir, "..", "numkit/build"),
            keel::path_join(*exe_dir, "..", "..", "numkit/build"),
        };
        for (const keel::String& rel_dir : rel_candidates) {
            keel::String full = keel::path_join(rel_dir.as_ref(), exe_name.as_ref());
            if (keel::fs_exists(full)) {
                return full;
            }
        }
    }

    const keel::String cwd_candidates[] = {
        keel::path_join("bundle", "build/bin/Release", exe_name),
        keel::path_join("..", "bundle", "build/bin/Release", exe_name),
        keel::path_join("../..", "bundle", "build/bin/Release", exe_name),
        keel::path_join("bundle", "build/bin", exe_name),
        keel::path_join("..", "bundle", "build/bin", exe_name),
        keel::path_join("numkit", "build", "Release", exe_name),
        keel::path_join("..", "numkit", "build/Release", exe_name),
        keel::path_join("../..", "numkit", "build/Release", exe_name),
    };
    for (const keel::String& cand : cwd_candidates) {
        if (keel::fs_exists(cand)) {
            return cand.clone();
        }
    }

    return {};
}

namespace {

[[nodiscard]] keel::String discoverCompanionExecutable(
    keel::StringRef explicit_hint,
    keel::StringRef primary_env,
    keel::StringRef fallback_env,
    keel::StringRef base_name
) {
    if (!explicit_hint.empty() && keel::fs_exists(explicit_hint)) {
        return keel::String::from(explicit_hint);
    }

    if (const auto env_exe = keel::env_get(primary_env);
        env_exe.has_value() && keel::fs_exists(env_exe->as_ref())) {
        return env_exe->clone();
    }
    if (!fallback_env.empty()) {
        if (const auto legacy_exe = keel::env_get(fallback_env);
            legacy_exe.has_value() && keel::fs_exists(legacy_exe->as_ref())) {
            return legacy_exe->clone();
        }
    }

    const keel::String exe_name = keel::format("{}{}", base_name, keel::process_exe_extension());

    if (const auto exe_dir = keel::fs_exe_dir(); exe_dir.is_ok()) {
        keel::String same_dir = keel::path_join(*exe_dir, exe_name);
        if (keel::fs_exists(same_dir)) {
            return same_dir;
        }
        const keel::String rel_candidates[] = {
            keel::path_join(*exe_dir, "..", "Release"),
            keel::path_join(*exe_dir, "..", "Debug"),
        };
        for (const keel::String& rel_dir : rel_candidates) {
            keel::String full = keel::path_join(rel_dir.as_ref(), exe_name.as_ref());
            if (keel::fs_exists(full)) {
                return full;
            }
        }
    }

    const keel::String cwd_candidates[] = {
        keel::path_join("build", "Release", exe_name),
        keel::path_join("build", "Debug", exe_name),
    };
    for (const keel::String& cand : cwd_candidates) {
        if (keel::fs_exists(cand)) {
            return cand.clone();
        }
    }

    return {};
}

} // namespace

keel::String EngineSession::discoverWorkspaceExecutable(keel::StringRef explicit_hint) {
    return discoverCompanionExecutable(explicit_hint, "NUMKIT_WORKSPACE_EXE", "NUMKIT_INSPECTOR_EXE", "numkit_workspace");
}

keel::String EngineSession::discoverFiguresExecutable(keel::StringRef explicit_hint) {
    return discoverCompanionExecutable(explicit_hint, "NUMKIT_FIGURES_EXE", "NUMKIT_FIGURE_EXE", "numkit_figures");
}

keel::String EngineSession::discoverFilesystemExecutable(keel::StringRef explicit_hint) {
    return discoverCompanionExecutable(explicit_hint, "NUMKIT_FILESYSTEM_EXE", "NUMKIT_FILES_EXE", "numkit_filesystem");
}

keel::String EngineSession::discoverTerminalExecutable(keel::StringRef explicit_hint) {
    return discoverCompanionExecutable(explicit_hint, "NUMKIT_TERMINAL_EXE", {}, "numkit_terminal");
}

keel::Result<void> EngineSession::start(keel::StringRef numkit_exe_path, WakeFn ui_wake) {
    m_channel.set_wake_callback(nullptr, nullptr);
    const keel::String prev_exe = m_exePath.clone();
    WakeFn effective_wake{};
    {
        keel::LockGuard<keel::Mutex> wg(m_wakeMutex);
        effective_wake = ui_wake ? keel::move(ui_wake) : keel::move(m_wake);
    }
    const bool is_restart = m_hasStartedOnce;
    failAllPendingRequests("Engine restarting");
    stop();
    {
        keel::LockGuard<keel::Mutex> wg(m_wakeMutex);
        m_wake = keel::move(effective_wake);
    }

    const keel::StringRef exe_hint = !numkit_exe_path.empty() ? numkit_exe_path : prev_exe.as_ref();
    {
        keel::ipc::ChannelOptions wasm_opts{};
        wasm_opts.magic = kIdeMagic;
        const keel::StringRef worker_url = !exe_hint.empty() ? exe_hint : keel::StringRef("numkit_worker.js");
        auto wasm_res = keel::ipc::IpcChannel::spawn_web_worker(worker_url, wasm_opts);
        if (wasm_res.is_ok()) {
            m_exePath = keel::String::from(worker_url);
            m_ownsEngine = true;
            m_hasStartedOnce = true;
            m_workspace.clear();
            m_figures.clear();
            m_pushedFigureViews.clear();
            m_receivedPushSeq = 0u;
            m_pendingAckPushSeq = 0u;
            m_currentFigureId = -1;
            m_figureRaiseSerial = 0u;
            m_raisedFigureId = -1;
            m_raisedForceShow = false;
            m_figureListLoaded = false;
            m_awaitFigureListReqId = 0u;
            ++m_workspaceGen;
            ++m_figureListRev;
            ++m_debugRev;
            WakeFn attach_wake{};
            {
                keel::LockGuard<keel::Mutex> wg(m_wakeMutex);
                attach_wake = keel::move(m_wake);
            }
            attachChannel(keel::move(wasm_res.value()), keel::move(attach_wake));
            m_isolatedWorkerVfs = true;
            m_vfsTracker.setSandboxRoot("/");
            m_vfsTracker.reset();
            syncLocalVfsToWorker(true);
            if (is_restart) {
                m_console.AppendInfo("Engine restarted and connected (Web Worker).");
            }
            if (m_cwd.empty()) {
                if (auto hd = keel::fs_home_dir(); hd.is_ok() && !hd.value().empty()) {
                    const keel::String home_norm = keel::path_normalize(hd.value().as_ref());
                    const keel::String proj_dir = keel::path_normalize(keel::path_join(home_norm.as_ref(), "projects").as_ref());
                    if (keel::fs_is_dir(proj_dir.as_ref())) {
                        m_cwd = proj_dir.clone();
                        ++m_cwdRev;
                    } else if (home_norm.as_ref() != "/" && keel::fs_is_dir(home_norm.as_ref())) {
                        m_cwd = home_norm.clone();
                        ++m_cwdRev;
                    }
                }
                if (m_cwd.empty() && keel::fs_is_dir("/examples")) {
                    m_cwd = keel::String::from("/examples");
                    ++m_cwdRev;
                }
            }
            if (!m_cwd.empty() && keel::fs_is_dir(m_cwd.as_ref())) {
                keel::discard(setCwd(m_cwd.as_ref()));
            } else {
                keel::discard(requestCwd());
            }
            if (!m_userSearchPaths.empty()) {
                ModifySearchPathRequest sp_req;
                sp_req.op = SearchPathOp::ReplaceAll;
                sp_req.paths.reserve(m_userSearchPaths.size());
                for (keel::usize i = 0u; i < m_userSearchPaths.size(); ++i) {
                    sp_req.paths.push_back(m_userSearchPaths[i].clone());
                }
                if (auto f = encode_modify_search_path_req(nextReqId(), sp_req); f.is_ok()) {
                    keel::discard(m_channel.send(f.value()));
                }
            } else {
                keel::discard(requestSearchPaths());
            }
            return {};
        }
        if (wasm_res.error().code != keel::ErrorCode::NotSupported) {
            m_lastError = keel::format("Failed to spawn Web Worker '{}': {}", worker_url, keel::error_message(wasm_res.error()));
            if (is_restart) {
                m_console.AppendError(m_lastError.as_ref());
            }
            return wasm_res.error();
        }
    }

    keel::String resolved_exe = discoverNumkitExecutable(exe_hint);
    if (resolved_exe.empty()) {
        m_exePath = prev_exe.clone();
        m_lastError = keel::String::from("Could not locate numkit executable (set NUMKIT_EXE or --numkit-exe)");
        if (is_restart) {
            m_console.AppendError(m_lastError.as_ref());
        }
        return keel::Error{keel::ErrorCode::NotFound, 0};
    }
    m_exePath = keel::move(resolved_exe);

    const keel::String ep = keel::ipc::make_unique_endpoint("nk-ide");
    keel::ipc::ChannelOptions opts{};
    opts.magic = kIdeMagic;

    auto listener_res = keel::ipc::IpcListener::bind(ep.as_ref(), opts);
    if (!listener_res.is_ok()) {
        m_lastError = keel::format("Failed to bind IPC listener: {}", keel::error_message(listener_res.error()));
        if (is_restart) {
            m_console.AppendError(m_lastError.as_ref());
        }
        return listener_res.error();
    }
    keel::ipc::IpcListener listener = keel::move(listener_res.value());

    const keel::StringRef argv[] = {
        m_exePath.as_ref(),
        "--ide-connect",
        ep.as_ref(),
    };
    keel::ProcessOptions spawn_opts{};
    spawn_opts.no_window = true;
    auto child_res = keel::ChildProcess::spawn(keel::ArrayRef<keel::StringRef>(argv, 3u), spawn_opts);
    if (!child_res.is_ok()) {
        m_lastError = keel::format("Failed to spawn '{}': {}", m_exePath, keel::error_message(child_res.error()));
        if (is_restart) {
            m_console.AppendError(m_lastError.as_ref());
        }
        return child_res.error();
    }
    keel::ChildProcess child = keel::move(child_res.value());

    auto conn_res = listener.accept_timeout(5000ULL);
    if (!conn_res.is_ok()) {
        keel::discard(child.kill());
        m_lastError = keel::String::from("Timed out waiting for numkit subprocess handshake");
        if (is_restart) {
            m_console.AppendError(m_lastError.as_ref());
        }
        return conn_res.error();
    }

    m_child = keel::move(child);
    m_isolatedWorkerVfs = false;
    m_ownsEngine = true;
    m_hasStartedOnce = true;
    m_workspace.clear();
    m_figures.clear();
    m_pushedFigureViews.clear();
    m_receivedPushSeq = 0u;
    m_pendingAckPushSeq = 0u;
    m_currentFigureId = -1;
    m_figureRaiseSerial = 0u;
    m_raisedFigureId = -1;
    m_raisedForceShow = false;
    m_figureListLoaded = false;
    m_awaitFigureListReqId = 0u;
    ++m_workspaceGen;
    ++m_figureListRev;
    ++m_debugRev;
    WakeFn attach_wake{};
    {
        keel::LockGuard<keel::Mutex> wg(m_wakeMutex);
        attach_wake = keel::move(m_wake);
    }
    attachChannel(keel::move(conn_res.value()), keel::move(attach_wake));

    if (is_restart) {
        m_console.AppendInfo("Engine restarted and connected (IPC).");
    }

    if (!m_cwd.empty() && keel::fs_is_dir(m_cwd.as_ref())) {
        keel::discard(setCwd(m_cwd.as_ref()));
    } else {
        keel::discard(requestCwd());
    }
    if (!m_userSearchPaths.empty()) {
        ModifySearchPathRequest sp_req;
        sp_req.op = SearchPathOp::ReplaceAll;
        sp_req.paths.reserve(m_userSearchPaths.size());
        for (keel::usize i = 0u; i < m_userSearchPaths.size(); ++i) {
            sp_req.paths.push_back(m_userSearchPaths[i].clone());
        }
        if (auto f = encode_modify_search_path_req(nextReqId(), sp_req); f.is_ok()) {
            keel::discard(m_channel.send(f.value()));
        }
    } else {
        keel::discard(requestSearchPaths());
    }
    keel::discard(refreshWorkspace());
    keel::discard(awaitFreshFigureList());
    return {};
}

keel::Result<void> EngineSession::connect(keel::StringRef endpoint, WakeFn ui_wake) {
    stop();

    if (endpoint.empty()) {
        m_lastError = keel::String::from("Empty IPC endpoint");
        return keel::Error{keel::ErrorCode::InvalidArgument, 0};
    }

    keel::ipc::ChannelOptions opts{};
    opts.magic = kIdeMagic;
    opts.connect_timeout_ms = 5000u;

    auto ch_res = keel::ipc::IpcChannel::connect(endpoint, opts);
    if (!ch_res.is_ok()) {
        m_lastError = keel::format("Failed to connect to numkit endpoint: {}", keel::error_message(ch_res.error()));
        return ch_res.error();
    }

    m_ownsEngine = false;
    attachChannel(keel::move(ch_res.value()), keel::move(ui_wake));

    keel::discard(requestCwd());
    keel::discard(requestSearchPaths());
    keel::discard(refreshWorkspace());
    keel::discard(awaitFreshFigureList());
    return {};
}

keel::Result<void> EngineSession::startOwnedChannel(keel::ipc::IpcChannel channel, WakeFn ui_wake) {
    const bool is_restart = m_hasStartedOnce;
    stop();

    if (!channel.is_open()) {
        m_lastError = keel::String::from("In-process IPC channel is closed");
        if (is_restart) {
            m_console.AppendError(m_lastError.as_ref());
        }
        return keel::Error{keel::ErrorCode::InvalidArgument, 0};
    }

    m_isolatedWorkerVfs = false;
    m_ownsEngine = true;
    m_hasStartedOnce = true;
    m_workspace.clear();
    m_figures.clear();
    m_pushedFigureViews.clear();
    m_receivedPushSeq = 0u;
    m_pendingAckPushSeq = 0u;
    m_currentFigureId = -1;
    m_figureRaiseSerial = 0u;
    m_raisedFigureId = -1;
    m_raisedForceShow = false;
    m_figureListLoaded = false;
    m_awaitFigureListReqId = 0u;
    ++m_workspaceGen;
    ++m_figureListRev;
    ++m_debugRev;

    attachChannel(keel::move(channel), keel::move(ui_wake));

    if (is_restart) {
        m_console.AppendInfo("Engine restarted and connected (in-process).");
    }

    if (!m_cwd.empty() && keel::fs_is_dir(m_cwd.as_ref())) {
        keel::discard(setCwd(m_cwd.as_ref()));
    } else {
        keel::discard(requestCwd());
    }
    if (!m_userSearchPaths.empty()) {
        ModifySearchPathRequest sp_req;
        sp_req.op = SearchPathOp::ReplaceAll;
        sp_req.paths.reserve(m_userSearchPaths.size());
        for (keel::usize i = 0u; i < m_userSearchPaths.size(); ++i) {
            sp_req.paths.push_back(m_userSearchPaths[i].clone());
        }
        if (auto f = encode_modify_search_path_req(nextReqId(), sp_req); f.is_ok()) {
            keel::discard(m_channel.send(f.value()));
        }
    } else {
        keel::discard(requestSearchPaths());
    }
    keel::discard(refreshWorkspace());
    keel::discard(awaitFreshFigureList());
    return {};
}

namespace {

[[nodiscard]] EvalResponse cloneEvalResponse(const EvalResponse& src) {
    EvalResponse dst;
    dst.ok = src.ok;
    dst.cancelled = src.cancelled;
    dst.error_line = src.error_line;
    dst.error_col = src.error_col;
    dst.error_id = src.error_id.clone();
    dst.error_msg = src.error_msg.clone();
    dst.error_file = src.error_file.clone();
    dst.error_context = src.error_context.clone();
    dst.error_stack.reserve(src.error_stack.size());
    for (keel::usize i = 0u; i < src.error_stack.size(); ++i) {
        WireStackFrame wf;
        wf.file = src.error_stack[i].file.clone();
        wf.function_name = src.error_stack[i].function_name.clone();
        wf.line = src.error_stack[i].line;
        wf.col = src.error_stack[i].col;
        dst.error_stack.push_back(keel::move(wf));
    }
    return dst;
}

} // namespace

void EngineSession::attachChannel(keel::ipc::IpcChannel channel, WakeFn ui_wake) {
    m_channel.set_wake_callback(nullptr, nullptr);
    m_channel.close();
    {
        keel::LockGuard<keel::Mutex> wg(m_wakeMutex);
        m_wake = keel::move(ui_wake);
    }
    m_channel = keel::move(channel);
    m_channel.set_wake_callback(&EngineSession::onIpcWake, this);
    m_connected = m_channel.is_open();
    m_busy = false;
    m_lastError.clear();
    if (m_connected) {
        keel::discard(requestDataFormats());
        if (m_telemetryEnabled) {
            sendTelemetrySubscription();
        }
    }
}

void EngineSession::stop() noexcept {
    m_channel.set_wake_callback(nullptr, nullptr);
    if (m_ownsEngine && m_channel.is_open()) {
        m_channel.signal_interrupt();
        keel::discard(m_channel.send(keel::to_underlying(IdeMsgType::ShutdownReq), nextReqId()));
    }
    m_channel.close();
    if (m_child.valid()) {
        auto wait_res = m_child.wait_for_ms(600ULL);
        if (!wait_res.is_ok()) {
            keel::discard(m_child.kill());
            keel::discard(m_child.wait_for_ms(400ULL));
        }
        m_child = keel::ChildProcess{};
    }
    m_ownsEngine = false;
    m_connected = false;
    m_busy = false;
    m_debugInFlight = false;
    m_activeEvalReqId = 0u;
    m_lastTelemetryReqId = 0u;
    m_telemetry = {};
    ++m_telemetryRev;
    m_pendingEvalScriptFile.clear();
    m_pushedFigureViews.clear();
    m_receivedPushSeq = 0u;
    m_pendingAckPushSeq = 0u;
    m_clientEndpoint.clear();
    m_debugState = {};
    m_lastScriptErrorResp = {};
    m_lastScriptErrorResp.ok = true;
    m_lastScriptErrorFile.clear();
    m_pendingTiles.clear();
    m_pendingStats.clear();
    m_pendingInspects.clear();
    m_pendingMutates.clear();
    m_pendingCompletes.clear();
    m_pendingSyntax.clear();
    m_pendingDefinitions.clear();
    m_pendingEndpoints.clear();
    m_pendingFigureViews.clear();
    m_pendingFigureHitTests.clear();
    m_pendingFigureInteracts.clear();
    m_pendingFigureExports.clear();
    m_pendingPackagesCatalogs.clear();
    m_pendingPackageOps.clear();
    m_pendingDataFormats.clear();
    m_pendingSignalWindows.clear();
    m_pendingImportNodes.clear();
    m_figures.clear();
    m_pushedFigureViews.clear();
    m_receivedPushSeq = 0u;
    m_pendingAckPushSeq = 0u;
    m_currentFigureId = -1;
    m_figureRaiseSerial = 0u;
    m_raisedFigureId = -1;
    m_raisedForceShow = false;
    m_figureListLoaded = false;
    m_awaitFigureListReqId = 0u;
    if (m_nkUiTree.active) {
        m_nkUiTree.active = false;
        ++m_nkUiTreeRev;
    }
}

void EngineSession::failAllPendingRequests(keel::StringRef reason) {
    keel::Array<PendingTile> tiles = keel::move(m_pendingTiles);
    keel::Array<PendingStats> stats = keel::move(m_pendingStats);
    keel::Array<PendingInspect> inspects = keel::move(m_pendingInspects);
    keel::Array<PendingMutate> mutates = keel::move(m_pendingMutates);
    keel::Array<PendingComplete> completes = keel::move(m_pendingCompletes);
    keel::Array<PendingSyntax> syntax = keel::move(m_pendingSyntax);
    keel::Array<PendingDefinition> defs = keel::move(m_pendingDefinitions);
    keel::Array<PendingEndpoint> endpoints = keel::move(m_pendingEndpoints);
    keel::Array<PendingFigureView> fig_views = keel::move(m_pendingFigureViews);
    keel::Array<PendingFigureHitTest> fig_hits = keel::move(m_pendingFigureHitTests);
    keel::Array<PendingFigureInteract> fig_interacts = keel::move(m_pendingFigureInteracts);
    keel::Array<PendingFigureExport> fig_exports = keel::move(m_pendingFigureExports);
    keel::Array<PendingPackagesCatalog> pkg_cats = keel::move(m_pendingPackagesCatalogs);
    keel::Array<PendingPackageOp> pkg_ops = keel::move(m_pendingPackageOps);
    keel::Array<PendingDataFormats> data_fmts = keel::move(m_pendingDataFormats);
    keel::Array<PendingSignalWindow> sig_wins = keel::move(m_pendingSignalWindows);
    keel::Array<PendingImportNode> imp_nodes = keel::move(m_pendingImportNodes);

    for (keel::usize i = 0u; i < tiles.size(); ++i) {
        if (tiles[i].cb) tiles[i].cb(tiles[i].req_id, false, VarTileResponse{}, reason);
    }
    for (keel::usize i = 0u; i < stats.size(); ++i) {
        if (stats[i].cb) stats[i].cb(stats[i].req_id, false, VarStatsResponse{}, reason);
    }
    for (keel::usize i = 0u; i < inspects.size(); ++i) {
        if (inspects[i].cb) inspects[i].cb(inspects[i].req_id, false, InspectPathResponse{}, reason);
    }
    for (keel::usize i = 0u; i < mutates.size(); ++i) {
        if (mutates[i].cb) {
            MutateVarResponse mr;
            mr.ok = false;
            mr.error_msg = keel::String::from(reason);
            mutates[i].cb(mutates[i].req_id, keel::move(mr));
        }
    }
    for (keel::usize i = 0u; i < completes.size(); ++i) {
        if (completes[i].cb) completes[i].cb(completes[i].req_id, CompleteResponse{});
    }
    for (keel::usize i = 0u; i < syntax.size(); ++i) {
        if (syntax[i].cb) syntax[i].cb(syntax[i].req_id, CheckSyntaxResponse{});
    }
    for (keel::usize i = 0u; i < defs.size(); ++i) {
        if (defs[i].cb) defs[i].cb(defs[i].req_id, ResolveDefinitionResponse{});
    }
    for (keel::usize i = 0u; i < endpoints.size(); ++i) {
        if (endpoints[i].cb) endpoints[i].cb(endpoints[i].req_id, false, {}, reason);
    }
    for (keel::usize i = 0u; i < fig_views.size(); ++i) {
        if (fig_views[i].cb) fig_views[i].cb(fig_views[i].req_id, false, FigureViewResponse{}, reason);
    }
    for (keel::usize i = 0u; i < fig_hits.size(); ++i) {
        if (fig_hits[i].cb) fig_hits[i].cb(fig_hits[i].req_id, false, FigureHitTestResponse{}, reason);
    }
    for (keel::usize i = 0u; i < fig_interacts.size(); ++i) {
        if (fig_interacts[i].cb) {
            FigureInteractResponse fir;
            fir.ok = false;
            fir.error_msg = keel::String::from(reason);
            fig_interacts[i].cb(fig_interacts[i].req_id, keel::move(fir));
        }
    }
    for (keel::usize i = 0u; i < fig_exports.size(); ++i) {
        if (fig_exports[i].cb) {
            FigureExportResponse fer;
            fer.ok = false;
            fer.error_msg = keel::String::from(reason);
            fig_exports[i].cb(fig_exports[i].req_id, keel::move(fer));
        }
    }
    for (keel::usize i = 0u; i < pkg_cats.size(); ++i) {
        if (pkg_cats[i].cb) {
            PackagesCatalogResponse pcr;
            pcr.ok = false;
            pcr.error_msg = keel::String::from(reason);
            pkg_cats[i].cb(pkg_cats[i].req_id, keel::move(pcr));
        }
    }
    for (keel::usize i = 0u; i < pkg_ops.size(); ++i) {
        if (pkg_ops[i].cb) {
            PackageOpResponse por;
            por.ok = false;
            por.error_msg = keel::String::from(reason);
            pkg_ops[i].cb(pkg_ops[i].req_id, keel::move(por));
        }
    }
    for (keel::usize i = 0u; i < data_fmts.size(); ++i) {
        if (data_fmts[i].cb) {
            data_fmts[i].cb(data_fmts[i].req_id, DataFormatsResponse{});
        }
    }
    for (keel::usize i = 0u; i < sig_wins.size(); ++i) {
        if (sig_wins[i].cb) {
            sig_wins[i].cb(sig_wins[i].req_id, false, GetSignalWindowResponse{}, reason);
        }
    }
    for (keel::usize i = 0u; i < imp_nodes.size(); ++i) {
        if (imp_nodes[i].cb) {
            ImportInspectedNodeResponse inr;
            inr.ok = false;
            inr.error_msg = keel::String::from(reason);
            imp_nodes[i].cb(imp_nodes[i].req_id, keel::move(inr));
        }
    }
}

void EngineSession::handleDisconnect(keel::StringRef reason) {
    const bool was_connected = m_connected;
    const bool had_active_eval = (m_activeEvalReqId != 0u) || m_busy;
    m_connected = false;
    m_busy = false;
    m_debugInFlight = false;
    m_externalBusy = false;
    m_externalDebugPaused = false;
    m_activeEvalReqId = 0u;
    m_lastTelemetryReqId = 0u;
    m_telemetry = {};
    ++m_telemetryRev;
    m_pendingEvalScriptFile.clear();
    m_pushedFigureViews.clear();
    m_receivedPushSeq = 0u;
    m_pendingAckPushSeq = 0u;
    m_clientEndpoint.clear();
    m_figureRaiseSerial = 0u;
    m_raisedFigureId = -1;
    m_raisedForceShow = false;
    if (m_nkUiTree.active) {
        m_nkUiTree.active = false;
        ++m_nkUiTreeRev;
    }
    if (m_debugState.paused) {
        m_debugState = {};
        ++m_debugRev;
    }
    m_channel.set_wake_callback(nullptr, nullptr);
    m_channel.close();

    keel::String msg = keel::String::from(reason.empty() ? keel::StringRef("IPC channel closed") : reason);
    if (m_child.valid()) {
        auto wr = m_child.wait_for_ms(50ULL);
        if (wr.is_ok()) {
            const keel::i32 code = wr.value();
            if (code != 0) {
                keel::format_into(msg, " (exit code {})", code);
            }
            m_child = keel::ChildProcess{};
        }
    }
    m_lastError = msg.clone();
    if (was_connected || had_active_eval) {
        m_lastEvalResp = {};
        m_lastEvalResp.ok = false;
        m_lastEvalResp.error_msg = m_lastError.clone();
        ++m_evalErrorRev;
    }
    if (was_connected && !m_terminalSubmitDelegate) {
        m_console.AppendError(keel::format("Engine disconnected: {}. Click 'Restart Engine' to reconnect.", m_lastError).as_ref());
    }
    failAllPendingRequests(m_lastError.as_ref());
}

bool EngineSession::isPackageTreePath(keel::StringRef path) noexcept {
    keel::usize i = 0u;
    while (i < path.size()) {
        while (i < path.size() && (path[i] == '/' || path[i] == '\\')) {
            ++i;
        }
        const keel::usize start = i;
        while (i < path.size() && path[i] != '/' && path[i] != '\\') {
            ++i;
        }
        if (i > start && keel::ascii_equals_ignore_case(path.substr(start, i - start), ".numkit")) {
            return true;
        }
    }
    return false;
}

void EngineSession::setIsolatedWorkerVfs(bool enabled, keel::StringRef sandbox_root) {
    m_isolatedWorkerVfs = enabled;
    m_pendingPackageVfsSync = false;
    if (!sandbox_root.empty()) {
        m_vfsTracker.setSandboxRoot(sandbox_root);
    }
    m_vfsTracker.reset();
    if (enabled && m_connected) {
        syncLocalVfsToWorker(true);
    }
}

void EngineSession::syncLocalVfsToWorker(bool include_packages) {
    const bool effective_include_pkgs = include_packages ||
        m_pendingPackageVfsSync ||
        isPackageTreePath(m_cwd.as_ref());
    if (!m_isolatedWorkerVfs || !m_connected || !m_channel.is_open()) {
        if (include_packages) {
            m_pendingPackageVfsSync = true;
        }
        return;
    }
    m_pendingPackageVfsSync = false;
    keel::Array<keel::ipc::Frame> frames;
    if (!m_vfsTracker.captureDeltaFrames(IdeMsgType::VfsSyncReq, 0u, frames, effective_include_pkgs)) {
        return;
    }
    for (keel::usize i = 0u; i < frames.size(); ++i) {
        if (!m_channel.send(frames[i]).is_ok()) {
            m_pendingPackageVfsSync = effective_include_pkgs;
            handleDisconnect("Lost IPC connection sending VfsSyncReq");
            return;
        }
    }
}

void EngineSession::notifyLocalVfsMutated(bool include_packages, keel::StringRef mutated_path_hint) {
    const bool touches_pkg = include_packages ||
        isPackageTreePath(mutated_path_hint) ||
        isPackageTreePath(m_cwd.as_ref());
    if (touches_pkg) {
        m_pendingPackageVfsSync = true;
    }
    ++m_vfsRev;
    ++m_dataFileWatchGen;
    syncLocalVfsToWorker(touches_pkg);
}

void EngineSession::appendTranscriptLine(keel::StringRef line) {
    m_console.AppendOutput(line);
}

void EngineSession::setTerminalReplDelegates(
    TerminalSubmitDelegate on_submit,
    TerminalActionDelegate on_interrupt,
    TerminalActionDelegate on_clear
) {
    m_terminalSubmitDelegate = keel::move(on_submit);
    m_terminalInterruptDelegate = keel::move(on_interrupt);
    m_terminalClearDelegate = keel::move(on_clear);
}

void EngineSession::setExternalExecState(bool busy, bool debug_paused) noexcept {
    m_externalExecOverride = true;
    m_externalBusy = busy;
    m_externalDebugPaused = debug_paused;
}

void EngineSession::clearExternalExecState() noexcept {
    m_externalExecOverride = false;
    m_externalBusy = false;
    m_externalDebugPaused = false;
}

void EngineSession::submitTerminalCommand(keel::StringRef code, keel::usize echoed_line_count) {
    if (m_terminalSubmitDelegate) {
        keel::discard(m_terminalSubmitDelegate(code, echoed_line_count));
        return;
    }
    bool is_blank = true;
    for (keel::usize i = 0u; i < code.size(); ++i) {
        const char c = code[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            is_blank = false;
            break;
        }
    }
    if (is_blank) {
        return;
    }
    keel::discard(eval(code, false, {}, {}, /*echo_command=*/false));
}

void EngineSession::interruptTerminalExecution() {
    if (m_terminalInterruptDelegate && m_terminalInterruptDelegate()) {
        return;
    }
    if (isDebugPaused()) {
        keel::discard(debugStep({.action = WireDebugAction::Stop}));
    } else {
        cancelEval();
    }
}

void EngineSession::clearTerminalTranscript() {
    clearTranscript();
    if (m_terminalClearDelegate) {
        keel::discard(m_terminalClearDelegate());
    }
}

keel::u32 EngineSession::eval(
    keel::StringRef code,
    bool silent,
    keel::StringRef script_dir,
    keel::StringRef script_file,
    bool echo_command
) {
    if (!m_connected) {
        return 0u;
    }
    syncLocalVfsToWorker(isPackageTreePath(script_file) || isPackageTreePath(script_dir));
    if (!m_connected) {
        return 0u;
    }
    const keel::u32 id = nextReqId();
    EvalRequest req;
    req.code = keel::String::from(code);
    req.script_dir = keel::String::from(script_dir);
    req.script_file = keel::String::from(script_file);
    req.silent = silent;
    req.emit_workspace_snap = true;
    auto frame = encode_eval_req(id, req);
    if (!frame.is_ok()) {
        return 0u;
    }
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection sending EvalReq");
        return 0u;
    }
    if (!silent) {
        m_busy = true;
        m_activeEvalReqId = id;
        m_pendingEvalScriptFile = keel::String::from(script_file);
        if (echo_command) {
            const bool paused = isDebugPaused();
            const keel::StringRef prompt_pfx = paused ? "K>> " : ">> ";
            const guikit::UiVariant prompt_var = paused ? guikit::UiVariant::Warning : guikit::UiVariant::Primary;
            if (!script_file.empty()) {
                const keel::String entry = detectMatlabFileEntryName(code);
                if (!entry.empty()) {
                    m_console.AppendCommand(prompt_pfx, entry.as_ref(), prompt_var);
                } else {
                    m_console.AppendCommand(prompt_pfx, keel::format("run '{}'", script_file).as_ref(), prompt_var);
                }
            } else {
                m_console.AppendCommand(prompt_pfx, code, prompt_var);
            }
        }
    }
    return id;
}

keel::u32 EngineSession::evalSection(
    keel::StringRef snippet,
    keel::u32 first_line,
    keel::StringRef context_code,
    keel::StringRef script_dir,
    keel::StringRef script_file,
    keel::StringRef display_command
) {
    if (!m_connected) {
        return 0u;
    }
    syncLocalVfsToWorker(isPackageTreePath(script_file) || isPackageTreePath(script_dir));
    if (!m_connected) {
        return 0u;
    }
    const keel::u32 id = nextReqId();
    EvalRequest req;
    req.code = keel::String::from(snippet);
    req.script_dir = keel::String::from(script_dir);
    req.script_file = keel::String::from(script_file);
    req.silent = false;
    req.emit_workspace_snap = true;
    req.first_line = keel::max<keel::u32>(1u, first_line);
    req.context_code = keel::String::from(context_code);
    req.display_command = keel::String::from(display_command);
    auto frame = encode_eval_req(id, req);
    if (!frame.is_ok()) {
        return 0u;
    }
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection sending EvalReq");
        return 0u;
    }
    m_busy = true;
    m_activeEvalReqId = id;
    m_pendingEvalScriptFile = keel::String::from(script_file);
    const bool paused = isDebugPaused();
    const keel::StringRef prompt_pfx = paused ? "K>> " : ">> ";
    const guikit::UiVariant prompt_var = paused ? guikit::UiVariant::Warning : guikit::UiVariant::Primary;
    const keel::StringRef shown = !display_command.empty() ? display_command : snippet;
    m_console.AppendCommand(prompt_pfx, shown, prompt_var);
    return id;
}

void EngineSession::cancelEval() {
    if (!m_connected) return;
    if (m_busy && m_debugState.paused) {
        m_debugState.paused = false;
        ++m_debugRev;
    }
    m_channel.signal_interrupt();
    if (!m_channel.send(keel::to_underlying(IdeMsgType::CancelReq), nextReqId()).is_ok()) {
        handleDisconnect("Lost IPC connection");
    }
}

keel::u32 EngineSession::refreshWorkspace() {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_get_workspace_req(id, m_workspaceStatsScope);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    return id;
}

void EngineSession::setWorkspaceStatsScope(VarStatsScope scope) {
    if (m_workspaceStatsScope == scope) {
        return;
    }
    m_workspaceStatsScope = scope;
    if (m_connected) {
        keel::discard(refreshWorkspace());
    }
}

void EngineSession::sendTelemetrySubscription() {
    if (!m_connected || !m_channel.is_open()) {
        return;
    }
    const keel::u32 id = nextReqId();
    m_lastTelemetryReqId = id;
    if (auto f = encode_set_telemetry_req(id, m_telemetryEnabled); f.is_ok()) {
        if (!m_channel.send(f.value()).is_ok()) {
            handleDisconnect("Lost IPC connection");
        }
    }
}

void EngineSession::setTelemetryEnabled(bool enabled) {
    if (m_telemetryEnabled == enabled) {
        return;
    }
    m_telemetryEnabled = enabled;
    if (!enabled) {
        m_telemetry = {};
        ++m_telemetryRev;
    }
    if (m_connected) {
        sendTelemetrySubscription();
    }
}

keel::u32 EngineSession::resetWorkspace() {
    if (!m_connected) return 0u;
    m_lastScriptErrorResp = {};
    m_lastScriptErrorResp.ok = true;
    m_lastScriptErrorFile.clear();
    m_pushedFigureViews.clear();
    m_pendingAckPushSeq = 0u;
    ++m_scriptErrorSeq;
    const keel::u32 id = nextReqId();
    if (!m_channel.send(keel::to_underlying(IdeMsgType::ResetWorkspaceReq), id).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    return id;
}

keel::u32 EngineSession::requestTile(const VarTileRequest& req, TileCallback on_done) {
    if (!m_connected) return 0u;
    if (req.root.isDataFile()) {
        syncLocalVfsToWorker();
        if (!m_connected) return 0u;
    }
    const keel::u32 id = nextReqId();
    auto frame = encode_var_tile_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingTiles.push_back(PendingTile{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::requestStats(const VarStatsRequest& req, StatsCallback on_done) {
    if (!m_connected) return 0u;
    if (req.root.isDataFile()) {
        syncLocalVfsToWorker();
        if (!m_connected) return 0u;
    }
    const keel::u32 id = nextReqId();
    auto frame = encode_var_stats_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingStats.push_back(PendingStats{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::requestInspect(const InspectPathRequest& req, InspectCallback on_done) {
    if (!m_connected) return 0u;
    if (req.root.isDataFile()) {
        syncLocalVfsToWorker();
        if (!m_connected) return 0u;
    }
    const keel::u32 id = nextReqId();
    auto frame = encode_inspect_path_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingInspects.push_back(PendingInspect{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::mutateVar(const MutateVarRequest& req, MutateCallback on_done) {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_mutate_var_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingMutates.push_back(PendingMutate{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::requestComplete(keel::StringRef prefix, CompleteCallback on_done) {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_complete_req(id, prefix);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingCompletes.push_back(PendingComplete{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::requestCwd() {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    if (!m_channel.send(keel::to_underlying(IdeMsgType::GetCwdReq), id).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    return id;
}

keel::u32 EngineSession::setCwd(keel::StringRef path) {
    if (!m_connected) return 0u;
    syncLocalVfsToWorker(isPackageTreePath(path));
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_set_cwd_req(id, path);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    return id;
}

namespace {

[[nodiscard]] bool sessionPathEq(keel::StringRef a, keel::StringRef b) noexcept {
    if (a == b) {
        return true;
    }
    if constexpr (keel::fs_native_sep() == '\\') {
        return keel::ascii_equals_ignore_case(a, b);
    } else {
        return false;
    }
}

[[nodiscard]] keel::String stripTrailingSlashesKeepRoot(keel::StringRef norm) {
    keel::String out = keel::String::from(norm);
    while (out.size() > 1u && out.back() == '/') {
        if (out.size() == 3u && out[1u] == ':') {
            break;
        }
        out.pop_back();
    }
    return out;
}

[[nodiscard]] bool sameNormDir(keel::StringRef a, keel::StringRef b) {
    if (a.empty() || b.empty()) {
        return false;
    }
    const keel::String na = stripTrailingSlashesKeepRoot(keel::path_normalize(a).as_ref());
    const keel::String nb = stripTrailingSlashesKeepRoot(keel::path_normalize(b).as_ref());
    return sessionPathEq(na.as_ref(), nb.as_ref());
}

} // namespace

void EngineSession::syncCwdLocal(keel::StringRef path) {
    if (path.empty()) {
        return;
    }
    const keel::String norm = stripTrailingSlashesKeepRoot(keel::path_normalize(path).as_ref());
    if (norm.empty()) {
        return;
    }
    if (m_cwd.empty() || !sameNormDir(m_cwd.as_ref(), norm.as_ref())) {
        m_cwd = norm.clone();
        ++m_cwdRev;
    }
}

void EngineSession::setInitialCwd(keel::StringRef path) {
    if (!path.empty() && keel::fs_is_dir(path)) {
        syncCwdLocal(path);
    }
}

keel::String EngineSession::resolveScriptRunDirectory(keel::StringRef script_file) {
    if (script_file.empty()) {
        return {};
    }
    const keel::String norm_file = keel::path_normalize(script_file);
    keel::String dir = stripTrailingSlashesKeepRoot(keel::path_dirname(norm_file.as_ref()));
    while (!dir.empty()) {
        const keel::StringRef base = keel::path_basename(dir.as_ref());
        const bool is_special_container =
            (!base.empty() && (base[0u] == '+' || base[0u] == '@')) ||
            keel::ascii_equals_ignore_case(base, "private");
        if (!is_special_container) {
            break;
        }
        keel::String parent = stripTrailingSlashesKeepRoot(keel::path_dirname(dir.as_ref()));
        if (parent.empty() || sameNormDir(parent.as_ref(), dir.as_ref())) {
            break;
        }
        dir = keel::move(parent);
    }
    return dir;
}

namespace {

[[nodiscard]] bool isSubpathOrSameDir(keel::StringRef parent_dir, keel::StringRef candidate_dir) {
    if (parent_dir.empty() || candidate_dir.empty()) {
        return false;
    }
    const keel::String np = stripTrailingSlashesKeepRoot(keel::path_normalize(parent_dir).as_ref());
    const keel::String nc = stripTrailingSlashesKeepRoot(keel::path_normalize(candidate_dir).as_ref());
    if (sessionPathEq(np.as_ref(), nc.as_ref())) {
        return true;
    }
    if (nc.size() <= np.size()) {
        return false;
    }
    if (!sessionPathEq(nc.as_ref().substr(0u, np.size()), np.as_ref())) {
        return false;
    }
    return (!np.empty() && np.back() == '/') || nc[np.size()] == '/';
}

[[nodiscard]] bool shouldSkipPathSubdir(keel::StringRef name) noexcept {
    if (name.empty()) {
        return true;
    }
    if (name[0u] == '.' || name[0u] == '+' || name[0u] == '@') {
        return true;
    }
    return sessionPathEq(name, "private") ||
           sessionPathEq(name, "node_modules") ||
           sessionPathEq(name, "__pycache__") ||
           sessionPathEq(name, "build") ||
           sessionPathEq(name, "out");
}

void collectGenpathSubdirs(
    keel::StringRef root_dir,
    keel::Array<keel::String>& out_dirs,
    keel::u32 max_depth = 6u,
    keel::usize max_dirs = 256u
) {
    if (root_dir.empty() || out_dirs.size() >= max_dirs) {
        return;
    }
    const keel::String norm = keel::path_normalize(root_dir);
    if (!keel::fs_is_dir(norm.as_ref())) {
        return;
    }
    auto walk = [&](auto& self, keel::StringRef dir, keel::u32 depth) -> void {
        if (out_dirs.size() >= max_dirs) {
            return;
        }
        bool dup = false;
        for (keel::usize i = 0u; i < out_dirs.size(); ++i) {
            if (sameNormDir(out_dirs[i].as_ref(), dir)) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            out_dirs.push_back(keel::String::from(dir));
        }
        if (depth >= max_depth || out_dirs.size() >= max_dirs) {
            return;
        }
        keel::Array<keel::String> children;
        keel::discard(keel::fs_read_dir(dir, [&](const keel::DirEntry& e) {
            if (!e.is_dir || shouldSkipPathSubdir(e.name)) {
                return true;
            }
            children.push_back(keel::path_normalize(e.full_path));
            return children.size() < max_dirs;
        }));
        if (!children.empty()) {
            keel::sort(children.begin(), children.end(), [](const keel::String& a, const keel::String& b) {
                return a.as_ref() < b.as_ref();
            });
            for (keel::usize i = 0u; i < children.size() && out_dirs.size() < max_dirs; ++i) {
                self(self, children[i].as_ref(), depth + 1u);
            }
        }
    };
    walk(walk, norm.as_ref(), 0u);
}

void appendUniqueSessionPath(keel::Array<keel::String>& list, keel::StringRef dir) {
    if (dir.empty()) {
        return;
    }
    const keel::String norm = keel::path_normalize(dir);
    for (keel::usize i = 0u; i < list.size(); ++i) {
        if (sameNormDir(list[i].as_ref(), norm.as_ref())) {
            return;
        }
    }
    list.push_back(norm.clone());
}

} // namespace

void EngineSession::setConfiguredSearchPaths(keel::ArrayRef<keel::String> paths) {
    m_userSearchPaths.clear();
    for (keel::usize i = 0u; i < paths.size(); ++i) {
        if (!paths[i].empty() && keel::fs_is_dir(paths[i].as_ref())) {
            appendUniqueSessionPath(m_userSearchPaths, paths[i].as_ref());
        }
    }
    ++m_userSearchPathRev;
    if (m_connected) {
        ModifySearchPathRequest req;
        req.op = SearchPathOp::ReplaceAll;
        req.paths.reserve(m_userSearchPaths.size());
        for (keel::usize i = 0u; i < m_userSearchPaths.size(); ++i) {
            req.paths.push_back(m_userSearchPaths[i].clone());
        }
        if (auto f = encode_modify_search_path_req(nextReqId(), req); f.is_ok()) {
            if (!m_channel.send(f.value()).is_ok()) {
                handleDisconnect("Lost IPC connection");
            }
        }
    } else {
        m_searchPaths.clear();
        m_searchPaths.reserve(m_userSearchPaths.size());
        for (keel::usize i = 0u; i < m_userSearchPaths.size(); ++i) {
            m_searchPaths.push_back(m_userSearchPaths[i].clone());
        }
        ++m_searchPathRev;
    }
}

void EngineSession::syncConfiguredSearchPathsLocal(keel::ArrayRef<keel::String> paths) {
    m_userSearchPaths.clear();
    for (keel::usize i = 0u; i < paths.size(); ++i) {
        if (!paths[i].empty() && keel::fs_is_dir(paths[i].as_ref())) {
            appendUniqueSessionPath(m_userSearchPaths, paths[i].as_ref());
        }
    }
    ++m_userSearchPathRev;
    if (!m_connected) {
        m_searchPaths.clear();
        m_searchPaths.reserve(m_userSearchPaths.size());
        for (keel::usize i = 0u; i < m_userSearchPaths.size(); ++i) {
            m_searchPaths.push_back(m_userSearchPaths[i].clone());
        }
        ++m_searchPathRev;
    }
}

bool EngineSession::isDirOnSearchPath(keel::StringRef dir) const {
    if (dir.empty()) {
        return false;
    }
    const keel::ArrayRef<keel::String> list = m_connected ? m_searchPaths.as_ref() : m_userSearchPaths.as_ref();
    for (keel::usize i = 0u; i < list.size(); ++i) {
        if (sameNormDir(list[i].as_ref(), dir)) {
            return true;
        }
    }
    return false;
}

bool EngineSession::hasSubtreeOnSearchPath(keel::StringRef dir) const {
    if (dir.empty()) {
        return false;
    }
    const keel::ArrayRef<keel::String> list = m_connected ? m_searchPaths.as_ref() : m_userSearchPaths.as_ref();
    for (keel::usize i = 0u; i < list.size(); ++i) {
        if (isSubpathOrSameDir(dir, list[i].as_ref())) {
            return true;
        }
    }
    return false;
}

keel::u32 EngineSession::requestSearchPaths() {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    if (!m_channel.send(keel::to_underlying(IdeMsgType::GetSearchPathReq), id).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    return id;
}

keel::u32 EngineSession::addSearchPath(keel::StringRef dir, bool include_subfolders) {
    if (dir.empty() || !keel::fs_is_dir(dir)) {
        return 0u;
    }
    const keel::String norm = keel::path_normalize(dir);
    if (include_subfolders) {
        keel::Array<keel::String> tree;
        collectGenpathSubdirs(norm.as_ref(), tree);
        for (keel::usize i = 0u; i < tree.size(); ++i) {
            appendUniqueSessionPath(m_userSearchPaths, tree[i].as_ref());
        }
    } else {
        appendUniqueSessionPath(m_userSearchPaths, norm.as_ref());
    }
    ++m_userSearchPathRev;

    if (!m_connected) {
        m_searchPaths.clear();
        m_searchPaths.reserve(m_userSearchPaths.size());
        for (keel::usize i = 0u; i < m_userSearchPaths.size(); ++i) {
            m_searchPaths.push_back(m_userSearchPaths[i].clone());
        }
        ++m_searchPathRev;
    }

    if (m_searchPathMutateDelegate && m_searchPathMutateDelegate(norm.as_ref(), true, include_subfolders)) {
        return 0u;
    }
    if (!m_connected) {
        return 0u;
    }
    syncLocalVfsToWorker(isPackageTreePath(norm.as_ref()));
    if (!m_connected) {
        return 0u;
    }

    ModifySearchPathRequest req;
    req.op = include_subfolders ? SearchPathOp::AddWithSubfolders : SearchPathOp::AddDir;
    req.paths.push_back(norm.clone());
    const keel::u32 id = nextReqId();
    auto frame = encode_modify_search_path_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    return id;
}

keel::u32 EngineSession::removeSearchPath(keel::StringRef dir, bool include_subfolders) {
    if (dir.empty()) {
        return 0u;
    }
    const keel::String norm = keel::path_normalize(dir);
    keel::Array<keel::String> kept;
    kept.reserve(m_userSearchPaths.size());
    for (keel::usize i = 0u; i < m_userSearchPaths.size(); ++i) {
        const bool hit = include_subfolders
            ? isSubpathOrSameDir(norm.as_ref(), m_userSearchPaths[i].as_ref())
            : sameNormDir(norm.as_ref(), m_userSearchPaths[i].as_ref());
        if (!hit) {
            kept.push_back(keel::move(m_userSearchPaths[i]));
        }
    }
    m_userSearchPaths = keel::move(kept);
    ++m_userSearchPathRev;

    if (!m_connected) {
        m_searchPaths.clear();
        m_searchPaths.reserve(m_userSearchPaths.size());
        for (keel::usize i = 0u; i < m_userSearchPaths.size(); ++i) {
            m_searchPaths.push_back(m_userSearchPaths[i].clone());
        }
        ++m_searchPathRev;
    }

    if (m_searchPathMutateDelegate && m_searchPathMutateDelegate(norm.as_ref(), false, include_subfolders)) {
        return 0u;
    }
    if (!m_connected) {
        return 0u;
    }
    syncLocalVfsToWorker(isPackageTreePath(norm.as_ref()));
    if (!m_connected) {
        return 0u;
    }

    ModifySearchPathRequest req;
    req.op = include_subfolders ? SearchPathOp::RemoveWithSubfolders : SearchPathOp::RemoveDir;
    req.paths.push_back(norm.clone());
    const keel::u32 id = nextReqId();
    auto frame = encode_modify_search_path_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    return id;
}

keel::u32 EngineSession::checkSyntax(keel::StringRef code, SyntaxCallback on_done, keel::StringRef script_file) {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_check_syntax_req(id, code, script_file);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingSyntax.push_back(PendingSyntax{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::resolveDefinition(const ResolveDefinitionRequest& req, DefinitionCallback on_done) {
    if (!m_connected) return 0u;
    syncLocalVfsToWorker(isPackageTreePath(req.script_file.as_ref()) || isPackageTreePath(req.script_dir.as_ref()));
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_resolve_definition_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingDefinitions.push_back(PendingDefinition{id, keel::move(on_done)});
    }
    return id;
}

bool EngineSession::syncBreakpoints(keel::ArrayRef<WireBreakpoint> breakpoints, bool stop_on_error) {
    if (!m_connected) {
        return false;
    }
    SyncBreakpointsRequest req;
    req.breakpoints.reserve(breakpoints.size());
    for (keel::usize i = 0u; i < breakpoints.size(); ++i) {
        WireBreakpoint wb;
        wb.file = breakpoints[i].file.clone();
        wb.line = breakpoints[i].line;
        wb.condition = breakpoints[i].condition.clone();
        req.breakpoints.push_back(keel::move(wb));
    }
    req.stop_on_error = stop_on_error;
    auto frame = encode_sync_breakpoints_req(nextReqId(), req);
    if (!frame.is_ok()) {
        return false;
    }
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return false;
    }
    return true;
}

keel::u32 EngineSession::debugStart(const DebugStartRequest& req) {
    if (!m_connected || m_busy) return 0u;
    syncLocalVfsToWorker(isPackageTreePath(req.script_file.as_ref()) || isPackageTreePath(req.script_dir.as_ref()));
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_debug_start_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    m_busy = true;
    m_debugInFlight = true;
    m_debugState.paused = false;
    ++m_debugRev;
    m_activeEvalReqId = id;
    m_pendingEvalScriptFile = req.script_file.clone();
    if (!req.display_command.empty()) {
        m_console.AppendCommand(">> ", req.display_command.as_ref(), guikit::UiVariant::Primary);
        return id;
    }
    if (!req.script_file.empty()) {
        if (req.step_first_line) {
            m_console.AppendCommand(">> ", keel::format("debug '{}'", req.script_file).as_ref(), guikit::UiVariant::Primary);
        } else {
            const keel::String entry = detectMatlabFileEntryName(req.code.as_ref());
            if (!entry.empty()) {
                m_console.AppendCommand(">> ", entry.as_ref(), guikit::UiVariant::Primary);
            } else {
                m_console.AppendCommand(">> ", keel::format("run '{}'", req.script_file).as_ref(), guikit::UiVariant::Primary);
            }
        }
    }
    return id;
}

keel::u32 EngineSession::debugStep(const DebugStepRequest& req) {
    if (!m_connected) return 0u;
    if (req.action == WireDebugAction::Stop && m_busy) {
        m_debugState.paused = false;
        ++m_debugRev;
        cancelEval();
        return 0u;
    }
    if (m_busy) return 0u;
    syncLocalVfsToWorker();
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_debug_step_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    m_busy = true;
    m_debugInFlight = true;
    m_debugState.paused = false;
    ++m_debugRev;
    m_activeEvalReqId = id;
    return id;
}

keel::u32 EngineSession::debugSelectFrame(keel::u32 depth) {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_debug_select_frame_req(id, depth);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    return id;
}

keel::u32 EngineSession::requestClientEndpoint(EndpointCallback on_done) {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    if (!m_channel.send(keel::to_underlying(IdeMsgType::OpenClientEndpointReq), id).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingEndpoints.push_back(PendingEndpoint{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::requestFigureList() {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    if (!m_channel.send(keel::to_underlying(IdeMsgType::GetFigureListReq), id).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    return id;
}

keel::u32 EngineSession::awaitFreshFigureList() {
    if (!m_connected) return 0u;
    m_figureListLoaded = false;
    const keel::u32 id = requestFigureList();
    m_awaitFigureListReqId = id;
    return id;
}

keel::u32 EngineSession::queryFigureView(const FigureViewRequest& req, FigureViewCallback on_done) {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_figure_view_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingFigureViews.push_back(PendingFigureView{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::figureHitTest(const FigureHitTestRequest& req, FigureHitTestCallback on_done) {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_figure_hit_test_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingFigureHitTests.push_back(PendingFigureHitTest{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::figureInteract(const FigureInteractRequest& req, FigureInteractCallback on_done) {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_figure_interact_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingFigureInteracts.push_back(PendingFigureInteract{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::figureExport(const FigureExportRequest& req, FigureExportCallback on_done) {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_figure_export_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingFigureExports.push_back(PendingFigureExport{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::requestPackagesCatalog(bool include_resources, PackagesCatalogCallback on_done) {
    if (!m_connected) return 0u;
    syncLocalVfsToWorker();
    if (!m_connected) return 0u;
    PackagesCatalogRequest req;
    req.include_resources = include_resources;
    const keel::u32 id = nextReqId();
    auto frame = encode_get_packages_catalog_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingPackagesCatalogs.push_back(PendingPackagesCatalog{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::executePackageOp(
    const PackageOpRequest& req,
    PackageOpCallback on_done,
    bool include_packages_vfs_sync
) {
    if (!m_connected) return 0u;
    syncLocalVfsToWorker(include_packages_vfs_sync);
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_package_op_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingPackageOps.push_back(PendingPackageOp{id, keel::move(on_done)});
    }
    return id;
}

keel::Optional<const WireDataFormatInfo&> EngineSession::findDataFormatByExtension(keel::StringRef path_or_ext) const noexcept {
    const keel::StringRef ext = extractExtNoDot(path_or_ext);
    if (ext.empty()) {
        return keel::kNullOpt;
    }
    for (keel::usize i = 0u; i < m_dataFormats.size(); ++i) {
        if (keel::ascii_equals_ignore_case(m_dataFormats[i].extension.as_ref(), ext)) {
            return m_dataFormats[i];
        }
    }
    return keel::kNullOpt;
}

bool EngineSession::isInspectableDataFile(keel::StringRef path_or_ext) const noexcept {
    return findDataFormatByExtension(path_or_ext).has_value();
}

keel::u32 EngineSession::requestDataFormats(DataFormatsCallback on_done) {
    if (!m_connected) return 0u;
    const keel::u32 id = nextReqId();
    auto frame = encode_get_data_formats_req(id);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingDataFormats.push_back(PendingDataFormats{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::requestSignalWindow(const GetSignalWindowRequest& req, SignalWindowCallback on_done) {
    if (!m_connected) return 0u;
    if (req.root.isDataFile()) {
        syncLocalVfsToWorker();
        if (!m_connected) return 0u;
    }
    const keel::u32 id = nextReqId();
    auto frame = encode_get_signal_window_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingSignalWindows.push_back(PendingSignalWindow{id, keel::move(on_done)});
    }
    return id;
}

keel::u32 EngineSession::importInspectedNode(const ImportInspectedNodeRequest& req, ImportNodeCallback on_done) {
    if (!m_connected) return 0u;
    if (req.root.isDataFile()) {
        syncLocalVfsToWorker();
        if (!m_connected) return 0u;
    }
    const keel::u32 id = nextReqId();
    auto frame = encode_import_inspected_node_req(id, req);
    if (!frame.is_ok()) return 0u;
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
        return 0u;
    }
    if (on_done) {
        m_pendingImportNodes.push_back(PendingImportNode{id, keel::move(on_done)});
    }
    return id;
}

void EngineSession::sendNkUiEvent(const WireNkUiEvent& ev) {
    if (!m_connected || !m_channel.is_open()) {
        return;
    }
    auto frame = encode_nk_ui_event_req(nextReqId(), ev);
    if (!frame.is_ok()) {
        return;
    }
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
    }
}

void EngineSession::sendUiWidgetEvent(const WireUiWidgetEvent& ev) {
    if (!m_connected || !m_channel.is_open()) {
        return;
    }
    auto frame = encode_ui_widget_event_req(nextReqId(), ev);
    if (!frame.is_ok()) {
        return;
    }
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
    }
}

void EngineSession::sendHostFileDialogResponse(const HostFileDialogResponse& resp) {
    if (!m_connected || !m_channel.is_open()) {
        return;
    }
    auto frame = encode_host_file_dialog_resp_req(nextReqId(), resp);
    if (!frame.is_ok()) {
        return;
    }
    if (!m_channel.send(frame.value()).is_ok()) {
        handleDisconnect("Lost IPC connection");
    }
}

bool EngineSession::consumePendingEditorOpenFile(keel::String& out_path) {
    if (m_pendingEditorOpenFiles.empty()) {
        return false;
    }
    out_path = keel::move(m_pendingEditorOpenFiles[0u]);
    m_pendingEditorOpenFiles.erase(0u);
    return true;
}

void EngineSession::servicePendingHostFileDialogs(guikit::Context& ui) {
    if (m_hostFileDialogActive || m_pendingHostFileDialogs.empty()) {
        return;
    }
    HostFileDialogEvent evt = keel::move(m_pendingHostFileDialogs[0u]);
    m_pendingHostFileDialogs.erase(0u);

    guikit::FileDialogOptions opts{};
    if (evt.mode == 2u) {
        opts.kind = guikit::FileDialogKind::SelectFolder;
    } else if (evt.mode == 1u) {
        opts.kind = guikit::FileDialogKind::SaveFile;
    } else {
        opts.kind = evt.multi_select ? guikit::FileDialogKind::OpenFiles : guikit::FileDialogKind::OpenFile;
    }
    opts.title = evt.title.as_ref();

    keel::String resolved_dir;
    keel::String resolved_name;
    if (!evt.default_path.empty()) {
        if (evt.mode == 2u || keel::fs_is_dir(evt.default_path.as_ref())) {
            resolved_dir = evt.default_path.clone();
        } else {
            const keel::StringRef dir_part = keel::path_dirname(evt.default_path.as_ref());
            const keel::StringRef base_part = keel::path_basename(evt.default_path.as_ref());
            resolved_dir = (dir_part.empty() || dir_part == ".") ? m_cwd.clone() : keel::String::from(dir_part);
            resolved_name = keel::String::from(base_part);
        }
    } else {
        resolved_dir = m_cwd.clone();
    }
    opts.defaultPath = resolved_dir.as_ref();
    opts.defaultName = resolved_name.as_ref();

    const keel::usize n_filters = keel::min(evt.filter_labels.size(), evt.filter_patterns.size());
    keel::Array<guikit::FileDialogFilter> filters;
    filters.reserve(n_filters);
    for (keel::usize i = 0u; i < n_filters; ++i) {
        filters.push_back(guikit::FileDialogFilter{
            .name = evt.filter_labels[i].as_ref(),
            .pattern = evt.filter_patterns[i].as_ref()
        });
    }
    opts.filters = filters.as_ref();

    m_hostFileDialogActive = true;
    const keel::u64 tok = evt.dialog_token;
    guikit::ShowFileDialogAsync(
        ui,
        opts,
        [this, tok](guikit::FileDialogResult res) {
            m_hostFileDialogActive = false;
            HostFileDialogResponse resp;
            resp.dialog_token = tok;
            resp.accepted = res.accepted && !res.paths.empty();
            resp.filter_index1 = 1;
            resp.paths = keel::move(res.paths);
            sendHostFileDialogResponse(resp);
        }
    );
}

void EngineSession::poll() {
    if (!m_connected) {
        return;
    }

    for (keel::usize batch = 0u; batch < 256u; ++batch) {
        auto rx = m_channel.try_recv();
        if (!rx.is_ok()) {
            handleDisconnect("IPC channel closed");
            return;
        }
        if (!rx.value().has_value()) {
            break;
        }
        handleFrame(rx.value().value());
        if (!m_connected) {
            break;
        }
    }
    if (m_connected && m_pendingAckPushSeq != 0u) {
        auto ack = encode_figure_frame_ack_req(nextReqId(), m_pendingAckPushSeq);
        if (ack.is_ok()) {
            keel::discard(m_channel.send(ack.value()));
        }
        m_pendingAckPushSeq = 0u;
    }
}

const EngineSession::PushedFigureViewEntry* EngineSession::findPushedFigureView(keel::i32 fig_id) const noexcept {
    for (keel::usize i = 0u; i < m_pushedFigureViews.size(); ++i) {
        if (m_pushedFigureViews[i].fig_node_id == fig_id) {
            return &m_pushedFigureViews[i];
        }
    }
    return nullptr;
}

void EngineSession::recordCompletedEvalOutcome(EvalResponse resp, keel::String cur_script_file) {
    m_lastEvalResp = keel::move(resp);
    m_lastEvalScriptFile = cur_script_file.clone();
    ++m_evalErrorRev;

    const bool has_script_origin =
        !cur_script_file.empty() ||
        !m_lastEvalResp.error_file.empty() ||
        (!m_lastEvalResp.error_stack.empty() && !m_lastEvalResp.error_stack[0u].file.empty());
    if (!m_lastEvalResp.ok && !m_lastEvalResp.cancelled && has_script_origin) {
        m_lastScriptErrorResp = cloneEvalResponse(m_lastEvalResp);
        m_lastScriptErrorFile = cur_script_file.clone();
        ++m_scriptErrorSeq;
    } else if (m_lastEvalResp.ok && !cur_script_file.empty()) {
        m_lastScriptErrorResp = {};
        m_lastScriptErrorResp.ok = true;
        m_lastScriptErrorFile.clear();
        ++m_scriptErrorSeq;
    }

    if (!m_lastEvalResp.ok) {
        if (m_lastEvalResp.cancelled) {
            m_console.AppendWarning("^C Execution interrupted");
        } else if (!m_lastEvalResp.error_msg.empty()) {
            const keel::String ctx = m_lastEvalResp.error_context.empty()
                ? keel::String{}
                : keel::format(" ({})", m_lastEvalResp.error_context);
            keel::String formatted;
            keel::Array<guikit::ConsoleLocationSpan> loc_spans;

            const keel::StringRef header_target = !m_lastEvalResp.error_file.empty()
                ? m_lastEvalResp.error_file.as_ref()
                : m_lastEvalScriptFile.as_ref();

            if (!m_lastEvalResp.error_file.empty() && m_lastEvalResp.error_line > 0) {
                const keel::StringRef base = keel::path_basename(m_lastEvalResp.error_file.as_ref());
                const keel::StringRef disp_file = base.empty() ? m_lastEvalResp.error_file.as_ref() : base;
                formatted = keel::String::from("Error: ");
                const keel::usize loc_start = formatted.size();
                keel::format_into(
                    formatted,
                    "{} (line {}, column {})",
                    disp_file,
                    m_lastEvalResp.error_line,
                    m_lastEvalResp.error_col
                );
                const keel::usize loc_len = formatted.size() - loc_start;
                keel::format_into(formatted, ": {}{}", m_lastEvalResp.error_msg, ctx);
                loc_spans.push_back(guikit::ConsoleLocationSpan{
                    .startCol = keel::as<keel::u32>(loc_start),
                    .length = keel::as<keel::u32>(loc_len),
                    .file = keel::String::from(header_target),
                    .line = keel::as<keel::u32>(m_lastEvalResp.error_line),
                    .column = keel::as<keel::u32>(keel::max(0, m_lastEvalResp.error_col))
                });
            } else if (m_lastEvalResp.error_line > 0) {
                formatted = keel::format("Error: {}{} ", m_lastEvalResp.error_msg, ctx);
                const keel::usize loc_start = formatted.size();
                keel::format_into(
                    formatted,
                    "(line {}, column {})",
                    m_lastEvalResp.error_line,
                    m_lastEvalResp.error_col
                );
                const keel::usize loc_len = formatted.size() - loc_start;
                if (!header_target.empty()) {
                    loc_spans.push_back(guikit::ConsoleLocationSpan{
                        .startCol = keel::as<keel::u32>(loc_start),
                        .length = keel::as<keel::u32>(loc_len),
                        .file = keel::String::from(header_target),
                        .line = keel::as<keel::u32>(m_lastEvalResp.error_line),
                        .column = keel::as<keel::u32>(keel::max(0, m_lastEvalResp.error_col))
                    });
                }
            } else {
                formatted = keel::format("Error: {}{}", m_lastEvalResp.error_msg, ctx);
            }
            if (m_lastEvalResp.error_stack.size() > 1u ||
                (!m_lastEvalResp.error_stack.empty() && !m_lastEvalResp.error_stack[0u].file.empty())) {
                for (keel::usize si = 0u; si < m_lastEvalResp.error_stack.size(); ++si) {
                    const WireStackFrame& fr = m_lastEvalResp.error_stack[si];
                    if (!fr.file.empty() && fr.line > 0u) {
                        keel::format_into(formatted, "\n  in {} (", fr.function_name);
                        const keel::usize fr_start = formatted.size();
                        keel::format_into(formatted, "{}:{}", fr.file, fr.line);
                        const keel::usize fr_len = formatted.size() - fr_start;
                        formatted.push_back(')');
                        loc_spans.push_back(guikit::ConsoleLocationSpan{
                            .startCol = keel::as<keel::u32>(fr_start),
                            .length = keel::as<keel::u32>(fr_len),
                            .file = fr.file.clone(),
                            .line = fr.line,
                            .column = fr.col
                        });
                    } else if (fr.line > 0u) {
                        keel::format_into(formatted, "\n  in {} (", fr.function_name);
                        const keel::usize fr_start = formatted.size();
                        keel::format_into(formatted, "line {}", fr.line);
                        const keel::usize fr_len = formatted.size() - fr_start;
                        formatted.push_back(')');
                        if (!m_lastEvalScriptFile.empty()) {
                            loc_spans.push_back(guikit::ConsoleLocationSpan{
                                .startCol = keel::as<keel::u32>(fr_start),
                                .length = keel::as<keel::u32>(fr_len),
                                .file = m_lastEvalScriptFile.clone(),
                                .line = fr.line,
                                .column = fr.col
                            });
                        }
                    } else {
                        keel::format_into(formatted, "\n  in {}", fr.function_name);
                    }
                }
            }
            m_console.AppendWithLocations(
                formatted.as_ref(),
                loc_spans.as_ref(),
                guikit::ConsoleEntryKind::Error
            );
        }
    }
}

void EngineSession::handleFrame(const keel::ipc::Frame& frame) {
    const IdeMsgType mt = static_cast<IdeMsgType>(frame.msg_type);
    switch (mt) {
        case IdeMsgType::StdoutChunkEvt: {
            auto evt = decode_stdout_chunk(frame.bytes());
            if (evt.is_ok()) {
                if (evt.value().clear_screen) {
                    m_console.Clear();
                }
                if (!evt.value().text.empty()) {
                    m_console.AppendStream(evt.value().text.as_ref());
                }
            }
            break;
        }
        case IdeMsgType::EvalResp: {
            ++m_evalDoneGen;
            auto er = decode_eval_resp(frame.bytes());
            if (frame.request_id == m_activeEvalReqId) {
                m_busy = false;
                m_activeEvalReqId = 0u;
            }
            if (er.is_ok()) {
                keel::String cur_script_file = m_pendingEvalScriptFile.clone();
                m_pendingEvalScriptFile.clear();
                recordCompletedEvalOutcome(keel::move(er.value()), keel::move(cur_script_file));
            }
            break;
        }
        case IdeMsgType::WorkspaceSnapResp: {
            auto snap = decode_workspace_snap(frame.bytes());
            if (snap.is_ok()) {
                m_workspace = keel::move(snap.value().variables);
                ++m_workspaceGen;
            }
            break;
        }
        case IdeMsgType::VfsSyncEvt: {
            if (m_isolatedWorkerVfs) {
                const auto summary = m_vfsTracker.applySyncFrame(frame.bytes());
                if (summary.any_changed) {
                    ++m_vfsRev;
                    ++m_dataFileWatchGen;
                }
            }
            break;
        }
        case IdeMsgType::CwdResp: {
            auto cr = decode_cwd_resp(frame.bytes());
            if (cr.is_ok() && cr.value().ok) {
                if (!cr.value().path.empty()) {
                    syncCwdLocal(cr.value().path.as_ref());
                } else if (m_cwdRev == 0u) {
                    ++m_cwdRev;
                }
            }
            break;
        }
        case IdeMsgType::SearchPathResp: {
            auto sr = decode_search_path_resp(frame.bytes());
            if (sr.is_ok() && sr.value().ok) {
                m_searchPaths.clear();
                m_searchPaths.reserve(sr.value().paths.size());
                for (keel::usize i = 0u; i < sr.value().paths.size(); ++i) {
                    if (!sr.value().paths[i].empty()) {
                        appendUniqueSessionPath(m_searchPaths, sr.value().paths[i].as_ref());
                    }
                }
                ++m_searchPathRev;
            }
            break;
        }
        case IdeMsgType::VarTileResp: {
            for (keel::usize i = 0u; i < m_pendingTiles.size(); ++i) {
                if (m_pendingTiles[i].req_id == frame.request_id) {
                    TileCallback cb = keel::move(m_pendingTiles[i].cb);
                    m_pendingTiles.swap_remove(i);
                    auto tr = decode_var_tile_resp(frame.bytes());
                    if (tr.is_ok()) {
                        cb(frame.request_id, true, keel::move(tr.value()), {});
                    } else {
                        cb(frame.request_id, false, VarTileResponse{}, "Failed to decode tile");
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::VarStatsResp: {
            for (keel::usize i = 0u; i < m_pendingStats.size(); ++i) {
                if (m_pendingStats[i].req_id == frame.request_id) {
                    StatsCallback cb = keel::move(m_pendingStats[i].cb);
                    m_pendingStats.swap_remove(i);
                    auto sr = decode_var_stats_resp(frame.bytes());
                    if (sr.is_ok()) {
                        cb(frame.request_id, true, sr.value(), {});
                    } else {
                        cb(frame.request_id, false, VarStatsResponse{}, "Failed to decode stats");
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::InspectPathResp: {
            for (keel::usize i = 0u; i < m_pendingInspects.size(); ++i) {
                if (m_pendingInspects[i].req_id == frame.request_id) {
                    InspectCallback cb = keel::move(m_pendingInspects[i].cb);
                    m_pendingInspects.swap_remove(i);
                    auto ir = decode_inspect_path_resp(frame.bytes());
                    if (ir.is_ok()) {
                        cb(frame.request_id, true, keel::move(ir.value()), {});
                    } else {
                        cb(frame.request_id, false, InspectPathResponse{}, "Failed to decode inspect");
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::MutateVarResp: {
            for (keel::usize i = 0u; i < m_pendingMutates.size(); ++i) {
                if (m_pendingMutates[i].req_id == frame.request_id) {
                    MutateCallback cb = keel::move(m_pendingMutates[i].cb);
                    m_pendingMutates.swap_remove(i);
                    auto mr = decode_mutate_var_resp(frame.bytes());
                    if (mr.is_ok()) {
                        cb(frame.request_id, keel::move(mr.value()));
                    } else {
                        MutateVarResponse fail;
                        fail.ok = false;
                        fail.error_msg = keel::String::from("Failed to decode mutate response");
                        cb(frame.request_id, keel::move(fail));
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::CompleteResp: {
            for (keel::usize i = 0u; i < m_pendingCompletes.size(); ++i) {
                if (m_pendingCompletes[i].req_id == frame.request_id) {
                    CompleteCallback cb = keel::move(m_pendingCompletes[i].cb);
                    m_pendingCompletes.swap_remove(i);
                    auto cr = decode_complete_resp(frame.bytes());
                    if (cr.is_ok()) {
                        cb(frame.request_id, keel::move(cr.value()));
                    } else {
                        cb(frame.request_id, CompleteResponse{});
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::CheckSyntaxResp: {
            for (keel::usize i = 0u; i < m_pendingSyntax.size(); ++i) {
                if (m_pendingSyntax[i].req_id == frame.request_id) {
                    SyntaxCallback cb = keel::move(m_pendingSyntax[i].cb);
                    m_pendingSyntax.swap_remove(i);
                    auto sr = decode_check_syntax_resp(frame.bytes());
                    if (sr.is_ok()) {
                        cb(frame.request_id, keel::move(sr.value()));
                    } else {
                        cb(frame.request_id, CheckSyntaxResponse{});
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::ResolveDefinitionResp: {
            for (keel::usize i = 0u; i < m_pendingDefinitions.size(); ++i) {
                if (m_pendingDefinitions[i].req_id == frame.request_id) {
                    DefinitionCallback cb = keel::move(m_pendingDefinitions[i].cb);
                    m_pendingDefinitions.swap_remove(i);
                    auto dr = decode_resolve_definition_resp(frame.bytes());
                    if (dr.is_ok()) {
                        cb(frame.request_id, keel::move(dr.value()));
                    } else {
                        cb(frame.request_id, ResolveDefinitionResponse{});
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::DebugStateResp: {
            ++m_evalDoneGen;
            const bool was_in_flight = m_debugInFlight;
            auto dr = decode_debug_state_resp(frame.bytes());
            if (dr.is_ok()) {
                m_debugState = keel::move(dr.value());
                if (!m_debugState.paused) {
                    m_debugInFlight = false;
                }
                if (frame.request_id == m_activeEvalReqId
                    || (was_in_flight && frame.request_id != 0u)) {
                    m_busy = false;
                    m_activeEvalReqId = 0u;
                }
                ++m_debugRev;
                if (!m_debugState.paused) {
                    keel::String cur_script_file = !m_pendingEvalScriptFile.empty()
                        ? m_pendingEvalScriptFile.clone()
                        : m_debugState.script_file.clone();
                    m_pendingEvalScriptFile.clear();
                    if (!m_debugState.cancelled && !m_debugState.error_msg.empty()) {
                        EvalResponse synth;
                        synth.ok = false;
                        synth.cancelled = false;
                        synth.error_line = m_debugState.error_line;
                        synth.error_col = m_debugState.error_col;
                        synth.error_id = m_debugState.error_id.clone();
                        synth.error_msg = m_debugState.error_msg.clone();
                        synth.error_file = m_debugState.error_file.clone();
                        synth.error_context = m_debugState.error_context.clone();
                        synth.error_stack.reserve(m_debugState.error_stack.size());
                        for (keel::usize si = 0u; si < m_debugState.error_stack.size(); ++si) {
                            WireStackFrame wf;
                            wf.file = m_debugState.error_stack[si].file.clone();
                            wf.function_name = m_debugState.error_stack[si].function_name.clone();
                            wf.line = m_debugState.error_stack[si].line;
                            wf.col = m_debugState.error_stack[si].col;
                            synth.error_stack.push_back(keel::move(wf));
                        }
                        recordCompletedEvalOutcome(keel::move(synth), keel::move(cur_script_file));
                    } else if (m_debugState.cancelled) {
                        m_console.AppendWarning("^C Execution interrupted");
                    } else {
                        m_lastEvalResp = {};
                        m_lastEvalResp.ok = true;
                        m_lastEvalScriptFile = cur_script_file.clone();
                        if (!cur_script_file.empty()) {
                            m_lastScriptErrorResp = {};
                            m_lastScriptErrorResp.ok = true;
                            m_lastScriptErrorFile.clear();
                            ++m_scriptErrorSeq;
                        }
                    }
                }
            } else if (frame.request_id == m_activeEvalReqId) {
                m_busy = false;
                m_debugInFlight = false;
                m_activeEvalReqId = 0u;
            }
            break;
        }
        case IdeMsgType::ClientEndpointResp: {
            auto ep = decode_client_endpoint_resp(frame.bytes());
            if (ep.is_ok() && ep.value().ok) {
                m_clientEndpoint = ep.value().endpoint.clone();
            }
            for (keel::usize i = 0u; i < m_pendingEndpoints.size(); ++i) {
                if (m_pendingEndpoints[i].req_id == frame.request_id) {
                    EndpointCallback cb = keel::move(m_pendingEndpoints[i].cb);
                    m_pendingEndpoints.swap_remove(i);
                    if (ep.is_ok()) {
                        cb(frame.request_id, ep.value().ok, ep.value().endpoint.as_ref(), ep.value().error_msg.as_ref());
                    } else {
                        cb(frame.request_id, false, {}, "Failed to decode client endpoint response");
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::FigureListResp: {
            auto fl = decode_figure_list_resp(frame.bytes());
            if (fl.is_ok()) {
                m_figureSceneGen = fl.value().scene_generation;
                m_currentFigureId = fl.value().current_figure_id;
                m_figureRaiseSerial = fl.value().figure_raise_serial;
                m_raisedFigureId = fl.value().raised_figure_id;
                m_raisedForceShow = fl.value().raised_force_show;
                m_figures = keel::move(fl.value().figures);
                ++m_figureListRev;
                keel::usize pi = 0u;
                while (pi < m_pushedFigureViews.size()) {
                    bool alive = false;
                    for (keel::usize fi = 0u; fi < m_figures.size(); ++fi) {
                        if (m_figures[fi].node_id == m_pushedFigureViews[pi].fig_node_id) {
                            if (m_pushedFigureViews[pi].view &&
                                m_pushedFigureViews[pi].view->scene_generation == m_figureSceneGen) {
                                m_pushedFigureViews[pi].fig_generation = m_figures[fi].generation;
                            }
                            alive = true;
                            break;
                        }
                    }
                    if (!alive) {
                        m_pushedFigureViews.swap_remove(pi);
                    } else {
                        ++pi;
                    }
                }
                if (m_awaitFigureListReqId == 0u || frame.request_id == m_awaitFigureListReqId) {
                    m_figureListLoaded = true;
                    m_awaitFigureListReqId = 0u;
                }
            } else if (m_awaitFigureListReqId == 0u || frame.request_id == m_awaitFigureListReqId) {
                m_figureListLoaded = true;
                m_awaitFigureListReqId = 0u;
            }
            break;
        }
        case IdeMsgType::FigureViewResp: {
            if (frame.request_id == 0u) {
                auto vr = decode_figure_view_resp(frame.bytes());
                if (vr.is_ok() && vr.value().ok && vr.value().fig_node_id > 0) {
                    const keel::i32 fid = vr.value().fig_node_id;
                    keel::u64 fig_gen = 0u;
                    for (keel::usize fi = 0u; fi < m_figures.size(); ++fi) {
                        if (m_figures[fi].node_id == fid) {
                            fig_gen = m_figures[fi].generation;
                            break;
                        }
                    }
                    const keel::u64 seq = ++m_receivedPushSeq;
                    keel::Arc<FigureViewResponse> arc = keel::make_arc<FigureViewResponse>(keel::move(vr.value()));
                    bool found = false;
                    for (keel::usize pi = 0u; pi < m_pushedFigureViews.size(); ++pi) {
                        if (m_pushedFigureViews[pi].fig_node_id == fid) {
                            m_pushedFigureViews[pi].fig_generation = fig_gen;
                            m_pushedFigureViews[pi].push_seq = seq;
                            m_pushedFigureViews[pi].view = keel::move(arc);
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        m_pushedFigureViews.push_back(PushedFigureViewEntry{fid, fig_gen, seq, keel::move(arc)});
                    }
                    ++m_pushedFigureViewRev;
                    m_pendingAckPushSeq = seq;
                }
                break;
            }
            for (keel::usize i = 0u; i < m_pendingFigureViews.size(); ++i) {
                if (m_pendingFigureViews[i].req_id == frame.request_id) {
                    FigureViewCallback cb = keel::move(m_pendingFigureViews[i].cb);
                    m_pendingFigureViews.swap_remove(i);
                    auto vr = decode_figure_view_resp(frame.bytes());
                    if (vr.is_ok()) {
                        const bool ok = vr.value().ok;
                        const keel::String err = vr.value().error_msg.clone();
                        cb(frame.request_id, ok, keel::move(vr.value()), err.as_ref());
                    } else {
                        cb(frame.request_id, false, FigureViewResponse{}, "Failed to decode figure view");
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::FigureHitTestResp: {
            for (keel::usize i = 0u; i < m_pendingFigureHitTests.size(); ++i) {
                if (m_pendingFigureHitTests[i].req_id == frame.request_id) {
                    FigureHitTestCallback cb = keel::move(m_pendingFigureHitTests[i].cb);
                    m_pendingFigureHitTests.swap_remove(i);
                    auto hr = decode_figure_hit_test_resp(frame.bytes());
                    if (hr.is_ok()) {
                        cb(frame.request_id, true, keel::move(hr.value()), {});
                    } else {
                        cb(frame.request_id, false, FigureHitTestResponse{}, "Failed to decode figure hit-test");
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::FigureInteractResp: {
            for (keel::usize i = 0u; i < m_pendingFigureInteracts.size(); ++i) {
                if (m_pendingFigureInteracts[i].req_id == frame.request_id) {
                    FigureInteractCallback cb = keel::move(m_pendingFigureInteracts[i].cb);
                    m_pendingFigureInteracts.swap_remove(i);
                    auto ir = decode_figure_interact_resp(frame.bytes());
                    if (ir.is_ok()) {
                        cb(frame.request_id, keel::move(ir.value()));
                    } else {
                        FigureInteractResponse fail;
                        fail.ok = false;
                        fail.error_msg = keel::String::from("Failed to decode figure interact response");
                        cb(frame.request_id, keel::move(fail));
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::FigureExportResp: {
            for (keel::usize i = 0u; i < m_pendingFigureExports.size(); ++i) {
                if (m_pendingFigureExports[i].req_id == frame.request_id) {
                    FigureExportCallback cb = keel::move(m_pendingFigureExports[i].cb);
                    m_pendingFigureExports.swap_remove(i);
                    auto er = decode_figure_export_resp(frame.bytes());
                    if (er.is_ok()) {
                        cb(frame.request_id, keel::move(er.value()));
                    } else {
                        FigureExportResponse fail;
                        fail.ok = false;
                        fail.error_msg = keel::String::from("Failed to decode figure export response");
                        cb(frame.request_id, keel::move(fail));
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::EngineTelemetryEvt: {
            auto tel = decode_engine_telemetry_evt(frame.bytes());
            if (tel.is_ok()) {
                m_telemetry = tel.value();
                ++m_telemetryRev;
            }
            break;
        }
        case IdeMsgType::NkUiTreeEvt: {
            auto tree = decode_nk_ui_tree_evt(frame.bytes());
            if (tree.is_ok()) {
                m_nkUiTree = keel::move(tree.value());
                ++m_nkUiTreeRev;
            }
            break;
        }
        case IdeMsgType::PackagesCatalogResp: {
            for (keel::usize i = 0u; i < m_pendingPackagesCatalogs.size(); ++i) {
                if (m_pendingPackagesCatalogs[i].req_id == frame.request_id) {
                    PackagesCatalogCallback cb = keel::move(m_pendingPackagesCatalogs[i].cb);
                    m_pendingPackagesCatalogs.swap_remove(i);
                    auto cr = decode_packages_catalog_resp(frame.bytes());
                    if (cr.is_ok()) {
                        cb(frame.request_id, keel::move(cr.value()));
                    } else {
                        PackagesCatalogResponse err_resp;
                        err_resp.ok = false;
                        err_resp.error_msg = keel::String::from("Malformed PackagesCatalogResp");
                        cb(frame.request_id, keel::move(err_resp));
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::PackageOpResp: {
            for (keel::usize i = 0u; i < m_pendingPackageOps.size(); ++i) {
                if (m_pendingPackageOps[i].req_id == frame.request_id) {
                    PackageOpCallback cb = keel::move(m_pendingPackageOps[i].cb);
                    m_pendingPackageOps.swap_remove(i);
                    auto pr = decode_package_op_resp(frame.bytes());
                    if (pr.is_ok()) {
                        cb(frame.request_id, keel::move(pr.value()));
                    } else {
                        PackageOpResponse err_resp;
                        err_resp.ok = false;
                        err_resp.error_msg = keel::String::from("Malformed PackageOpResp");
                        cb(frame.request_id, keel::move(err_resp));
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::DataFormatsResp: {
            auto dr = decode_data_formats_resp(frame.bytes());
            if (dr.is_ok() && !dr.value().formats.empty()) {
                m_dataFormats.clear();
                m_dataFormats.reserve(dr.value().formats.size());
                for (keel::usize fi = 0u; fi < dr.value().formats.size(); ++fi) {
                    m_dataFormats.push_back(dr.value().formats[fi].clone());
                }
                ++m_dataFormatsRev;
            }
            for (keel::usize i = 0u; i < m_pendingDataFormats.size(); ++i) {
                if (m_pendingDataFormats[i].req_id == frame.request_id) {
                    DataFormatsCallback cb = keel::move(m_pendingDataFormats[i].cb);
                    m_pendingDataFormats.swap_remove(i);
                    if (dr.is_ok()) {
                        cb(frame.request_id, keel::move(dr.value()));
                    } else {
                        cb(frame.request_id, DataFormatsResponse{});
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::GetSignalWindowResp: {
            for (keel::usize i = 0u; i < m_pendingSignalWindows.size(); ++i) {
                if (m_pendingSignalWindows[i].req_id == frame.request_id) {
                    SignalWindowCallback cb = keel::move(m_pendingSignalWindows[i].cb);
                    m_pendingSignalWindows.swap_remove(i);
                    auto sw = decode_get_signal_window_resp(frame.bytes());
                    if (sw.is_ok()) {
                        cb(frame.request_id, true, keel::move(sw.value()), {});
                    } else {
                        cb(frame.request_id, false, GetSignalWindowResponse{}, "Failed to decode signal window");
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::ImportInspectedNodeResp: {
            for (keel::usize i = 0u; i < m_pendingImportNodes.size(); ++i) {
                if (m_pendingImportNodes[i].req_id == frame.request_id) {
                    ImportNodeCallback cb = keel::move(m_pendingImportNodes[i].cb);
                    m_pendingImportNodes.swap_remove(i);
                    auto ir = decode_import_inspected_node_resp(frame.bytes());
                    if (ir.is_ok()) {
                        cb(frame.request_id, keel::move(ir.value()));
                    } else {
                        ImportInspectedNodeResponse fail;
                        fail.ok = false;
                        fail.error_msg = keel::String::from("Failed to decode import response");
                        cb(frame.request_id, keel::move(fail));
                    }
                    break;
                }
            }
            break;
        }
        case IdeMsgType::OpenEditorFileEvt: {
            auto oe = decode_open_editor_file_evt(frame.bytes());
            if (oe.is_ok() && !oe.value().file_path.empty()) {
                m_pendingEditorOpenFiles.push_back(keel::move(oe.value().file_path));
            }
            break;
        }
        case IdeMsgType::HostFileDialogEvt: {
            auto hd = decode_host_file_dialog_evt(frame.bytes());
            if (hd.is_ok() && hd.value().dialog_token != 0u) {
                m_pendingHostFileDialogs.push_back(keel::move(hd.value()));
            }
            break;
        }
        case IdeMsgType::ErrorResp: {
            if (m_lastTelemetryReqId != 0u && frame.request_id == m_lastTelemetryReqId) {
                m_lastTelemetryReqId = 0u;
                break;
            }
            if (m_awaitFigureListReqId != 0u && frame.request_id == m_awaitFigureListReqId) {
                m_awaitFigureListReqId = 0u;
                m_figureListLoaded = true;
                break;
            }
            auto err = decode_error_resp(frame.bytes());
            const keel::StringRef msg = err.is_ok() ? err.value().message.as_ref() : keel::StringRef("Engine error");
            m_lastError = keel::String::from(msg);
            for (keel::usize i = 0u; i < m_pendingTiles.size(); ++i) {
                if (m_pendingTiles[i].req_id == frame.request_id) {
                    TileCallback cb = keel::move(m_pendingTiles[i].cb);
                    m_pendingTiles.swap_remove(i);
                    cb(frame.request_id, false, VarTileResponse{}, msg);
                    return;
                }
            }
            for (keel::usize i = 0u; i < m_pendingInspects.size(); ++i) {
                if (m_pendingInspects[i].req_id == frame.request_id) {
                    InspectCallback cb = keel::move(m_pendingInspects[i].cb);
                    m_pendingInspects.swap_remove(i);
                    cb(frame.request_id, false, InspectPathResponse{}, msg);
                    return;
                }
            }
            for (keel::usize i = 0u; i < m_pendingStats.size(); ++i) {
                if (m_pendingStats[i].req_id == frame.request_id) {
                    StatsCallback cb = keel::move(m_pendingStats[i].cb);
                    m_pendingStats.swap_remove(i);
                    cb(frame.request_id, false, VarStatsResponse{}, msg);
                    return;
                }
            }
            for (keel::usize i = 0u; i < m_pendingEndpoints.size(); ++i) {
                if (m_pendingEndpoints[i].req_id == frame.request_id) {
                    EndpointCallback cb = keel::move(m_pendingEndpoints[i].cb);
                    m_pendingEndpoints.swap_remove(i);
                    cb(frame.request_id, false, {}, msg);
                    return;
                }
            }
            for (keel::usize i = 0u; i < m_pendingDefinitions.size(); ++i) {
                if (m_pendingDefinitions[i].req_id == frame.request_id) {
                    DefinitionCallback cb = keel::move(m_pendingDefinitions[i].cb);
                    m_pendingDefinitions.swap_remove(i);
                    cb(frame.request_id, ResolveDefinitionResponse{});
                    return;
                }
            }
            for (keel::usize i = 0u; i < m_pendingPackagesCatalogs.size(); ++i) {
                if (m_pendingPackagesCatalogs[i].req_id == frame.request_id) {
                    PackagesCatalogCallback cb = keel::move(m_pendingPackagesCatalogs[i].cb);
                    m_pendingPackagesCatalogs.swap_remove(i);
                    PackagesCatalogResponse cr;
                    cr.ok = false;
                    cr.error_msg = keel::String::from(msg);
                    cb(frame.request_id, keel::move(cr));
                    return;
                }
            }
            for (keel::usize i = 0u; i < m_pendingPackageOps.size(); ++i) {
                if (m_pendingPackageOps[i].req_id == frame.request_id) {
                    PackageOpCallback cb = keel::move(m_pendingPackageOps[i].cb);
                    m_pendingPackageOps.swap_remove(i);
                    PackageOpResponse pr;
                    pr.ok = false;
                    pr.error_msg = keel::String::from(msg);
                    cb(frame.request_id, keel::move(pr));
                    return;
                }
            }
            for (keel::usize i = 0u; i < m_pendingSignalWindows.size(); ++i) {
                if (m_pendingSignalWindows[i].req_id == frame.request_id) {
                    SignalWindowCallback cb = keel::move(m_pendingSignalWindows[i].cb);
                    m_pendingSignalWindows.swap_remove(i);
                    cb(frame.request_id, false, GetSignalWindowResponse{}, msg);
                    return;
                }
            }
            for (keel::usize i = 0u; i < m_pendingImportNodes.size(); ++i) {
                if (m_pendingImportNodes[i].req_id == frame.request_id) {
                    ImportNodeCallback cb = keel::move(m_pendingImportNodes[i].cb);
                    m_pendingImportNodes.swap_remove(i);
                    ImportInspectedNodeResponse ir;
                    ir.ok = false;
                    ir.error_msg = keel::String::from(msg);
                    cb(frame.request_id, keel::move(ir));
                    return;
                }
            }
            break;
        }
        case IdeMsgType::PongResp:
        case IdeMsgType::VarShapeResp:
        default:
            break;
    }
}

keel::String EngineSession::buildDataFormatsWildcardPattern(
    keel::Optional<WireDataFormatCategory> category
) const {
    keel::Array<keel::StringRef> seen;
    seen.reserve(m_dataFormats.size());
    keel::String out;
    for (keel::usize i = 0u; i < m_dataFormats.size(); ++i) {
        const WireDataFormatInfo& fmt = m_dataFormats[i];
        if (category.has_value() && fmt.category != *category) {
            continue;
        }
        const keel::StringRef ext = extractExtNoDot(fmt.extension.as_ref());
        if (ext.empty()) {
            continue;
        }
        bool dup = false;
        for (keel::usize j = 0u; j < seen.size(); ++j) {
            if (keel::ascii_equals_ignore_case(seen[j], ext)) {
                dup = true;
                break;
            }
        }
        if (dup) {
            continue;
        }
        seen.push_back(ext);
        if (!out.empty()) {
            out.push_back(';');
        }
        out.append("*.");
        out.append(ext);
    }
    return out;
}

keel::u64 EngineSession::inspectTargetGeneration(const InspectRoot& root) const {
    if (!root.isDataFile()) {
        return m_workspaceGen;
    }
    if (root.target.empty()) {
        return 1u;
    }

    keel::String resolved = keel::path_normalize(root.target.as_ref());
    if (!keel::path_is_absolute(resolved.as_ref()) && !m_cwd.empty()) {
        resolved = keel::path_normalize(keel::path_join(m_cwd.as_ref(), resolved.as_ref()).as_ref());
    }
    const keel::u64 probe_token = keel::hash_u64(
        keel::hash_args(m_evalDoneGen, m_dataFileWatchGen, m_vfsRev)
    );

    for (keel::usize i = 0u; i < m_dataFileProbes.size(); ++i) {
        DataFileStatProbeEntry& entry = m_dataFileProbes[i];
        if (entry.norm_path != resolved) {
            continue;
        }
        if (entry.last_probe_token == probe_token) {
            return entry.content_gen;
        }
        entry.last_probe_token = probe_token;
        if (const auto st = keel::fs_stat(resolved.as_ref()); st.is_ok()) {
            const keel::u64 sz = st.value().size;
            const keel::i64 mt = st.value().mtime_ns;
            if (!entry.has_stat) {
                entry.has_stat = true;
                entry.file_size = sz;
                entry.mtime_ns = mt;
            } else if (entry.file_size != sz || entry.mtime_ns != mt) {
                entry.file_size = sz;
                entry.mtime_ns = mt;
                ++entry.content_gen;
            }
        } else if (entry.has_stat) {
            entry.has_stat = false;
            ++entry.content_gen;
        } else {
            ++entry.content_gen;
        }
        return entry.content_gen;
    }

    if (m_dataFileProbes.size() >= 16u) {
        m_dataFileProbes.erase(0u);
    }
    DataFileStatProbeEntry fresh;
    fresh.norm_path = keel::move(resolved);
    fresh.last_probe_token = probe_token;
    fresh.content_gen = 1u;
    if (const auto st = keel::fs_stat(fresh.norm_path.as_ref()); st.is_ok()) {
        fresh.has_stat = true;
        fresh.file_size = st.value().size;
        fresh.mtime_ns = st.value().mtime_ns;
    }
    m_dataFileProbes.push_back(keel::move(fresh));
    return 1u;
}

} // namespace numkit::ide
