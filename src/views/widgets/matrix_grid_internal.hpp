#pragma once

#include <guikit/context.hpp>
#include <guikit/style/palette.hpp>
#include <guikit/views/data_grid.hpp>
#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <numkit/ide/views/widgets/matrix_grid_view.hpp>

namespace numkit::ide::matrix_grid_detail {

using MatrixGridState = MatrixGridView::State;

inline constexpr keel::f32 kRowHeight = 24.0f;
inline constexpr keel::f32 kColHeaderHeight = 26.0f;
inline constexpr keel::f32 kTableColHeaderHeight = 38.0f;
inline constexpr keel::f32 kMinColWidth = 44.0f;
inline constexpr keel::f32 kMaxColWidth = 480.0f;

enum class CopyScope : keel::u8 {
    Selection = 0,
    SelectionOrAll = 1,
    WholeMatrix = 2
};

[[nodiscard]] keel::f32 activeColHeaderHeight(const MatrixGridState& st) noexcept;

[[nodiscard]] keel::u8 lookupTileCellFlags(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col
) noexcept;

[[nodiscard]] keel::StringRef formatTableColSubtitle(const TableColumnMeta& tc, keel::Arena& arena);

[[nodiscard]] keel::ArrayRef<TableColumnMeta> sliceTableColMeta(
    const MatrixGridState& st,
    keel::u64 c0,
    keel::u64 count
) noexcept;

[[nodiscard]] keel::Array<TableColumnMeta> cloneTableColMeta(
    const MatrixGridState& st,
    keel::u64 c0,
    keel::u64 count
);

[[nodiscard]] keel::f32 computeEffectiveGutterWidth(
    guikit::ICanvas* canvas,
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 total_rows,
    keel::u64 corner_rows,
    keel::u64 corner_cols
) noexcept;

void refreshMonoCharWidth(guikit::ICanvas* canvas, MatrixGridState& st) noexcept;
[[nodiscard]] keel::f32 getBaseSliderColWidth(const MatrixGridState& st) noexcept;
[[nodiscard]] keel::f32 getColWidth(const MatrixGridState& st, keel::u64 col) noexcept;

[[nodiscard]] keel::u64 computeLinearCellIndex(
    const SliceSpec& norm_slice,
    keel::ArrayRef<keel::u64> dims,
    keel::u64 row,
    keel::u64 col,
    keel::u64 total_rows
) noexcept;

void syncPageFromSlice(MatrixGridState& st, const WorkspaceVarEntry& meta) noexcept;

void resolveSliceShape(
    const MatrixGridState& st,
    const WorkspaceVarEntry& meta,
    keel::u64& out_rows,
    keel::u64& out_cols,
    keel::u64& out_slices
) noexcept;

[[nodiscard]] keel::String formatSliceCoord(
    const SliceSpec& norm_slice,
    keel::ArrayRef<keel::u64> dims,
    keel::u64 row,
    keel::u64 col
);

[[nodiscard]] keel::StringRef formatSliceFormula(
    const SliceSpec& norm_slice,
    keel::ArrayRef<keel::u64> dims,
    keel::Arena& arena
);

[[nodiscard]] bool isNumericToolbarType(WireDType dt) noexcept;
[[nodiscard]] guikit::Color computeSoftHeatColor(keel::f64 val, keel::f64 mn, keel::f64 mx) noexcept;

[[nodiscard]] const VarTileResponse* lookupCellInCache(
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 row,
    keel::u64 col,
    keel::u32& out_local_r,
    keel::u32& out_local_c
) noexcept;

[[nodiscard]] bool measureMatrixColumnFitPx(
    guikit::ICanvas* canvas,
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 col,
    keel::u64 first_row,
    keel::u64 scan_end_row,
    keel::Arena& scratch,
    keel::f32& out_px
);

[[nodiscard]] guikit::DataGridColHeader formatMatrixColHeader(
    const MatrixGridState& st,
    keel::u64 col,
    keel::Arena& arena
);

[[nodiscard]] guikit::DataGridRowHeader formatMatrixRowHeader(
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 row,
    keel::u64 first_col,
    keel::Arena& arena
);

[[nodiscard]] guikit::DataGridCellView queryMatrixCell(
    MatrixGridState& st,
    const guikit::UiTheme& theme,
    keel::u64 slice_key,
    bool is_complex,
    keel::u64 row,
    keel::u64 col,
    keel::Arena& arena
);

[[nodiscard]] guikit::DataGridOptions buildBaseDataGridOptions(
    guikit::Context& ui,
    MatrixGridState& st,
    const WorkspaceVarEntry& meta,
    keel::u64 slice_key,
    keel::u64 total_rows,
    keel::u64 total_cols,
    bool render_internal_chrome,
    bool effective_read_only
);

void requestVisibleTiles(
    EngineSession& session,
    MatrixGridState& st,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const SliceSpec& slice,
    keel::u64 slice_key,
    keel::u64 page,
    keel::u64 first_row,
    keel::u64 last_row,
    keel::u64 first_col,
    keel::u64 last_col,
    keel::u64 total_rows,
    keel::u64 total_cols
);

void flushPendingClipboard(guikit::Context& ui, MatrixGridState& st);

void copyMatrixOrSelection(
    guikit::Context& ui,
    EngineSession& session,
    MatrixGridState& st,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    WireDType dtype,
    const SliceSpec& slice,
    keel::u64 slice_key,
    keel::u64 page,
    keel::u64 total_rows,
    keel::u64 total_cols,
    const MatrixCopySettings& settings,
    CopyScope scope
);

void submitCellMutation(
    EngineSession& session,
    MatrixGridState& st,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const SliceSpec& slice,
    keel::u64 page,
    keel::u64 row,
    keel::u64 col,
    keel::StringRef expr
);

void clearInlineEdit(MatrixGridState& st) noexcept;

void beginInlineEdit(
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 page,
    keel::u64 row,
    keel::u64 col
);

void applySliceAxes(
    MatrixGridState& st,
    const WorkspaceVarEntry& meta,
    keel::u32 new_row,
    keel::u32 new_col,
    bool swap_scroll
) noexcept;

// ── Chrome & Overlay Helpers (matrix_grid_chrome.cpp) ───────────────────────

void renderGridContextMenu(
    guikit::Context& ui,
    EngineSession& session,
    MatrixGridView& view,
    MatrixGridState& st,
    const guikit::Response& grid_res,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    keel::u64 slice_key,
    keel::u64 page_val,
    keel::u64 total_rows,
    keel::u64 total_cols,
    bool is_drillable,
    bool effective_read_only,
    const MatrixGridView::DrillCallback& on_drill,
    const MatrixGridView::TableDrillCallbacks& table_drill
);

void renderGridStatusBar(
    guikit::Context& ui,
    const EngineSession& session,
    MatrixGridState& st,
    const WorkspaceVarEntry& meta,
    keel::u64 slice_key,
    keel::u64 total_rows,
    keel::u64 total_cols,
    bool show_numeric_toolbar,
    bool is_drillable,
    bool effective_read_only,
    bool can_escape_back,
    keel::StringRef window_metrics_text = {}
);

void renderInlinePlotStub(
    guikit::Context& ui,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    MatrixGridState& st
);

void triggerSaveAsDialogAndExport(
    guikit::Context& ui,
    EngineSession& session,
    MatrixGridView& view,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    MatrixExportFormat fmt
);

} // namespace numkit::ide::matrix_grid_detail
