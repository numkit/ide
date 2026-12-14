#include <numkit/ide/value_formatter.hpp>

#include <keel/complex.h>
#include <keel/format.h>
#include <keel/math.h>
#include <keel/memory.h>
#include <keel/number.h>

namespace numkit::ide {

namespace {

template <typename T>
[[nodiscard]] bool readTileTyped(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col,
    T& out_val
) noexcept {
    if (local_row >= tile.tile_rows || local_col >= tile.tile_cols) {
        return false;
    }
    const keel::usize idx = keel::as<keel::usize>(local_col) * tile.tile_rows + local_row;
    const keel::usize byte_off = idx * sizeof(T);
    if (byte_off + sizeof(T) > tile.raw_bytes.size()) {
        return false;
    }
    keel::mem_copy(&out_val, tile.raw_bytes.data() + byte_off, sizeof(T));
    return true;
}

[[nodiscard]] keel::StringRef formatFixedArena(keel::f64 v, keel::i32 prec, keel::Arena& arena) {
    switch (keel::clamp(prec, 0, 15)) {
        case 0:  return keel::format_arena(arena, "{:.0f}", v);
        case 1:  return keel::format_arena(arena, "{:.1f}", v);
        case 2:  return keel::format_arena(arena, "{:.2f}", v);
        case 3:  return keel::format_arena(arena, "{:.3f}", v);
        case 4:  return keel::format_arena(arena, "{:.4f}", v);
        case 5:  return keel::format_arena(arena, "{:.5f}", v);
        case 6:  return keel::format_arena(arena, "{:.6f}", v);
        case 7:  return keel::format_arena(arena, "{:.7f}", v);
        case 8:  return keel::format_arena(arena, "{:.8f}", v);
        case 9:  return keel::format_arena(arena, "{:.9f}", v);
        case 10: return keel::format_arena(arena, "{:.10f}", v);
        case 11: return keel::format_arena(arena, "{:.11f}", v);
        case 12: return keel::format_arena(arena, "{:.12f}", v);
        case 13: return keel::format_arena(arena, "{:.13f}", v);
        case 14: return keel::format_arena(arena, "{:.14f}", v);
        default: return keel::format_arena(arena, "{:.15f}", v);
    }
}

[[nodiscard]] keel::StringRef formatExpArena(keel::f64 v, keel::i32 prec, keel::Arena& arena) {
    switch (keel::clamp(prec, 0, 15)) {
        case 0:  return keel::format_arena(arena, "{:.0e}", v);
        case 1:  return keel::format_arena(arena, "{:.1e}", v);
        case 2:  return keel::format_arena(arena, "{:.2e}", v);
        case 3:  return keel::format_arena(arena, "{:.3e}", v);
        case 4:  return keel::format_arena(arena, "{:.4e}", v);
        case 5:  return keel::format_arena(arena, "{:.5e}", v);
        case 6:  return keel::format_arena(arena, "{:.6e}", v);
        case 7:  return keel::format_arena(arena, "{:.7e}", v);
        case 8:  return keel::format_arena(arena, "{:.8e}", v);
        case 9:  return keel::format_arena(arena, "{:.9e}", v);
        case 10: return keel::format_arena(arena, "{:.10e}", v);
        case 11: return keel::format_arena(arena, "{:.11e}", v);
        case 12: return keel::format_arena(arena, "{:.12e}", v);
        case 13: return keel::format_arena(arena, "{:.13e}", v);
        case 14: return keel::format_arena(arena, "{:.14e}", v);
        default: return keel::format_arena(arena, "{:.15e}", v);
    }
}

[[nodiscard]] keel::StringRef formatComplexArena(
    keel::c64 z,
    NotationMode mode,
    keel::i32 precision,
    keel::Arena& arena
) {
    const keel::StringRef re_s = formatNumber(z.re, mode, precision, arena);
    const keel::f64 abs_im = keel::abs(z.im);
    const keel::StringRef im_s = formatNumber(abs_im, mode, precision, arena);
    const char sign = (z.im < 0.0) ? '-' : '+';
    return keel::format_arena(arena, "{}{}{}i", re_s, sign, im_s);
}

[[nodiscard]] keel::StringRef trimAscii(keel::StringRef s) noexcept {
    keel::usize a = 0u;
    keel::usize b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) {
        ++a;
    }
    while (b > a && (s[b - 1u] == ' ' || s[b - 1u] == '\t' || s[b - 1u] == '\r' || s[b - 1u] == '\n')) {
        --b;
    }
    return s.substr(a, b - a);
}

} // namespace

