#pragma once

#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide {

/// Scientific numeric notation mode for matrix cells (matches reference `fixed | exp | auto`).
enum class NotationMode : keel::u8 {
    Fixed = 0,
    Exp = 1,
    Auto = 2
};

/// Clipboard copy serialization format for `MatrixGridView`.
enum class MatrixCopyFormat : keel::u8 {
    Csv = 0,
    Tsv = 1,
    Json = 2,
    Code = 3
};

/// Numeric precision mode used when copying cells to the clipboard.
enum class MatrixCopyPrecisionMode : keel::u8 {
    Full = 0,    ///< Lossless full precision (`%.15g` for float64, exact ints)
    Display = 1, ///< Matches active toolbar `NOTATION` + `PRECISION` slider
    Custom = 2   ///< Uses active toolbar `NOTATION` with `custom_precision` digits (0..15)
};

/// User-configurable clipboard copy settings shared across inspector sessions.
struct MatrixCopySettings {
    MatrixCopyFormat format = MatrixCopyFormat::Csv;
    MatrixCopyPrecisionMode precision_mode = MatrixCopyPrecisionMode::Full;
    keel::i32 custom_precision = 6;

    [[nodiscard]] bool operator==(const MatrixCopySettings& other) const noexcept {
        return format == other.format &&
               precision_mode == other.precision_mode &&
               custom_precision == other.custom_precision;
    }
    [[nodiscard]] bool operator!=(const MatrixCopySettings& other) const noexcept {
        return !(*this == other);
    }
};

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

inline constexpr keel::u32 kOrderStatBarMask =
    keel::to_underlying(StatBarFlag::Median) |
    keel::to_underlying(StatBarFlag::Mode);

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

/// Canonical descriptor for a selectable summary statistic in `MatrixGridView` and `IdeSessionState`.
struct StatBarMetricSpec {
    StatBarFlag flag;
    keel::StringRef key;
};

inline constexpr StatBarMetricSpec kStatBarMetrics[9] = {
    {StatBarFlag::Min,    "min"},
    {StatBarFlag::Max,    "max"},
    {StatBarFlag::Range,  "range"},
    {StatBarFlag::Mean,   "mean"},
    {StatBarFlag::Median, "median"},
    {StatBarFlag::Mode,   "mode"},
    {StatBarFlag::Var,    "var"},
    {StatBarFlag::Std,    "std"},
    {StatBarFlag::Count,  "n"},
};

/// User-configurable summary statistics strip settings shared across inspector sessions.
struct MatrixStatsSettings {
    bool visible = false;
    keel::u32 mask = kDefaultStatBarMask;

    [[nodiscard]] bool operator==(const MatrixStatsSettings& other) const noexcept {
        return visible == other.visible && mask == other.mask;
    }
    [[nodiscard]] bool operator!=(const MatrixStatsSettings& other) const noexcept {
        return !(*this == other);
    }
};

inline constexpr keel::i32 kMinInspectorColChars = 6;
inline constexpr keel::i32 kMaxInspectorColChars = 48;
inline constexpr keel::i32 kDefaultNumericColChars = 10;
inline constexpr keel::i32 kDefaultCellColChars = 18;

/// Active display mode for `CellArray` and `StructArray` variables in the Variable Inspector (`Grid` vs `List`).
enum class InspectorArrayViewMode : keel::u8 {
    Grid = 0,
    List = 1
};
using InspectorCellViewMode = InspectorArrayViewMode;

/// Active display mode for `table` and `timetable` variables in the Variable Inspector (`Data` vs `Columns`).
enum class InspectorTableViewMode : keel::u8 {
    Data = 0,
    Columns = 1
};

/// Persisted global column widths (in monospace characters) configured via the inspector toolbar slider
/// (manual per-column drags and auto-fit overrides remain transient).
struct InspectorColumnWidthSettings {
    keel::i32 numeric_chars = kDefaultNumericColChars;
    keel::i32 cell_chars = kDefaultCellColChars;

    [[nodiscard]] bool operator==(const InspectorColumnWidthSettings& other) const noexcept {
        return numeric_chars == other.numeric_chars && cell_chars == other.cell_chars;
    }
    [[nodiscard]] bool operator!=(const InspectorColumnWidthSettings& other) const noexcept {
        return !(*this == other);
    }
};

/// Converts a column width in monospace characters into logical pixels (`chars * mono_char_px + cell_padding`).
[[nodiscard]] keel::f32 inspectorCharsToPx(keel::i32 chars, keel::f32 mono_char_px) noexcept;

