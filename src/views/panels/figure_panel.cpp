#include <numkit/ide/views/panels/figure_panel.hpp>

#include <guikit/overlays/modal.hpp>
#include <keel/math.h>

namespace numkit::ide {

void FigurePanel::openOverview() noexcept {
    m_open = true;
    m_view.openOverview();
}

void FigurePanel::openFigure(keel::i32 fig_node_id, keel::i32 axes_node_id) noexcept {
    m_open = true;
    m_view.openFigure(fig_node_id, axes_node_id);
}

void FigurePanel::close() noexcept {
    m_open = false;
    m_fullscreen = false;
    m_view.clear();
}

void FigurePanel::render(
    guikit::Context& ui,
    EngineSession& session,
    PopOutCallback on_popout,
    keel::FunctionRef<void()> on_restart_engine
) {
    const bool has_popup = ui.GetOpenPopupId().IsValid();
    const bool editing_text = m_open && ui.WantsTextInput();
    const bool subplot_focused = m_open && m_view.isSubplotFocused();
    if (editing_text && !has_popup && ui.ConsumeKey(guikit::Key::Escape)) {
        ui.ClearFocus();
    }

    const bool was_open = m_open;
    bool pending_popout = false;
    keel::i32 popout_fig_id = -1;
    keel::i32 popout_axes_id = -1;
    bool popout_overview = false;
    bool pending_open_card_window = false;
    keel::i32 open_card_fig_id = -1;

    if (auto modal = guikit::Modal(ui, m_open, {
        .backdropOpacity = 0.55f,
        .closeOnBackdrop = true,
        .closeOnEscape = !editing_text && !has_popup && !subplot_focused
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

    if (pending_open_card_window && on_popout && open_card_fig_id > 0) {
        on_popout(open_card_fig_id, -1, false);
    }
    if (pending_popout && on_popout) {
        on_popout(popout_fig_id, popout_axes_id, popout_overview);
        close();
    } else if (was_open && !m_open) {
        close();
    }
}

} // namespace numkit::ide