keel::StringRef notationModeLabel(NotationMode mode) noexcept {
    switch (mode) {
        case NotationMode::Fixed: return "fixed";
        case NotationMode::Exp:   return "exp";
        case NotationMode::Auto:  return "auto";
    }
    return "fixed";
}

keel::StringRef matrixCopyFormatLabel(MatrixCopyFormat fmt) noexcept {
    switch (fmt) {
        case MatrixCopyFormat::Csv:  return "CSV";
        case MatrixCopyFormat::Tsv:  return "TSV";
        case MatrixCopyFormat::Json: return "JSON";
        case MatrixCopyFormat::Code: return "Code";
    }
    return "CSV";
}

keel::StringRef formatDims(keel::ArrayRef<keel::u64> dims, keel::Arena& arena) {
    if (dims.empty()) {
        return "0x0";
    }
    if (dims.size() == 1u) {
        return keel::format_arena(arena, "{}x1", dims[0u]);
    }
    keel::StringRef acc = keel::format_arena(arena, "{}", dims[0u]);
    for (keel::usize i = 1u; i < dims.size(); ++i) {
        acc = keel::format_arena(arena, "{}x{}", acc, dims[i]);
    }
    return acc;
}

keel::StringRef formatBytes(keel::u64 bytes, keel::Arena& arena) {
    if (bytes < 1024ULL) {
        return keel::format_arena(arena, "{} B", bytes);
    }
    const keel::f64 kb = keel::as<keel::f64>(bytes) / 1024.0;
    if (kb < 1024.0) {
        return keel::format_arena(arena, "{:.1f} KB", kb);
    }
    const keel::f64 mb = kb / 1024.0;
    if (mb < 1024.0) {
        return keel::format_arena(arena, "{:.2f} MB", mb);
    }
    const keel::f64 gb = mb / 1024.0;
    return keel::format_arena(arena, "{:.2f} GB", gb);
}

keel::StringRef formatNumber(
    keel::f64 val,
    NotationMode mode,
    keel::i32 precision,
    keel::Arena& arena
) {
    if (keel::is_nan(val)) return "NaN";
    if (keel::is_inf(val)) return (val < 0.0) ? "-Inf" : "Inf";
    if (val == 0.0) val = 0.0; // normalize -0.0

    switch (mode) {
        case NotationMode::Fixed:
            return formatFixedArena(val, precision, arena);
        case NotationMode::Exp:
            return formatExpArena(val, precision, arena);
        case NotationMode::Auto:
        default: {
            if (val == 0.0) {
                return "0";
            }
            const keel::f64 av = keel::abs(val);
            if (av < 10000.0 && keel::floor(val) == val) {
                return keel::format_arena(arena, "{}", keel::as<keel::i64>(val));
            }
            if (av >= 1e5 || (av > 0.0 && av < 1e-3)) {
                return formatExpArena(val, precision, arena);
            }
            return formatFixedArena(val, precision, arena);
        }
    }
}

keel::StringRef formatStat(keel::f64 val, bool valid, keel::Arena& arena) {
    if (!valid || !keel::is_finite(val)) {
        return "-";
    }
    if (val == 0.0) {
        return "0";
    }
    const keel::f64 av = keel::abs(val);
    if (av < 1e-3 || av >= 1e6) {
        return keel::format_arena(arena, "{:.2e}", val);
    }
    if (av < 1e15 && keel::floor(val) == val) {
        return keel::format_arena(arena, "{}", keel::as<keel::i64>(val));
    }
    return keel::format_arena(arena, "{:.5g}", val);
}

