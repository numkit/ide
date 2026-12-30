#include <numkit/ide/views/widgets/figure/engine_figure_host.hpp>
#include <numkit/ide/wire_figure_projector.hpp>

#include <guikit/backend/i_html_surface_provider.hpp>
#include <keel/format.h>

namespace numkit::ide {

namespace {

[[nodiscard]] constexpr FigureExportFormat mapExportFormat(guikit::plot::ExportFormat fmt) noexcept {
    switch (fmt) {
        case guikit::plot::ExportFormat::Png: return FigureExportFormat::Png;
        case guikit::plot::ExportFormat::Svg: return FigureExportFormat::Svg;
        case guikit::plot::ExportFormat::Pdf: return FigureExportFormat::Pdf;
        case guikit::plot::ExportFormat::Eps: return FigureExportFormat::Eps;
    }
    return FigureExportFormat::Png;
}

} // namespace

void EngineFigureHost::bindSession(EngineSession* session) noexcept {
    if (m_session != session) {
        m_session = session;
        clearCache();
    }
    pruneClosedEntries();
}

void EngineFigureHost::clearCache() noexcept {
    if (guikit::IHtmlSurfaceProvider* hp = guikit::GetDefaultHtmlSurfaceProvider()) {
        hp->ReleaseSurface(0u);
    }
    m_entries.clear();
    m_hoverHitPending = false;
    m_hasCompletedHit = false;
    m_completedHit = {};
    m_statusBanner.clear();
}

void EngineFigureHost::clearTransientState() noexcept {
    m_hoverHitPending = false;
    m_hasCompletedHit = false;
    m_completedHit = {};
    m_statusBanner.clear();
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        CachedFigureEntry& e = *m_entries[i];
        e.actively_moving = false;
        e.has_staged_wire = false;
        e.staged_wire_data = FigureViewResponse{};
    }
    pruneClosedEntries();
}

void EngineFigureHost::clearViewportOverrides(keel::i32 fig_id) noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        CachedFigureEntry& e = *m_entries[i];
        if (fig_id < 0 || e.fig_node_id == fig_id) {
            e.overrides.clear();
            e.synced_fig_gen = 0u;
            e.synced_scene_gen = 0u;
        }
    }
}

const FigureViewResponse* EngineFigureHost::cachedWireFigure(keel::i32 fig_id) const noexcept {
    if (const CachedFigureEntry* e = findEntry(fig_id)) {
        return e->activeWire();
    }
    return nullptr;
}

bool EngineFigureHost::hasPreviewData(keel::i32 fig_id) const noexcept {
    if (const CachedFigureEntry* e = findEntry(fig_id)) {
        return e->has_data;
    }
    return false;
}

guikit::plot::FigureSceneView EngineFigureHost::projectWireFigure(
    const FigureViewResponse& wire,
    keel::Arena& arena
) {
    return wire_projector::projectWireFigure(wire, arena);
}

EngineFigureHost::CachedFigureEntry* EngineFigureHost::findOrCreateEntry(keel::i32 fig_id) {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->fig_node_id == fig_id) {
            return m_entries[i].get();
        }
    }
    auto e = keel::make_unique<CachedFigureEntry>();
    e->fig_node_id = fig_id;
    CachedFigureEntry* ptr = e.get();
    m_entries.push_back(keel::move(e));
    return ptr;
}

const EngineFigureHost::CachedFigureEntry* EngineFigureHost::findEntry(keel::i32 fig_id) const noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->fig_node_id == fig_id) {
            return m_entries[i].get();
        }
    }
    return nullptr;
}

void EngineFigureHost::pruneClosedEntries() {
    if (m_session == nullptr || !m_session->isConnected()) return;
    const auto figs = m_session->figures();
    keel::usize idx = 0u;
    while (idx < m_entries.size()) {
        bool alive = false;
        for (keel::usize j = 0u; j < figs.size(); ++j) {
            if (figs[j].node_id == m_entries[idx]->fig_node_id) {
                alive = true;
                break;
            }
        }
        if (!alive) {
            const keel::i32 closed_id = m_entries[idx]->fig_node_id;
            if (closed_id > 0) {
                if (guikit::IHtmlSurfaceProvider* hp = guikit::GetDefaultHtmlSurfaceProvider()) {
                    hp->ReleaseFigureSurfaces(keel::as<keel::u32>(closed_id));
                }
            }
            m_entries.swap_remove(idx);
        } else {
            ++idx;
        }
    }
}

