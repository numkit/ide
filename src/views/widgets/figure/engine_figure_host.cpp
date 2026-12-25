#include <numkit/ide/views/widgets/figure/engine_figure_host.hpp>

#include <keel/format.h>

namespace numkit::ide {

namespace {

[[nodiscard]] constexpr guikit::Color toGuiColor(WireRgb c, keel::u8 a = 255u) noexcept {
    return guikit::Color(c.r, c.g, c.b, a);
}

[[nodiscard]] constexpr guikit::plot::ChartKind mapChartKind(WireChartKind k) noexcept {
    return keel::from_underlying<guikit::plot::ChartKind>(keel::to_underlying(k));
}

[[nodiscard]] constexpr guikit::plot::LineStyle mapLineStyle(WireLineStyle s) noexcept {
    return keel::from_underlying<guikit::plot::LineStyle>(keel::to_underlying(s));
}

[[nodiscard]] constexpr guikit::plot::ColorMode mapColorMode(WireColorMode m) noexcept {
    return keel::from_underlying<guikit::plot::ColorMode>(keel::to_underlying(m));
}

[[nodiscard]] constexpr FigureExportFormat mapExportFormat(guikit::plot::ExportFormat fmt) noexcept {
    switch (fmt) {
        case guikit::plot::ExportFormat::Png: return FigureExportFormat::Png;
        case guikit::plot::ExportFormat::Svg: return FigureExportFormat::Svg;
        case guikit::plot::ExportFormat::Pdf: return FigureExportFormat::Pdf;
        case guikit::plot::ExportFormat::Eps: return FigureExportFormat::Eps;
    }
    return FigureExportFormat::Png;
}

[[nodiscard]] keel::ArrayRef<keel::StringRef> projectStringRefs(
    keel::ArrayRef<keel::String> src,
    keel::Arena& arena
) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<keel::StringRef>(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) {
        dst[i] = src[i].as_ref();
    }
    return keel::ArrayRef<keel::StringRef>(dst.data(), dst.size());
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
    guikit::plot::FigureSceneView out;
    out.ok = wire.ok;
    out.errorMsg = wire.error_msg.as_ref();
    out.figNodeId = wire.fig_node_id;
    out.figNumber = wire.fig_number;
    out.currentAxesId = wire.current_axes_id;
    out.sceneGeneration = wire.scene_generation;
    out.figWidth = wire.fig_width;
    out.figHeight = wire.fig_height;
    out.bgColor = toGuiColor(wire.bg_color);
    out.name = wire.name.as_ref();
    out.displayTitle = wire.display_title.as_ref();
    out.superTitle = wire.super_title.as_ref();
    out.superTitleFontSize = wire.super_title_font_size;
    out.superTitleBold = wire.super_title_bold;
    out.superTitleVisible = wire.super_title_visible;
    out.canvasTheme = keel::from_underlying<guikit::plot::FigureCanvasTheme>(wire.canvas_theme);
    out.seriesPalette = keel::from_underlying<guikit::plot::SeriesPalette>(wire.series_palette);
    out.hasCustomSeriesPalette = wire.has_custom_series_palette;

