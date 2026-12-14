#pragma once

#include <guikit/context.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/views/table.hpp>
#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/ref.h>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

inline constexpr keel::f32 kVarTableHeaderHeight = 26.0f;

/// Shared sort key for `WorkspaceVarEntry`-backed tables (`WorkspacePanel`, `StructScalar`, `CellArray List`).
enum class VarTableSortKey : keel::u8 {
    Name = 0,   ///< Primary column: variable Name, struct Field, or cell linear Index
    Value = 1,
    Size = 2,
    Bytes = 3,
    Type = 4,
    Min = 5,
    Max = 6,
    Range = 7,
    Mean = 8,
    Median = 9,
    Mode = 10,
    Var = 11,
    Std = 12,
    Count = 13
};

/// Active column descriptors and parallel metadata produced by `buildVarTableColumns`.
struct VarTableBuiltColumns {
    keel::Array<guikit::TableColumn> columns{};
    keel::Array<keel::usize> active_col_indices{}; ///< Indices into `kVarTableCols` (0..12)
    keel::Array<VarTableSortKey> sort_keys{};      ///< Parallel to `columns` (index 0 = `VarTableSortKey::Name`)
};

/// Builds the column list starting with `primary_col` (and optional `secondary_primary_col`), followed by
/// all columns enabled in `col_mask`. When `inspector_layout` is true, uses comfortable fixed inspector widths.
void buildVarTableColumns(
    const guikit::TableColumn& primary_col,
    keel::u32 col_mask,
    bool inspector_layout,
    VarTableBuiltColumns& out,
    const guikit::TableColumn* secondary_primary_col = nullptr
);

/// Resets `sort_key` to `VarTableSortKey::Name` if the column it references is no longer enabled in `col_mask`.
void clampHiddenVarTableSortKey(keel::u32 col_mask, VarTableSortKey& sort_key) noexcept;

/// Ensures the column corresponding to `sort_key` is enabled in `col_mask` (no-op for `VarTableSortKey::Name`).
void ensureSortKeyColumnVisible(keel::u32& col_mask, VarTableSortKey sort_key) noexcept;

/// Formats cell text for optional column index `col_idx` (0..12 in `kVarTableCols`) into `arena`.
[[nodiscard]] keel::StringRef formatVarTableCell(
    const WorkspaceVarEntry& entry,
    keel::usize col_idx,
    keel::Arena& arena
);

/// Sorts `indices` (referencing `entries`) by `sort_key` and `sort_asc`.
/// When `primary_by_index` is true (`CellArray List`), `VarTableSortKey::Name` sorts by linear index.
void sortVarEntryIndices(
    keel::ArrayRef<WorkspaceVarEntry> entries,
    keel::Array<keel::usize>& indices,
    VarTableSortKey sort_key,
    bool sort_asc,
    bool primary_by_index = false
);

/// Synchronizes `table_state.sortColumn` and `sortDirection` to match `(sort_key, sort_asc)`.
void syncVarTableSortState(
    guikit::TableViewState& table_state,
    keel::ArrayRef<VarTableSortKey> sort_keys,
    VarTableSortKey sort_key,
    bool sort_asc
) noexcept;

/// Returns the minimum `VarStatsScope` needed to render and sort the active table columns (`None`, `BasicOnly`, or `Full`).
[[nodiscard]] VarStatsScope requiredVarTableStatsScope(
    keel::u32 col_mask,
    VarTableSortKey sort_key
) noexcept;

/// Emits core (`Value`, `Size`, `Bytes`, `Class`) column checkboxes inside `menu`.
void emitVarTableCoreColumnsMenuItems(guikit::MenuScope& menu, keel::u32& col_mask);

/// Emits `Select all`, `Clear all`, and the 9 statistics column checkboxes (`Min..N`) inside `menu`.
void emitVarTableStatsMenuItems(guikit::MenuScope& menu, keel::u32& col_mask);

/// Emits `Value`, `Size`, `Bytes`, `Class`, and `Statistics >` column checkboxes inside `menu`.
void emitVarTableColumnsMenuItems(guikit::MenuScope& menu, keel::u32& col_mask);

/// Emits `Sort By` radio items + `Ascending` checkbox inside `menu`.
void emitVarTableSortMenuItems(
    guikit::MenuScope& menu,
    keel::StringRef primary_sort_label,
    VarTableSortKey& sort_key,
    bool& sort_asc
);

/// Returns human-readable display label for `key` (using `primary_label` for `VarTableSortKey::Name`).
[[nodiscard]] keel::StringRef varTableSortKeyLabel(
    VarTableSortKey key,
    keel::StringRef primary_label
) noexcept;

/// Emits `Columns ▾`, toggleable `Statistics | ▾` SplitButton, and `Sort: <col> ▾` toolbar controls.
/// Returns true when `Reset Default Columns` was chosen.
bool renderVarTableToolbarControls(
    guikit::Context& ui,
    keel::StringRef primary_sort_label,
    keel::u32& col_mask,
    keel::u32& saved_stats_mask,
    VarTableSortKey& sort_key,
    bool& sort_asc,
    keel::u32 default_col_mask
);

/// Emits the shared sticky-header right-click context menu (`Value`/`Size`/`Bytes`/`Class`, `Statistics >`,
/// `Sort By >`, `Reset Default Columns`). Returns true when `Reset Default Columns` is chosen.
bool renderVarTableHeaderContextMenu(
    guikit::Context& ui,
    guikit::Id tbl_id,
    guikit::Rect tbl_rect,
    keel::f32 header_height,
    bool row_right_clicked,
    keel::StringRef primary_sort_label,
    keel::u32& col_mask,
    VarTableSortKey& sort_key,
    bool& sort_asc,
    keel::u32 default_col_mask,
    bool* out_header_right_clicked = nullptr
);

} // namespace numkit::ide
