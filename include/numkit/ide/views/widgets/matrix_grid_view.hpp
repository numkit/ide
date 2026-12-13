#pragma once

#include <guikit/context.hpp>
#include <guikit/engine/scrollbar.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/hash_map.h>
#include <keel/optional.h>
#include <keel/ref.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/matrix_serializer.hpp>
#include <numkit/ide/tile_cache.hpp>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

/// Bitmask flags controlling which aggregate statistics appear in the live StatsBar.
enum class StatBarFlag : keel::u32 {
    None   = 0u,
    Min    = 1u << 0u,
    Max    = 1u << 1u,
    Range  = 1u << 2u,
    Mean   = 1u << 3u,
    Median = 1u << 4u,
    Mode   = 1u << 5u,
    Var    = 1u << 6u,
    Std    = 1u << 7u,
    Count  = 1u << 8u,
};

inline constexpr keel::u32 kDefaultStatBarMask =
    keel::to_underlying(StatBarFlag::Min) |
    keel::to_underlying(StatBarFlag::Max) |
    keel::to_underlying(StatBarFlag::Mean) |
    keel::to_underlying(StatBarFlag::Count);

inline constexpr keel::u32 kAllStatBarMask =
    keel::to_underlying(StatBarFlag::Min) |
    keel::to_underlying(StatBarFlag::Max) |
    keel::to_underlying(StatBarFlag::Range) |
    keel::to_underlying(StatBarFlag::Mean) |
    keel::to_underlying(StatBarFlag::Median) |
    keel::to_underlying(StatBarFlag::Mode) |
    keel::to_underlying(StatBarFlag::Var) |
    keel::to_underlying(StatBarFlag::Std) |
    keel::to_underlying(StatBarFlag::Count);

/// Specialized virtualized 2D/N-D matrix/cell grid widget:
/// scientific toolbar (N-D slice nav, notation, precision, stats chooser, heatmap, inline-plot stub,
/// copy CSV, export), dynamic StatsBar, inline cell editor, and bottom status bar.
class MatrixGridView {
public:
    static constexpr keel::u64 kInvalidPage = 0xFFFFFFFFFFFFFFFFULL;
    static constexpr keel::u64 kInvalidSliceKey = 0xFFFFFFFFFFFFFFFFULL;
    static constexpr keel::u64 kMaxExportCells = 250000ULL;
    static constexpr keel::u64 kMaxClipboardCells = kMaxExportCells;
    using DrillCallback = keel::Function<void(keel::u64 linear_cell_index)>;

    /// Internal persistent state owned by `MatrixGridView`.
    struct State {
        static constexpr keel::u64 kInvalidPage = MatrixGridView::kInvalidPage;
        static constexpr keel::u64 kInvalidSliceKey = MatrixGridView::kInvalidSliceKey;

        keel::Arc<bool> alive{keel::make_arc<bool>(true)};
        TileCache cache{};

        keel::f64 scroll_row = 0.0;
        keel::f64 scroll_col = 0.0;

        SliceSpec slice{};
        bool slice_dirty_from_page = false;
        keel::u64 current_page = 0u;
        keel::u64 stats_req_seq = 0u;
        keel::u64 stats_fetched_key = kInvalidSliceKey;
        keel::u64 stats_pending_key = kInvalidSliceKey;
        keel::u64 stats_fetched_page = kInvalidPage;
        keel::u64 synced_generation = 0u;

        bool has_selection = false;
        keel::u64 sel_anchor_row = 0u;
        keel::u64 sel_anchor_col = 0u;
        keel::u64 sel_active_row = 0u;
        keel::u64 sel_active_col = 0u;
        bool dragging_selection = false;

        // Inline cell editor state (opened on Enter / F2 / double-click)
        bool editing_cell = false;
        bool focus_edit_next = false;
        bool edit_was_focused = false;
        keel::u64 edit_session_id = 0u;
        keel::u64 edit_row = 0u;
        keel::u64 edit_col = 0u;
        keel::u64 edit_page = 0u;
        SliceSpec edit_slice{};
        keel::String edit_buf{};
        keel::String edit_initial{};

        keel::String mutation_error{};

        MatrixCopySettings copy_settings{};
        keel::u64 copy_seq = 0u;
        keel::Optional<keel::String> pending_clipboard_text{};

        NotationMode notation = NotationMode::Fixed;
        keel::i32 precision = 4;
        keel::u32 stat_mask = kDefaultStatBarMask;
        bool heatmap = false;
        bool show_plot = false;
        keel::f32 plot_split_ratio = 0.56f;

        VarStatsData active_stats{};

        keel::HashMap<keel::u64, keel::f32> col_widths{};
        bool resizing_col = false;
        keel::u64 resize_col_idx = 0u;
        keel::f32 resize_start_mouse_x = 0.0f;
        keel::f32 resize_start_width = 92.0f;

        guikit::ScrollbarState vscroll{};
        guikit::ScrollbarState hscroll{};
        guikit::Rect last_grid_bounds{};
        guikit::Id last_grid_id{guikit::Id::Null()};
    };

    MatrixGridView() = default;
    ~MatrixGridView() noexcept;

    MatrixGridView(const MatrixGridView&) = delete;
    MatrixGridView& operator=(const MatrixGridView&) = delete;

    void resetForTarget() noexcept;

    /// Synchronizes workspace generation, clamps active page/cell, and fetches slice stats.
    /// Call before `renderToolbarControls` / `renderSliceControls` / `renderStatsStripItems`.
    void prepareFrame(
        EngineSession& session,
        keel::StringRef root_name,
        keel::ArrayRef<InspectStep> path,
        const WorkspaceVarEntry& meta
    );

