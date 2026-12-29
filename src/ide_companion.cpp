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
    w.write_u8(keel::as<keel::u8>(keel::to_underlying(snap.syntax_preset)));
    w.write_u8(snap.terminal_auto_execute_paste ? 1u : 0u);
    w.write_u8(keel::as<keel::u8>(keel::to_underlying(snap.fs_clipboard.op)));
    const keel::u32 fc_cnt = keel::as<keel::u32>(
        (snap.fs_clipboard.paths.size() > 256u) ? 256u : snap.fs_clipboard.paths.size()
    );
    w.write_u32(fc_cnt);
    for (keel::u32 i = 0u; i < fc_cnt; ++i) {
        w.write_str(snap.fs_clipboard.paths[i].as_ref());
    }
    w.write_f32(keel::clamp(snap.ui_scale, 0.75f, 2.0f));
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
    out.syntax_preset = guikit::SyntaxPreset::Auto;
    out.terminal_auto_execute_paste = false;
    out.ui_scale = 1.0f;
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
        if (const auto sx = r.read_u8(); sx.is_ok() && *sx < guikit::kSyntaxPresetCount) {
            out.syntax_preset = keel::from_underlying<guikit::SyntaxPreset>(*sx);
        }
        if (const auto ap = r.read_u8(); ap.is_ok()) {
            out.terminal_auto_execute_paste = (*ap != 0u);
        }
        out.fs_clipboard.Clear();
        if (const auto fop = r.read_u8(); fop.is_ok()) {
            const auto fcnt = r.read_u32();
            if (fcnt.is_ok() && *fop <= keel::to_underlying(guikit::FileClipboardOp::Cut)) {
                out.fs_clipboard.op = keel::from_underlying<guikit::FileClipboardOp>(*fop);
                const keel::u32 fc_m = (*fcnt > 256u) ? 256u : *fcnt;
                out.fs_clipboard.paths.reserve(fc_m);
                for (keel::u32 i = 0u; i < fc_m; ++i) {
                    if (const auto fp = r.read_str(); fp.is_ok()) {
                        out.fs_clipboard.paths.push_back(keel::String::from(*fp));
                    } else {
                        out.fs_clipboard.Clear();
                        break;
                    }
                }
                if (out.fs_clipboard.paths.empty()) {
                    out.fs_clipboard.op = guikit::FileClipboardOp::None;
                }
            }
            if (const auto sc = r.read_f32(); sc.is_ok() && keel::is_finite(keel::as<keel::f64>(*sc))) {
                out.ui_scale = keel::clamp(*sc, 0.75f, 2.0f);
            }
        }
    }
    return true;
}

[[nodiscard]] keel::Result<keel::ipc::Frame> encodeTerminalSyncFrame(const IdeCompanionTerminalSync& sync) {
    keel::ipc::WireWriter w;
    keel::u8 flags = 0u;
    if (sync.full_reset) flags |= 1u;
    if (sync.busy) flags |= 2u;
    if (sync.debug_paused) flags |= 4u;
    if (sync.include_history) flags |= 8u;
    w.write_u8(flags);
    w.write_f32(sync.zoom);

    const keel::u32 line_cnt = keel::as<keel::u32>((sync.lines.size() > 10000u) ? 10000u : sync.lines.size());
    w.write_u32(line_cnt);
    for (keel::u32 i = 0u; i < line_cnt; ++i) {
        const IdeCompanionTerminalLine& ln = sync.lines[i];
        w.write_str(ln.text.as_ref());
        w.write_str(ln.prompt.as_ref());
        w.write_str(ln.prefix.as_ref());
        w.write_u8(keel::as<keel::u8>(keel::to_underlying(ln.kind)));
        w.write_u8(keel::as<keel::u8>(keel::to_underlying(ln.prompt_variant)));
        w.write_u32(ln.group_id);
        w.write_u8(ln.open_stream ? 1u : 0u);

        const keel::u32 sp_cnt = keel::as<keel::u32>((ln.spans.size() > 1024u) ? 1024u : ln.spans.size());
        w.write_u32(sp_cnt);
        for (keel::u32 s = 0u; s < sp_cnt; ++s) {
            w.write_u32(ln.spans[s].startCol);
            w.write_u32(ln.spans[s].length);
            w.write_u8(ln.spans[s].color.r);
            w.write_u8(ln.spans[s].color.g);
            w.write_u8(ln.spans[s].color.b);
            w.write_u8(ln.spans[s].color.a);
        }

        const keel::u32 loc_cnt = keel::as<keel::u32>((ln.locations.size() > 128u) ? 128u : ln.locations.size());
        w.write_u32(loc_cnt);
        for (keel::u32 l = 0u; l < loc_cnt; ++l) {
            const guikit::ConsoleLocationSpan& lc = ln.locations[l];
            w.write_u32(lc.startCol);
            w.write_u32(lc.length);
            w.write_str(lc.file.as_ref());
            w.write_u32(lc.line);
            w.write_u32(lc.column);
            w.write_str(lc.tooltip.as_ref());
        }
    }

    const keel::u32 hist_cnt = sync.include_history
        ? keel::as<keel::u32>((sync.history.size() > 512u) ? 512u : sync.history.size())
        : 0u;
    w.write_u32(hist_cnt);
    for (keel::u32 h = 0u; h < hist_cnt; ++h) {
        w.write_str(sync.history[h].as_ref());
    }
    return w.finish_frame(keel::to_underlying(IdeCompanionMsg::TerminalTranscriptSync), sync.acked_resync_seq);
}

