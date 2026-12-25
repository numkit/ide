#pragma once

#include <guikit/context.hpp>
#include <guikit/core/geometry.hpp>
#include <guikit/plot.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/figure/engine_figure_host.hpp>

namespace numkit::ide {

using FigurePreviewAspect = guikit::plot::PreviewAspect;

/// Action callbacks dispatched by `FiguresGalleryWidget` when opening, focusing subplots, or popping out a figure.
struct FiguresGalleryCallbacks {
    keel::Function<void(keel::i32 fig_node_id)> on_open_figure{};
    keel::Function<void(keel::i32 fig_node_id, keel::i32 axes_node_id)> on_open_subplot{};
    keel::Function<void(keel::i32 fig_node_id)> on_open_window{};
    keel::Function<void(keel::i32 fig_node_id)> on_figure_reset{};
};

/// Thin `numkit::ide` wrapper binding `EngineFigureHost` to `guikit::plot::FiguresGallery` (`activeBadgeText = "gcf"`).
class FiguresGalleryWidget {
public:
    explicit FiguresGalleryWidget(keel::u32 default_columns = 1u) noexcept
        : m_gallery(default_columns) {}

    FiguresGalleryWidget(const FiguresGalleryWidget&) = delete;
    FiguresGalleryWidget& operator=(const FiguresGalleryWidget&) = delete;

    void render(
        guikit::Context& ui,
        EngineSession& session,
        bool compact_layout,
        const FiguresGalleryCallbacks& cb = {},
        keel::StringRef window_metrics_text = {}
    );

    [[nodiscard]] keel::u32 columns() const noexcept { return m_gallery.Columns(); }
    void setColumns(keel::u32 cols) noexcept { m_gallery.SetColumns(cols); }

    [[nodiscard]] FigurePreviewAspect aspectRatio() const noexcept { return m_gallery.AspectRatio(); }
    void setAspectRatio(FigurePreviewAspect aspect) noexcept { m_gallery.SetAspectRatio(aspect); }

    void resetLayout() noexcept { m_gallery.ResetLayout(); }
    void setAutoRefreshSuspended(bool suspended) noexcept { m_host.setAutoRefreshSuspended(suspended); }
    [[nodiscard]] guikit::plot::FiguresGallery& gallery() noexcept { return m_gallery; }

    [[nodiscard]] keel::i32 selectedFigureId() const noexcept { return m_gallery.SelectedFigureId(); }
    void setSelectedFigureId(keel::i32 fig_node_id) noexcept { m_gallery.SetSelectedFigureId(fig_node_id); }

    [[nodiscard]] keel::usize cachedPreviewCount() const noexcept { return m_gallery.CachedPreviewCount(); }
    [[nodiscard]] bool isFigureExpanded(keel::i32 fig_node_id) const noexcept { return m_gallery.IsFigureExpanded(fig_node_id); }
    void setFigureExpanded(keel::i32 fig_node_id, bool expanded) noexcept { m_gallery.SetFigureExpanded(fig_node_id, expanded); }
    [[nodiscard]] guikit::Rect cardRect(keel::i32 fig_node_id) const noexcept { return m_gallery.CardRect(fig_node_id); }
    [[nodiscard]] guikit::Rect headerRect(keel::i32 fig_node_id) const noexcept { return m_gallery.HeaderRect(fig_node_id); }
    [[nodiscard]] guikit::Rect previewRect(keel::i32 fig_node_id) const noexcept { return m_gallery.PreviewRect(fig_node_id); }
    [[nodiscard]] bool hasPreviewData(keel::i32 fig_node_id) const noexcept { return m_gallery.HasPreviewData(fig_node_id); }
    [[nodiscard]] const FigureViewResponse* previewFigureData(keel::i32 fig_node_id) const noexcept {
        return m_host.cachedWireFigure(fig_node_id);
    }

private:
    EngineFigureHost m_host{};
    guikit::plot::FiguresGallery m_gallery{1u};
};

} // namespace numkit::ide
