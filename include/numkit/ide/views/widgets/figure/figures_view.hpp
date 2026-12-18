#pragma once

#include <guikit/context.hpp>
#include <guikit/core/geometry.hpp>
#include <guikit/core/id.hpp>
#include <guikit/core/sizing.hpp>
#include <guikit/style/state_color.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/figure/figure_types.hpp>
#include <numkit/ide/views/widgets/figure/figures_gallery_widget.hpp>

namespace numkit::ide {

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

/// Shared interactive MATLAB Figures surface (zero host coupling: runs inside both `FiguresModal` and `numkit_figures`).
class FiguresView {
public:
    FiguresView() = default;
    ~FiguresView() noexcept {
        if (m_alive) {
            *m_alive = false;
        }
    }

    FiguresView(const FiguresView&) = delete;
    FiguresView& operator=(const FiguresView&) = delete;

    /// Navigates to the root `Figures` gallery overview of all open engine figures.
    void openOverview() noexcept;

    /// Targets a specific figure (`fig_node_id <= 0` selects the engine's current figure) and optional subplot (`focused_axes_id >= 0`).
    void openFigure(keel::i32 fig_node_id = -1, keel::i32 focused_axes_id = -1) noexcept;

    /// Focuses a single subplot inside a multi-subplot figure across 100% of the canvas.
    void focusSubplot(keel::i32 axes_node_id) noexcept;

    /// Exits single-subplot focus back to the full multi-subplot figure layout.
    void clearFocusedSubplot() noexcept;

    /// Programmatically evaluates an `AddressBar` text query (`"Figures"`, `"1"`, `"1/2"`, `"Figure 1 > Subplot 2"`, etc.).
    bool navigateAddress(const EngineSession& session, keel::StringRef expr);

    /// Steps backward / forward in the hierarchical Figure navigation history (`Figures` / `Figure N` / `Subplot K`).
    void goBack() noexcept;
    void goForward() noexcept;

    /// Clears all cached figure state.
    void clear() noexcept;

    /// Renders the complete Figure window/card: CSD HeaderBar, AddressBar navigation row, FigureToolbar/Gallery, CanvasWidget, and StatusBar.
    void render(
        guikit::Context& ui,
        EngineSession& session,
        const FiguresViewOptions& opts = {}
    );

    [[nodiscard]] bool isOverview() const noexcept { return m_overviewActive; }
    [[nodiscard]] bool hasFigure() const noexcept { return !m_overviewActive && m_hasData && m_figData.ok; }
    [[nodiscard]] keel::i32 activeFigureId() const noexcept { return m_targetFigId; }
    [[nodiscard]] keel::i32 activeAxesId() const noexcept { return m_activeAxesId; }
    [[nodiscard]] keel::i32 focusedAxesId() const noexcept { return m_focusedAxesId; }
    [[nodiscard]] bool isSubplotFocused() const noexcept {
        return !m_overviewActive && m_focusedAxesId >= 0 && m_hasData && m_figData.axes.size() > 1u;
    }
    [[nodiscard]] FigureTool activeTool() const noexcept { return m_tool; }
    void setActiveTool(FigureTool tool) noexcept { m_tool = tool; }

    [[nodiscard]] FiguresGalleryWidget& gallery() noexcept { return m_gallery; }
    [[nodiscard]] const FiguresGalleryWidget& gallery() const noexcept { return m_gallery; }
    [[nodiscard]] bool canGoBack() const noexcept { return m_navIndex > 0u && !m_navStack.empty(); }
    [[nodiscard]] bool canGoForward() const noexcept { return !m_navStack.empty() && (m_navIndex + 1u < m_navStack.size()); }

    [[nodiscard]] const FigureViewResponse& figureData() const noexcept { return m_figData; }
    [[nodiscard]] keel::ArrayRef<AxesInteractiveState> interactiveStates() noexcept { return m_axesStates; }
    [[nodiscard]] keel::ArrayRef<AxesInteractiveState> interactiveStates() const noexcept { return m_axesStates; }
    [[nodiscard]] keel::ArrayRef<ResolvedAxesBox> layoutBoxes() const noexcept { return m_layoutBoxes; }
    [[nodiscard]] keel::ArrayRef<FigureDataTip> pinnedDataTips() const noexcept { return m_pinnedTips; }
    [[nodiscard]] guikit::Id canvasWidgetId() const noexcept { return m_canvasId; }

    [[nodiscard]] keel::String buildWindowTitle() const;

    /// Programmatically triggers figure export to `file_path` (used by Save dialog & automated tests).
    void exportToFile(
        EngineSession& session,
        FigureExportFormat fmt,
        keel::StringRef file_path,
        keel::u32 width_px = 1400u,
        keel::u32 height_px = 980u
    );

