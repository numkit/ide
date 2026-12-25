#include <numkit/ide/views/widgets/figure/figures_gallery_widget.hpp>

namespace numkit::ide {

void FiguresGalleryWidget::render(
    guikit::Context& ui,
    EngineSession& session,
    bool compact_layout,
    const FiguresGalleryCallbacks& cb,
    keel::StringRef window_metrics_text
) {
    m_host.bindSession(&session);

    guikit::plot::FiguresGalleryOptions opts;
    opts.compactLayout = compact_layout;
    opts.showStatusBar = !compact_layout;
    opts.allowCloseFigure = true;
    opts.activeBadgeText = "gcf";
    opts.emptyTitle = "No open figures";
    opts.windowMetricsText = window_metrics_text;
    if (cb.on_open_figure) {
        opts.onOpenFigure = [&](keel::i32 fid) { cb.on_open_figure(fid); };
    }
    if (cb.on_open_subplot) {
        opts.onOpenSubplot = [&](keel::i32 fid, keel::i32 aid) { cb.on_open_subplot(fid, aid); };
    }
    if (cb.on_open_window) {
        opts.onOpenWindow = [&](keel::i32 fid) { cb.on_open_window(fid); };
    }
    if (cb.on_figure_reset) {
        opts.onFigureReset = [&](keel::i32 fid) { cb.on_figure_reset(fid); };
    }

    m_gallery.Render(ui, m_host, opts);
}

} // namespace numkit::ide