void EngineFigureHost::requestRefresh(CachedFigureEntry& entry, bool include_overrides) {
    if (m_session == nullptr || !m_session->isConnected() || entry.fig_node_id <= 0) return;
    if (entry.query_pending) {
        entry.queued_refresh = true;
        entry.queued_include_overrides = entry.queued_include_overrides || include_overrides;
        return;
    }

    FigureViewRequest req;
    req.fig_node_id = entry.fig_node_id;
    req.viewport_w_px = entry.viewport_w;
    req.viewport_h_px = entry.viewport_h;
    if (include_overrides) {
        for (keel::usize i = 0u; i < entry.overrides.size(); ++i) {
            req.overrides.push_back(entry.overrides[i]);
        }
    }

    entry.query_pending = true;
    const keel::i32 fid = entry.fig_node_id;
    const keel::u64 target_scene_gen = m_session->figureSceneGeneration();
    keel::Arc<bool> alive = m_alive;
    EngineFigureHost* self = this;

    const keel::u32 rid = m_session->queryFigureView(
        req,
        [alive, self, fid, target_scene_gen](keel::u32, bool ok, FigureViewResponse resp, keel::StringRef) {
            if (!*alive) return;
            CachedFigureEntry* e = self->findOrCreateEntry(fid);
            e->query_pending = false;
            if (ok && resp.ok && (e->in_flight_interacts == 0u || !e->has_data)) {
                const keel::u64 resolved_scene_gen = (resp.scene_generation > 0u) ? resp.scene_generation : target_scene_gen;
                keel::u64 resolved_fig_gen = e->synced_fig_gen;
                if (self->m_session != nullptr) {
                    const auto figs = self->m_session->figures();
                    for (keel::usize i = 0u; i < figs.size(); ++i) {
                        if (figs[i].node_id == fid) {
                            resolved_fig_gen = figs[i].generation;
                            break;
                        }
                    }
                }
                if (e->actively_moving && e->has_data) {
                    e->staged_wire_data = keel::move(resp);
                    e->staged_scene_gen = resolved_scene_gen;
                    e->staged_fig_gen = resolved_fig_gen;
                    e->has_staged_wire = true;
                } else {
                    e->has_staged_wire = false;
                    e->staged_wire_data = FigureViewResponse{};
                    e->shared_wire_data.reset();
                    e->wire_data = keel::move(resp);
                    e->synced_scene_gen = resolved_scene_gen;
                    e->synced_fig_gen = resolved_fig_gen;
                    e->has_data = true;
                }
            }
            if (e->queued_refresh && e->in_flight_interacts == 0u) {
                const bool inc = e->queued_include_overrides;
                e->queued_refresh = false;
                e->queued_include_overrides = false;
                self->requestRefresh(*e, inc);
            }
        }
    );
    if (rid == 0u) {
        entry.query_pending = false;
    }
}

void EngineFigureHost::sendInteract(keel::i32 fig_id, const FigureInteractRequest& req, bool refresh_list) {
    if (m_session == nullptr || !m_session->isConnected()) return;
    CachedFigureEntry* e = (fig_id > 0) ? findOrCreateEntry(fig_id) : nullptr;
    if (e != nullptr) {
        ++e->in_flight_interacts;
    }
    keel::Arc<bool> alive = m_alive;
    EngineFigureHost* self = this;
    const keel::u32 rid = m_session->figureInteract(
        req,
        [alive, self, fig_id, refresh_list](keel::u32, FigureInteractResponse) {
            if (!*alive) return;
            if (self->m_session != nullptr && refresh_list) {
                keel::discard(self->m_session->requestFigureList());
            }
            if (CachedFigureEntry* ce = self->findOrCreateEntry(fig_id)) {
                if (ce->in_flight_interacts > 0u) {
                    --ce->in_flight_interacts;
                }
                if (!refresh_list && ce->in_flight_interacts == 0u) {
                    ce->queued_refresh = false;
                    ce->queued_include_overrides = false;
                    self->requestRefresh(*ce, !ce->overrides.empty());
                }
            }
        }
    );
    if (rid == 0u && e != nullptr && e->in_flight_interacts > 0u) {
        --e->in_flight_interacts;
    }
}