[[nodiscard]] bool decodeTerminalSyncPayload(keel::ByteRef payload, IdeCompanionTerminalSync& out) {
    keel::ipc::WireReader r(payload);
    const auto flags = r.read_u8();
    const auto zoom = r.read_f32();
    const auto line_cnt = r.read_u32();
    if (!flags.is_ok() || !zoom.is_ok() || !line_cnt.is_ok()) {
        return false;
    }
    out.full_reset = ((*flags & 1u) != 0u);
    out.busy = ((*flags & 2u) != 0u);
    out.debug_paused = ((*flags & 4u) != 0u);
    out.include_history = ((*flags & 8u) != 0u);
    out.zoom = *zoom;
    const keel::u32 n = (*line_cnt > 10000u) ? 10000u : *line_cnt;
    out.lines.clear();
    out.lines.reserve(n);
    for (keel::u32 i = 0u; i < n; ++i) {
        IdeCompanionTerminalLine ln{};
        const auto txt = r.read_str();
        const auto prm = r.read_str();
        const auto pfx = r.read_str();
        const auto knd = r.read_u8();
        const auto pvar = r.read_u8();
        const auto gid = r.read_u32();
        const auto ostr = r.read_u8();
        const auto sp_cnt = r.read_u32();
        if (!txt.is_ok() || !prm.is_ok() || !pfx.is_ok() || !knd.is_ok() ||
            !pvar.is_ok() || !gid.is_ok() || !ostr.is_ok() || !sp_cnt.is_ok()) {
            return false;
        }
        ln.text = keel::String::from(*txt);
        ln.prompt = keel::String::from(*prm);
        ln.prefix = keel::String::from(*pfx);
        ln.kind = (*knd <= 5u) ? keel::from_underlying<guikit::ConsoleEntryKind>(*knd) : guikit::ConsoleEntryKind::Output;
        ln.prompt_variant = (*pvar <= 6u) ? keel::from_underlying<guikit::UiVariant>(*pvar) : guikit::UiVariant::Primary;
        ln.group_id = *gid;
        ln.open_stream = (*ostr != 0u);

        const keel::u32 sn = (*sp_cnt > 1024u) ? 1024u : *sp_cnt;
        ln.spans.reserve(sn);
        for (keel::u32 s = 0u; s < sn; ++s) {
            const auto sc = r.read_u32();
            const auto sl = r.read_u32();
            const auto cr = r.read_u8();
            const auto cg = r.read_u8();
            const auto cb = r.read_u8();
            const auto ca = r.read_u8();
            if (!sc.is_ok() || !sl.is_ok() || !cr.is_ok() || !cg.is_ok() || !cb.is_ok() || !ca.is_ok()) {
                return false;
            }
            guikit::TextSpan ts{};
            ts.startCol = *sc;
            ts.length = *sl;
            ts.color = guikit::Color(*cr, *cg, *cb, *ca);
            ln.spans.push_back(ts);
        }

        const auto loc_cnt = r.read_u32();
        if (!loc_cnt.is_ok()) {
            return false;
        }
        const keel::u32 ln_cnt = (*loc_cnt > 128u) ? 128u : *loc_cnt;
        ln.locations.reserve(ln_cnt);
        for (keel::u32 l = 0u; l < ln_cnt; ++l) {
            const auto sc = r.read_u32();
            const auto sl = r.read_u32();
            const auto lf = r.read_str();
            const auto ll = r.read_u32();
            const auto lc = r.read_u32();
            const auto lt = r.read_str();
            if (!sc.is_ok() || !sl.is_ok() || !lf.is_ok() || !ll.is_ok() || !lc.is_ok() || !lt.is_ok()) {
                return false;
            }
            guikit::ConsoleLocationSpan loc{};
            loc.startCol = *sc;
            loc.length = *sl;
            loc.file = keel::String::from(*lf);
            loc.line = *ll;
            loc.column = *lc;
            loc.tooltip = keel::String::from(*lt);
            ln.locations.push_back(keel::move(loc));
        }
        out.lines.push_back(keel::move(ln));
    }

    const auto hist_cnt = r.read_u32();
    if (!hist_cnt.is_ok()) {
        return false;
    }
    const keel::u32 hn = (*hist_cnt > 512u) ? 512u : *hist_cnt;
    out.history.clear();
    out.history.reserve(hn);
    for (keel::u32 h = 0u; h < hn; ++h) {
        const auto he = r.read_str();
        if (!he.is_ok()) {
            return false;
        }
        out.history.push_back(keel::String::from(*he));
    }
    return true;
}

} // namespace

