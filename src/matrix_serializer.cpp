#include <numkit/ide/matrix_serializer.hpp>

#include <keel/array.h>
#include <keel/bits.h>
#include <keel/complex.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/math.h>
#include <keel/memory.h>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::i32 resolveCopyPrecision(
    keel::i32 display_prec,
    const MatrixCopySettings& settings
) noexcept {
    return (settings.precision_mode == MatrixCopyPrecisionMode::Custom)
        ? keel::clamp(settings.custom_precision, 0, 15)
        : keel::clamp(display_prec, 0, 15);
}

[[nodiscard]] bool readComplexCell(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col,
    keel::c64& out_z
) noexcept {
    if (tile.dtype != WireDType::Complex64 ||
        local_row >= tile.tile_rows ||
        local_col >= tile.tile_cols) {
        return false;
    }
    const keel::usize idx = keel::as<keel::usize>(local_col) * tile.tile_rows + local_row;
    const keel::usize byte_off = idx * sizeof(keel::c64);
    if (byte_off + sizeof(keel::c64) > tile.raw_bytes.size()) {
        return false;
    }
    keel::mem_copy(&out_z, tile.raw_bytes.data() + byte_off, sizeof(keel::c64));
    return true;
}

void appendNumkitStringLiteral(keel::String& out, keel::StringRef s) {
    out.push_back('"');
    for (keel::usize i = 0u; i < s.size(); ++i) {
        if (s[i] == '"') {
            out.append("\"\"");
        } else {
            out.push_back(s[i]);
        }
    }
    out.push_back('"');
}

void appendNumkitCharLiteral(keel::String& out, keel::StringRef s) {
    out.push_back('\'');
    for (keel::usize i = 0u; i < s.size(); ++i) {
        if (s[i] == '\'') {
            out.append("''");
        } else {
            out.push_back(s[i]);
        }
    }
    out.push_back('\'');
}

void appendCopyCellDelimited(
    keel::String& out,
    const VarTileResponse& tile,
    keel::u32 lr,
    keel::u32 lc,
    NotationMode notation,
    keel::i32 display_prec,
    const MatrixCopySettings& settings,
    char sep_char,
    keel::Arena& scratch
) {
    if (settings.precision_mode == MatrixCopyPrecisionMode::Full) {
        const keel::String cell = formatTileCellForEdit(tile, lr, lc);
        appendDelimitedCell(out, cell.as_ref(), sep_char, false);
        return;
    }
    const keel::i32 prec = resolveCopyPrecision(display_prec, settings);
    scratch.reset();
    const keel::StringRef cell = formatTileCell(tile, lr, lc, notation, prec, scratch);
    appendDelimitedCell(out, cell, sep_char, false);
}

[[nodiscard]] bool isJsonNumberLiteral(keel::StringRef s) noexcept {
    if (s.empty()) {
        return false;
    }
    keel::usize i = 0u;
    if (s[i] == '-') {
        ++i;
        if (i >= s.size()) return false;
    }
    if (s[i] == '0') {
        ++i;
    } else if (s[i] >= '1' && s[i] <= '9') {
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            ++i;
        }
    } else {
        return false;
    }
    if (i < s.size() && s[i] == '.') {
        ++i;
        if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            ++i;
        }
    }
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
            ++i;
        }
        if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            ++i;
        }
    }
    return i == s.size();
}

