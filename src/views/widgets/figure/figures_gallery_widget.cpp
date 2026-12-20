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
    opts.activeBadgeText = "gcf";
    opts.emptyTitle = compact_layout
        ? keel::StringRef("No figures. Run a script to create plots.")
        : keel::StringRef("No open figures. Run plot(...) to create a figure.");
    opts.windowMetricsText = window_metrics_text;
    opts.onOpenFigure = [&](keel::i32 fid) {
        if (cb.on_open_figure) cb.on_open_figure(fid);
    };
    opts.onOpenSubplot = [&](keel::i32 fid, keel::i32 aid) {
        if (cb.on_open_subplot) cb.on_open_subplot(fid, aid);
    };
    opts.onOpenWindow = [&](keel::i32 fid) {
        if (cb.on_open_window) cb.on_open_window(fid);
    };

    m_gallery.Render(ui, m_host, opts);
}

} // namespace numkit::ide
