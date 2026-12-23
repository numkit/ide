#include <numkit/ide/views/modals/figures_modal.hpp>

#include <numkit/ide/views/modals/modal_surface_host.hpp>

namespace numkit::ide {

void FiguresModal::openOverview() noexcept {
    if (m_pendingClear) {
        m_pendingClear = false;
        m_view.closeSession();
    }
    m_open = true;
    m_view.openOverview();
}

void FiguresModal::openFigure(keel::i32 fig_node_id, keel::i32 axes_node_id) noexcept {
    if (m_pendingClear) {
        m_pendingClear = false;
        m_view.closeSession();
    }
    m_open = true;
    m_view.openFigure(fig_node_id, axes_node_id);
}

void FiguresModal::close() noexcept {
    m_open = false;
    m_fullscreen = false;
    if (m_inRender) {
        m_pendingClear = true;
    } else {
        m_pendingClear = false;
        m_view.closeSession();
    }
}

void FiguresModal::render(
    guikit::Context& ui,
    EngineSession& session,
    PopOutCallback on_popout,
    keel::FunctionRef<void()> on_restart_engine
) {
    if (!m_open && m_pendingClear) {
        m_pendingClear = false;
        m_view.closeSession();
    }
    m_inRender = true;
    const bool subplot_focused = m_open && m_view.isSubplotFocused();
    const ModalSurfaceFrame frame = prepareModalSurfaceFrame(ui, m_open, m_fullscreen, /*modal_busy=*/false, subplot_focused);

    const bool was_open = m_open;
    bool pending_popout = false;
    keel::i32 popout_fig_id = -1;
    keel::i32 popout_axes_id = -1;
    bool popout_overview = false;
    bool pending_open_card_window = false;
    keel::i32 open_card_fig_id = -1;

    if (auto modal = guikit::Modal(ui, m_open, frame.modal_opts)) {
        FiguresViewOptions vopts;
        vopts.show_title_bar = true;
        vopts.bind_to_window = false;
        vopts.show_fig_switcher = true;
        vopts.show_popout_button = on_popout ? true : false;
        vopts.show_fullscreen_button = true;
        vopts.show_close_button = true;
        vopts.is_fullscreen = m_fullscreen;
        vopts.width = frame.width;
        vopts.height = frame.height;
        vopts.border = frame.border;
        vopts.on_popout_state = [&](keel::i32 fid, keel::i32 aid, bool ov) {
            pending_popout = true;
            popout_fig_id = fid;
            popout_axes_id = aid;
            popout_overview = ov;
        };
        if (on_popout) {
            vopts.on_open_figure_in_window = [&](keel::i32 fid) {
                if (fid > 0) {
                    pending_open_card_window = true;
                    open_card_fig_id = fid;
                }
            };
        }
        vopts.on_toggle_fullscreen = [this]() {
            m_fullscreen = !m_fullscreen;
        };
        vopts.on_close = [&modal]() {
            modal.Close();
        };
        vopts.on_restart_engine = on_restart_engine;

        m_view.render(ui, session, vopts);
    }
    finalizeModalSurfaceFrame(ui, frame);

    if (pending_open_card_window && on_popout && open_card_fig_id > 0) {
        on_popout(open_card_fig_id, -1, false);
    }
    if (pending_popout && on_popout) {
        on_popout(popout_fig_id, popout_axes_id, popout_overview);
        close();
    } else if (was_open && !m_open) {
        close();
    }
    m_inRender = false;
}

} // namespace numkit::ide