    [[nodiscard]] bool hasToolbarControls(const WorkspaceVarEntry& meta) const noexcept;
    [[nodiscard]] bool hasSliceControls(const WorkspaceVarEntry& meta) const noexcept;
    [[nodiscard]] bool hasVisibleStats(const WorkspaceVarEntry& meta) const noexcept;

    /// Emits notation, precision, stats chooser, heatmap, inline plot, copy, and export controls
    /// inline inside a host toolbar row.
    void renderToolbarControls(
        guikit::Context& ui,
        EngineSession& session,
        keel::StringRef root_name,
        keel::ArrayRef<InspectStep> path,
        const WorkspaceVarEntry& meta,
        bool compact_labels = false
    );

    /// Emits N-D `Slice: [spinbox]` controls inline inside a host sunken info strip.
    void renderSliceControls(
        guikit::Context& ui,
        const WorkspaceVarEntry& meta
    );

    /// Emits the active summary statistics (`min`, `max`, `mean`, `n`, ...) inline inside a host strip.
    void renderStatsStripItems(
        guikit::Context& ui,
        const WorkspaceVarEntry& meta
    );

    void render(
        guikit::Context& ui,
        EngineSession& session,
        keel::StringRef root_name,
        keel::ArrayRef<InspectStep> path,
        const WorkspaceVarEntry& meta,
        DrillCallback on_drill = {},
        bool can_escape_back = false,
        bool read_only = false,
        bool render_internal_chrome = true
    );

    /// Exports the currently displayed 2D slice asynchronously to `file_path` in the given format.
    /// Primarily invoked from the Export menu and exposed for deterministic integration tests.
    bool requestExportToFile(
        EngineSession& session,
        keel::StringRef root_name,
        keel::ArrayRef<InspectStep> path,
        const WorkspaceVarEntry& meta,
        MatrixExportFormat fmt,
        keel::StringRef file_path
    );

    [[nodiscard]] keel::f64 scrollRow() const noexcept { return m_state.scroll_row; }
    void setScrollRow(keel::f64 row) noexcept { m_state.scroll_row = row; }

    [[nodiscard]] keel::f64 scrollCol() const noexcept { return m_state.scroll_col; }
    void setScrollCol(keel::f64 col) noexcept { m_state.scroll_col = col; }

    [[nodiscard]] bool heatmap() const noexcept { return m_state.heatmap; }
    void setHeatmap(bool enabled) noexcept { m_state.heatmap = enabled; }

    [[nodiscard]] bool showPlot() const noexcept { return m_state.show_plot; }
    void setShowPlot(bool enabled) noexcept { m_state.show_plot = enabled; }

    [[nodiscard]] keel::u64 currentPage() const noexcept { return m_state.current_page; }
    void setCurrentPage(keel::u64 page) noexcept {
        m_state.current_page = page;
        m_state.slice_dirty_from_page = true;
    }

    [[nodiscard]] const SliceSpec& sliceSpec() const noexcept { return m_state.slice; }
    void setSliceSpec(SliceSpec spec) noexcept {
        m_state.slice = keel::move(spec);
        m_state.slice_dirty_from_page = false;
    }
    void setSliceAxes(keel::u32 row_dim, keel::u32 col_dim) noexcept {
        if (row_dim == col_dim) {
            return;
        }
        m_state.slice.row_dim = row_dim;
        m_state.slice.col_dim = col_dim;
        m_state.slice_dirty_from_page = false;
        m_state.scroll_row = 0.0;
        m_state.scroll_col = 0.0;
        m_state.col_widths.clear();
        cancelCellEdit();
    }
    void swapSliceAxes() noexcept {
        setSliceAxes(m_state.slice.col_dim, m_state.slice.row_dim);
    }

    [[nodiscard]] keel::u64 statsFetchedPage() const noexcept { return m_state.stats_fetched_page; }
    [[nodiscard]] keel::u64 statsFetchedSliceKey() const noexcept { return m_state.stats_fetched_key; }

    [[nodiscard]] NotationMode notation() const noexcept { return m_state.notation; }
    void setNotation(NotationMode mode) noexcept { m_state.notation = mode; }

    [[nodiscard]] keel::i32 precision() const noexcept { return m_state.precision; }
    void setPrecision(keel::i32 prec) noexcept { m_state.precision = keel::clamp(prec, 0, 8); }

    [[nodiscard]] keel::u32 statMask() const noexcept { return m_state.stat_mask; }
    void setStatMask(keel::u32 mask) noexcept { m_state.stat_mask = mask; }

    [[nodiscard]] const MatrixCopySettings& copySettings() const noexcept { return m_state.copy_settings; }
    void setCopySettings(MatrixCopySettings settings) noexcept {
        settings.custom_precision = keel::clamp(settings.custom_precision, 0, 15);
        m_state.copy_settings = settings;
    }

    [[nodiscard]] bool isEditingCell() const noexcept { return m_state.editing_cell; }
    void cancelCellEdit() noexcept {
        m_state.editing_cell = false;
        m_state.focus_edit_next = false;
        m_state.edit_was_focused = false;
    }

    [[nodiscard]] keel::u64 activeRow() const noexcept { return m_state.sel_active_row; }
    [[nodiscard]] keel::u64 activeCol() const noexcept { return m_state.sel_active_col; }

private:
    State m_state{};
};

} // namespace numkit::ide
