#pragma once

#include <keel/arena.h>
#include <keel/core.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide {

/// Display notation for numeric matrix cells.
enum class NumericFormat : keel::u8 {
    Short = 0,
    Long,
    Compact,
    Scientific,
    Hex
};

/// Returns human-readable display name for a `NumericFormat` preset.
[[nodiscard]] keel::StringRef numericFormatLabel(NumericFormat fmt) noexcept;

/// Formats dimension tuple (e.g., "100x50x3") into arena memory.
[[nodiscard]] keel::StringRef formatDims(keel::ArrayRef<keel::u64> dims, keel::Arena& arena);

/// Formats byte count (e.g., "40.0 KB", "1.5 MB") into arena memory.
[[nodiscard]] keel::StringRef formatBytes(keel::u64 bytes, keel::Arena& arena);

/// Formats a summary statistic value into arena memory (or "-" when invalid).
[[nodiscard]] keel::StringRef formatStat(keel::f64 val, bool valid, keel::Arena& arena);

/// Formats a single cell at `(local_row, local_col)` inside `tile` into `arena` using zero JSON.
[[nodiscard]] keel::StringRef formatTileCell(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col,
    NumericFormat fmt,
    keel::Arena& arena
);

/// Owned `keel::String` variant for populating cell edit buffers (uses full precision for floats).
[[nodiscard]] keel::String formatTileCellForEdit(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col
);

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

} // namespace numkit::ide
