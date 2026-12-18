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

/// Measures the advance width of a single 12dp monospace digit (returns `fallback` when canvas is unavailable).
[[nodiscard]] keel::f32 measureInspectorMonoCharPx(guikit::ICanvas* canvas, keel::f32 fallback = 7.2f) noexcept;

/// Result returned by `renderInspectorColWidthControls`.
struct InspectorColWidthToolbarResult {
    bool width_changed = false;
    bool fit_clicked = false;
};

/// Renders the shared inspector toolbar `WIDTH [slider] <chars> [Fit]` controls.
[[nodiscard]] InspectorColWidthToolbarResult renderInspectorColWidthControls(
    guikit::Context& ui,
    keel::i32& width_chars,
    bool compact_labels,
    bool fit_disabled,
    keel::StringRef slider_tooltip = "Default column width in characters (6..48)",
    keel::StringRef fit_tooltip = "Auto-fit columns to content",
    bool fit_active = false
);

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

    /// Optional callbacks invoked when drilling into a column or cell of a `table` / `timetable`.
    struct TableDrillCallbacks {
        keel::Function<void(keel::usize col_idx)> on_drill_column{};
        keel::Function<void(keel::u64 row_idx, keel::usize col_idx)> on_drill_cell{};
    };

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
        VarStatsScope stats_fetched_scope = VarStatsScope::None;
        VarStatsScope stats_pending_scope = VarStatsScope::None;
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
        MatrixStatsSettings stats_settings{};
        bool heatmap = false;
        bool show_plot = false;
        keel::f32 plot_split_ratio = 0.56f;

        VarStatsData active_stats{};

        InspectorColumnWidthSettings col_width_settings{};
        bool current_is_cell_width_bucket = false;
        keel::f32 mono_char_px = 7.2f;
        keel::HashMap<keel::u64, keel::f32> col_widths{};
        keel::HashMap<keel::u64, keel::f32> auto_col_widths{};
        bool auto_fit_columns = false;
        keel::f64 auto_fitted_sum_px = 0.0;
        keel::f32 auto_default_col_px = 0.0f;
        keel::u64 auto_fit_epoch_hash = 0u;
        keel::u64 auto_fit_view_hash = 0u;
        bool resizing_col = false;
        keel::u64 resize_col_idx = 0u;
        keel::f32 resize_start_mouse_x = 0.0f;
        keel::f32 resize_start_width = 92.0f;

        guikit::ScrollbarState vscroll{};
        guikit::ScrollbarState hscroll{};
        guikit::Rect last_grid_bounds{};
        guikit::Id last_grid_id{guikit::Id::Null()};

        bool table_mode = false;
        bool table_is_timetable = false;
        bool table_has_row_names = false;
        keel::u64 table_total_rows = 0u;
        keel::Array<TableColumnMeta> table_columns{};
        keel::Optional<keel::u64> context_header_col{};
    };

    MatrixGridView() = default;
    ~MatrixGridView() noexcept;

    MatrixGridView(const MatrixGridView&) = delete;
    MatrixGridView& operator=(const MatrixGridView&) = delete;

    void resetForTarget() noexcept;

    /// Configures tabular headers, types, units, and row-name mode from an `InspectPathResponse` (`Table`),
    /// or clears tabular mode if `inspect.node_kind != InspectNodeKind::Table`.
    void setTableMeta(const InspectPathResponse& inspect);
    void clearTableMeta() noexcept;
    [[nodiscard]] bool isTableMode() const noexcept { return m_state.table_mode; }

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
        bool render_internal_chrome = true,
        TableDrillCallbacks table_drill = {},
        keel::StringRef window_metrics_text = {}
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
        m_state.auto_col_widths.clear();
        m_state.auto_fitted_sum_px = 0.0;
        m_state.auto_default_col_px = 0.0f;
        m_state.auto_fit_epoch_hash = 0u;
        m_state.auto_fit_view_hash = 0u;
        cancelCellEdit();
    }
    void swapSliceAxes() noexcept {
        setSliceAxes(m_state.slice.col_dim, m_state.slice.row_dim);
    }

    [[nodiscard]] keel::u64 statsFetchedPage() const noexcept { return m_state.stats_fetched_page; }
    [[nodiscard]] keel::u64 statsFetchedSliceKey() const noexcept { return m_state.stats_fetched_key; }
    [[nodiscard]] VarStatsScope statsFetchedScope() const noexcept { return m_state.stats_fetched_scope; }

    [[nodiscard]] NotationMode notation() const noexcept { return m_state.notation; }
    void setNotation(NotationMode mode) noexcept { m_state.notation = mode; }

    [[nodiscard]] keel::i32 precision() const noexcept { return m_state.precision; }
    void setPrecision(keel::i32 prec) noexcept { m_state.precision = keel::clamp(prec, 0, 8); }

    [[nodiscard]] keel::u32 statMask() const noexcept { return m_state.stats_settings.mask; }
    void setStatMask(keel::u32 mask) noexcept { m_state.stats_settings.mask = (mask & kAllStatBarMask); }

    [[nodiscard]] bool showStats() const noexcept { return m_state.stats_settings.visible; }
    void setShowStats(bool enabled) noexcept { m_state.stats_settings.visible = enabled; }

    [[nodiscard]] const MatrixStatsSettings& statsSettings() const noexcept { return m_state.stats_settings; }
    void setStatsSettings(MatrixStatsSettings settings) noexcept {
        settings.mask &= kAllStatBarMask;
        m_state.stats_settings = settings;
    }

    /// Enables reactive Auto-Fit mode and fits all columns covering the viewport immediately.
    void autoFitVisibleColumns(guikit::Context& ui, const WorkspaceVarEntry& meta);

    /// Toggles reactive Auto-Fit mode on/off (restoring persisted slider width when turned off).
    void toggleAutoFitColumns(guikit::Context& ui, const WorkspaceVarEntry& meta);

    /// Auto-fits a single column into the manual per-column override map (e.g. header border double-click).
    void autoFitSingleColumn(guikit::Context& ui, const WorkspaceVarEntry& meta, keel::u64 col);

    /// Clears all manual overrides and disables reactive Auto-Fit mode.
    void resetColumnWidths() noexcept;

    [[nodiscard]] bool autoFitColumns() const noexcept { return m_state.auto_fit_columns; }

    [[nodiscard]] const InspectorColumnWidthSettings& columnWidthSettings() const noexcept {
        return m_state.col_width_settings;
    }
    void setColumnWidthSettings(InspectorColumnWidthSettings settings) noexcept {
        settings.numeric_chars = keel::clamp(settings.numeric_chars, kMinInspectorColChars, kMaxInspectorColChars);
        settings.cell_chars = keel::clamp(settings.cell_chars, kMinInspectorColChars, kMaxInspectorColChars);
        m_state.col_width_settings = settings;
    }
    [[nodiscard]] keel::f32 columnWidthFor(keel::u64 col) const noexcept {
        if (const keel::f32* manual = m_state.col_widths.get(col)) {
            return *manual;
        }
        if (m_state.auto_fit_columns) {
            if (const keel::f32* fitted = m_state.auto_col_widths.get(col)) {
                return *fitted;
            }
            if (m_state.auto_default_col_px > 0.0f) {
                return m_state.auto_default_col_px;
            }
        }
        const keel::i32 base_chars = m_state.current_is_cell_width_bucket
            ? m_state.col_width_settings.cell_chars
            : m_state.col_width_settings.numeric_chars;
        return inspectorCharsToPx(base_chars, m_state.mono_char_px);
    }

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