    if (!wire.axes.empty()) {
        auto axOut = arena.alloc_slice<guikit::plot::AxesSceneView>(wire.axes.size());
        for (keel::usize i = 0u; i < wire.axes.size(); ++i) {
            const WireAxesData& wa = wire.axes[i];
            guikit::plot::AxesSceneView ax;
            ax.nodeId = wa.node_id;
            ax.isHeatmap = wa.is_heatmap;
            ax.polar = wa.polar;
            ax.is3D = wa.is_3d;
            ax.has3DContent = wa.has_3d_content;
            ax.visible = wa.visible;
            ax.boxOn = wa.box_on;
            ax.xGrid = wa.x_grid;
            ax.yGrid = wa.y_grid;
            ax.zGrid = wa.z_grid;
            ax.gridMinor = wa.grid_minor;
            ax.xMinorGrid = wa.x_minor_grid;
            ax.yMinorGrid = wa.y_minor_grid;
            ax.zMinorGrid = wa.z_minor_grid;
            ax.gridLineStyle = mapLineStyle(wa.grid_line_style);
            ax.minorGridLineStyle = mapLineStyle(wa.minor_grid_line_style);
            ax.gridAlpha = wa.grid_alpha;
            ax.aspectPreset = keel::from_underlying<guikit::plot::AxesAspectPreset>(wa.aspect_preset);
            ax.tightLimits = wa.tight_limits;
            ax.titleVisible = wa.title_visible;
            ax.xLabelVisible = wa.xlabel_visible;
            ax.yLabelVisible = wa.ylabel_visible;
            ax.y2LabelVisible = wa.y2label_visible;
            ax.zLabelVisible = wa.zlabel_visible;
            ax.colormapReversed = wa.colormap_reversed;
            ax.climAuto = wa.clim_auto;
            ax.xLog = wa.x_log;
            ax.yLog = wa.y_log;
            ax.y2Log = wa.y2_log;
            ax.zLog = wa.z_log;
            ax.xReverse = wa.x_reverse;
            ax.yReverse = wa.y_reverse;
            ax.zReverse = wa.z_reverse;
            ax.yyEnabled = wa.yy_enabled;
            ax.hasYLeftColor = wa.has_y_left_color;
            ax.hasYRightColor = wa.has_y_right_color;
            ax.hasDataAspect = wa.has_data_aspect;
            ax.hasPba = wa.has_pba;
            ax.thetaClockwise = wa.theta_clockwise;
            ax.colorbarVisible = wa.colorbar_visible;
            ax.legendVisible = wa.legend_visible;
            ax.legendBoxOn = wa.legend_box_on;
            ax.fontBold = wa.font_bold;
            ax.fontItalic = wa.font_italic;
            ax.cellLabelVisible = wa.cell_label_visible;
            ax.linkX = wa.link_x;
            ax.linkY = wa.link_y;
            ax.linkGroupId = wa.link_group_id;

            // Worker already resolved exact MATLAB limits
            ax.hasExplicitXLim = true;
            ax.hasExplicitYLim = true;
            ax.hasExplicitY2Lim = true;
            ax.hasExplicitZLim = true;
            ax.hasExplicitRLim = true;
            ax.hasExplicitCLim = true;

            ax.posLeft = wa.pos_left;
            ax.posBottom = wa.pos_bottom;
            ax.posWidth = wa.pos_width;
            ax.posHeight = wa.pos_height;
            ax.posIsOuterSlot = wa.pos_is_outer_slot;
            ax.xLo = wa.x_lo; ax.xHi = wa.x_hi;
            ax.yLo = wa.y_lo; ax.yHi = wa.y_hi;
            ax.y2Lo = wa.y2_lo; ax.y2Hi = wa.y2_hi;
            ax.zLo = wa.z_lo; ax.zHi = wa.z_hi;
            ax.rLo = wa.r_lo; ax.rHi = wa.r_hi;
            ax.cLo = wa.c_lo; ax.cHi = wa.c_hi;
            ax.autoXLo = wa.auto_x_lo; ax.autoXHi = wa.auto_x_hi;
            ax.autoYLo = wa.auto_y_lo; ax.autoYHi = wa.auto_y_hi;
            ax.autoY2Lo = wa.auto_y2_lo; ax.autoY2Hi = wa.auto_y2_hi;
            ax.autoZLo = wa.auto_z_lo; ax.autoZHi = wa.auto_z_hi;
            ax.autoRLo = wa.auto_r_lo; ax.autoRHi = wa.auto_r_hi;
            ax.darX = wa.dar_x; ax.darY = wa.dar_y; ax.darZ = wa.dar_z;
            ax.pbaX = wa.pba_x; ax.pbaY = wa.pba_y; ax.pbaZ = wa.pba_z;
            ax.viewAz = wa.view_az;
            ax.viewEl = wa.view_el;
            ax.rAxisDeg = wa.r_axis_deg;
            ax.yLeftColor = toGuiColor(wa.y_left_color);
            ax.yRightColor = toGuiColor(wa.y_right_color);
            ax.fontSize = wa.font_size;
            ax.lineWidth = wa.line_width;
            ax.xTickRot = wa.x_tick_rot;
            ax.yTickRot = wa.y_tick_rot;

            ax.title = wa.title.as_ref();
            ax.subtitle = wa.subtitle.as_ref();
            ax.xLabel = wa.xlabel.as_ref();
            ax.yLabel = wa.ylabel.as_ref();
            ax.yLabel2 = wa.ylabel2.as_ref();
            ax.zLabel = wa.zlabel.as_ref();
            ax.thetaZeroLoc = wa.theta_zero_loc.as_ref();
            ax.colormapName = wa.colormap_name.as_ref();
            ax.colorbarLocation = wa.colorbar_location.as_ref();
            ax.colorbarLabel = wa.colorbar_label.as_ref();
            ax.legendLocation = wa.legend_location.as_ref();

            ax.xTicks = wa.x_ticks.as_ref();
            ax.yTicks = wa.y_ticks.as_ref();
            ax.zTicks = wa.z_ticks.as_ref();
            ax.rTicks = wa.r_ticks.as_ref();
            ax.thetaTicks = wa.theta_ticks.as_ref();
            ax.xTickLabels = projectStringRefs(wa.x_tick_labels.as_ref(), arena);
            ax.yTickLabels = projectStringRefs(wa.y_tick_labels.as_ref(), arena);
            ax.zTickLabels = projectStringRefs(wa.z_tick_labels.as_ref(), arena);
            ax.thetaTickLabels = projectStringRefs(wa.theta_tick_labels.as_ref(), arena);

            if (!wa.colormap_lut.empty()) {
                auto lut = arena.alloc_slice<guikit::Color>(wa.colormap_lut.size());
                for (keel::usize k = 0u; k < wa.colormap_lut.size(); ++k) {
                    lut[k] = toGuiColor(wa.colormap_lut[k]);
                }
                ax.colormapLut = keel::ArrayRef<guikit::Color>(lut.data(), lut.size());
            }

            if (!wa.legend_entries.empty()) {
                auto leg = arena.alloc_slice<guikit::plot::LegendEntryView>(wa.legend_entries.size());
                for (keel::usize k = 0u; k < wa.legend_entries.size(); ++k) {
                    const WireLegendEntry& wl = wa.legend_entries[k];
                    guikit::plot::LegendEntryView le;
                    le.seriesNodeId = wl.series_node_id;
                    le.seriesVisible = wl.series_visible;
                    le.isPatch = wl.is_patch;
                    le.color = toGuiColor(wl.color);
                    le.faceColor = toGuiColor(wl.face_color);
                    le.faceMode = mapColorMode(wl.face_mode);
                    le.lineStyle = mapLineStyle(wl.line_style);
                    le.lineWidth = wl.line_width;
                    le.marker = wl.marker.as_ref();
                    le.label = wl.label.as_ref();
                    leg[k] = le;
                }
                ax.legendEntries = keel::ArrayRef<guikit::plot::LegendEntryView>(leg.data(), leg.size());
            }

            if (!wa.series.empty()) {
                auto ser = arena.alloc_slice<guikit::plot::SeriesSceneView>(wa.series.size());
                for (keel::usize j = 0u; j < wa.series.size(); ++j) {
                    const WireSeriesData& ws = wa.series[j];
                    guikit::plot::SeriesSceneView s;
                    s.nodeId = ws.node_id;
                    s.seriesIndex = ws.series_index;
                    s.kind = mapChartKind(ws.kind);
                    s.visible = ws.visible;
                    s.handleVisible = ws.handle_visible;
                    s.rightYAxis = ws.right_y_axis;
                    s.is3D = ws.is_3d;
                    s.isPreDecimated = ws.decimated;
                    s.contourFilled = ws.contour_filled;
                    s.contourAtZMin = ws.contour_at_zmin;
                    s.barStacked = ws.bar_stacked;
                    s.barHorizontal = ws.bar_horizontal;
                    s.quiverAutoscale = ws.quiver_autoscale;
                    s.fontBold = ws.font_bold;
                    s.fontItalic = ws.font_italic;
                    s.textClip = ws.text_clip;
                    s.textBox = ws.text_box;
                    s.halign = ws.halign;
                    s.valign = ws.valign;
                    s.cdataCols = ws.cdata_cols;
                    s.rawPointCount = ws.raw_point_count;
                    s.gridRows = ws.grid_rows;
                    s.gridCols = ws.grid_cols;
                    s.imageRows = ws.image_rows;
                    s.imageCols = ws.image_cols;
                    s.label = ws.label.as_ref();
                    s.marker = ws.marker.as_ref();

                    // Zero-copy views directly into wire response buffers
                    s.x = ws.x.as_ref();
                    s.y = ws.y.as_ref();
                    s.z = ws.z.as_ref();
                    s.aux1 = ws.aux1.as_ref();
                    s.aux2 = ws.aux2.as_ref();
                    s.sizes = ws.sizes.as_ref();
                    s.cdata = ws.cdata.as_ref();
                    s.imagePixels = ws.image_pixels.as_ref();

                    if (!ws.boxes.empty()) {
                        auto boxes = arena.alloc_slice<guikit::plot::BoxSummaryView>(ws.boxes.size());
                        for (keel::usize b = 0u; b < ws.boxes.size(); ++b) {
                            const WireBoxSummary& wb = ws.boxes[b];
                            boxes[b] = guikit::plot::BoxSummaryView{
                                wb.x_pos, wb.box_width, wb.q1, wb.median, wb.q3,
                                wb.whisker_lo, wb.whisker_hi, wb.outliers.as_ref()
                            };
                        }
                        s.boxes = keel::ArrayRef<guikit::plot::BoxSummaryView>(boxes.data(), boxes.size());
                    }

                    s.color = toGuiColor(ws.color);
                    s.faceColor = toGuiColor(ws.face_color);
                    s.edgeColor = toGuiColor(ws.edge_color);
                    s.markerFaceColor = toGuiColor(ws.marker_face_color);
                    s.markerEdgeColor = toGuiColor(ws.marker_edge_color);
                    s.faceMode = mapColorMode(ws.face_mode);
                    s.edgeMode = mapColorMode(ws.edge_mode);
                    s.markerFaceMode = mapColorMode(ws.marker_face_mode);
                    s.markerEdgeMode = mapColorMode(ws.marker_edge_mode);
                    s.lineStyle = mapLineStyle(ws.line_style);
                    s.lineWidth = ws.line_width;
                    s.markerSize = ws.marker_size;
                    s.faceAlpha = ws.face_alpha;
                    s.barWidth = ws.bar_width;
                    s.baseValue = ws.base_value;
                    s.quiverScale = ws.quiver_scale;
                    s.cMin = ws.c_min;
                    s.cMax = ws.c_max;
                    s.fontSize = ws.font_size;
                    s.textRotation = ws.text_rotation;
                    s.textMargin = ws.text_margin;
                    ser[j] = s;
                }
                ax.series = keel::ArrayRef<guikit::plot::SeriesSceneView>(ser.data(), ser.size());
            }
            axOut[i] = ax;
        }
        out.axes = keel::ArrayRef<guikit::plot::AxesSceneView>(axOut.data(), axOut.size());
    }

    if (!wire.annotations.empty()) {
        auto ann = arena.alloc_slice<guikit::plot::AnnotationSceneView>(wire.annotations.size());
        for (keel::usize i = 0u; i < wire.annotations.size(); ++i) {
            const WireAnnotationData& wn = wire.annotations[i];
            ann[i] = guikit::plot::AnnotationSceneView{
                wn.node_id, wn.shape_type.as_ref(), wn.x1, wn.y1, wn.x2, wn.y2,
                wn.text.as_ref(), toGuiColor(wn.color), toGuiColor(wn.face_color),
                wn.has_face_color, wn.has_edge, wn.halign, wn.valign,
                wn.font_size, wn.font_bold, wn.font_italic
            };
        }
        out.annotations = keel::ArrayRef<guikit::plot::AnnotationSceneView>(ann.data(), ann.size());
    }

    return out;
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
    return (m_session != nullptr) ? m_session->figureSceneGeneration() : 0u;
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
                res.seriesColor = toGuiColor(hr.series_color);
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
