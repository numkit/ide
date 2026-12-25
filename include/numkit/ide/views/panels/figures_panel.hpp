#pragma once

#include <guikit/context.hpp>
#include <guikit/core/geometry.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/widgets/figure/figures_gallery_widget.hpp>

namespace numkit::ide {

/// Action callbacks dispatched by `FiguresPanel` when the user clicks, focuses a subplot, or pops out a figure preview.
struct FiguresPanelCallbacks {
    keel::Function<void(keel::i32 fig_node_id)> on_open_figure{};
    keel::Function<void(keel::i32 fig_node_id, keel::i32 axes_node_id)> on_open_subplot{};
    keel::Function<void(keel::i32 fig_node_id)> on_open_window{};
    keel::Function<void(keel::i32 fig_node_id)> on_figure_reset{};
};

/// Dockable `Figures` panel delegating to the shared `FiguresGalleryWidget` (`compact_layout = true`).
class FiguresPanel {
public:
    FiguresPanel() = default;
    ~FiguresPanel() noexcept = default;

    FiguresPanel(const FiguresPanel&) = delete;
    FiguresPanel& operator=(const FiguresPanel&) = delete;

    void render(
        guikit::Context& ui,
        EngineSession& session,
        const FiguresPanelCallbacks& cb = {}
    );

    [[nodiscard]] keel::u32 columns() const noexcept { return m_gallery.columns(); }
    void setColumns(keel::u32 cols) noexcept { m_gallery.setColumns(cols); }

    [[nodiscard]] FigurePreviewAspect aspectRatio() const noexcept { return m_gallery.aspectRatio(); }
    void setAspectRatio(FigurePreviewAspect aspect) noexcept { m_gallery.setAspectRatio(aspect); }
    void setAutoRefreshSuspended(bool suspended) noexcept { m_gallery.setAutoRefreshSuspended(suspended); }

    [[nodiscard]] keel::i32 selectedFigureId() const noexcept { return m_gallery.selectedFigureId(); }
    void setSelectedFigureId(keel::i32 fig_node_id) noexcept { m_gallery.setSelectedFigureId(fig_node_id); }

    [[nodiscard]] keel::usize cachedPreviewCount() const noexcept { return m_gallery.cachedPreviewCount(); }
    [[nodiscard]] bool isFigureExpanded(keel::i32 fig_node_id) const noexcept { return m_gallery.isFigureExpanded(fig_node_id); }
    void setFigureExpanded(keel::i32 fig_node_id, bool expanded) noexcept { m_gallery.setFigureExpanded(fig_node_id, expanded); }
    [[nodiscard]] guikit::Rect cardRect(keel::i32 fig_node_id) const noexcept { return m_gallery.cardRect(fig_node_id); }
    [[nodiscard]] guikit::Rect headerRect(keel::i32 fig_node_id) const noexcept { return m_gallery.headerRect(fig_node_id); }
    [[nodiscard]] guikit::Rect previewRect(keel::i32 fig_node_id) const noexcept { return m_gallery.previewRect(fig_node_id); }
    [[nodiscard]] bool hasPreviewData(keel::i32 fig_node_id) const noexcept { return m_gallery.hasPreviewData(fig_node_id); }

private:
    FiguresGalleryWidget m_gallery{1u};
};

} // namespace numkit::ide