/// Bitmask flags controlling optional columns in `WorkspacePanel`, `StructScalar`, and `CellArray (List)`.
enum class VarTableColFlag : keel::u32 {
    None   = 0u,
    Value  = 1u << 0u,
    Size   = 1u << 1u,
    Bytes  = 1u << 2u,
    Class  = 1u << 3u,
    Min    = 1u << 4u,
    Max    = 1u << 5u,
    Range  = 1u << 6u,
    Mean   = 1u << 7u,
    Median = 1u << 8u,
    Mode   = 1u << 9u,
    Var    = 1u << 10u,
    Std    = 1u << 11u,
    Count  = 1u << 12u,
};

inline constexpr keel::usize kVarTableColCount = 13u;
inline constexpr keel::usize kVarTableCoreColCount = 4u;
inline constexpr keel::u32 kAllVarTableColMask = (1u << 13u) - 1u;

inline constexpr keel::u32 kVarTableOrderStatsColMask =
    keel::to_underlying(VarTableColFlag::Median) |
    keel::to_underlying(VarTableColFlag::Mode);

inline constexpr keel::u32 kVarTableStatsColMask =
    kAllVarTableColMask & ~(
        keel::to_underlying(VarTableColFlag::Value) |
        keel::to_underlying(VarTableColFlag::Size) |
        keel::to_underlying(VarTableColFlag::Bytes) |
        keel::to_underlying(VarTableColFlag::Class)
    );

inline constexpr keel::u32 kDefaultWorkspaceColMask =
    keel::to_underlying(VarTableColFlag::Value) |
    keel::to_underlying(VarTableColFlag::Size) |
    keel::to_underlying(VarTableColFlag::Class) |
    keel::to_underlying(VarTableColFlag::Min) |
    keel::to_underlying(VarTableColFlag::Max);

inline constexpr keel::u32 kDefaultInspectorListColMask =
    keel::to_underlying(VarTableColFlag::Value) |
    keel::to_underlying(VarTableColFlag::Size) |
    keel::to_underlying(VarTableColFlag::Bytes) |
    keel::to_underlying(VarTableColFlag::Class);

/// Canonical descriptor for an optional column in variable/struct/cell-list tables.
struct VarTableColSpec {
    VarTableColFlag flag;
    keel::StringRef title;
    keel::StringRef json_key;
};

inline constexpr VarTableColSpec kVarTableCols[kVarTableColCount] = {
    {VarTableColFlag::Value,  "Value",  "Value"},
    {VarTableColFlag::Size,   "Size",   "Size"},
    {VarTableColFlag::Bytes,  "Bytes",  "Bytes"},
    {VarTableColFlag::Class,  "Class",  "Class"},
    {VarTableColFlag::Min,    "Min",    "Min"},
    {VarTableColFlag::Max,    "Max",    "Max"},
    {VarTableColFlag::Range,  "Range",  "Range"},
    {VarTableColFlag::Mean,   "Mean",   "Mean"},
    {VarTableColFlag::Median, "Median", "Median"},
    {VarTableColFlag::Mode,   "Mode",   "Mode"},
    {VarTableColFlag::Var,    "Var",    "Var"},
    {VarTableColFlag::Std,    "Std",    "Std"},
    {VarTableColFlag::Count,  "N",      "N"},
};

/// Returns lowercase segmented label for a `NotationMode` (`"fixed"`, `"exp"`, `"auto"`).
[[nodiscard]] keel::StringRef notationModeLabel(NotationMode mode) noexcept;

/// Returns uppercase display label for a `MatrixCopyFormat` (`"CSV"`, `"TSV"`, `"JSON"`).
[[nodiscard]] keel::StringRef matrixCopyFormatLabel(MatrixCopyFormat fmt) noexcept;

/// Formats dimension tuple (e.g., "24x24x24") into arena memory.
[[nodiscard]] keel::StringRef formatDims(keel::ArrayRef<keel::u64> dims, keel::Arena& arena);

/// Formats a 0-based column-major linear index as 1-based multi-dimensional subscript
/// (e.g., `(1,2)` or `{2,1,3}`) using `dims` into `arena`.
[[nodiscard]] keel::StringRef formatMultiDimSubscript(
    keel::u64 lin_idx,
    keel::ArrayRef<keel::u64> dims,
    char open_ch,
    char close_ch,
    keel::Arena& arena
);