keel::StringRef formatTileCell(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col,
    NotationMode mode,
    keel::i32 precision,
    keel::Arena& arena
) {
    if (local_row >= tile.tile_rows || local_col >= tile.tile_cols) {
        return {};
    }

    switch (tile.dtype) {
        case WireDType::Float64: {
            keel::f64 v = 0.0;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return formatNumber(v, mode, precision, arena);
        }
        case WireDType::Float32: {
            keel::f32 v = 0.0f;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return formatNumber(keel::as<keel::f64>(v), mode, precision, arena);
        }
        case WireDType::Complex64: {
            keel::c64 z{};
            if (!readTileTyped(tile, local_row, local_col, z)) return {};
            return formatComplexArena(z, mode, precision, arena);
        }
        case WireDType::Logical: {
            keel::u8 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (v != 0u) ? "true" : "false";
        }
        case WireDType::Char: {
            keel::u8 ch = 0u;
            if (!readTileTyped(tile, local_row, local_col, ch)) return {};
            const char raw[2] = {static_cast<char>(ch), '\0'};
            return keel::format_arena(arena, "{}", raw);
        }
        case WireDType::Int8: {
            keel::i8 v = 0;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (mode == NotationMode::Exp)
                ? formatExpArena(keel::as<keel::f64>(v), precision, arena)
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::Int16: {
            keel::i16 v = 0;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (mode == NotationMode::Exp)
                ? formatExpArena(keel::as<keel::f64>(v), precision, arena)
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::Int32: {
            keel::i32 v = 0;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (mode == NotationMode::Exp)
                ? formatExpArena(keel::as<keel::f64>(v), precision, arena)
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::Int64: {
            keel::i64 v = 0;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (mode == NotationMode::Exp)
                ? formatExpArena(keel::as<keel::f64>(v), precision, arena)
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::UInt8: {
            keel::u8 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (mode == NotationMode::Exp)
                ? formatExpArena(keel::as<keel::f64>(v), precision, arena)
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::UInt16: {
            keel::u16 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (mode == NotationMode::Exp)
                ? formatExpArena(keel::as<keel::f64>(v), precision, arena)
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::UInt32: {
            keel::u32 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (mode == NotationMode::Exp)
                ? formatExpArena(keel::as<keel::f64>(v), precision, arena)
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::UInt64: {
            keel::u64 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (mode == NotationMode::Exp)
                ? formatExpArena(keel::as<keel::f64>(v), precision, arena)
                : keel::format_arena(arena, "{}", v);
        }
        default: {
            const keel::usize idx = keel::as<keel::usize>(local_col) * tile.tile_rows + local_row;
            if (idx < tile.string_cells.size()) {
                return tile.string_cells[idx].as_ref();
            }
            return {};
        }
    }
}

keel::String formatTileCellForEdit(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col
) {
    auto formatExactFloat = [](keel::f64 v, bool is_f32) -> keel::String {
        if (keel::is_nan(v)) return keel::String::from("NaN");
        if (keel::is_inf(v)) return keel::String::from((v < 0.0) ? "-Inf" : "Inf");
        if (v == 0.0) v = 0.0; // normalize -0.0
        return is_f32 ? keel::format("{:.8g}", v) : keel::format("{:.15g}", v);
    };

    keel::Arena scratch(1024u);
    switch (tile.dtype) {
        case WireDType::Float64: {
            keel::f64 v = 0.0;
            if (readTileTyped(tile, local_row, local_col, v)) {
                return formatExactFloat(v, false);
            }
            return {};
        }
        case WireDType::Float32: {
            keel::f32 v = 0.0f;
            if (readTileTyped(tile, local_row, local_col, v)) {
                return formatExactFloat(keel::as<keel::f64>(v), true);
            }
            return {};
        }
        case WireDType::Complex64: {
            keel::c64 z{};
            if (readTileTyped(tile, local_row, local_col, z)) {
                const keel::String re = formatExactFloat(z.re, false);
                if (!keel::is_finite(z.im)) {
                    const keel::String im = formatExactFloat(z.im, false);
                    return keel::format("complex({}, {})", re, im);
                }
                const keel::f64 abs_im = (z.im == 0.0) ? 0.0 : keel::abs(z.im);
                const keel::String im = formatExactFloat(abs_im, false);
                return keel::format("{}{}{}i", re, (z.im < 0.0) ? "-" : "+", im);
            }
            return {};
        }
        case WireDType::Char: {
            keel::u8 ch = 0u;
            if (readTileTyped(tile, local_row, local_col, ch)) {
                const char s[2] = {static_cast<char>(ch), '\0'};
                return keel::String::from(s);
            }
            return {};
        }
        case WireDType::String: {
            const keel::StringRef raw = formatTileCell(tile, local_row, local_col, NotationMode::Auto, 4, scratch);
            return keel::String::from(raw);
        }
        default:
            return keel::String::from(formatTileCell(tile, local_row, local_col, NotationMode::Auto, 4, scratch));
    }
}

keel::String formatCellInputToRhs(keel::StringRef input, WireDType dtype) {
    if (dtype == WireDType::Char) {
        const keel::StringRef trimmed = trimAscii(input);
        if (trimmed.size() >= 2u && trimmed.front() == '\'' && trimmed.back() == '\'') {
            return keel::String::from(trimmed);
        }
        keel::String out;
        out.push_back('\'');
        for (keel::usize i = 0u; i < input.size(); ++i) {
            if (input[i] == '\'') out.append("''");
            else out.push_back(input[i]);
        }
        out.push_back('\'');
        return out;
    }
    if (dtype == WireDType::String) {
        const keel::StringRef trimmed = trimAscii(input);
        if (trimmed.size() >= 2u && trimmed.front() == '"' && trimmed.back() == '"') {
            return keel::String::from(trimmed);
        }
        keel::String out;
        out.push_back('"');
        for (keel::usize i = 0u; i < input.size(); ++i) {
            if (input[i] == '"') out.append("\"\"");
            else out.push_back(input[i]);
        }
        out.push_back('"');
        return out;
    }
    const keel::StringRef trimmed = trimAscii(input);
    if (trimmed.empty()) {
        return {};
    }
    switch (dtype) {
        case WireDType::Float32: return keel::format("single({})", trimmed);
        case WireDType::Logical: return keel::format("logical({})", trimmed);
        case WireDType::Int8:    return keel::format("int8({})", trimmed);
        case WireDType::Int16:   return keel::format("int16({})", trimmed);
        case WireDType::Int32:   return keel::format("int32({})", trimmed);
        case WireDType::Int64:   return keel::format("int64({})", trimmed);
        case WireDType::UInt8:   return keel::format("uint8({})", trimmed);
        case WireDType::UInt16:  return keel::format("uint16({})", trimmed);
        case WireDType::UInt32:  return keel::format("uint32({})", trimmed);
        case WireDType::UInt64:  return keel::format("uint64({})", trimmed);
        default:                 return keel::String::from(trimmed);
    }
}

bool extractTileNumericScalar(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col,
    keel::f64& out_val,
    bool& out_is_nan,
    bool& out_is_inf
) noexcept {
    out_val = 0.0;
    out_is_nan = false;
    out_is_inf = false;

    auto setFloat = [&](keel::f64 v) noexcept -> bool {
        out_is_nan = keel::is_nan(v);
        out_is_inf = keel::is_inf(v);
        out_val = v;
        return true;
    };

    switch (tile.dtype) {
        case WireDType::Float64: {
            keel::f64 v = 0.0;
            return readTileTyped(tile, local_row, local_col, v) && setFloat(v);
        }
        case WireDType::Float32: {
            keel::f32 v = 0.0f;
            return readTileTyped(tile, local_row, local_col, v) && setFloat(keel::as<keel::f64>(v));
        }
        case WireDType::Complex64: {
            keel::c64 z{};
            if (!readTileTyped(tile, local_row, local_col, z)) return false;
            return setFloat(keel::hypot(z.re, z.im));
        }
        case WireDType::Logical: {
            keel::u8 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return false;
            out_val = (v != 0u) ? 1.0 : 0.0;
            return true;
        }
        case WireDType::Int8: {
            keel::i8 v = 0;
            if (!readTileTyped(tile, local_row, local_col, v)) return false;
            out_val = keel::as<keel::f64>(v);
            return true;
        }
        case WireDType::Int16: {
            keel::i16 v = 0;
            if (!readTileTyped(tile, local_row, local_col, v)) return false;
            out_val = keel::as<keel::f64>(v);
            return true;
        }
        case WireDType::Int32: {
            keel::i32 v = 0;
            if (!readTileTyped(tile, local_row, local_col, v)) return false;
            out_val = keel::as<keel::f64>(v);
            return true;
        }
        case WireDType::Int64: {
            keel::i64 v = 0;
            if (!readTileTyped(tile, local_row, local_col, v)) return false;
            out_val = keel::as<keel::f64>(v);
            return true;
        }
        case WireDType::UInt8: {
            keel::u8 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return false;
            out_val = keel::as<keel::f64>(v);
            return true;
        }
        case WireDType::UInt16: {
            keel::u16 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return false;
            out_val = keel::as<keel::f64>(v);
            return true;
        }
        case WireDType::UInt32: {
            keel::u32 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return false;
            out_val = keel::as<keel::f64>(v);
            return true;
        }
        case WireDType::UInt64: {
            keel::u64 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return false;
            out_val = keel::as<keel::f64>(v);
            return true;
        }
        default:
            return false;
    }
}

keel::u64 computePageCount(keel::ArrayRef<keel::u64> dims) noexcept {
    if (dims.size() <= 2u) {
        return 1u;
    }
    keel::u64 pages = 1u;
    for (keel::usize i = 2u; i < dims.size(); ++i) {
        pages *= keel::max<keel::u64>(1u, dims[i]);
    }
    return keel::max<keel::u64>(1u, pages);
}

void pageToSliceSubs(
    keel::u64 page,
    keel::ArrayRef<keel::u64> dims,
    keel::Array<keel::u64>& out_subs
) {
    out_subs.clear();
    if (dims.size() <= 2u) {
        return;
    }
    out_subs.reserve(dims.size() - 2u);
    keel::u64 rem = page;
    for (keel::usize i = 2u; i < dims.size(); ++i) {
        const keel::u64 d = keel::max<keel::u64>(1u, dims[i]);
        out_subs.push_back(rem % d);
        rem /= d;
    }
}

keel::u64 sliceSubsToPage(
    keel::ArrayRef<keel::u64> subs,
    keel::ArrayRef<keel::u64> dims
) noexcept {
    if (dims.size() <= 2u) {
        return 0u;
    }
    keel::u64 page = 0u;
    keel::u64 stride = 1u;
    for (keel::usize i = 2u; i < dims.size(); ++i) {
        const keel::u64 d = keel::max<keel::u64>(1u, dims[i]);
        const keel::usize si = i - 2u;
        const keel::u64 raw = (si < subs.size()) ? subs[si] : 0u;
        const keel::u64 k = (raw >= d) ? (d - 1u) : raw;
        page += k * stride;
        stride *= d;
    }
    return page;
}

keel::String encodeInspectPath(keel::ArrayRef<InspectStep> path) {
    keel::String out;
    for (keel::usize i = 0u; i < path.size(); ++i) {
        if (i > 0u) {
            out.push_back(';');
        }
        const InspectStep& st = path[i];
        if (st.kind == StepKind::Field) {
            keel::format_into(out, "f:{}", st.field_name);
        } else if (st.kind == StepKind::StructElem) {
            keel::format_into(out, "e:{}", st.index);
        } else if (st.kind == StepKind::CellElem) {
            keel::format_into(out, "c:{}", st.index);
        }
    }
    return out;
}

keel::Array<InspectStep> decodeInspectPath(keel::StringRef encoded) {
    keel::Array<InspectStep> out;
    keel::usize pos = 0u;
    while (pos < encoded.size()) {
        keel::usize sep = encoded.find(';', pos);
        if (sep == keel::kInvalidIndex) {
            sep = encoded.size();
        }
        const keel::StringRef tok = encoded.substr(pos, sep - pos);
        pos = sep + 1u;
        if (tok.size() < 3u || tok[1u] != ':') {
            continue;
        }
        const char k = tok[0u];
        const keel::StringRef val = tok.substr(2u);
        InspectStep st;
        if (k == 'f') {
            st.kind = StepKind::Field;
            st.field_name = keel::String::from(val);
            out.push_back(keel::move(st));
        } else if (k == 'e' || k == 'c') {
            const auto parsed = keel::parse_u64(val);
            if (parsed.is_ok()) {
                st.kind = (k == 'e') ? StepKind::StructElem : StepKind::CellElem;
                st.index = parsed.value();
                out.push_back(keel::move(st));
            }
        }
    }
    return out;
}

keel::String formatInspectTargetTitle(
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path
) {
    keel::String out = keel::String::from(root_name);
    for (keel::usize i = 0u; i < path.size(); ++i) {
        const InspectStep& st = path[i];
        if (st.kind == StepKind::Field) {
            keel::format_into(out, ".{}", st.field_name);
        } else if (st.kind == StepKind::StructElem) {
            keel::format_into(out, "({})", st.index + 1u);
        } else if (st.kind == StepKind::CellElem) {
            keel::format_into(out, "{{{}}}", st.index + 1u);
        }
    }
    return out;
}

bool parseInspectExpressionPath(
    keel::StringRef expr,
    keel::String& out_root,
    keel::Array<InspectStep>& out_path
) {
    out_root.clear();
    out_path.clear();

    const keel::StringRef s = trimAscii(expr);
    if (s.empty()) {
        return false;
    }

    auto isIdentStart = [](char c) noexcept -> bool {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
    };
    auto isIdentCont = [](char c) noexcept -> bool {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
               (c >= '0' && c <= '9') || c == '_';
    };

    if (!isIdentStart(s[0u])) {
        return false;
    }
    keel::usize pos = 1u;
    while (pos < s.size() && isIdentCont(s[pos])) {
        ++pos;
    }
    keel::String root = keel::String::from(s.substr(0u, pos));
    keel::Array<InspectStep> steps;

    while (pos < s.size()) {
        while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) {
            ++pos;
        }
        if (pos >= s.size()) {
            break;
        }

        const char ch = s[pos];
        if (ch == '.') {
            ++pos;
            while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) {
                ++pos;
            }
            if (pos >= s.size() || !isIdentStart(s[pos])) {
                return false;
            }
            const keel::usize start = pos;
            ++pos;
            while (pos < s.size() && isIdentCont(s[pos])) {
                ++pos;
            }
            InspectStep st;
            st.kind = StepKind::Field;
            st.field_name = keel::String::from(s.substr(start, pos - start));
            steps.push_back(keel::move(st));
        } else if (ch == '(' || ch == '{') {
            const char close_ch = (ch == '(') ? ')' : '}';
            ++pos;
            const keel::usize close_pos = s.find(close_ch, pos);
            if (close_pos == keel::kInvalidIndex) {
                return false;
            }
            const keel::StringRef inner = trimAscii(s.substr(pos, close_pos - pos));
            if (inner.empty()) {
                return false;
            }
            for (keel::usize k = 0u; k < inner.size(); ++k) {
                if (inner[k] < '0' || inner[k] > '9') {
                    return false;
                }
            }
            const auto parsed = keel::parse_u64(inner);
            if (!parsed.is_ok() || parsed.value() == 0u) {
                return false;
            }
            InspectStep st;
            st.kind = (ch == '(') ? StepKind::StructElem : StepKind::CellElem;
            st.index = parsed.value() - 1u;
            steps.push_back(keel::move(st));
            pos = close_pos + 1u;
        } else {
            return false;
        }
    }

    out_root = keel::move(root);
    out_path = keel::move(steps);
    return true;
}

keel::f32 inspectorCharsToPx(keel::i32 chars, keel::f32 mono_char_px) noexcept {
    const keel::i32 clamped = keel::clamp(chars, kMinInspectorColChars, kMaxInspectorColChars);
    const keel::f32 cw = (mono_char_px > 2.0f) ? mono_char_px : 7.2f;
    return keel::ceil(keel::as<keel::f32>(clamped) * cw + 16.0f);
}

keel::StringRef formatMultiDimSubscript(
    keel::u64 lin_idx,
    keel::ArrayRef<keel::u64> dims,
    char open_ch,
    char close_ch,
    keel::Arena& arena
) {
    if (dims.empty()) {
        return keel::format_arena(arena, "{}{}{}", open_ch, lin_idx + 1u, close_ch);
    }
    keel::String out;
    out.push_back(open_ch);
    keel::u64 rem = lin_idx;
    for (keel::usize d = 0u; d < dims.size(); ++d) {
        if (d > 0u) {
            out.push_back(',');
        }
        const keel::u64 dim_sz = (dims[d] > 0u) ? dims[d] : 1u;
        const keel::u64 coord = (d + 1u < dims.size()) ? (rem % dim_sz) : rem;
        rem /= dim_sz;
        keel::format_into(out, "{}", coord + 1u);
    }
    out.push_back(close_ch);
    char* buf = arena.alloc_array<char>(out.size());
    if (buf != nullptr && !out.empty()) {
        keel::mem_copy(buf, out.data(), out.size());
        return keel::StringRef(buf, out.size());
    }
    return {};
}

} // namespace numkit::ide