bool EngineFigureHost::IsConnected() const noexcept {
    return (m_session != nullptr) && m_session->isConnected();
}

bool EngineFigureHost::IsFigureListReady() const noexcept {
    return (m_session != nullptr) && m_session->isFigureListReady();
}

keel::u64 EngineFigureHost::SceneGeneration() const noexcept {
    if (m_session == nullptr) return 0u;
    if (m_autoRefreshSuspended) {
        keel::u64 maxSynced = 0u;
        for (keel::usize i = 0u; i < m_entries.size(); ++i) {
            if (m_entries[i]->has_data && m_entries[i]->synced_scene_gen > maxSynced) {
                maxSynced = m_entries[i]->synced_scene_gen;
            }
        }
        if (maxSynced > 0u) return maxSynced;
    }
    return m_session->figureSceneGeneration();
}

keel::usize EngineFigureHost::FigureCount() const noexcept {
    return (m_session != nullptr) ? m_session->figures().size() : 0u;
}

guikit::plot::FigureSummary EngineFigureHost::FigureSummaryAt(keel::usize index) const {
    if (m_session == nullptr) return {};
    const auto figs = m_session->figures();
    if (index >= figs.size()) return {};
    const WireFigureSummary& wf = figs[index];
    guikit::plot::FigureSummary out;
    out.nodeId = wf.node_id;
    out.number = wf.number;
    out.generation = wf.generation;
    if (m_autoRefreshSuspended) {
        if (const CachedFigureEntry* ce = findEntry(wf.node_id); ce != nullptr && ce->has_data) {
            out.generation = ce->synced_fig_gen;
        }
    }
    out.visible = wf.visible;
    out.numberTitle = wf.number_title;
    out.axesCount = wf.axes_count;
    out.name = wf.name.clone();
    out.displayTitle = wf.display_title.clone();
    return out;
}

keel::i32 EngineFigureHost::ActiveFigureId() const noexcept {
    return (m_session != nullptr) ? m_session->currentFigureId() : -1;
}

keel::StringRef EngineFigureHost::DefaultExportDirectory() const noexcept {
    return (m_session != nullptr) ? m_session->cwd() : keel::StringRef{};
}

bool EngineFigureHost::TryGetFigureScene(
    keel::i32 figId,
    keel::u64 expectedGen,
    keel::Arena& arena,
    guikit::plot::FigureSceneView& outScene
) {
    if (m_session == nullptr || !m_session->isConnected() || figId <= 0) {
        return false;
    }
    CachedFigureEntry* e = findOrCreateEntry(figId);
    if (!(m_autoRefreshSuspended && e->has_data)) {
        if (const EngineSession::PushedFigureViewEntry* pushed = m_session->findPushedFigureView(figId);
            pushed != nullptr && pushed->view && e->in_flight_interacts == 0u) {
            if (pushed->push_seq != e->adopted_push_seq && pushed->view->scene_generation >= e->synced_scene_gen &&
                !(e->actively_moving && e->has_data)) {
                e->has_staged_wire = false;
                e->staged_wire_data = FigureViewResponse{};
                e->shared_wire_data = pushed->view;
                e->wire_data = FigureViewResponse{};
                e->adopted_push_seq = pushed->push_seq;
                e->has_data = true;
                e->synced_scene_gen = pushed->view->scene_generation;
                e->synced_fig_gen = (pushed->fig_generation > 0u) ? pushed->fig_generation : expectedGen;
            }
        }
    }
    const keel::u64 curSceneGen = m_session->figureSceneGeneration();
    if (!e->has_data ||
        (!m_autoRefreshSuspended && e->in_flight_interacts == 0u &&
         (e->synced_fig_gen != expectedGen || e->synced_scene_gen != curSceneGen))) {
        requestRefresh(*e, !e->overrides.empty());
    }
    const FigureViewResponse* wire = e->activeWire();
    if (wire == nullptr) {
        return false;
    }
    outScene = projectWireFigure(*wire, arena);
    const guikit::IHtmlSurfaceProvider* html_prov = guikit::GetDefaultHtmlSurfaceProvider();
    if (html_prov == nullptr || !html_prov->IsAvailable()) {
        m_htmlFallback.syncSceneAndInjectUrls(*wire, outScene, arena);
        keel::Array<guikit::plot::UiEventPayload> fb_events;
        m_htmlFallback.drainIncomingEvents(fb_events);
        for (keel::usize i = 0u; i < fb_events.size(); ++i) {
            DispatchUiEvent(fb_events[i]);
        }
    }
    return true;
}

