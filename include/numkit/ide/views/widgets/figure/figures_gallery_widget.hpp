#pragma once

#include <guikit/context.hpp>
#include <guikit/core/geometry.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/figure/figure_types.hpp>

namespace numkit::ide {

/// Aspect ratio presets for thumbnail cards inside `FiguresGalleryWidget`.
enum class FigurePreviewAspect : keel::u8 {
    Widescreen16x9 = 0u,
    Standard4x3 = 1u,
    Wide16x10 = 2u,
    Square1x1 = 3u,
};

/// Action callbacks dispatched by `FiguresGalleryWidget` when opening, focusing subplots, or popping out a figure.
struct FiguresGalleryCallbacks {
    keel::Function<void(keel::i32 fig_node_id)> on_open_figure{};
    keel::Function<void(keel::i32 fig_node_id, keel::i32 axes_node_id)> on_open_subplot{};
    keel::Function<void(keel::i32 fig_node_id)> on_open_window{};
};

/// Shared live thumbnail gallery of open engine figures, reused with zero duplication between
/// the docked `Figures` sidebar (`compact_layout = true`) and the `Figures` root overview
/// page inside `FiguresView` (`compact_layout = false`).
class FiguresGalleryWidget {
public:
    explicit FiguresGalleryWidget(keel::u32 default_columns = 1u) noexcept
        : m_columns((default_columns < 1u) ? 1u : ((default_columns > 4u) ? 4u : default_columns)) {}

    ~FiguresGalleryWidget() noexcept {
        if (m_alive) {
            *m_alive = false;
        }
    }

    FiguresGalleryWidget(const FiguresGalleryWidget&) = delete;
    FiguresGalleryWidget& operator=(const FiguresGalleryWidget&) = delete;

    void render(
        guikit::Context& ui,
        EngineSession& session,
        bool compact_layout,
        const FiguresGalleryCallbacks& cb = {},
        keel::StringRef window_metrics_text = {}
    );

    [[nodiscard]] keel::u32 columns() const noexcept { return m_columns; }
    void setColumns(keel::u32 cols) noexcept {
        m_columns = (cols < 1u) ? 1u : ((cols > 4u) ? 4u : cols);
    }

    [[nodiscard]] FigurePreviewAspect aspectRatio() const noexcept { return m_aspect; }
    void setAspectRatio(FigurePreviewAspect aspect) noexcept { m_aspect = aspect; }

    [[nodiscard]] keel::i32 selectedFigureId() const noexcept { return m_selectedFigId; }
    void setSelectedFigureId(keel::i32 fig_node_id) noexcept { m_selectedFigId = fig_node_id; }

    [[nodiscard]] keel::usize cachedPreviewCount() const noexcept { return m_entries.size(); }
    [[nodiscard]] guikit::Rect cardRect(keel::i32 fig_node_id) const noexcept;
    [[nodiscard]] bool hasPreviewData(keel::i32 fig_node_id) const noexcept;
    [[nodiscard]] const FigureViewResponse* previewFigureData(keel::i32 fig_node_id) const noexcept;

private:
    struct PreviewEntry {
        keel::i32 fig_node_id = -1;
        keel::u64 synced_fig_gen = 0u;
        keel::u64 synced_scene_gen = 0u;
        bool query_pending = false;
        bool has_data = false;
        guikit::Rect last_card_rect{};
        FigureViewResponse fig_data{};
        FigureBaseLayerCache pixel_cache{};
    };

    [[nodiscard]] PreviewEntry* findOrCreateEntry(keel::i32 fig_node_id);
    void pruneClosedEntries(keel::ArrayRef<WireFigureSummary> figs);
    void requestPreviewRefresh(
        EngineSession& session,
        PreviewEntry& entry,
        keel::u64 fig_gen,
        keel::u64 scene_gen
    );

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    keel::u32 m_columns = 1u;
    FigurePreviewAspect m_aspect = FigurePreviewAspect::Widescreen16x9;
    keel::f32 m_lastContentWidth = 240.0f;
    keel::i32 m_selectedFigId = -1;
    keel::String m_filter{};
    keel::Array<keel::UniquePtr<PreviewEntry>> m_entries{};
};

} // namespace numkit::ide
