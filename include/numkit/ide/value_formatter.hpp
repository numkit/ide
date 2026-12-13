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

/// Returns lowercase segmented label for a `NotationMode` (`"fixed"`, `"exp"`, `"auto"`).
[[nodiscard]] keel::StringRef notationModeLabel(NotationMode mode) noexcept;

/// Returns uppercase display label for a `MatrixCopyFormat` (`"CSV"`, `"TSV"`, `"JSON"`).
[[nodiscard]] keel::StringRef matrixCopyFormatLabel(MatrixCopyFormat fmt) noexcept;

/// Formats dimension tuple (e.g., "24x24x24") into arena memory.
[[nodiscard]] keel::StringRef formatDims(keel::ArrayRef<keel::u64> dims, keel::Arena& arena);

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

/// Serializes drill-in `InspectStep` sequence into `"f:arr;e:1;f:mat"` CLI/IPC format.
[[nodiscard]] keel::String encodeInspectPath(keel::ArrayRef<InspectStep> path);

/// Parses `"f:arr;e:1;f:mat"` back into `InspectStep` sequence.
[[nodiscard]] keel::Array<InspectStep> decodeInspectPath(keel::StringRef encoded);

/// Builds human-readable expression title such as `"V"` or `"s.arr(2).mat"`.
[[nodiscard]] keel::String formatInspectTargetTitle(
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path
);

/// Parses a MATLAB-style inspector expression path such as `"V"`, `"s.arr(2).mat"`, or `"c{1}.x"`
/// into `out_root` and 0-based `out_path` steps. Returns `false` on malformed syntax.
[[nodiscard]] bool parseInspectExpressionPath(
    keel::StringRef expr,
    keel::String& out_root,
    keel::Array<InspectStep>& out_path
);

} // namespace numkit::ide
