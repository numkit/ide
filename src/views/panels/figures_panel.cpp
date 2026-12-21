#include <numkit/ide/views/panels/figures_panel.hpp>

namespace numkit::ide {

void FiguresPanel::render(
    guikit::Context& ui,
    EngineSession& session,
    const FiguresPanelCallbacks& cb
) {
    m_gallery.render(
        ui,
        session,
        /*compact_layout=*/true,
        FiguresGalleryCallbacks{
            .on_open_figure = [&cb](keel::i32 fid) {
                if (cb.on_open_figure) cb.on_open_figure(fid);
            },
            .on_open_subplot = [&cb](keel::i32 fid, keel::i32 aid) {
                if (cb.on_open_subplot) cb.on_open_subplot(fid, aid);
            },
            .on_open_window = [&cb](keel::i32 fid) {
                if (cb.on_open_window) cb.on_open_window(fid);
            },
            .on_figure_reset = [&cb](keel::i32 fid) {
                if (cb.on_figure_reset) cb.on_figure_reset(fid);
            }
        }
    );
}

} // namespace numkit::ide
