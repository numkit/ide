#include <numkit/ide/views/widgets/figure/figures_view.hpp>

#include <keel/arena.h>

namespace numkit::ide {

namespace {

[[nodiscard]] guikit::plot::ExportFormat mapWireExportFormat(FigureExportFormat fmt) noexcept {
    switch (fmt) {
        case FigureExportFormat::Png: return guikit::plot::ExportFormat::Png;
        case FigureExportFormat::Svg: return guikit::plot::ExportFormat::Svg;
        case FigureExportFormat::Pdf: return guikit::plot::ExportFormat::Pdf;
        case FigureExportFormat::Eps: return guikit::plot::ExportFormat::Eps;
        default: return guikit::plot::ExportFormat::Png;
    }
}

} // namespace

bool FiguresView::navigateAddress(const EngineSession& session, keel::StringRef expr) {
    m_host.bindSession(const_cast<EngineSession*>(&session));
    return m_explorer.NavigateAddress(m_host, expr);
}

const FigureViewResponse& FiguresView::figureData() const noexcept {
    static const FigureViewResponse kEmpty{};
    if (const FigureViewResponse* wire = m_host.cachedWireFigure(m_explorer.ActiveFigureId())) {
        return *wire;
    }
    return kEmpty;
}

void FiguresView::render(
    guikit::Context& ui,
    EngineSession& session,
    const FiguresViewOptions& opts
) {
    m_host.bindSession(&session);

    guikit::plot::FiguresExplorerOptions eopts;
    eopts.showTitleBar = opts.show_title_bar;
    eopts.bindToWindow = opts.bind_to_window;
    eopts.showPopoutButton = opts.show_popout_button;
    eopts.showFullscreenButton = opts.show_fullscreen_button;
    eopts.showCloseButton = opts.show_close_button;
    eopts.allowCloseFigure = true;
    eopts.isFullscreen = opts.is_fullscreen;
    eopts.rootLabel = "Figures";
    eopts.activeBadgeText = "gcf";
    eopts.emptyTitle = "No open figures";
    eopts.disconnectedActionLabel = "Restart Engine";
    eopts.windowMetricsText = opts.window_metrics_text;
    eopts.width = opts.width;
    eopts.height = opts.height;
    eopts.border = opts.border;
    if (opts.on_popout) {
        eopts.onPopout = [&](keel::i32 fid) {
            opts.on_popout(fid);
        };
    }
    if (opts.on_popout_state) {
        eopts.onPopoutState = [&](keel::i32 fid, keel::i32 aid, bool ov) {
            opts.on_popout_state(fid, aid, ov);
        };
    }
    if (opts.on_open_figure_in_window) {
        eopts.onOpenFigureInWindow = [&](keel::i32 fid) {
            opts.on_open_figure_in_window(fid);
        };
    }
    if (opts.on_toggle_fullscreen) {
        eopts.onToggleFullscreen = [&]() {
            opts.on_toggle_fullscreen();
        };
    }
    if (opts.on_close) {
        eopts.onClose = [&]() {
            opts.on_close();
        };
    }
    eopts.onDisconnectedAction = opts.on_restart_engine;

    m_explorer.Render(ui, m_host, eopts);
}

void FiguresView::exportToFile(
    EngineSession& session,
    FigureExportFormat fmt,
    keel::StringRef file_path,
    keel::u32 width_px,
    keel::u32 height_px
) {
    m_host.bindSession(&session);
    const keel::i32 focused_ax = m_explorer.FocusedAxesId();
    if (!m_explorer.IsOverview() && focused_ax >= 0 && (fmt == FigureExportFormat::Png || fmt == FigureExportFormat::Svg)) {
        if (const FigureViewResponse* wire = m_host.cachedWireFigure(m_explorer.ActiveFigureId())) {
            if (wire->axes.size() > 1u) {
                keel::Arena arena(512u * 1024u);
                const guikit::plot::FigureSceneView scene = EngineFigureHost::projectWireFigure(*wire, arena);
                keel::discard(m_explorer.Canvas().ExportToFile(
                    scene,
                    mapWireExportFormat(fmt),
                    file_path,
                    &m_host,
                    width_px,
                    height_px,
                    focused_ax
                ));
                return;
            }
        }
    }
    keel::discard(m_host.ExportFigureToFile(
        m_explorer.ActiveFigureId(),
        mapWireExportFormat(fmt),
        file_path,
        width_px,
        height_px
    ));
}

void FiguresView::renderPreview(
    guikit::ICanvas& canvas,
    guikit::Rect bounds,
    const FigureViewResponse& fig_data
) {
    if (bounds.w < 4.0f || bounds.h < 4.0f) return;
    keel::Arena arena(256u * 1024u);
    const guikit::plot::FigureSceneView scene = EngineFigureHost::projectWireFigure(fig_data, arena);
    guikit::plot::FigurePainter::PaintPreview(canvas, bounds, scene);
}

} // namespace numkit::ide