    /// Renders a static vector preview of `fig_data` into `bounds` (used by `FiguresPanel` thumbnails).
    static void renderPreview(
        guikit::ICanvas& canvas,
        guikit::Rect bounds,
        const FigureViewResponse& fig_data
    );

private:
    enum class DragMode : keel::u8 {
        None = 0u,
        Pan = 1u,
        BoxZoom = 2u,
        Orbit3D = 3u,
    };

    struct NavEntry {
        bool overview = false;
        keel::i32 fig_id = -1;
        keel::i32 axes_id = -1;

        [[nodiscard]] bool equals(const NavEntry& o) const noexcept {
            if (overview != o.overview) return false;
            if (overview) return true;
            return fig_id == o.fig_id && axes_id == o.axes_id;
        }
    };

    void clearFigureDataOnly() noexcept;
    void applyNavEntry(const NavEntry& entry, bool record_history) noexcept;
    void recordNavHistory(const NavEntry& entry);
    void recordRecentPath(keel::StringRef canonical_path);
    void resolvePendingSubplotQuery() noexcept;
    [[nodiscard]] const FigureViewResponse* figureDataForId(keel::i32 fig_node_id) const noexcept;

    [[nodiscard]] AxesInteractiveState* findOrCreateAxesState(const WireAxesData& ax);
    [[nodiscard]] const AxesInteractiveState* findAxesState(keel::i32 axes_node_id) const noexcept;
    [[nodiscard]] const WireAxesData* findWireAxes(keel::i32 axes_node_id) const noexcept;
    void syncAxesStatesFromWire();
    void requestViewRefresh(EngineSession& session, bool include_local_overrides);
    void commitAxesLimitsToEngine(EngineSession& session, AxesInteractiveState& st, const WireAxesData& ax);
    void commitAxesView3DToEngine(EngineSession& session, AxesInteractiveState& st);
    void restoreAxesAutoView(EngineSession& session, keel::i32 axes_node_id);
    void triggerSaveExportDialog(guikit::Context& ui, EngineSession& session, FigureExportFormat fmt);

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    bool m_overviewActive = false;
    keel::i32 m_targetFigId = -1;
    keel::i32 m_activeAxesId = -1;
    keel::i32 m_focusedAxesId = -1;
    keel::String m_pendingSubplotQuery{};
    FigureTool m_tool = FigureTool::Pan;

    // Hierarchical AddressBar & Navigation history
    FiguresGalleryWidget m_gallery{2u};
    keel::Array<NavEntry> m_navStack{};
    keel::usize m_navIndex = 0u;
    bool m_navPendingRecord = false;
    keel::Array<keel::String> m_recentPaths{};
    keel::String m_addressInput{};
    keel::u64 m_completeRevision = 1u;

    FigureViewResponse m_figData{};
    bool m_hasData = false;
    bool m_queryPending = false;
    bool m_queuedRefresh = false;
    bool m_queuedIncludeOverrides = false;
    keel::u32 m_inFlightInteracts = 0u;
    keel::u64 m_syncedSceneGen = 0u;
    keel::u32 m_lastQueryViewportW = 960u;
    keel::u32 m_lastQueryViewportH = 640u;

    keel::Array<AxesInteractiveState> m_axesStates{};
    keel::Array<ResolvedAxesBox> m_layoutBoxes{};
    guikit::Rect m_superTitleRect{};
    FigureBaseLayerCache m_baseCache{};

    // Mouse interaction & debounce state
    guikit::Id m_canvasId{guikit::Id::Null()};
    guikit::Rect m_lastCanvasBounds{};
    DragMode m_dragMode = DragMode::None;
    keel::i32 m_dragAxesId = -1;
    guikit::Vec2 m_dragStartMouse{};
    guikit::Vec2 m_dragCurMouse{};
    AxesLimitsSnapshot m_dragStartSnap{};
    bool m_wheelLodPending = false;
    keel::i32 m_wheelAxesId = -1;
    keel::f64 m_lastWheelSec = 0.0;

    // Live cursor readout & Data Tips
    bool m_hasHoverReadout = false;
    keel::i32 m_hoverAxesId = -1;
    keel::f64 m_hoverDataX = 0.0;
    keel::f64 m_hoverDataY = 0.0;
    bool m_hitTestPending = false;
    FigureDataTip m_hoverTip{};
    bool m_hasHoverTip = false;
    keel::Array<FigureDataTip> m_pinnedTips{};
    keel::String m_statusBanner{};
};

} // namespace numkit::ide