bool EngineFigureHost::TryGetCachedPreviewScene(
    keel::i32 figId,
    keel::Arena& arena,
    guikit::plot::FigureSceneView& outScene
) {
    const CachedFigureEntry* e = findEntry(figId);
    if (e == nullptr) return false;
    const FigureViewResponse* wire = e->activeWire();
    if (wire == nullptr) return false;
    outScene = projectWireFigure(*wire, arena);
    return true;
}

void EngineFigureHost::NotifyViewportOverrides(
    keel::i32 figId,
    keel::u32 viewportW,
    keel::u32 viewportH,
    keel::ArrayRef<guikit::plot::AxesViewportOverride> overrides
) {
    if (m_session == nullptr || !m_session->isConnected() || figId <= 0) return;
    CachedFigureEntry* e = findOrCreateEntry(figId);
    e->viewport_w = viewportW;
    e->viewport_h = viewportH;
    e->overrides.clear();
    e->overrides.reserve(overrides.size());
    for (keel::usize i = 0u; i < overrides.size(); ++i) {
        const auto& src = overrides[i];
        WireAxesViewOverride dst;
        dst.axes_node_id = src.axesNodeId;
        dst.plot_width_px = src.plotWidthPx;
        dst.plot_height_px = src.plotHeightPx;
        dst.has_xlim = src.hasXLim; dst.x_lo = src.xLo; dst.x_hi = src.xHi;
        dst.has_ylim = src.hasYLim; dst.y_lo = src.yLo; dst.y_hi = src.yHi;
        dst.has_y2lim = src.hasY2Lim; dst.y2_lo = src.y2Lo; dst.y2_hi = src.y2Hi;
        dst.has_zlim = src.hasZLim; dst.z_lo = src.zLo; dst.z_hi = src.zHi;
        dst.has_rlim = src.hasRLim; dst.r_lo = src.rLo; dst.r_hi = src.rHi;
        dst.has_view = src.hasView; dst.view_az = src.viewAz; dst.view_el = src.viewEl;
        e->overrides.push_back(dst);
    }
    if (e->in_flight_interacts == 0u) {
        requestRefresh(*e, true);
    }
}

void EngineFigureHost::SetInteractiveViewportMotion(keel::i32 figId, bool activelyMoving) {
    if (figId <= 0) return;
    CachedFigureEntry* e = findOrCreateEntry(figId);
    e->actively_moving = activelyMoving;
    if (!activelyMoving && e->has_staged_wire) {
        e->shared_wire_data.reset();
        e->wire_data = keel::move(e->staged_wire_data);
        e->synced_fig_gen = e->staged_fig_gen;
        e->synced_scene_gen = e->staged_scene_gen;
        e->has_data = true;
        e->has_staged_wire = false;
    }
}