void appendCopyCellJson(
    keel::String& out,
    const VarTileResponse& tile,
    keel::u32 lr,
    keel::u32 lc,
    NotationMode notation,
    keel::i32 display_prec,
    const MatrixCopySettings& settings,
    keel::Arena& scratch,
    const TableColumnMeta* table_col = nullptr
) {
    if (table_col != nullptr) {
        const keel::usize flat_idx = keel::as<keel::usize>(lc) * tile.tile_rows + lr;
        const keel::u8 cflags = (flat_idx < tile.cell_flags.size()) ? tile.cell_flags[flat_idx] : 0u;
        if ((cflags & kTileCellMissing) != 0u) {
            out.append("null");
            return;
        }
        if (table_col->dtype == WireDType::Logical && table_col->sub_cols == 1u) {
            scratch.reset();
            const keel::StringRef s = formatTileCell(tile, lr, lc, NotationMode::Auto, 4, scratch);
            if (s == "true" || s == "false") {
                out.append(s);
                return;
            }
        }
        if (table_col->is_numeric && table_col->dtype != WireDType::Complex64) {
            scratch.reset();
            const keel::StringRef s = formatTileCell(tile, lr, lc, NotationMode::Auto, 4, scratch);
            if (s == "NaN" || s == "Inf" || s == "-Inf") {
                out.append("null");
                return;
            }
            if (isJsonNumberLiteral(s)) {
                out.append(s);
                return;
            }
        }
        const keel::String cell = formatTileCellForEdit(tile, lr, lc);
        appendJsonEscapedString(out, cell.as_ref());
        return;
    }
    if (tile.dtype == WireDType::Logical) {
        scratch.reset();
        out.append(formatTileCell(tile, lr, lc, NotationMode::Auto, 4, scratch));
        return;
    }
    if (tile.dtype != WireDType::Complex64) {
        keel::f64 v = 0.0;
        bool is_nan = false;
        bool is_inf = false;
        if (extractTileNumericScalar(tile, lr, lc, v, is_nan, is_inf)) {
            if (is_nan || is_inf) {
                out.append("null");
            } else if (settings.precision_mode == MatrixCopyPrecisionMode::Full) {
                const keel::String cell = formatTileCellForEdit(tile, lr, lc);
                out.append(cell);
            } else {
                const keel::i32 prec = resolveCopyPrecision(display_prec, settings);
                scratch.reset();
                out.append(formatTileCell(tile, lr, lc, notation, prec, scratch));
            }
            return;
        }
    }
    if (settings.precision_mode == MatrixCopyPrecisionMode::Full) {
        const keel::String cell = formatTileCellForEdit(tile, lr, lc);
        appendJsonEscapedString(out, cell.as_ref());
        return;
    }
    const keel::i32 prec = resolveCopyPrecision(display_prec, settings);
    scratch.reset();
    appendJsonEscapedString(out, formatTileCell(tile, lr, lc, notation, prec, scratch));
}

void appendCodeFloatPart(
    keel::String& out,
    keel::f64 v,
    NotationMode notation,
    keel::i32 display_prec,
    const MatrixCopySettings& settings,
    keel::Arena& scratch
) {
    if (keel::is_nan(v)) {
        out.append("NaN");
        return;
    }
    if (keel::is_inf(v)) {
        out.append((v < 0.0) ? "-Inf" : "Inf");
        return;
    }
    if (v == 0.0) {
        v = 0.0;
    }
    if (settings.precision_mode == MatrixCopyPrecisionMode::Full) {
        keel::format_into(out, "{:.15g}", v);
        return;
    }
    const keel::i32 prec = resolveCopyPrecision(display_prec, settings);
    scratch.reset();
    out.append(formatNumber(v, notation, prec, scratch));
}

} // namespace

void appendDelimitedCell(
    keel::String& out,
    keel::StringRef cell,
    char sep_char,
    bool force_quote
) {
    bool needs_quote = force_quote;
    if (!needs_quote) {
        for (keel::usize i = 0u; i < cell.size(); ++i) {
            const char ch = cell[i];
            if (ch == sep_char || ch == '"' || ch == '\n' || ch == '\r') {
                needs_quote = true;
                break;
            }
        }
    }
    if (!needs_quote) {
        out.append(cell);
        return;
    }
    out.push_back('"');
    for (keel::usize i = 0u; i < cell.size(); ++i) {
        if (cell[i] == '"') {
            out.append("\"\"");
        } else {
            out.push_back(cell[i]);
        }
    }
    out.push_back('"');
}

void appendJsonEscapedString(keel::String& out, keel::StringRef s) {
    out.push_back('"');
    for (keel::usize i = 0u; i < s.size(); ++i) {
        const char ch = s[i];
        if (ch == '"') out.append("\\\"");
        else if (ch == '\\') out.append("\\\\");
        else if (ch == '\n') out.append("\\n");
        else if (ch == '\r') out.append("\\r");
        else if (ch == '\t') out.append("\\t");
        else out.push_back(ch);
    }
    out.push_back('"');
}