IdeCompanionTerminalSync buildTerminalSyncSnapshot(
    const guikit::ConsoleBuffer& buf,
    keel::usize start_line_index,
    bool full_reset,
    bool include_history,
    bool busy,
    bool debug_paused
) {
    IdeCompanionTerminalSync sync{};
    sync.full_reset = full_reset;
    sync.busy = busy;
    sync.debug_paused = debug_paused;
    sync.include_history = include_history;
    sync.zoom = buf.Zoom();

    const keel::usize total = buf.LineCount();
    const keel::usize start = (start_line_index < total) ? start_line_index : total;
    sync.lines.reserve(total - start);
    for (keel::usize i = start; i < total; ++i) {
        const guikit::ConsoleLine& src = buf.Line(i);
        IdeCompanionTerminalLine dst{};
        dst.text = src.text.clone();
        dst.prompt = src.prompt.clone();
        dst.prefix = src.prefix.clone();
        dst.kind = src.kind;
        dst.prompt_variant = src.promptVariant;
        dst.group_id = src.groupId;
        dst.open_stream = src.openStream;
        dst.spans.reserve(src.spans.size());
        for (keel::usize s = 0u; s < src.spans.size(); ++s) {
            dst.spans.push_back(src.spans[s]);
        }
        dst.locations.reserve(src.locations.size());
        for (keel::usize l = 0u; l < src.locations.size(); ++l) {
            guikit::ConsoleLocationSpan lc{};
            lc.startCol = src.locations[l].startCol;
            lc.length = src.locations[l].length;
            lc.file = src.locations[l].file.clone();
            lc.line = src.locations[l].line;
            lc.column = src.locations[l].column;
            lc.tooltip = src.locations[l].tooltip.clone();
            dst.locations.push_back(keel::move(lc));
        }
        sync.lines.push_back(keel::move(dst));
    }

    if (include_history) {
        const auto hist = buf.History();
        sync.history.reserve(hist.size());
        for (keel::usize i = 0u; i < hist.size(); ++i) {
            sync.history.push_back(hist[i].clone());
        }
    }
    return sync;
}

namespace {

[[nodiscard]] bool isBlankCommandCode(keel::StringRef code) noexcept {
    for (keel::usize i = 0u; i < code.size(); ++i) {
        const char c = code[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            return false;
        }
    }
    return true;
}

} // namespace

void IdeCompanionTerminalEchoTracker::reset() noexcept {
    m_pending.clear();
    m_targetResyncSeq = 0u;
}

keel::u32 IdeCompanionTerminalEchoTracker::issueResyncSeq() noexcept {
    keel::u32 seq = m_nextResyncSeq++;
    if (seq == 0u) {
        seq = m_nextResyncSeq++;
    }
    m_pending.clear();
    m_targetResyncSeq = seq;
    return seq;
}

void IdeCompanionTerminalEchoTracker::recordLocalSubmit(
    const guikit::ConsoleBuffer& buf,
    keel::StringRef submitted_code,
    keel::usize echoed_line_count
) {
    if (isAwaitingResync() || echoed_line_count == 0u) {
        return;
    }
    const keel::usize line_count = buf.LineCount();
    const keel::usize take = keel::min(echoed_line_count, line_count);
    if (take == 0u) {
        return;
    }
    const bool non_blank = !isBlankCommandCode(submitted_code);
    const keel::usize start = line_count - take;
    for (keel::usize i = 0u; i < take; ++i) {
        const guikit::ConsoleLine& ln = buf.Line(start + i);
        PendingLine pl;
        pl.prompt = ln.prompt.clone();
        pl.text = ln.text.clone();
        pl.prefix = ln.prefix.clone();
        pl.prompt_variant = ln.promptVariant;
        pl.triggers_eval = non_blank;
        if (non_blank && (i + 1u == take)) {
            pl.history_entry = keel::String::from(submitted_code);
        }
        m_pending.push_back(keel::move(pl));
    }
}

bool IdeCompanionTerminalEchoTracker::hasPendingEval() const noexcept {
    for (keel::usize i = 0u; i < m_pending.size(); ++i) {
        if (m_pending[i].triggers_eval) {
            return true;
        }
    }
    return false;
}