void EngineFigureHost::CommitAxesLimits(keel::i32 figId, keel::i32 axesId, const guikit::plot::AxesLimitsCommit& commit) {
    FigureInteractRequest req;
    req.kind = FigureInteractKind::SetLimits;
    req.fig_node_id = figId;
    req.axes_node_id = axesId;
    req.has_xlim = commit.hasXLim; req.x_lo = commit.xLo; req.x_hi = commit.xHi;
    req.has_ylim = commit.hasYLim; req.y_lo = commit.yLo; req.y_hi = commit.yHi;
    req.has_y2lim = commit.hasY2Lim; req.y2_lo = commit.y2Lo; req.y2_hi = commit.y2Hi;
    req.has_rlim = commit.hasRLim; req.r_lo = commit.rLo; req.r_hi = commit.rHi;
    sendInteract(figId, req);
}

void EngineFigureHost::ResetAxesView(keel::i32 figId, keel::i32 axesId) {
    if (figId > 0) {
        if (CachedFigureEntry* e = findOrCreateEntry(figId)) {
            e->overrides.clear();
            e->has_staged_wire = false;
            e->staged_wire_data = FigureViewResponse{};
        }
    }
    FigureInteractRequest req;
    req.kind = FigureInteractKind::ResetView;
    req.fig_node_id = figId;
    req.axes_node_id = axesId;
    sendInteract(figId, req);
}

void EngineFigureHost::CommitAxesView3D(keel::i32 figId, keel::i32 axesId, keel::f64 azDeg, keel::f64 elDeg) {
    FigureInteractRequest req;
    req.kind = FigureInteractKind::SetView3D;
    req.fig_node_id = figId;
    req.axes_node_id = axesId;
    req.view_az = azDeg;
    req.view_el = elDeg;
    sendInteract(figId, req);
}

void EngineFigureHost::SetAxesGrid(keel::i32 figId, keel::i32 axesId, bool majorOn, bool minorOn) {
    FigureInteractRequest req;
    req.kind = FigureInteractKind::SetGrid;
    req.fig_node_id = figId;
    req.axes_node_id = axesId;
    req.flag_a = majorOn;
    req.flag_b = minorOn;
    sendInteract(figId, req);
}

void EngineFigureHost::ToggleAxesLegend(keel::i32 figId, keel::i32 axesId) {
    FigureInteractRequest req;
    req.kind = FigureInteractKind::ToggleLegend;
    req.fig_node_id = figId;
    req.axes_node_id = axesId;
    sendInteract(figId, req);
}

void EngineFigureHost::ToggleAxesColorbar(keel::i32 figId, keel::i32 axesId) {
    FigureInteractRequest req;
    req.kind = FigureInteractKind::ToggleColorbar;
    req.fig_node_id = figId;
    req.axes_node_id = axesId;
    sendInteract(figId, req);
}

void EngineFigureHost::ToggleSeriesVisible(keel::i32 figId, keel::i32 axesId, keel::i32 seriesId) {
    FigureInteractRequest req;
    req.kind = FigureInteractKind::ToggleSeriesVisible;
    req.fig_node_id = figId;
    req.axes_node_id = axesId;
    req.target_node_id = seriesId;
    sendInteract(figId, req);
}

void EngineFigureHost::SetFigureColormap(keel::i32 figId, keel::i32 axesId, keel::StringRef cmapName) {
    FigureInteractRequest req;
    req.kind = FigureInteractKind::SetColormap;
    req.fig_node_id = figId;
    req.axes_node_id = axesId;
    req.str_param = keel::String::from(cmapName);
    sendInteract(figId, req);
}

