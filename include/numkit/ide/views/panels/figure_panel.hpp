#pragma once

#include <guikit/context.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/widgets/figure/figure_view.hpp>

namespace numkit::ide {

/// Modal (~82% viewport, expandable to fullscreen, with one-click pop-out to standalone `numkit_figure` window)
/// hosting the shared `FigureView`.
class FigurePanel {
public:
    using PopOutCallback = keel::Function<void(keel::i32 fig_node_id, keel::i32 axes_node_id, bool overview)>;

    /// Opens the Figure modal at the root `Figures` gallery overview of all open engine figures.
    void openOverview() noexcept;

    /// Opens the Figure modal targeting `fig_node_id` (`<= 0` selects current figure) and optional `axes_node_id`.
    void openFigure(keel::i32 fig_node_id = -1, keel::i32 axes_node_id = -1) noexcept;

    /// Closes the Figure modal and resets fullscreen state.
    void close() noexcept;

    /// Renders the Figure modal overlay when open.
    void render(
        guikit::Context& ui,
        EngineSession& session,
        PopOutCallback on_popout = {},
        keel::FunctionRef<void()> on_restart_engine = {}
    );

    [[nodiscard]] bool isOpen() const noexcept { return m_open; }
    [[nodiscard]] bool isFullscreen() const noexcept { return m_fullscreen; }
    void setFullscreen(bool fullscreen) noexcept { m_fullscreen = fullscreen; }

    [[nodiscard]] FigureView& view() noexcept { return m_view; }
    [[nodiscard]] const FigureView& view() const noexcept { return m_view; }

private:
    FigureView m_view{};
    bool m_open = false;
    bool m_fullscreen = false;
};

} // namespace numkit::ide
