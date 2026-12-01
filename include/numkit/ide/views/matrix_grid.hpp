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

/// Persistent view, selection, scroll, and tile cache state for one specialized 2D `MatrixGrid`.
struct MatrixGridState {
    static constexpr keel::u64 kInvalidPage = 0xFFFFFFFFFFFFFFFFULL;

    MatrixGridState() = default;
    ~MatrixGridState() noexcept {
        if (alive) {
            *alive = false;
        }
    }

    MatrixGridState(const MatrixGridState&) = delete;
    MatrixGridState& operator=(const MatrixGridState&) = delete;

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

    void resetForTarget() noexcept {
        cache.invalidateAll();
        scroll_row = 0.0;
        scroll_col = 0.0;
        current_page = 0u;
        stats_fetched_page = kInvalidPage;
        stats_pending_page = kInvalidPage;
        synced_generation = 0u;
        has_selection = false;
        dragging_selection = false;
        edit_seeded_valid = false;
        formula_buf.clear();
        mutation_error.clear();
        col_widths.clear();
        vscroll = {};
        hscroll = {};
    }
};

using MatrixDrillCallback = keel::Function<void(keel::u64 linear_cell_index)>;

/// Renders the specialized virtualized 2D matrix/cell grid (toolbar, formula bar, canvas grid, STAT_BAR).
void renderMatrixGrid(
    guikit::Context& ui,
    EngineSession& session,
    MatrixGridState& st,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    MatrixDrillCallback on_drill = {}
);

} // namespace numkit::ide
