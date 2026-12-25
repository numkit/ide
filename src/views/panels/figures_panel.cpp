#include <numkit/ide/views/panels/figures_panel.hpp>

namespace numkit::ide {

void FiguresPanel::render(
    guikit::Context& ui,
    EngineSession& session,
    const FiguresPanelCallbacks& cb
) {
    FiguresGalleryCallbacks gcb{};
    if (cb.on_open_figure) {
        gcb.on_open_figure = [&cb](keel::i32 fid) { cb.on_open_figure(fid); };
    }
    if (cb.on_open_subplot) {
        gcb.on_open_subplot = [&cb](keel::i32 fid, keel::i32 aid) { cb.on_open_subplot(fid, aid); };
    }
    if (cb.on_open_window) {
        gcb.on_open_window = [&cb](keel::i32 fid) { cb.on_open_window(fid); };
    }
    if (cb.on_figure_reset) {
        gcb.on_figure_reset = [&cb](keel::i32 fid) { cb.on_figure_reset(fid); };
    }
    m_gallery.render(ui, session, /*compact_layout=*/true, gcb);
}

} // namespace numkit::ide