void appendNumkitCodeCell(
    keel::String& out,
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col,
    NotationMode notation,
    keel::i32 display_prec,
    const MatrixCopySettings& settings,
    keel::Arena& scratch
) {
    switch (tile.dtype) {
        case WireDType::String: {
            scratch.reset();
            const keel::StringRef s = formatTileCell(tile, local_row, local_col, NotationMode::Auto, 4, scratch);
            appendNumkitStringLiteral(out, s);
            return;
        }
        case WireDType::Char: {
            const keel::String s = formatTileCellForEdit(tile, local_row, local_col);
            appendNumkitCharLiteral(out, s.as_ref());
            return;
        }
        case WireDType::Logical: {
            scratch.reset();
            out.append(formatTileCell(tile, local_row, local_col, NotationMode::Auto, 4, scratch));
            return;
        }
        case WireDType::Complex64: {
            keel::c64 z{};
            if (!readComplexCell(tile, local_row, local_col, z)) {
                out.append("0");
                return;
            }
            // Non-finite imaginary parts cannot use `NaNi` / `Infi` suffix syntax -> use `complex(re, im)`.
            if (!keel::is_finite(z.im)) {
                out.append("complex(");
                appendCodeFloatPart(out, z.re, notation, display_prec, settings, scratch);
                out.append(", ");
                appendCodeFloatPart(out, z.im, notation, display_prec, settings, scratch);
                out.push_back(')');
                return;
            }
            const keel::f64 re = (z.re == 0.0) ? 0.0 : z.re;
            const keel::f64 abs_im = (z.im == 0.0) ? 0.0 : keel::abs(z.im);
            appendCodeFloatPart(out, re, notation, display_prec, settings, scratch);
            out.push_back((z.im < 0.0) ? '-' : '+');
            appendCodeFloatPart(out, abs_im, notation, display_prec, settings, scratch);
            out.push_back('i');
            return;
        }
        case WireDType::Float64:
        case WireDType::Float32:
        case WireDType::Int8:
        case WireDType::Int16:
        case WireDType::Int32:
        case WireDType::Int64:
        case WireDType::UInt8:
        case WireDType::UInt16:
        case WireDType::UInt32:
        case WireDType::UInt64: {
            if (settings.precision_mode == MatrixCopyPrecisionMode::Full) {
                const keel::String s = formatTileCellForEdit(tile, local_row, local_col);
                out.append((s == "-0") ? keel::StringRef("0") : s.as_ref());
            } else {
                const keel::i32 prec = resolveCopyPrecision(display_prec, settings);
                scratch.reset();
                out.append(formatTileCell(tile, local_row, local_col, notation, prec, scratch));
            }
            return;
        }
        default: {
            scratch.reset();
            const keel::StringRef s = formatTileCell(tile, local_row, local_col, NotationMode::Auto, 4, scratch);
            appendNumkitStringLiteral(out, s);
            return;
        }
    }
}

keel::String serializeMatrixRect(
    keel::u64 rows,
    keel::u64 cols,
    WireDType dtype,
    const MatrixCellLookupFn& lookup,
    NotationMode notation,
    keel::i32 display_prec,
    const MatrixCopySettings& settings,
    keel::ArrayRef<TableColumnMeta> table_cols
) {
    keel::Arena scratch(8192u);
    keel::String out;
    out.reserve(keel::as<keel::usize>(rows) * keel::as<keel::usize>(cols) * 10u + 32u);
    const bool has_table_cols = !table_cols.empty() && table_cols.size() >= keel::as<keel::usize>(cols);

    if (settings.format == MatrixCopyFormat::Code) {
        const char open_br = (dtype == WireDType::Cell) ? '{' : '[';
        const char close_br = (dtype == WireDType::Cell) ? '}' : ']';
        if (rows == 0u || cols == 0u) {
            out.push_back(open_br);
            out.push_back(close_br);
            return out;
        }
        out.push_back(open_br);
        for (keel::u64 r = 0u; r < rows; ++r) {
            if (r > 0u) {
                out.append("; ...\n ");
            }
            for (keel::u64 c = 0u; c < cols; ++c) {
                if (c > 0u) {
                    out.append(", ");
                }
                const MatrixCellLocation loc = lookup(r, c);
                if (loc.tile != nullptr) {
                    appendNumkitCodeCell(
                        out, *loc.tile, loc.local_row, loc.local_col, notation, display_prec, settings, scratch
                    );
                } else {
                    out.append("NaN");
                }
            }
        }
        out.push_back(close_br);
        return out;
    }

    if (settings.format == MatrixCopyFormat::Json) {
        out.append("[\n");
        for (keel::u64 r = 0u; r < rows; ++r) {
            out.append(has_table_cols ? "  {" : "  [");
            for (keel::u64 c = 0u; c < cols; ++c) {
                if (c > 0u) out.append(", ");
                const TableColumnMeta* tc_ptr = has_table_cols
                    ? &table_cols[keel::as<keel::usize>(c)]
                    : nullptr;
                if (tc_ptr != nullptr) {
                    appendJsonEscapedString(out, tc_ptr->name.as_ref());
                    out.append(": ");
                }
                const MatrixCellLocation loc = lookup(r, c);
                if (loc.tile != nullptr) {
                    appendCopyCellJson(
                        out, *loc.tile, loc.local_row, loc.local_col, notation, display_prec, settings, scratch, tc_ptr
                    );
                } else {
                    out.append("null");
                }
            }
            if (has_table_cols) {
                out.append((r + 1u < rows) ? "},\n" : "}\n");
            } else {
                out.append((r + 1u < rows) ? "],\n" : "]\n");
            }
        }
        out.append("]");
        return out;
    }

    const char sep_char = (settings.format == MatrixCopyFormat::Csv) ? ',' : '\t';
    if (has_table_cols) {
        for (keel::u64 c = 0u; c < cols; ++c) {
            if (c > 0u) out.push_back(sep_char);
            appendDelimitedCell(out, table_cols[keel::as<keel::usize>(c)].name.as_ref(), sep_char, false);
        }
        if (rows > 0u) {
            out.push_back('\n');
        }
    }
    for (keel::u64 r = 0u; r < rows; ++r) {
        if (r > 0u) out.push_back('\n');
        for (keel::u64 c = 0u; c < cols; ++c) {
            if (c > 0u) out.push_back(sep_char);
            const MatrixCellLocation loc = lookup(r, c);
            if (loc.tile != nullptr) {
                appendCopyCellDelimited(
                    out, *loc.tile, loc.local_row, loc.local_col, notation, display_prec, settings, sep_char, scratch
                );
            }
        }
    }
    return out;
}

