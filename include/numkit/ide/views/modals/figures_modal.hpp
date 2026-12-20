#pragma once

#include <guikit/context.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/widgets/figure/figures_view.hpp>

namespace numkit::ide {

/// Modal (~82% viewport, expandable to fullscreen, with one-click pop-out to standalone `numkit_figures` window)
/// hosting the shared `FiguresView`.
class FiguresModal {
public:
    using PopOutCallback = keel::Function<void(keel::i32 fig_node_id, keel::i32 axes_node_id, bool overview)>;

    /// Opens the Figures modal at the root `Figures` gallery overview of all open engine figures.
    void openOverview() noexcept;

    /// Opens the Figures modal targeting `fig_node_id` (`<= 0` selects current figure) and optional `axes_node_id`.
    void openFigure(keel::i32 fig_node_id = -1, keel::i32 axes_node_id = -1) noexcept;

    /// Closes the Figures modal and resets fullscreen state.
    void close() noexcept;

    /// Renders the Figures modal overlay when open.
    void render(
        guikit::Context& ui,
        EngineSession& session,
        PopOutCallback on_popout = {},
        keel::FunctionRef<void()> on_restart_engine = {}
    );

    [[nodiscard]] bool isOpen() const noexcept { return m_open; }
    [[nodiscard]] bool isFullscreen() const noexcept { return m_fullscreen; }
    void setFullscreen(bool fullscreen) noexcept { m_fullscreen = fullscreen; }

    [[nodiscard]] FiguresView& view() noexcept { return m_view; }
    [[nodiscard]] const FiguresView& view() const noexcept { return m_view; }

private:
    FiguresView m_view{};
    bool m_open = false;
    bool m_fullscreen = false;
    bool m_inRender = false;
    bool m_pendingClear = false;
};

} // namespace numkit::ide