bool applyTerminalSyncToBuffer(
    guikit::ConsoleBuffer& buf,
    const IdeCompanionTerminalSync& sync,
    IdeCompanionTerminalEchoTracker* echo_tracker
) {
    if (sync.full_reset) {
        if (echo_tracker != nullptr) {
            echo_tracker->m_pending.clear();
            if (echo_tracker->m_targetResyncSeq != 0u &&
                sync.acked_resync_seq == echo_tracker->m_targetResyncSeq) {
                echo_tracker->m_targetResyncSeq = 0u;
            }
        }
        buf.Clear();
        buf.SetZoom(sync.zoom);
    } else if (echo_tracker != nullptr && echo_tracker->isAwaitingResync()) {
        return false;
    }

    const keel::usize n = sync.lines.size();
    keel::usize i = 0u;
    while (i < n) {
        const IdeCompanionTerminalLine& ln = sync.lines[i];
        if (!sync.full_reset && echo_tracker != nullptr && !echo_tracker->m_pending.empty()) {
            const IdeCompanionTerminalEchoTracker::PendingLine& exp = echo_tracker->m_pending.front();
            if (ln.kind == guikit::ConsoleEntryKind::Command &&
                ln.text == exp.text &&
                ln.prompt == exp.prompt &&
                ln.prefix == exp.prefix &&
                ln.prompt_variant == exp.prompt_variant) {
                echo_tracker->m_pending.pop_front();
                ++i;
                continue;
            }
            keel::discard(echo_tracker->issueResyncSeq());
            return true;
        }
        if (ln.kind == guikit::ConsoleEntryKind::Command) {
            buf.AppendCommand(ln.prompt.as_ref(), ln.text.as_ref(), ln.prompt_variant, ln.prefix.as_ref());
            ++i;
            continue;
        }
        if (ln.group_id != 0u) {
            keel::usize j = i + 1u;
            while (j < n &&
                   sync.lines[j].group_id == ln.group_id &&
                   sync.lines[j].kind == ln.kind &&
                   sync.lines[j].prefix == ln.prefix) {
                ++j;
            }
            if (j == i + 1u) {
                buf.AppendWithLocations(
                    ln.text.as_ref(),
                    ln.locations.as_ref(),
                    ln.kind,
                    ln.spans.as_ref(),
                    ln.prefix.as_ref()
                );
            } else {
                keel::String joined;
                keel::Array<guikit::TextSpan> joined_spans;
                keel::Array<guikit::ConsoleLocationSpan> joined_locs;
                for (keel::usize k = i; k < j; ++k) {
                    if (k > i) {
                        joined.push_back('\n');
                    }
                    const keel::u32 base = keel::as<keel::u32>(joined.size());
                    const IdeCompanionTerminalLine& cur = sync.lines[k];
                    joined.append(cur.text.as_ref());
                    for (keel::usize s = 0u; s < cur.spans.size(); ++s) {
                        guikit::TextSpan ts = cur.spans[s];
                        ts.startCol += base;
                        joined_spans.push_back(ts);
                    }
                    for (keel::usize l = 0u; l < cur.locations.size(); ++l) {
                        guikit::ConsoleLocationSpan lc{};
                        lc.startCol = cur.locations[l].startCol + base;
                        lc.length = cur.locations[l].length;
                        lc.file = cur.locations[l].file.clone();
                        lc.line = cur.locations[l].line;
                        lc.column = cur.locations[l].column;
                        lc.tooltip = cur.locations[l].tooltip.clone();
                        joined_locs.push_back(keel::move(lc));
                    }
                }
                buf.AppendWithLocations(
                    joined.as_ref(),
                    joined_locs.as_ref(),
                    ln.kind,
                    joined_spans.as_ref(),
                    ln.prefix.as_ref()
                );
            }
            i = j;
            continue;
        }
        if (ln.open_stream &&
            (i + 1u == n) &&
            ln.locations.empty() &&
            ln.spans.empty() &&
            ln.prefix.empty()) {
            buf.AppendStream(ln.text.as_ref(), ln.kind);
            ++i;
            continue;
        }
        buf.AppendWithLocations(
            ln.text.as_ref(),
            ln.locations.as_ref(),
            ln.kind,
            ln.spans.as_ref(),
            ln.prefix.as_ref()
        );
        ++i;
    }

    if (sync.include_history) {
        buf.ClearHistory();
        for (keel::usize h = 0u; h < sync.history.size(); ++h) {
            buf.PushHistory(sync.history[h].as_ref());
        }
        if (echo_tracker != nullptr) {
            for (keel::usize p = 0u; p < echo_tracker->m_pending.size(); ++p) {
                if (!echo_tracker->m_pending[p].history_entry.empty()) {
                    buf.PushHistory(echo_tracker->m_pending[p].history_entry.as_ref());
                }
            }
        }
    }
    return false;
}

namespace {

} // namespace

// ============================================================================
// IdeCompanionServer
// ============================================================================

IdeCompanionServer::~IdeCompanionServer() noexcept {
    stop();
}

void IdeCompanionServer::triggerWake() noexcept {
    keel::LockGuard<keel::Mutex> wg(m_wakeMutex);
    if (m_wake) {
        m_wake();
    }
}

void IdeCompanionServer::onIpcWake(void* user_data) noexcept {
    auto* self = static_cast<IdeCompanionServer*>(user_data);
    if (self != nullptr) {
        self->triggerWake();
    }
}

void IdeCompanionServer::acceptLoop() {
    while (m_acceptRunning.load(keel::MemoryOrder::Acquire)) {
        auto acc = m_listener.accept();
        if (!acc.is_ok()) {
            break;
        }
        if (!m_acceptRunning.load(keel::MemoryOrder::Acquire)) {
            acc.value().close();
            break;
        }
        keel::ipc::IpcChannel ch = keel::move(acc.value());
        ch.set_wake_callback(&IdeCompanionServer::onIpcWake, this);
        {
            keel::LockGuard<keel::Mutex> ag(m_pendingAcceptMutex);
            m_pendingAccepted.push_back(keel::move(ch));
        }
        triggerWake();
    }
}

