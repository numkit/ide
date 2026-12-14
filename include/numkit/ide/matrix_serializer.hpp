#pragma once

#include <keel/arena.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

/// Supported file export formats for the Variable Inspector matrix viewer.
enum class MatrixExportFormat : keel::u8 {
    Csv = 0,
    Tsv = 1,
    Json = 2,
    NumkitScript = 3,
    NumpyNpy = 4
};

/// Resolved tile cell coordinates returned by a `MatrixCellLookupFn`.
struct MatrixCellLocation {
    const VarTileResponse* tile = nullptr;
    keel::u32 local_row = 0u;
    keel::u32 local_col = 0u;
};

/// Callback mapping 0-based `(row, col)` inside a serialized rectangle to a cached or fetched tile cell.
using MatrixCellLookupFn = keel::Function<MatrixCellLocation(keel::u64 row, keel::u64 col)>;

/// Appends a single cell value with RFC 4180 CSV/TSV quoting whenever needed (or when `force_quote` is true).
void appendDelimitedCell(
    keel::String& out,
    keel::StringRef cell,
    char sep_char,
    bool force_quote = false
);

/// Appends a double-quoted JSON-escaped UTF-8 string.
void appendJsonEscapedString(keel::String& out, keel::StringRef s);

/// Appends a single cell formatted as a valid NumKit/MATLAB code literal (`1+0i`, `NaN`, `true`, `"str"`, `'a'`).
void appendNumkitCodeCell(
    keel::String& out,
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col,
    NotationMode notation,
    keel::i32 display_prec,
    const MatrixCopySettings& settings,
    keel::Arena& scratch
);

/// Unified clipboard serializer for any 2D cell source (single IPC tile or virtualized `TileCache` rect).
/// When `table_cols` is non-empty, CSV/TSV emit a leading header row and JSON emits an array of typed row objects.
[[nodiscard]] keel::String serializeMatrixRect(
    keel::u64 rows,
    keel::u64 cols,
    WireDType dtype,
    const MatrixCellLookupFn& lookup,
    NotationMode notation,
    keel::i32 display_prec,
    const MatrixCopySettings& settings,
    keel::ArrayRef<TableColumnMeta> table_cols = {}
);

/// Serializes an entire `VarTileResponse` for clipboard copy using the active `MatrixCopySettings`.
[[nodiscard]] keel::String serializeTileForClipboard(
    const VarTileResponse& tile,
    NotationMode notation,
    keel::i32 display_prec,
    const MatrixCopySettings& settings,
    keel::ArrayRef<TableColumnMeta> table_cols = {}
);

/// Writes an entire 2D tile slice to disk in the requested `MatrixExportFormat`.
/// When `table_cols` is non-empty, CSV/TSV include column headers (and row names if present) and JSON emits typed row objects with `"columns"`.
[[nodiscard]] bool writeMatrixExportFile(
    MatrixExportFormat fmt,
    keel::StringRef file_path,
    keel::StringRef var_name,
    const WorkspaceVarEntry& meta,
    const VarTileResponse& tile,
    keel::String& err_out,
    keel::ArrayRef<TableColumnMeta> table_cols = {}
);

} // namespace numkit::ide
