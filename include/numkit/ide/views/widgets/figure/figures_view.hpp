#pragma once

#include <guikit/context.hpp>
#include <guikit/core/geometry.hpp>
#include <guikit/core/id.hpp>
#include <guikit/core/sizing.hpp>
#include <guikit/plot.hpp>
#include <guikit/style/state_color.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/figure/engine_figure_host.hpp>

namespace numkit::ide {

using FigureTool = guikit::plot::PlotTool;

/// Host-supplied chrome and action callbacks for `FiguresView` (shared between `FiguresModal` & `numkit_figures`).
struct FiguresViewOptions {
    bool show_title_bar = true;
    bool bind_to_window = false;
    bool show_fig_switcher = true;
    bool show_popout_button = false;
    bool show_fullscreen_button = false;
    bool show_close_button = false;
    bool is_fullscreen = false;
    keel::StringRef window_metrics_text{};
    guikit::AxisSize width{guikit::SizeMode::Stretch};
    guikit::AxisSize height{guikit::SizeMode::Stretch};
    guikit::Border border{.width = 0.0f, .radius = 0.0f};
    keel::Function<void(keel::i32 fig_node_id)> on_popout{};
    keel::Function<void(keel::i32 fig_node_id, keel::i32 axes_node_id, bool overview)> on_popout_state{};
    keel::Function<void(keel::i32 fig_node_id)> on_open_figure_in_window{};
    keel::Function<void()> on_toggle_fullscreen{};
    keel::Function<void()> on_close{};
    keel::FunctionRef<void()> on_restart_engine{};
};

/// Thin `numkit::ide` wrapper binding `EngineFigureHost` to `guikit::plot::FiguresExplorer`.
class FiguresView {
public:
    FiguresView() = default;
    ~FiguresView() noexcept = default;

    FiguresView(const FiguresView&) = delete;
    FiguresView& operator=(const FiguresView&) = delete;

    void openOverview() noexcept { m_explorer.OpenOverview(); }
    void openFigure(keel::i32 fig_node_id = -1, keel::i32 focused_axes_id = -1) noexcept {
        m_explorer.OpenFigure(fig_node_id, focused_axes_id);
    }
    void focusSubplot(keel::i32 axes_node_id) noexcept { m_explorer.FocusSubplot(axes_node_id); }
    void clearFocusedSubplot() noexcept { m_explorer.ClearFocusedSubplot(); }
    bool navigateAddress(const EngineSession& session, keel::StringRef expr);
    void goBack() noexcept { m_explorer.GoBack(); }
    void goForward() noexcept { m_explorer.GoForward(); }
    void notifyFigureReset(keel::i32 fig_node_id = -1) noexcept {
        m_explorer.NotifyFigureReset(fig_node_id);
        m_host.clearViewportOverrides(fig_node_id);
    }
    void closeSession() noexcept {
        m_explorer.ResetNavigationSession();
        m_host.clearTransientState();
    }
    void clear() noexcept {
        m_explorer.Clear();
        m_host.clearCache();
    }

    void render(
        guikit::Context& ui,
        EngineSession& session,
        const FiguresViewOptions& opts = {}
    );

    [[nodiscard]] bool isOverview() const noexcept { return m_explorer.IsOverview(); }
    [[nodiscard]] bool hasFigure() const noexcept {
        return !m_explorer.IsOverview() && m_host.cachedWireFigure(m_explorer.ActiveFigureId()) != nullptr;
    }
    [[nodiscard]] keel::i32 activeFigureId() const noexcept { return m_explorer.ActiveFigureId(); }
    [[nodiscard]] keel::i32 activeAxesId() const noexcept { return m_explorer.ActiveAxesId(); }
    [[nodiscard]] keel::i32 hoveredSubplotId() const noexcept { return m_explorer.Canvas().HoveredSubplotId(); }
    [[nodiscard]] keel::i32 focusedAxesId() const noexcept { return m_explorer.FocusedAxesId(); }
    [[nodiscard]] bool isSubplotFocused() const noexcept { return m_explorer.IsSubplotFocused(); }
    [[nodiscard]] FigureTool activeTool() const noexcept { return m_explorer.ActiveTool(); }
    void setActiveTool(FigureTool tool) noexcept { m_explorer.SetActiveTool(tool); }

    [[nodiscard]] guikit::plot::FiguresGallery& gallery() noexcept { return m_explorer.Gallery(); }
    [[nodiscard]] const guikit::plot::FiguresGallery& gallery() const noexcept { return m_explorer.Gallery(); }
    [[nodiscard]] bool canGoBack() const noexcept { return m_explorer.CanGoBack(); }
    [[nodiscard]] bool canGoForward() const noexcept { return m_explorer.CanGoForward(); }

    [[nodiscard]] const FigureViewResponse& figureData() const noexcept;
    [[nodiscard]] keel::ArrayRef<guikit::plot::AxesInteractiveState> interactiveStates() noexcept {
        return m_explorer.Canvas().InteractiveStates();
    }
    [[nodiscard]] keel::ArrayRef<guikit::plot::AxesInteractiveState> interactiveStates() const noexcept {
        return m_explorer.Canvas().InteractiveStates();
    }
    [[nodiscard]] keel::ArrayRef<guikit::plot::ResolvedAxesBox> layoutBoxes() const noexcept {
        return m_explorer.Canvas().LayoutBoxes();
    }
    [[nodiscard]] keel::ArrayRef<guikit::plot::PlotDataTip> pinnedDataTips() const noexcept {
        return m_explorer.Canvas().PinnedDataTips();
    }
    [[nodiscard]] guikit::Id canvasWidgetId() const noexcept { return m_explorer.Canvas().CanvasWidgetId(); }

    [[nodiscard]] keel::String buildWindowTitle() const {
        return m_explorer.BuildWindowTitle("NumKit Figures");
    }

    void exportToFile(
        EngineSession& session,
        FigureExportFormat fmt,
        keel::StringRef file_path,
        keel::u32 width_px = 1400u,
        keel::u32 height_px = 980u
    );

    static void renderPreview(
        guikit::ICanvas& canvas,
        guikit::Rect bounds,
        const FigureViewResponse& fig_data
    );

private:
    EngineFigureHost m_host{};
    guikit::plot::FiguresExplorer m_explorer{};
};

} // namespace numkit::ide
