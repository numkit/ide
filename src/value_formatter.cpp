#include <numkit/ide/value_formatter.hpp>

#include <keel/complex.h>
#include <keel/format.h>
#include <keel/math.h>
#include <keel/memory.h>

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

[[nodiscard]] keel::StringRef formatFloatArena(keel::f64 v, NumericFormat fmt, keel::Arena& arena) {
    if (keel::is_nan(v)) return "NaN";
    if (keel::is_inf(v)) return (v < 0.0) ? "-Inf" : "Inf";
    if (v == 0.0) v = 0.0; // normalize -0.0

    switch (fmt) {
        case NumericFormat::Long:
            return keel::format_arena(arena, "{:.15g}", v);
        case NumericFormat::Compact:
            return keel::format_arena(arena, "{:.4g}", v);
        case NumericFormat::Scientific:
            return keel::format_arena(arena, "{:.4e}", v);
        case NumericFormat::Hex: {
            keel::u64 bits = 0u;
            keel::mem_copy(&bits, &v, sizeof(bits));
            return keel::format_arena(arena, "{:#018x}", bits);
        }
        case NumericFormat::Short:
        default: {
            const keel::f64 av = keel::abs(v);
            if (av == 0.0 || (av >= 1e-4 && av < 1e6)) {
                return keel::format_arena(arena, "{:.6g}", v);
            }
            return keel::format_arena(arena, "{:.4e}", v);
        }
    }
}

[[nodiscard]] keel::StringRef formatComplexArena(keel::c64 z, NumericFormat fmt, keel::Arena& arena) {
    const keel::StringRef re_s = formatFloatArena(z.re, fmt, arena);
    const keel::f64 abs_im = keel::abs(z.im);
    const keel::StringRef im_s = formatFloatArena(abs_im, fmt, arena);
    const char sign = (z.im < 0.0) ? '-' : '+';
    return keel::format_arena(arena, "{} {}{}i", re_s, sign, im_s);
}

} // namespace

keel::StringRef numericFormatLabel(NumericFormat fmt) noexcept {
    switch (fmt) {
        case NumericFormat::Short:      return "Short";
        case NumericFormat::Long:       return "Long";
        case NumericFormat::Compact:    return "Compact";
        case NumericFormat::Scientific: return "Scientific";
        case NumericFormat::Hex:        return "Hex";
    }
    return "Short";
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

keel::StringRef formatStat(keel::f64 val, bool valid, keel::Arena& arena) {
    if (!valid) {
        return "-";
    }
    return formatFloatArena(val, NumericFormat::Short, arena);
}

keel::StringRef formatTileCell(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col,
    NumericFormat fmt,
    keel::Arena& arena
) {
    if (local_row >= tile.tile_rows || local_col >= tile.tile_cols) {
        return {};
    }

    switch (tile.dtype) {
        case WireDType::Float64: {
            keel::f64 v = 0.0;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return formatFloatArena(v, fmt, arena);
        }
        case WireDType::Float32: {
            keel::f32 v = 0.0f;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            if (fmt == NumericFormat::Hex) {
                keel::u32 bits = 0u;
                keel::mem_copy(&bits, &v, sizeof(bits));
                return keel::format_arena(arena, "{:#010x}", bits);
            }
            return formatFloatArena(keel::as<keel::f64>(v), fmt, arena);
        }
        case WireDType::Complex64: {
            keel::c64 z{};
            if (!readTileTyped(tile, local_row, local_col, z)) return {};
            return formatComplexArena(z, fmt, arena);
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
            return (fmt == NumericFormat::Hex)
                ? keel::format_arena(arena, "{:#04x}", keel::as<keel::u8>(v))
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::Int16: {
            keel::i16 v = 0;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (fmt == NumericFormat::Hex)
                ? keel::format_arena(arena, "{:#06x}", keel::as<keel::u16>(v))
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::Int32: {
            keel::i32 v = 0;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (fmt == NumericFormat::Hex)
                ? keel::format_arena(arena, "{:#010x}", keel::as<keel::u32>(v))
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::Int64: {
            keel::i64 v = 0;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (fmt == NumericFormat::Hex)
                ? keel::format_arena(arena, "{:#018x}", keel::as<keel::u64>(v))
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::UInt8: {
            keel::u8 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (fmt == NumericFormat::Hex)
                ? keel::format_arena(arena, "{:#04x}", v)
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::UInt16: {
            keel::u16 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (fmt == NumericFormat::Hex)
                ? keel::format_arena(arena, "{:#06x}", v)
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::UInt32: {
            keel::u32 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (fmt == NumericFormat::Hex)
                ? keel::format_arena(arena, "{:#010x}", v)
                : keel::format_arena(arena, "{}", v);
        }
        case WireDType::UInt64: {
            keel::u64 v = 0u;
            if (!readTileTyped(tile, local_row, local_col, v)) return {};
            return (fmt == NumericFormat::Hex)
                ? keel::format_arena(arena, "{:#018x}", v)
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
    keel::Arena scratch(1024u);
    if (tile.dtype == WireDType::Char) {
        keel::u8 ch = 0u;
        if (readTileTyped(tile, local_row, local_col, ch)) {
            const char s[2] = {static_cast<char>(ch), '\0'};
            return keel::format("'{}'", s);
        }
        return {};
    }
    if (tile.dtype == WireDType::String) {
        const keel::StringRef raw = formatTileCell(tile, local_row, local_col, NumericFormat::Long, scratch);
        return keel::format("\"{}\"", raw);
    }
    return keel::String::from(formatTileCell(tile, local_row, local_col, NumericFormat::Long, scratch));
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

} // namespace numkit::ide