bool IdeCompanionServer::start(WakeFn ui_wake) {
    if (ui_wake) {
        keel::LockGuard<keel::Mutex> wg(m_wakeMutex);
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
    m_acceptRunning.store(true, keel::MemoryOrder::Release);
    auto thr = keel::Thread::spawn([this]() { acceptLoop(); }, "nk-ide-accept");
    if (thr.is_ok()) {
        m_acceptThread = keel::move(thr.value());
    } else {
        m_acceptRunning.store(false, keel::MemoryOrder::Release);
    }
    notifyExpectingClient(500ULL);
    return true;
}

void IdeCompanionServer::setWakeCallback(WakeFn ui_wake) {
    keel::LockGuard<keel::Mutex> wg(m_wakeMutex);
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
    m_acceptRunning.store(false, keel::MemoryOrder::Release);
    m_listener.close();
    if (m_acceptThread.joinable()) {
        m_acceptThread.join();
    }
    keel::Array<keel::ipc::IpcChannel> pending;
    {
        keel::LockGuard<keel::Mutex> ag(m_pendingAcceptMutex);
        pending = keel::move(m_pendingAccepted);
    }
    for (keel::usize i = 0u; i < pending.size(); ++i) {
        pending[i].set_wake_callback(nullptr, nullptr);
        pending[i].close();
    }
    for (keel::usize i = 0u; i < m_clients.size(); ++i) {
        m_clients[i].channel.set_wake_callback(nullptr, nullptr);
        m_clients[i].channel.close();
    }
    m_clients.clear();
    m_endpoint.clear();
    m_lastAcceptPollNs = 0ULL;
    m_fastAcceptUntilNs = 0ULL;
}

void IdeCompanionServer::acceptPendingClients(bool force) {
    keel::Array<keel::ipc::IpcChannel> accepted;
    {
        keel::LockGuard<keel::Mutex> ag(m_pendingAcceptMutex);
        if (!m_pendingAccepted.empty()) {
            accepted = keel::move(m_pendingAccepted);
        }
    }
    for (keel::usize i = 0u; i < accepted.size(); ++i) {
        ClientSlot slot{};
        slot.id = m_nextClientId++;
        slot.role = IdeCompanionRole::Unknown;
        slot.channel = keel::move(accepted[i]);
        m_clients.push_back(keel::move(slot));
    }

    if (m_acceptThread.joinable() || !m_listener.is_open()) {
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
                    if (const auto raw_role = r.read_u8(); raw_role.is_ok() && *raw_role <= 4u) {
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
                case IdeCompanionMsg::FsClipboardChanged: {
                    const auto fop = r.read_u8();
                    const auto fcnt = r.read_u32();
                    if (fop.is_ok() && fcnt.is_ok() &&
                        *fop <= keel::to_underlying(guikit::FileClipboardOp::Cut)) {
                        guikit::FileClipboardData clip{};
                        clip.op = keel::from_underlying<guikit::FileClipboardOp>(*fop);
                        const keel::u32 m = (*fcnt > 256u) ? 256u : *fcnt;
                        clip.paths.reserve(m);
                        bool ok_paths = true;
                        for (keel::u32 i = 0u; i < m; ++i) {
                            if (const auto fp = r.read_str(); fp.is_ok()) {
                                clip.paths.push_back(keel::String::from(*fp));
                            } else {
                                ok_paths = false;
                                break;
                            }
                        }
                        if (ok_paths) {
                            if (clip.paths.empty()) {
                                clip.op = guikit::FileClipboardOp::None;
                            }
                            if (cb.on_fs_clipboard_changed) {
                                cb.on_fs_clipboard_changed(cid, clip);
                            } else {
                                broadcastFsClipboard(clip, cid);
                            }
                        }
                    }
                    break;
                }
                case IdeCompanionMsg::FsPathRelocated: {
                    const auto old_p = r.read_str();
                    const auto new_p = r.read_str();
                    const auto fdir = r.read_u8();
                    if (old_p.is_ok() && new_p.is_ok() && fdir.is_ok() && cb.on_fs_path_relocated) {
                        cb.on_fs_path_relocated(*old_p, *new_p, *fdir != 0u);
                    }
                    break;
                }
                case IdeCompanionMsg::FsPathDeleted: {
                    const auto del_p = r.read_str();
                    const auto fdir = r.read_u8();
                    if (del_p.is_ok() && fdir.is_ok() && cb.on_fs_path_deleted) {
                        cb.on_fs_path_deleted(*del_p, *fdir != 0u);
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
                case IdeCompanionMsg::TerminalEval: {
                    if (const auto code = r.read_str(); code.is_ok() && cb.on_terminal_eval) {
                        cb.on_terminal_eval(*code);
                    }
                    break;
                }
                case IdeCompanionMsg::TerminalInterrupt: {
                    if (cb.on_terminal_interrupt) {
                        cb.on_terminal_interrupt();
                    }
                    break;
                }
                case IdeCompanionMsg::TerminalClear: {
                    if (cb.on_terminal_clear) {
                        cb.on_terminal_clear();
                    }
                    break;
                }
                case IdeCompanionMsg::TerminalSetAutoPaste: {
                    if (const auto en = r.read_u8(); en.is_ok() && cb.on_terminal_set_auto_paste) {
                        cb.on_terminal_set_auto_paste(*en != 0u);
                    }
                    break;
                }
                case IdeCompanionMsg::TerminalSetZoom: {
                    if (const auto zm = r.read_f32(); zm.is_ok() && cb.on_terminal_set_zoom) {
                        cb.on_terminal_set_zoom(*zm);
                    }
                    break;
                }
                case IdeCompanionMsg::TerminalRequestResync: {
                    if (cb.on_terminal_request_resync) {
                        cb.on_terminal_request_resync(cid, frame.request_id);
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
    keel::ArrayRef<keel::String> user_search_paths,
    guikit::SyntaxPreset syntax_preset,
    bool terminal_auto_execute_paste,
    const guikit::FileClipboardData& fs_clipboard,
    keel::f32 ui_scale
) {
    if (m_clients.empty()) {
        return;
    }
    IdeCompanionSyncSnapshot snap;
    snap.engine_endpoint = keel::String::from(engine_endpoint);
    snap.theme_preset = theme_preset;
    snap.syntax_preset = syntax_preset;
    snap.terminal_auto_execute_paste = terminal_auto_execute_paste;
    snap.ui_scale = ui_scale;
    snap.cwd = keel::String::from(cwd);
    snap.recent_dirs.reserve(recent_dirs.size());
    for (keel::usize i = 0u; i < recent_dirs.size(); ++i) {
        snap.recent_dirs.push_back(recent_dirs[i].clone());
    }
    snap.user_search_paths.reserve(user_search_paths.size());
    for (keel::usize i = 0u; i < user_search_paths.size(); ++i) {
        snap.user_search_paths.push_back(user_search_paths[i].clone());
    }
    snap.fs_clipboard = fs_clipboard.Clone();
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

void IdeCompanionServer::broadcastUiScale(keel::f32 scale) {
    if (m_clients.empty()) {
        return;
    }
    const keel::f32 clamped = keel::clamp(scale, 0.75f, 2.0f);
    keel::ipc::WireWriter w;
    w.write_f32(clamped);
    if (const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::UiScaleChanged)); fr.is_ok()) {
        sendFrameToAll(fr.value());
    }
}

void IdeCompanionServer::broadcastSyntax(guikit::SyntaxPreset preset) {
    if (m_clients.empty()) {
        return;
    }
    keel::ipc::WireWriter w;
    w.write_u8(keel::as<keel::u8>(keel::to_underlying(preset)));
    if (const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::SyntaxChanged)); fr.is_ok()) {
        sendFrameToAll(fr.value());
    }
}

void IdeCompanionServer::broadcastTerminalAutoPaste(bool enabled, keel::u64 exclude_client_id) {
    if (m_clients.empty()) {
        return;
    }
    keel::ipc::WireWriter w;
    w.write_u8(enabled ? 1u : 0u);
    if (const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::TerminalAutoPasteChanged)); fr.is_ok()) {
        sendFrameToAll(fr.value(), exclude_client_id);
    }
}

void IdeCompanionServer::broadcastTerminalZoom(keel::f32 zoom, keel::u64 exclude_client_id) {
    if (m_clients.empty()) {
        return;
    }
    const keel::f32 clamped = (zoom < 0.5f) ? 0.5f : ((zoom > 3.0f) ? 3.0f : zoom);
    keel::ipc::WireWriter w;
    w.write_f32(clamped);
    if (const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::TerminalZoomChanged)); fr.is_ok()) {
        for (keel::usize i = 0u; i < m_clients.size(); ++i) {
            if (m_clients[i].id == exclude_client_id ||
                m_clients[i].role != IdeCompanionRole::Terminal ||
                !m_clients[i].channel.is_open()) {
                continue;
            }
            keel::discard(m_clients[i].channel.send(fr.value()));
        }
    }
}