void EngineFigureHost::ApplyStylePatch(keel::i32 figId, keel::i32 targetAxesId, const guikit::plot::FigureStylePatch& patch) {
    if (figId > 0) {
        const bool clears_ov =
            patch.op == guikit::plot::FigurePatchOp::ResetCategory ||
            patch.op == guikit::plot::FigurePatchOp::FitAxes ||
            patch.op == guikit::plot::FigurePatchOp::SetView3D ||
            patch.op == guikit::plot::FigurePatchOp::SetAspectPreset ||
            patch.op == guikit::plot::FigurePatchOp::SetAxisLog ||
            patch.op == guikit::plot::FigurePatchOp::SetAxisReverse;
        if (clears_ov) {
            if (CachedFigureEntry* e = findOrCreateEntry(figId)) {
                e->overrides.clear();
            }
        }
    }
    FigureInteractRequest req;
    req.kind = FigureInteractKind::ApplyStylePatch;
    req.fig_node_id = figId;
    req.axes_node_id = targetAxesId;
    req.patch_op = keel::to_underlying(patch.op);
    req.patch_axis_mask = patch.axisMask;
    req.patch_u8 = patch.u8Param;
    req.flag_a = patch.boolParam;
    req.flag_b = patch.ideIsDark;
    req.patch_f64_a = patch.f64A;
    req.patch_f64_b = patch.f64B;
    req.str_param = patch.strParam.clone();
    sendInteract(figId, req);
}

void EngineFigureHost::DispatchUiEvent(const guikit::plot::UiEventPayload& ev) {
    if (m_session == nullptr || !m_session->isConnected()) return;
    WireUiWidgetEvent wire;
    wire.kind = keel::to_underlying(ev.kind);
    wire.fig_node_id = ev.figNodeId;
    wire.node_id = ev.nodeId;
    wire.dialog_id = ev.dialogId;
    wire.bool_val = ev.boolVal;
    wire.index1 = ev.index1;
    wire.row1 = ev.row1;
    wire.col1 = ev.col1;
    wire.scalar_val = ev.scalarVal;
    wire.scalar_val2 = ev.scalarVal2;
    wire.text_val = ev.textVal.clone();
    wire.json_val = ev.jsonVal.clone();
    wire.multi_indices1.reserve(ev.multiIndices1.size());
    for (keel::usize i = 0u; i < ev.multiIndices1.size(); ++i) {
        wire.multi_indices1.push_back(ev.multiIndices1[i]);
    }
    m_session->sendUiWidgetEvent(wire);
}

void EngineFigureHost::SetActiveFigure(keel::i32 figId) {
    if (m_session == nullptr || !m_session->isConnected() || figId <= 0) return;
    if (figId == m_session->currentFigureId()) return;
    FigureInteractRequest req;
    req.kind = FigureInteractKind::ActivateFigure;
    req.fig_node_id = figId;
    sendInteract(figId, req, true);
}

void EngineFigureHost::CreateFigure() {
    if (m_session == nullptr || !m_session->isConnected()) return;
    keel::discard(m_session->eval("figure;", true));
    keel::discard(m_session->requestFigureList());
}

void EngineFigureHost::ClearFigure(keel::i32 figId) {
    FigureInteractRequest req;
    req.kind = FigureInteractKind::ClearFigure;
    req.fig_node_id = figId;
    sendInteract(figId, req);
}

void EngineFigureHost::CloseFigure(keel::i32 figId) {
    if (figId > 0) {
        if (guikit::IHtmlSurfaceProvider* hp = guikit::GetDefaultHtmlSurfaceProvider()) {
            hp->ReleaseFigureSurfaces(keel::as<keel::u32>(figId));
        }
    }
    FigureInteractRequest req;
    req.kind = FigureInteractKind::CloseFigure;
    req.fig_node_id = figId;
    sendInteract(figId, req, true);
}