keel::String serializeTileForClipboard(
    const VarTileResponse& tile,
    NotationMode notation,
    keel::i32 display_prec,
    const MatrixCopySettings& settings,
    keel::ArrayRef<TableColumnMeta> table_cols
) {
    const MatrixCellLookupFn lookup = [&tile](keel::u64 r, keel::u64 c) noexcept -> MatrixCellLocation {
        return MatrixCellLocation{&tile, keel::as<keel::u32>(r), keel::as<keel::u32>(c)};
    };
    return serializeMatrixRect(
        tile.tile_rows, tile.tile_cols, tile.dtype, lookup, notation, display_prec, settings, table_cols
    );
}

bool writeMatrixExportFile(
    MatrixExportFormat fmt,
    keel::StringRef file_path,
    keel::StringRef var_name,
    const WorkspaceVarEntry& meta,
    const VarTileResponse& tile,
    keel::String& err_out,
    keel::ArrayRef<TableColumnMeta> table_cols
) {
    const keel::u32 rows = tile.tile_rows;
    const keel::u32 cols = tile.tile_cols;
    const bool has_table_cols = !table_cols.empty() && table_cols.size() >= keel::as<keel::usize>(cols);
    const bool has_row_labels = !tile.row_labels.empty() && tile.row_labels.size() >= keel::as<keel::usize>(rows);

    if (fmt == MatrixExportFormat::NumpyNpy) {
        const keel::String dict = keel::format(
            "{{'descr': '<f8', 'fortran_order': False, 'shape': ({}, {}), }}",
            rows,
            cols
        );
        // Header total (10 bytes preamble + dict + padding + '\n') must be 64-byte aligned.
        const keel::usize unpadded = 10u + dict.size() + 1u;
        const keel::usize rem = unpadded % 64u;
        const keel::usize pad = (rem == 0u) ? 0u : (64u - rem);
        keel::String header = dict.clone();
        for (keel::usize i = 0u; i < pad; ++i) {
            header.push_back(' ');
        }
        header.push_back('\n');

        const keel::usize elem_count = keel::as<keel::usize>(rows) * cols;
        keel::Array<keel::u8> bytes;
        bytes.reserve(10u + header.size() + elem_count * 8u);
        const keel::u8 magic[8] = {0x93u, 'N', 'U', 'M', 'P', 'Y', 1u, 0u};
        bytes.append(keel::ByteRef(magic, 8u));
        keel::u8 hlen[2]{};
        keel::write_le16(hlen, keel::as<keel::u16>(header.size()));
        bytes.append(keel::ByteRef(hlen, 2u));
        bytes.append(keel::ByteRef(reinterpret_cast<const keel::u8*>(header.data()), header.size()));

        keel::u8 fbuf[8]{};
        for (keel::u32 r = 0u; r < rows; ++r) {
            for (keel::u32 c = 0u; c < cols; ++c) {
                keel::f64 v = 0.0;
                bool is_nan = false;
                bool is_inf = false;
                if (!extractTileNumericScalar(tile, r, c, v, is_nan, is_inf)) {
                    v = 0.0;
                }
                keel::write_le64(fbuf, keel::bit_cast<keel::u64>(v));
                bytes.append(keel::ByteRef(fbuf, 8u));
            }
        }
        auto wres = keel::fs_write_file(file_path, bytes.as_ref());
        if (wres.is_err()) {
            err_out = keel::String::from(keel::error_message(wres.error()));
            return false;
        }
        return true;
    }

    keel::Arena scratch(4096u);
    keel::String text;
    if (fmt == MatrixExportFormat::Csv || fmt == MatrixExportFormat::Tsv) {
        const char sep_char = (fmt == MatrixExportFormat::Csv) ? ',' : '\t';
        const bool force_quote = (tile.dtype == WireDType::String || tile.dtype == WireDType::Char);
        if (has_table_cols) {
            if (has_row_labels) {
                appendDelimitedCell(text, "Row", sep_char, false);
                if (cols > 0u) text.push_back(sep_char);
            }
            for (keel::u32 c = 0u; c < cols; ++c) {
                if (c > 0u) text.push_back(sep_char);
                appendDelimitedCell(text, table_cols[c].name.as_ref(), sep_char, false);
            }
            if (rows > 0u) text.push_back('\n');
        }
        for (keel::u32 r = 0u; r < rows; ++r) {
            if (r > 0u) text.push_back('\n');
            if (has_row_labels) {
                appendDelimitedCell(text, tile.row_labels[r].as_ref(), sep_char, false);
                if (cols > 0u) text.push_back(sep_char);
            }
            for (keel::u32 c = 0u; c < cols; ++c) {
                if (c > 0u) text.push_back(sep_char);
                const keel::String cell = formatTileCellForEdit(tile, r, c);
                appendDelimitedCell(text, cell.as_ref(), sep_char, force_quote);
            }
        }
    } else if (fmt == MatrixExportFormat::Json) {
        text.append("{\n  \"name\": ");
        appendJsonEscapedString(text, var_name);
        text.append(",\n  \"class\": ");
        appendJsonEscapedString(text, meta.class_name.as_ref());
        text.append(",\n  \"dims\": [");
        for (keel::usize i = 0u; i < meta.dims.size(); ++i) {
            if (i > 0u) text.append(", ");
            keel::format_into(text, "{}", meta.dims[i]);
        }
        text.append("]");
        if (has_table_cols) {
            text.append(",\n  \"columns\": [");
            for (keel::u32 c = 0u; c < cols; ++c) {
                if (c > 0u) text.append(", ");
                appendJsonEscapedString(text, table_cols[c].name.as_ref());
            }
            text.append("]");
        }
        if (has_row_labels) {
            text.append(",\n  \"rowNames\": [");
            for (keel::u32 r = 0u; r < rows; ++r) {
                if (r > 0u) text.append(", ");
                appendJsonEscapedString(text, tile.row_labels[r].as_ref());
            }
            text.append("]");
        }
        text.append(",\n  \"data\": [\n");
        const MatrixCopySettings full_json{MatrixCopyFormat::Json, MatrixCopyPrecisionMode::Full, 15};
        for (keel::u32 r = 0u; r < rows; ++r) {
            text.append(has_table_cols ? "    {" : "    [");
            for (keel::u32 c = 0u; c < cols; ++c) {
                if (c > 0u) text.append(", ");
                const TableColumnMeta* tc_ptr = has_table_cols ? &table_cols[c] : nullptr;
                if (tc_ptr != nullptr) {
                    appendJsonEscapedString(text, tc_ptr->name.as_ref());
                    text.append(": ");
                }
                appendCopyCellJson(text, tile, r, c, NotationMode::Auto, 4, full_json, scratch, tc_ptr);
            }
            if (has_table_cols) {
                text.append((r + 1u < rows) ? "},\n" : "}\n");
            } else {
                text.append((r + 1u < rows) ? "],\n" : "]\n");
            }
        }
        text.append("  ]\n}\n");
    } else if (fmt == MatrixExportFormat::NumkitScript) {
        const MatrixCopySettings full_code{MatrixCopyFormat::Code, MatrixCopyPrecisionMode::Full, 15};
        keel::format_into(text, "% NumKit export\n{} = [\n", var_name);
        for (keel::u32 r = 0u; r < rows; ++r) {
            text.append("  ");
            for (keel::u32 c = 0u; c < cols; ++c) {
                if (c > 0u) text.append(", ");
                appendNumkitCodeCell(text, tile, r, c, NotationMode::Auto, 4, full_code, scratch);
            }
            text.append((r + 1u < rows) ? ";\n" : "\n");
        }
        text.append("];\n");
    }

    auto wres = keel::fs_write_text(file_path, text.as_ref());
    if (wres.is_err()) {
        err_out = keel::String::from(keel::error_message(wres.error()));
        return false;
    }
    return true;
}

} // namespace numkit::ide