void IdeCompanionServer::sendTerminalSync(keel::u64 client_id, const IdeCompanionTerminalSync& sync) {
    if (m_clients.empty()) {
        return;
    }
    const auto fr = encodeTerminalSyncFrame(sync);
    if (!fr.is_ok()) {
        return;
    }
    if (client_id != 0u) {
        for (keel::usize i = 0u; i < m_clients.size(); ++i) {
            if (m_clients[i].id == client_id && m_clients[i].channel.is_open()) {
                keel::discard(m_clients[i].channel.send(fr.value()));
                break;
            }
        }
        return;
    }
    for (keel::usize i = 0u; i < m_clients.size(); ++i) {
        if (m_clients[i].role == IdeCompanionRole::Terminal && m_clients[i].channel.is_open()) {
            keel::discard(m_clients[i].channel.send(fr.value()));
        }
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

void IdeCompanionServer::broadcastFsClipboard(const guikit::FileClipboardData& clip, keel::u64 exclude_client_id) {
    if (m_clients.empty()) {
        return;
    }
    keel::ipc::WireWriter w;
    w.write_u8(keel::as<keel::u8>(keel::to_underlying(clip.op)));
    const keel::u32 cnt = keel::as<keel::u32>((clip.paths.size() > 256u) ? 256u : clip.paths.size());
    w.write_u32(cnt);
    for (keel::u32 i = 0u; i < cnt; ++i) {
        w.write_str(clip.paths[i].as_ref());
    }
    if (const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::FsClipboardSync)); fr.is_ok()) {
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

bool IdeCompanionServer::focusFilesystemWindow(keel::StringRef reveal_file, keel::StringRef await_root_dir) {
    acceptPendingClients(/*force=*/true);

    for (keel::usize i = m_clients.size(); i > 0u; --i) {
        ClientSlot& slot = m_clients[i - 1u];
        if (slot.role != IdeCompanionRole::Filesystem || !slot.channel.is_open()) {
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

bool IdeCompanionServer::focusFiguresWindow(keel::i32 fig_id, keel::i32 axes_id, bool overview) {
    acceptPendingClients(/*force=*/true);

    for (keel::usize i = m_clients.size(); i > 0u; --i) {
        ClientSlot& slot = m_clients[i - 1u];
        if (slot.role != IdeCompanionRole::Figures || !slot.channel.is_open()) {
            continue;
        }

        keel::ipc::WireWriter nw;
        nw.write_i32(fig_id);
        nw.write_i32(axes_id);
        nw.write_u8(overview ? 1u : 0u);
        if (const auto nf = nw.finish_frame(keel::to_underlying(IdeCompanionMsg::NavigateFigures)); nf.is_ok()) {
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

bool IdeCompanionServer::focusWorkspaceWindow(const InspectRoot& root, keel::StringRef encoded_path) {
    acceptPendingClients(/*force=*/true);

    for (keel::usize i = m_clients.size(); i > 0u; --i) {
        ClientSlot& slot = m_clients[i - 1u];
        if (slot.role != IdeCompanionRole::Workspace || !slot.channel.is_open()) {
            continue;
        }

        keel::ipc::WireWriter nw;
        nw.write_u8(keel::to_underlying(root.kind));
        nw.write_str(root.target.as_ref());
        nw.write_str(encoded_path);
        if (const auto nf = nw.finish_frame(keel::to_underlying(IdeCompanionMsg::NavigateWorkspace)); nf.is_ok()) {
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

bool IdeCompanionServer::focusTerminalWindow() {
    acceptPendingClients(/*force=*/true);

    for (keel::usize i = m_clients.size(); i > 0u; --i) {
        ClientSlot& slot = m_clients[i - 1u];
        if (slot.role != IdeCompanionRole::Terminal || !slot.channel.is_open()) {
            continue;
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

void IdeCompanionClient::triggerWake() noexcept {
    keel::LockGuard<keel::Mutex> wg(m_wakeMutex);
    if (m_wake) {
        m_wake();
    }
}

void IdeCompanionClient::onIpcWake(void* user_data) noexcept {
    auto* self = static_cast<IdeCompanionClient*>(user_data);
    if (self != nullptr) {
        self->triggerWake();
    }
}

bool IdeCompanionClient::connect(keel::StringRef endpoint, IdeCompanionRole role, WakeFn ui_wake) {
    disconnect();
    if (endpoint.empty()) {
        return false;
    }
    {
        keel::LockGuard<keel::Mutex> wg(m_wakeMutex);
        m_wake = keel::move(ui_wake);
    }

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
    m_channel.set_wake_callback(nullptr, nullptr);
    m_channel.close();
    m_connected = false;
}

void IdeCompanionClient::poll(const IdeCompanionClientCallbacks& cb) {
    if (!m_connected) {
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
            case IdeCompanionMsg::UiScaleChanged: {
                if (const auto sc = r.read_f32();
                    sc.is_ok() && keel::is_finite(keel::as<keel::f64>(*sc)) && cb.on_ui_scale_changed) {
                    cb.on_ui_scale_changed(keel::clamp(*sc, 0.75f, 2.0f));
                }
                break;
            }
            case IdeCompanionMsg::SyntaxChanged: {
                if (const auto sx = r.read_u8(); sx.is_ok() && *sx < guikit::kSyntaxPresetCount && cb.on_syntax_changed) {
                    cb.on_syntax_changed(keel::from_underlying<guikit::SyntaxPreset>(*sx));
                }
                break;
            }
            case IdeCompanionMsg::TerminalAutoPasteChanged: {
                if (const auto en = r.read_u8(); en.is_ok() && cb.on_terminal_auto_paste_changed) {
                    cb.on_terminal_auto_paste_changed(*en != 0u);
                }
                break;
            }
            case IdeCompanionMsg::TerminalZoomChanged: {
                if (const auto zm = r.read_f32(); zm.is_ok() && cb.on_terminal_zoom_changed) {
                    cb.on_terminal_zoom_changed(*zm);
                }
                break;
            }
            case IdeCompanionMsg::TerminalTranscriptSync: {
                IdeCompanionTerminalSync sync;
                if (decodeTerminalSyncPayload(frame.bytes(), sync) && cb.on_terminal_sync) {
                    sync.acked_resync_seq = frame.request_id;
                    cb.on_terminal_sync(sync);
                }
                break;
            }
            case IdeCompanionMsg::FsMutatedNotify: {
                if (const auto dir = r.read_str(); dir.is_ok() && cb.on_fs_mutated) {
                    cb.on_fs_mutated(*dir);
                }
                break;
            }
            case IdeCompanionMsg::FsClipboardSync: {
                const auto fop = r.read_u8();
                const auto fcnt = r.read_u32();
                if (fop.is_ok() && fcnt.is_ok() &&
                    *fop <= keel::to_underlying(guikit::FileClipboardOp::Cut) &&
                    cb.on_fs_clipboard_sync) {
                    guikit::FileClipboardData clip{};
                    clip.op = keel::from_underlying<guikit::FileClipboardOp>(*fop);
                    const keel::u32 m = (*fcnt > 256u) ? 256u : *fcnt;
                    clip.paths.reserve(m);
                    bool ok_paths = true;
                    for (keel::u32 i = 0u; i < m; ++i) {
                        if (const auto fp = r.read_str(); fp.is_ok()) {
                            clip.paths.push_back(keel::String::from(*fp));
                        } else {
                            ok_paths = false;
                            break;
                        }
                    }
                    if (ok_paths) {
                        if (clip.paths.empty()) {
                            clip.op = guikit::FileClipboardOp::None;
                        }
                        cb.on_fs_clipboard_sync(clip);
                    }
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
            case IdeCompanionMsg::NavigateFigures: {
                const auto fid = r.read_i32();
                const auto aid = r.read_i32();
                const auto ov = r.read_u8();
                if (fid.is_ok() && aid.is_ok() && ov.is_ok() && cb.on_navigate_figures) {
                    cb.on_navigate_figures(*fid, *aid, *ov != 0u);
                }
                break;
            }
            case IdeCompanionMsg::NavigateWorkspace: {
                const auto rk = r.read_u8();
                const auto rt = r.read_str();
                const auto ep = r.read_str();
                if (rk.is_ok() && rt.is_ok() && ep.is_ok() && cb.on_navigate_workspace) {
                    InspectRoot root{};
                    root.kind = (*rk == keel::to_underlying(InspectRootKind::DataFile))
                        ? InspectRootKind::DataFile
                        : InspectRootKind::WorkspaceVar;
                    root.target = keel::String::from(*rt);
                    cb.on_navigate_workspace(root, *ep);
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

bool IdeCompanionClient::sendFsClipboardChanged(const guikit::FileClipboardData& clip) {
    if (!isConnected()) return false;
    keel::ipc::WireWriter w;
    w.write_u8(keel::as<keel::u8>(keel::to_underlying(clip.op)));
    const keel::u32 cnt = keel::as<keel::u32>((clip.paths.size() > 256u) ? 256u : clip.paths.size());
    w.write_u32(cnt);
    for (keel::u32 i = 0u; i < cnt; ++i) {
        w.write_str(clip.paths[i].as_ref());
    }
    const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::FsClipboardChanged));
    return fr.is_ok() && m_channel.send(fr.value()).is_ok();
}

bool IdeCompanionClient::sendFsPathRelocated(keel::StringRef old_path, keel::StringRef new_path, bool is_dir) {
    if (!isConnected() || old_path.empty() || new_path.empty()) return false;
    keel::ipc::WireWriter w;
    w.write_str(old_path);
    w.write_str(new_path);
    w.write_u8(is_dir ? 1u : 0u);
    const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::FsPathRelocated));
    return fr.is_ok() && m_channel.send(fr.value()).is_ok();
}

bool IdeCompanionClient::sendFsPathDeleted(keel::StringRef deleted_path, bool is_dir) {
    if (!isConnected() || deleted_path.empty()) return false;
    keel::ipc::WireWriter w;
    w.write_str(deleted_path);
    w.write_u8(is_dir ? 1u : 0u);
    const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::FsPathDeleted));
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

bool IdeCompanionClient::sendTerminalEval(keel::StringRef code) {
    if (!isConnected()) return false;
    keel::ipc::WireWriter w;
    w.write_str(code);
    const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::TerminalEval));
    return fr.is_ok() && m_channel.send(fr.value()).is_ok();
}

bool IdeCompanionClient::sendTerminalInterrupt() {
    if (!isConnected()) return false;
    return m_channel.send(keel::to_underlying(IdeCompanionMsg::TerminalInterrupt)).is_ok();
}

bool IdeCompanionClient::sendTerminalClear() {
    if (!isConnected()) return false;
    return m_channel.send(keel::to_underlying(IdeCompanionMsg::TerminalClear)).is_ok();
}

bool IdeCompanionClient::sendTerminalSetAutoPaste(bool enabled) {
    if (!isConnected()) return false;
    keel::ipc::WireWriter w;
    w.write_u8(enabled ? 1u : 0u);
    const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::TerminalSetAutoPaste));
    return fr.is_ok() && m_channel.send(fr.value()).is_ok();
}

bool IdeCompanionClient::sendTerminalSetZoom(keel::f32 zoom) {
    if (!isConnected()) return false;
    const keel::f32 clamped = (zoom < 0.5f) ? 0.5f : ((zoom > 3.0f) ? 3.0f : zoom);
    keel::ipc::WireWriter w;
    w.write_f32(clamped);
    const auto fr = w.finish_frame(keel::to_underlying(IdeCompanionMsg::TerminalSetZoom));
    return fr.is_ok() && m_channel.send(fr.value()).is_ok();
}

bool IdeCompanionClient::sendTerminalRequestResync(keel::u32 resync_seq) {
    if (!isConnected()) return false;
    return m_channel.send(keel::to_underlying(IdeCompanionMsg::TerminalRequestResync), resync_seq).is_ok();
}

} // namespace numkit::ide