/// Formats byte count (e.g., "40.0 KB", "1.5 MB") into arena memory.
[[nodiscard]] keel::StringRef formatBytes(keel::u64 bytes, keel::Arena& arena);

/// Formats a floating-point value using the active scientific notation & precision (0..8).
[[nodiscard]] keel::StringRef formatNumber(
    keel::f64 val,
    NotationMode mode,
    keel::i32 precision,
    keel::Arena& arena
);

/// Formats a summary statistic value into arena memory (or "-" when invalid).
[[nodiscard]] keel::StringRef formatStat(keel::f64 val, bool valid, keel::Arena& arena);

/// Formats a single cell at `(local_row, local_col)` inside `tile` into `arena` using zero JSON.
[[nodiscard]] keel::StringRef formatTileCell(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col,
    NotationMode mode,
    keel::i32 precision,
    keel::Arena& arena
);

/// Owned `keel::String` variant for populating cell edit buffers (uses full precision for floats).
[[nodiscard]] keel::String formatTileCellForEdit(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col
);

/// Formats an edited cell string into a NumKit/MATLAB RHS expression respecting `dtype` quoting.
[[nodiscard]] keel::String formatCellInputToRhs(keel::StringRef input, WireDType dtype);

/// Extracts a scalar magnitude (`out_val`) and NaN/Inf flags from a numeric/logical/complex tile cell.
/// Returns `false` if the cell is out of bounds or non-numeric (`String`, `Cell`, `Struct`, etc.).
[[nodiscard]] bool extractTileNumericScalar(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col,
    keel::f64& out_val,
    bool& out_is_nan,
    bool& out_is_inf
) noexcept;

/// Computes total number of 2D slices = product of `dims[2..]` (1 for <= 2D).
[[nodiscard]] keel::u64 computePageCount(keel::ArrayRef<keel::u64> dims) noexcept;

/// Converts a 0-based linear page index into 0-based subscripts for `dims[2..]` (column-major).
void pageToSliceSubs(
    keel::u64 page,
    keel::ArrayRef<keel::u64> dims,
    keel::Array<keel::u64>& out_subs
);

/// Converts 0-based subscripts for `dims[2..]` into a 0-based linear page index (column-major).
[[nodiscard]] keel::u64 sliceSubsToPage(
    keel::ArrayRef<keel::u64> subs,
    keel::ArrayRef<keel::u64> dims
) noexcept;

/// Returns `true` for supported HDF5-based data file extensions (`.h5`, `.hdf5`, `.nde`).
[[nodiscard]] bool isHdf5FileExtension(keel::StringRef ext) noexcept;

/// Builds a canonical virtual inspector root (`h5://<normalized_file_path>`) for an HDF5/NDE file.
[[nodiscard]] keel::String makeHdf5InspectRoot(keel::StringRef file_path);

/// Serializes drill-in `InspectStep` sequence into `"f:arr;e:1;f:mat"` CLI/IPC format.
[[nodiscard]] keel::String encodeInspectPath(keel::ArrayRef<InspectStep> path);

/// Parses `"f:arr;e:1;f:mat"` back into `InspectStep` sequence.
[[nodiscard]] keel::Array<InspectStep> decodeInspectPath(keel::StringRef encoded);

/// Builds canonical inspector expression target such as `"V"`, `"s.arr(2).mat"`, or `"h5://C:/a.nde#/Public/Setup#@json:Setup"`.
[[nodiscard]] keel::String formatInspectTargetTitle(
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path
);

/// Builds a concise window/display title (`<basename>` or `<basename> — /Public/Groups/0` for `h5://` roots).
[[nodiscard]] keel::String formatInspectDisplayTitle(
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path
);

/// Generates a script command that loads the addressed HDF5 group/dataset/JSON/attribute into Workspace,
/// returning the destination variable name in `out_var_name`. Returns empty string if `root_name` is not `h5://`.
[[nodiscard]] keel::String buildHdf5LoadToWorkspaceCommand(
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    keel::String& out_var_name,
    bool target_is_group = false
);

/// Parses an inspector expression path such as `"V"`, `"s.arr(2).mat"`, `"c{1}.x"`, or `"h5://..."`
/// into `out_root` and 0-based `out_path` steps. Returns `false` on malformed syntax.
[[nodiscard]] bool parseInspectExpressionPath(
    keel::StringRef expr,
    keel::String& out_root,
    keel::Array<InspectStep>& out_path
);

} // namespace numkit::ide