void EngineFigureHost::RequestAsyncHitTest(const guikit::plot::AsyncHitTestQuery& query) {
    if (m_session == nullptr || !m_session->isConnected()) return;
    if (!query.pinOnResult && m_hoverHitPending) return;

    FigureHitTestRequest req;
    req.fig_node_id = query.figNodeId;
    req.axes_node_id = query.axesNodeId;
    req.query_x = query.queryX;
    req.query_y = query.queryY;
    req.x_lo = query.xLo; req.x_hi = query.xHi;
    req.y_lo = query.yLo; req.y_hi = query.yHi;
    req.y2_lo = query.y2Lo; req.y2_hi = query.y2Hi;
    req.x_log = query.xLog; req.y_log = query.yLog; req.y2_log = query.y2Log;

    if (!query.pinOnResult) {
        m_hoverHitPending = true;
    }

    const keel::i32 target_ax = query.axesNodeId;
    const bool pin_on_res = query.pinOnResult;
    const bool append_pin = query.appendPin;
    keel::Arc<bool> alive = m_alive;
    EngineFigureHost* self = this;

    const keel::u32 rid = m_session->figureHitTest(
        req,
        [alive, self, target_ax, pin_on_res, append_pin](keel::u32, bool ok, FigureHitTestResponse hr, keel::StringRef) {
            if (!*alive) return;
            if (!pin_on_res) {
                self->m_hoverHitPending = false;
            }
            if (ok && hr.found) {
                guikit::plot::HitTestResult res;
                res.found = true;
                res.axesNodeId = target_ax;
                res.seriesNodeId = hr.series_node_id;
                res.pointIndex = hr.point_index;
                res.exactX = hr.exact_x;
                res.exactY = hr.exact_y;
                res.exactZ = hr.exact_z;
                res.exactC = hr.exact_c;
                res.hasZ = hr.has_z;
                res.hasC = hr.has_c;
                res.rightYAxis = hr.right_y_axis;
                res.pinOnResult = pin_on_res;
                res.appendPin = append_pin;
                res.seriesColor = wire_projector::toGuiColor(hr.series_color);
                res.seriesLabel = keel::move(hr.series_label);
                self->m_completedHit = keel::move(res);
                self->m_hasCompletedHit = true;
            }
        }
    );
    if (rid == 0u && !query.pinOnResult) {
        m_hoverHitPending = false;
    }
}

bool EngineFigureHost::PollAsyncHitTest(guikit::plot::HitTestResult& outResult) {
    if (!m_hasCompletedHit) return false;
    m_hasCompletedHit = false;
    outResult = keel::move(m_completedHit);
    return true;
}

bool EngineFigureHost::ExportFigureToFile(
    keel::i32 figId,
    guikit::plot::ExportFormat fmt,
    keel::StringRef filePath,
    keel::u32 widthPx,
    keel::u32 heightPx,
    guikit::plot::ExportBackgroundMode bgMode
) {
    return ExportFigureToFileAsync(figId, fmt, filePath, widthPx, heightPx, bgMode, {});
}

bool EngineFigureHost::ExportFigureToFileAsync(
    keel::i32 figId,
    guikit::plot::ExportFormat fmt,
    keel::StringRef filePath,
    keel::u32 widthPx,
    keel::u32 heightPx,
    guikit::plot::ExportBackgroundMode bgMode,
    keel::Function<void(bool ok, keel::StringRef path)> onDone
) {
    if (m_session == nullptr || !m_session->isConnected() || filePath.empty()) return false;
    if (const FigureViewResponse* cached = cachedWireFigure(figId);
        cached != nullptr && (cached->is_ui_figure || !cached->ui_nodes.empty())) {
        if (fmt == guikit::plot::ExportFormat::Png || fmt == guikit::plot::ExportFormat::Svg) {
            return false;
        }
    }
    FigureExportRequest req;
    req.fig_node_id = figId;
    req.format = mapExportFormat(fmt);
    req.width_px = widthPx;
    req.height_px = heightPx;
    req.force_paper_white = (bgMode == guikit::plot::ExportBackgroundMode::PaperWhite);
    req.file_path = keel::String::from(filePath);

    keel::Arc<bool> alive = m_alive;
    EngineFigureHost* self = this;
    keel::discard(m_session->figureExport(req, [alive, self, onDone = keel::move(onDone)](keel::u32, FigureExportResponse er) mutable {
        if (!*alive) return;
        if (er.ok) {
            self->m_statusBanner = keel::format("Exported '{}' ({}x{})", er.file_path, er.width_px, er.height_px);
        } else {
            self->m_statusBanner = keel::format("Export failed: {}", er.error_msg);
        }
        if (onDone) {
            onDone(er.ok, er.file_path.as_ref());
        }
    }));
    return true;
}

keel::String EngineFigureHost::ConsumeStatusBanner() {
    keel::String out = keel::move(m_statusBanner);
    m_statusBanner.clear();
    return out;
}

} // namespace numkit::ide
