#pragma once

#include <guikit/context.hpp>
#include <guikit/core/scrollbar.hpp>
#include <guikit/graphics/colormap.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/hash_map.h>
#include <keel/ref.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/tile_cache.hpp>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

/// Specialized virtualized 2D matrix/cell grid widget (toolbar, formula bar, canvas grid, and live STAT_BAR).
class MatrixGridView {
public:
    static constexpr keel::u64 kInvalidPage = 0xFFFFFFFFFFFFFFFFULL;
    using DrillCallback = keel::Function<void(keel::u64 linear_cell_index)>;

    /// Internal persistent state owned by `MatrixGridView`.
    struct State {
        static constexpr keel::u64 kInvalidPage = MatrixGridView::kInvalidPage;

        keel::Arc<bool> alive{keel::make_arc<bool>(true)};
        TileCache cache{};

        keel::f64 scroll_row = 0.0;
        keel::f64 scroll_col = 0.0;

        keel::u64 current_page = 0u;
        keel::u64 stats_fetched_page = kInvalidPage;
        keel::u64 stats_pending_page = kInvalidPage;
        keel::u64 synced_generation = 0u;

        bool has_selection = false;
        keel::u64 sel_anchor_row = 0u;
        keel::u64 sel_anchor_col = 0u;
        keel::u64 sel_active_row = 0u;
        keel::u64 sel_active_col = 0u;
        bool dragging_selection = false;

        bool focus_formula_next = false;
        keel::u64 edit_seeded_row = 0u;
        keel::u64 edit_seeded_col = 0u;
        keel::u64 edit_seeded_page = kInvalidPage;
        bool edit_seeded_valid = false;
        keel::String formula_buf{};
        keel::String mutation_error{};

        NumericFormat num_fmt = NumericFormat::Short;
        bool heatmap = false;
        guikit::Colormap colormap = guikit::Colormap::Viridis;

        VarStatsData active_stats{};

        keel::HashMap<keel::u64, keel::f32> col_widths{};
        bool resizing_col = false;
        keel::u64 resize_col_idx = 0u;
        keel::f32 resize_start_mouse_x = 0.0f;
        keel::f32 resize_start_width = 92.0f;

        guikit::ScrollbarState vscroll{};
        guikit::ScrollbarState hscroll{};
        guikit::Rect last_grid_bounds{};
    };

    MatrixGridView() = default;
    ~MatrixGridView() noexcept;

    MatrixGridView(const MatrixGridView&) = delete;
    MatrixGridView& operator=(const MatrixGridView&) = delete;

    void resetForTarget() noexcept;

    void render(
        guikit::Context& ui,
        EngineSession& session,
        keel::StringRef root_name,
        keel::ArrayRef<InspectStep> path,
        const WorkspaceVarEntry& meta,
        DrillCallback on_drill = {}
    );

    [[nodiscard]] keel::f64 scrollRow() const noexcept { return m_state.scroll_row; }
    void setScrollRow(keel::f64 row) noexcept { m_state.scroll_row = row; }

    [[nodiscard]] keel::f64 scrollCol() const noexcept { return m_state.scroll_col; }
    void setScrollCol(keel::f64 col) noexcept { m_state.scroll_col = col; }

    [[nodiscard]] bool heatmap() const noexcept { return m_state.heatmap; }
    void setHeatmap(bool enabled) noexcept { m_state.heatmap = enabled; }

    [[nodiscard]] keel::u64 currentPage() const noexcept { return m_state.current_page; }
    void setCurrentPage(keel::u64 page) noexcept { m_state.current_page = page; }

    [[nodiscard]] keel::u64 statsFetchedPage() const noexcept { return m_state.stats_fetched_page; }

    [[nodiscard]] NumericFormat numericFormat() const noexcept { return m_state.num_fmt; }
    void setNumericFormat(NumericFormat fmt) noexcept { m_state.num_fmt = fmt; }

private:
    State m_state{};
};

} // namespace numkit::ide
