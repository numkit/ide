#include <numkit/ide/views/panels/figure_panel.hpp>

#include <guikit/overlays/modal.hpp>
#include <keel/math.h>

namespace numkit::ide {

void FigurePanel::openFigure(keel::i32 fig_node_id) noexcept {
    m_open = true;
    m_view.openFigure(fig_node_id);
}

void FigurePanel::close() noexcept {
    m_open = false;
    m_fullscreen = false;
    m_view.clear();
}

void FigurePanel::render(
    guikit::Context& ui,
    EngineSession& session,
    PopOutCallback on_popout
) {
    if (m_open && session.isConnected() && session.figures().empty() && m_view.hasFigure()) {
        // All figures were closed via `close all`
        close();
        return;
    }

    const bool has_popup = ui.GetOpenPopupId().IsValid();
    bool pending_popout = false;
    keel::i32 popout_fig_id = -1;

    if (auto modal = guikit::Modal(ui, m_open, {
        .backdropOpacity = 0.55f,
        .closeOnBackdrop = true,
        .closeOnEscape = !has_popup
    })) {
        const guikit::Vec2 vp = ui.GetLogicalViewport();
        const keel::f32 max_w = keel::max(280.0f, vp.x - 32.0f);
        const keel::f32 max_h = keel::max(220.0f, vp.y - 32.0f);
        const keel::f32 card_w = m_fullscreen
            ? vp.x
            : keel::clamp(vp.x * 0.84f, keel::min(620.0f, max_w), max_w);
        const keel::f32 card_h = m_fullscreen
            ? vp.y
            : keel::clamp(vp.y * 0.84f, keel::min(440.0f, max_h), max_h);

        const guikit::Border card_border = m_fullscreen
            ? guikit::Border{.width = 0.0f, .radius = 0.0f}
            : guikit::Border{.width = 1.0f};

        FigureViewOptions vopts;
        vopts.show_title_bar = true;
        vopts.bind_to_window = false;
        vopts.show_fig_switcher = true;
        vopts.show_popout_button = static_cast<bool>(on_popout);
        vopts.show_fullscreen_button = true;
        vopts.show_close_button = true;
        vopts.is_fullscreen = m_fullscreen;
        vopts.width = card_w;
        vopts.height = card_h;
        vopts.border = card_border;
        vopts.on_popout = [&](keel::i32 fid) {
            pending_popout = true;
            popout_fig_id = fid;
        };
        vopts.on_toggle_fullscreen = [this]() {
            m_fullscreen = !m_fullscreen;
        };
        vopts.on_close = [&modal]() {
            modal.Close();
        };

        m_view.render(ui, session, vopts);
    }

    if (pending_popout && on_popout) {
        on_popout(popout_fig_id);
        close();
    }
}

} // namespace numkit::ide
