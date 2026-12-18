#include "matrix_grid_internal.hpp"

#include <guikit/text/text_util.hpp>
#include <keel/bits.h>
#include <keel/format.h>
#include <keel/hash.h>
#include <keel/math.h>
#include <keel/memory.h>

namespace numkit::ide {

namespace matrix_grid_detail {

namespace {

[[nodiscard]] bool isRectFullyCached(
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 r0,
    keel::u64 r1,
    keel::u64 c0,
    keel::u64 c1
) noexcept {
    const keel::u64 tr_start = (r0 / kDefaultTileSize) * kDefaultTileSize;
    const keel::u64 tr_end = (r1 / kDefaultTileSize) * kDefaultTileSize;
    const keel::u64 tc_start = (c0 / kDefaultTileSize) * kDefaultTileSize;
    const keel::u64 tc_end = (c1 / kDefaultTileSize) * kDefaultTileSize;

    for (keel::u64 tr = tr_start; tr <= tr_end; tr += kDefaultTileSize) {
        for (keel::u64 tc = tc_start; tc <= tc_end; tc += kDefaultTileSize) {
            const VarTileResponse* tile = st.cache.findTile(slice_key, tr, tc);
            if (tile == nullptr) {
                return false;
            }
            const keel::u64 need_r = keel::min(r1, tr + kDefaultTileSize - 1u) - tr + 1u;
            const keel::u64 need_c = keel::min(c1, tc + kDefaultTileSize - 1u) - tc + 1u;
            if (tile->tile_rows < need_r || tile->tile_cols < need_c) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

keel::f32 activeColHeaderHeight(const MatrixGridState& st) noexcept {
    return st.table_mode ? kTableColHeaderHeight : kColHeaderHeight;
}

keel::u8 lookupTileCellFlags(
    const VarTileResponse& tile,
    keel::u32 local_row,
    keel::u32 local_col
) noexcept {
    if (local_row >= tile.tile_rows || local_col >= tile.tile_cols) {
        return 0u;
    }
    const keel::usize idx = keel::as<keel::usize>(local_col) * tile.tile_rows + local_row;
    return (idx < tile.cell_flags.size()) ? tile.cell_flags[idx] : 0u;
}

keel::StringRef formatTableColSubtitle(const TableColumnMeta& tc, keel::Arena& arena) {
    const keel::StringRef cls = tc.class_name.empty() ? keel::StringRef("any") : tc.class_name.as_ref();
    if (tc.sub_cols > 1u && !tc.units.empty()) {
        return keel::format_arena(arena, "{} \xC3\x97{} \xC2\xB7 {}", cls, tc.sub_cols, tc.units);
    }
    if (tc.sub_cols > 1u) {
        return keel::format_arena(arena, "{} \xC3\x97{}", cls, tc.sub_cols);
    }
    if (!tc.units.empty()) {
        return keel::format_arena(arena, "{} \xC2\xB7 {}", cls, tc.units);
    }
    return cls;
}

keel::ArrayRef<TableColumnMeta> sliceTableColMeta(
    const MatrixGridState& st,
    keel::u64 c0,
    keel::u64 count
) noexcept {
    if (!st.table_mode || count == 0u || c0 >= st.table_columns.size()) {
        return {};
    }
    const keel::usize start = keel::as<keel::usize>(c0);
    const keel::usize avail = keel::min<keel::usize>(
        keel::as<keel::usize>(count),
        st.table_columns.size() - start
    );
    return keel::ArrayRef<TableColumnMeta>(st.table_columns.data() + start, avail);
}

keel::Array<TableColumnMeta> cloneTableColMeta(
    const MatrixGridState& st,
    keel::u64 c0,
    keel::u64 count
) {
    const keel::ArrayRef<TableColumnMeta> view = sliceTableColMeta(st, c0, count);
    keel::Array<TableColumnMeta> out;
    out.reserve(view.size());
    for (keel::usize i = 0u; i < view.size(); ++i) {
        out.push_back(view[i].clone());
    }
    return out;
}

keel::f32 computeGutterWidth(
    guikit::ICanvas* canvas,
    keel::u64 total_rows,
    keel::u64 total_cols
) noexcept {
    char row_buf[32]{};
    char corner_buf[64]{};
    const keel::StringRef row_str = keel::format_buf(row_buf, "{}", keel::max<keel::u64>(1u, total_rows));
    const keel::StringRef corner_str = keel::format_buf(corner_buf, "{}x{}", total_rows, total_cols);
    const keel::f32 for_rows = 14.0f + guikit::TextUtil::MeasureStyledWidth(
        row_str, 11.5f, canvas, guikit::FontStyle::Monospace
    );
    const keel::f32 for_corner = 14.0f + guikit::TextUtil::MeasureStyledWidth(
        corner_str, 10.5f, canvas, guikit::FontStyle::Monospace
    );
    return keel::max(54.0f, keel::ceil(keel::max(for_rows, for_corner)));
}

keel::f32 computeEffectiveGutterWidth(
    guikit::ICanvas* canvas,
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 total_rows,
    keel::u64 corner_rows,
    keel::u64 corner_cols
) noexcept {
    keel::f32 gutter_w = computeGutterWidth(canvas, corner_rows, corner_cols);
    if (st.table_mode && st.table_has_row_names && total_rows > 0u) {
        const keel::u64 scan_r0 = keel::min<keel::u64>(
            keel::as<keel::u64>(keel::max(0.0, keel::floor(st.scroll_row))),
            total_rows - 1u
        );
        const keel::u64 scan_r1 = keel::min(total_rows, scan_r0 + 32u);
        keel::f32 max_lbl_w = 0.0f;
        for (keel::u64 r = scan_r0; r < scan_r1; ++r) {
            keel::u32 lr = 0u;
            keel::u32 lc = 0u;
            const VarTileResponse* tile = lookupCellInCache(st, slice_key, r, 0u, lr, lc);
            if (tile != nullptr && lr < tile->row_labels.size()) {
                const keel::StringRef lbl = tile->row_labels[lr].as_ref();
                const keel::f32 w = guikit::TextUtil::MeasureStyledWidth(
                    lbl, 11.5f, canvas, guikit::FontStyle::Bold
                );
                max_lbl_w = keel::max(max_lbl_w, w);
            }
        }
        if (max_lbl_w > 0.0f) {
            gutter_w = keel::clamp(keel::ceil(max_lbl_w + 16.0f), gutter_w, 180.0f);
        }
    }
    return gutter_w;
}

void refreshMonoCharWidth(guikit::ICanvas* canvas, MatrixGridState& st) noexcept {
    st.mono_char_px = measureInspectorMonoCharPx(canvas, st.mono_char_px);
}

keel::f32 getDefaultColWidth(const MatrixGridState& st) noexcept {
    if (st.auto_fit_columns && st.auto_default_col_px > 0.0f) {
        return st.auto_default_col_px;
    }
    const keel::i32 raw_chars = st.current_is_cell_width_bucket
        ? st.col_width_settings.cell_chars
        : st.col_width_settings.numeric_chars;
    return inspectorCharsToPx(raw_chars, st.mono_char_px);
}

keel::f32 getColWidth(const MatrixGridState& st, keel::u64 col) noexcept {
    if (const keel::f32* manual = st.col_widths.get(col)) {
        return *manual;
    }
    if (st.auto_fit_columns) {
        if (const keel::f32* fitted = st.auto_col_widths.get(col)) {
            return *fitted;
        }
    }
    return getDefaultColWidth(st);
}

void clearAutoFitCache(MatrixGridState& st) noexcept {
    st.auto_col_widths.clear();
    st.auto_fitted_sum_px = 0.0;
    st.auto_default_col_px = 0.0f;
    st.auto_fit_epoch_hash = 0u;
    st.auto_fit_view_hash = 0u;
}

keel::u64 computeLinearCellIndex(
    const SliceSpec& norm_slice,
    keel::ArrayRef<keel::u64> dims,
    keel::u64 row,
    keel::u64 col,
    keel::u64 total_rows
) noexcept {
    if (dims.size() >= 2u && norm_slice.indices.size() == dims.size()) {
        keel::u64 lin = 0u;
        keel::u64 stride = 1u;
        for (keel::usize d = 0u; d < dims.size(); ++d) {
            keel::u64 idx = norm_slice.indices[d];
            if (d == norm_slice.row_dim) {
                idx = row;
            } else if (d == norm_slice.col_dim) {
                idx = col;
            }
            lin += idx * stride;
            stride *= keel::max<keel::u64>(1u, dims[d]);
        }
        return lin;
    }
    return col * total_rows + row;
}

void syncPageFromSlice(MatrixGridState& st, const WorkspaceVarEntry& meta) noexcept {
    if (st.slice.row_dim == 0u && st.slice.col_dim == 1u &&
        st.slice.indices.size() > 2u && meta.dims.size() > 2u) {
        const keel::usize nd = keel::min(st.slice.indices.size(), meta.dims.size());
        keel::u64 page = 0u;
        keel::u64 mul = 1u;
        for (keel::usize d = 2u; d < nd; ++d) {
            page += st.slice.indices[d] * mul;
            mul *= keel::max<keel::u64>(1u, meta.dims[d]);
        }
        st.current_page = page;
    } else {
        st.current_page = 0u;
    }
}

void resolveSliceShape(
    const MatrixGridState& st,
    const WorkspaceVarEntry& meta,
    keel::u64& out_rows,
    keel::u64& out_cols,
    keel::u64& out_slices
) noexcept {
    if (st.table_mode) {
        out_rows = st.table_total_rows;
        out_cols = keel::as<keel::u64>(st.table_columns.size());
        out_slices = 1u;
        return;
    }
    resolve_slice_shape(st.slice, meta.dims.as_ref(), out_rows, out_cols, out_slices);
}

keel::String formatSliceCoord(
    const SliceSpec& norm_slice,
    keel::ArrayRef<keel::u64> dims,
    keel::u64 row,
    keel::u64 col
) {
    keel::String out;
    if (dims.size() >= 2u && norm_slice.indices.size() == dims.size()) {
        keel::SmallArray<keel::u64, 4> coords = norm_slice.indices.clone();
        coords[norm_slice.row_dim] = row;
        coords[norm_slice.col_dim] = col;
        out.push_back('(');
        for (keel::usize d = 0u; d < coords.size(); ++d) {
            if (d > 0u) out.push_back(',');
            keel::format_into(out, "{}", coords[d] + 1u);
        }
        out.push_back(')');
        return out;
    }
    return keel::format("({},{})", row + 1u, col + 1u);
}

keel::StringRef formatSliceFormula(
    const SliceSpec& norm_slice,
    keel::ArrayRef<keel::u64> dims,
    keel::Arena& arena
) {
    keel::String buf;
    buf.push_back('(');
    for (keel::usize d = 0u; d < dims.size(); ++d) {
        if (d > 0u) {
            buf.append(", ");
        }
        if (d == norm_slice.row_dim || d == norm_slice.col_dim) {
            buf.push_back(':');
        } else {
            const keel::u64 idx = (d < norm_slice.indices.size()) ? norm_slice.indices[d] : 0u;
            keel::format_into(buf, "{}", idx + 1u);
        }
    }
    buf.push_back(')');
    if (norm_slice.row_dim > norm_slice.col_dim) {
        buf.push_back('\'');
    }
    return keel::format_arena(arena, "{}", buf);
}

bool isNumericToolbarType(WireDType dt) noexcept {
    switch (dt) {
        case WireDType::Float64:
        case WireDType::Float32:
        case WireDType::Complex64:
        case WireDType::Logical:
        case WireDType::Int8:
        case WireDType::Int16:
        case WireDType::Int32:
        case WireDType::Int64:
        case WireDType::UInt8:
        case WireDType::UInt16:
        case WireDType::UInt32:
        case WireDType::UInt64:
            return true;
        default:
            return false;
    }
}

guikit::Color computeSoftHeatColor(keel::f64 val, keel::f64 mn, keel::f64 mx) noexcept {
    const keel::f64 span = mx - mn;
    if (span <= 1e-18) {
        return guikit::Color::Transparent();
    }
    const keel::f64 t = keel::clamp((val - mn) / span, 0.0, 1.0);
    keel::f64 r = 0.0;
    keel::f64 g = 0.0;
    keel::f64 b = 0.0;
    if (t < 0.5) {
        const keel::f64 u = t * 2.0;
        r = 72.0 + (78.0 - 72.0) * u;
        g = 122.0 + (152.0 - 122.0) * u;
        b = 184.0 + (142.0 - 184.0) * u;
    } else {
        const keel::f64 u = (t - 0.5) * 2.0;
        r = 78.0 + (192.0 - 78.0) * u;
        g = 152.0 + (110.0 - 152.0) * u;
        b = 142.0 + (72.0 - 142.0) * u;
    }
    const keel::f64 edge_weight = keel::abs(t - 0.5) * 2.0;
    const keel::f64 alpha_f = 0.16 + 0.22 * edge_weight;
    return guikit::Color(
        keel::as<keel::u8>(keel::clamp(r, 0.0, 255.0)),
        keel::as<keel::u8>(keel::clamp(g, 0.0, 255.0)),
        keel::as<keel::u8>(keel::clamp(b, 0.0, 255.0)),
        keel::as<keel::u8>(keel::clamp(alpha_f * 255.0, 0.0, 255.0))
    );
}

const VarTileResponse* lookupCellInCache(
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 row,
    keel::u64 col,
    keel::u32& out_local_r,
    keel::u32& out_local_c
) noexcept {
    const keel::u64 tr0 = (row / kDefaultTileSize) * kDefaultTileSize;
    const keel::u64 tc0 = (col / kDefaultTileSize) * kDefaultTileSize;
    const VarTileResponse* tile = st.cache.findTile(slice_key, tr0, tc0);
    if (!tile) {
        return nullptr;
    }
    out_local_r = keel::as<keel::u32>(row - tr0);
    out_local_c = keel::as<keel::u32>(col - tc0);
    return tile;
}

void computeColumnRangeX(
    const MatrixGridState& st,
    keel::u64 total_cols,
    keel::f32 avail_w,
    keel::u64& out_first_col,
    keel::u64& out_last_col,
    keel::f32& out_first_col_offset_px
) noexcept {
    if (total_cols == 0u || avail_w <= 1.0f) {
        out_first_col = 0u;
        out_last_col = 0u;
        out_first_col_offset_px = 0.0f;
        return;
    }
    const keel::u64 base_col = keel::min<keel::u64>(keel::as<keel::u64>(keel::max(0.0, st.scroll_col)), total_cols - 1u);
    const keel::f64 frac = keel::clamp(st.scroll_col - keel::as<keel::f64>(base_col), 0.0, 0.9999);
    const keel::f32 first_w = getColWidth(st, base_col);
    out_first_col = base_col;
    out_first_col_offset_px = -keel::as<keel::f32>(frac) * first_w;

    keel::f32 x = out_first_col_offset_px;
    keel::u64 c = base_col;
    while (c < total_cols && x < avail_w) {
        x += getColWidth(st, c);
        ++c;
    }
    out_last_col = (c > base_col) ? (c - 1u) : base_col;
}

void estimateHorizontalViewport(
    const MatrixGridState& st,
    keel::u64 total_cols,
    keel::f32 avail_w,
    bool& out_need_h,
    keel::f64& out_vis_cols
) noexcept {
    const keel::f32 def_w = getDefaultColWidth(st);
    if (total_cols == 0u || avail_w <= 1.0f) {
        out_need_h = false;
        out_vis_cols = 1.0;
        return;
    }
    if (st.col_widths.empty() && (!st.auto_fit_columns || st.auto_col_widths.empty())) {
        out_vis_cols = keel::max(1.0, keel::as<keel::f64>(avail_w / def_w));
        out_need_h = (keel::as<keel::f64>(total_cols) * keel::as<keel::f64>(def_w)) >
                     (keel::as<keel::f64>(avail_w) + 0.5);
        return;
    }
    keel::f64 total_w = 0.0;
    bool overflows = false;
    for (keel::u64 c = 0u; c < total_cols; ++c) {
        total_w += keel::as<keel::f64>(getColWidth(st, c));
        if (total_w > keel::as<keel::f64>(avail_w) + 0.5) {
            overflows = true;
            break;
        }
    }
    out_need_h = overflows;

    keel::u64 first_col = 0u;
    keel::u64 last_col = 0u;
    keel::f32 first_off = 0.0f;
    computeColumnRangeX(st, total_cols, avail_w, first_col, last_col, first_off);
    keel::f64 span_w = 0.0;
    keel::u64 span_n = 0u;
    for (keel::u64 c = first_col; c <= last_col && c < total_cols; ++c) {
        span_w += keel::as<keel::f64>(getColWidth(st, c));
        ++span_n;
    }
    const keel::f64 avg_w = (span_n > 0u && span_w > 1.0)
        ? (span_w / keel::as<keel::f64>(span_n))
        : keel::as<keel::f64>(def_w);
    out_vis_cols = keel::max(1.0, keel::as<keel::f64>(avail_w) / avg_w);
}

bool findColAtX(
    const MatrixGridState& st,
    keel::f32 local_x,
    keel::u64 first_col,
    keel::u64 total_cols,
    keel::f32 first_col_offset_px,
    keel::u64& out_col,
    keel::f32& out_col_left,
    keel::f32& out_col_right
) noexcept {
    keel::f32 x = first_col_offset_px;
    for (keel::u64 c = first_col; c < total_cols; ++c) {
        const keel::f32 w = getColWidth(st, c);
        if (local_x >= x && local_x < x + w) {
            out_col = c;
            out_col_left = x;
            out_col_right = x + w;
            return true;
        }
        x += w;
        if (x > 32768.0f) break;
    }
    return false;
}

bool computeCellScreenRect(
    const MatrixGridState& st,
    keel::u64 total_rows,
    keel::u64 total_cols,
    keel::f32 gutter_w,
    keel::f32 sb_reserve,
    keel::u64 row,
    keel::u64 col,
    guikit::Rect& out_rect
) noexcept {
    const guikit::Rect b = st.last_grid_bounds;
    const keel::f32 col_hdr_h = activeColHeaderHeight(st);
    if (b.w <= gutter_w + 4.0f || b.h <= col_hdr_h + 4.0f || total_rows == 0u || total_cols == 0u) {
        return false;
    }
    const keel::f64 est_vis_rows = keel::max(1.0, keel::as<keel::f64>((b.h - col_hdr_h) / kRowHeight));
    const bool need_v = total_rows > keel::as<keel::u64>(est_vis_rows);
    bool need_h = false;
    keel::f64 est_vis_cols = 1.0;
    estimateHorizontalViewport(
        st, total_cols, keel::max(1.0f, b.w - gutter_w - (need_v ? sb_reserve : 0.0f)), need_h, est_vis_cols
    );
    const guikit::Rect body_rect{
        b.x + gutter_w,
        b.y + col_hdr_h,
        keel::max(1.0f, b.w - gutter_w - (need_v ? sb_reserve : 0.0f)),
        keel::max(1.0f, b.h - col_hdr_h - (need_h ? sb_reserve : 0.0f))
    };

    const keel::f64 base_row_f = keel::floor(keel::clamp(st.scroll_row, 0.0, keel::as<keel::f64>(total_rows - 1u)));
    const keel::u64 first_row = keel::as<keel::u64>(base_row_f);
    const keel::f32 row_sub_off = -keel::as<keel::f32>(st.scroll_row - base_row_f) * kRowHeight;

    keel::u64 first_col = 0u;
    keel::u64 last_col = 0u;
    keel::f32 col_sub_off = 0.0f;
    computeColumnRangeX(st, total_cols, body_rect.w, first_col, last_col, col_sub_off);

    if (row < first_row || col < first_col || col > last_col) {
        return false;
    }
    const keel::f32 cell_y = body_rect.y + row_sub_off + keel::as<keel::f32>(row - first_row) * kRowHeight;
    if (cell_y + kRowHeight < body_rect.y || cell_y > body_rect.Bottom()) {
        return false;
    }

    keel::f32 cell_x = body_rect.x + col_sub_off;
    for (keel::u64 c = first_col; c < col; ++c) {
        cell_x += getColWidth(st, c);
    }
    const keel::f32 cell_w = getColWidth(st, col);
    out_rect = guikit::Rect{cell_x, cell_y, cell_w, kRowHeight};
    return true;
}

guikit::ScrollbarGeometry computeNormalizedScrollbar(
    guikit::Rect viewport,
    keel::f64 total_units,
    keel::f64 visible_units,
    keel::f64 scroll_units,
    bool is_horizontal,
    const guikit::ScrollbarMetrics& metrics,
    const guikit::ScrollbarStyleTokens& style,
    keel::f32 corner_reserve
) noexcept {
    if (total_units <= visible_units + 0.01) {
        return {};
    }
    const keel::f32 view_len = is_horizontal ? viewport.w : viewport.h;
    const keel::f32 max_scroll_units = keel::as<keel::f32>(keel::max(0.0, total_units - visible_units));
    const keel::f32 content_len = keel::max(view_len + 1.0f, keel::as<keel::f32>(view_len * (total_units / keel::max(1.0, visible_units))));
    const keel::f32 ratio = (max_scroll_units > 0.0f)
        ? keel::clamp(keel::as<keel::f32>(scroll_units) / max_scroll_units, 0.0f, 1.0f)
        : 0.0f;
    const keel::f32 scroll_px = ratio * keel::max(0.0f, content_len - view_len);
    return guikit::Scrollbar::ComputeAxis(
        viewport,
        content_len,
        scroll_px,
        is_horizontal,
        metrics,
        style,
        corner_reserve
    );
}

void updateAxisScrollbar(
    guikit::Context& ui,
    guikit::Id owner_id,
    guikit::Rect viewport,
    keel::f64 total_units,
    keel::f64 visible_units,
    keel::f64& io_scroll_units,
    guikit::ScrollbarState& io_state,
    bool is_horizontal,
    const guikit::ScrollbarMetrics& metrics,
    const guikit::ScrollbarStyleTokens& style,
    keel::f32 corner_reserve
) noexcept {
    const keel::f64 max_units = keel::max(0.0, total_units - visible_units);
    io_scroll_units = keel::clamp(io_scroll_units, 0.0, max_units);

    guikit::ScrollbarGeometry geom = computeNormalizedScrollbar(
        viewport, total_units, visible_units, io_scroll_units, is_horizontal, metrics, style, corner_reserve
    );
    if (!geom.visible) {
        io_state.dragging = false;
        io_state.hovered = false;
        io_state.hoveredPart = guikit::ScrollbarPart::None;
        io_state.pressedPart = guikit::ScrollbarPart::None;
        return;
    }

    const guikit::Vec2 mouse = ui.GetMousePos();
    const keel::f32 mouse_axis = is_horizontal ? mouse.x : mouse.y;
    const bool over_start = geom.hasButtons && geom.startButtonRect.Contains(mouse);
    const bool over_end = geom.hasButtons && geom.endButtonRect.Contains(mouse);
    const bool over_thumb = !over_start && !over_end && geom.hitThumbRect.Contains(mouse);
    const bool over_track = geom.hitTrackRect.Contains(mouse);
    io_state.hovered = over_start || over_end || over_thumb || over_track;

    if (over_start)      io_state.hoveredPart = guikit::ScrollbarPart::StartButton;
    else if (over_end)   io_state.hoveredPart = guikit::ScrollbarPart::EndButton;
    else if (over_thumb) io_state.hoveredPart = guikit::ScrollbarPart::Thumb;
    else if (over_track) io_state.hoveredPart = guikit::ScrollbarPart::Track;
    else                 io_state.hoveredPart = guikit::ScrollbarPart::None;

    const keel::f64 now = ui.GetCurrentTime();
    if (io_state.dragging) {
        if (ui.IsMouseDown()) {
            io_state.pressedPart = guikit::ScrollbarPart::Thumb;
            if (geom.travel > 0.5f) {
                const keel::f64 delta_px = keel::as<keel::f64>(mouse_axis - io_state.dragStartMouse);
                const keel::f64 frac_delta = delta_px / keel::as<keel::f64>(geom.travel);
                io_scroll_units = keel::clamp(
                    keel::as<keel::f64>(io_state.dragStartScroll) + frac_delta * max_units,
                    0.0,
                    max_units
                );
                ui.RequestRepaint(1);
            }
        } else {
            io_state.dragging = false;
            io_state.pressedPart = guikit::ScrollbarPart::None;
            if (ui.GetActiveId() == owner_id) ui.SetActiveId(guikit::Id::Null());
            ui.ConsumeMouseClick();
        }
        return;
    }

    if (ui.IsMouseClicked() && over_track) {
        if (over_start) {
            io_scroll_units = keel::max(0.0, io_scroll_units - 1.0);
            io_state.pressedPart = guikit::ScrollbarPart::StartButton;
            io_state.nextRepeatSec = now + 0.30;
        } else if (over_end) {
            io_scroll_units = keel::min(max_units, io_scroll_units + 1.0);
            io_state.pressedPart = guikit::ScrollbarPart::EndButton;
            io_state.nextRepeatSec = now + 0.30;
        } else if (over_thumb) {
            io_state.dragging = true;
            io_state.pressedPart = guikit::ScrollbarPart::Thumb;
            io_state.dragStartMouse = mouse_axis;
            io_state.dragStartScroll = keel::as<keel::f32>(io_scroll_units);
            if (owner_id.IsValid()) ui.SetActiveId(owner_id);
        } else {
            const keel::f32 thumb_start = is_horizontal ? geom.thumbRect.x : geom.thumbRect.y;
            const keel::f32 thumb_end = is_horizontal ? geom.thumbRect.Right() : geom.thumbRect.Bottom();
            const keel::f64 page_step = keel::max(1.0, visible_units * 0.85);
            if (mouse_axis < thumb_start) {
                io_scroll_units = keel::max(0.0, io_scroll_units - page_step);
            } else if (mouse_axis > thumb_end) {
                io_scroll_units = keel::min(max_units, io_scroll_units + page_step);
            }
        }
        ui.ConsumeMouseClick();
        ui.RequestRepaint(2);
    }
}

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
) {
    if (total_rows == 0u || total_cols == 0u || !session.isConnected()) {
        return;
    }

    const keel::u64 tr_start = (first_row / kDefaultTileSize) * kDefaultTileSize;
    const keel::u64 tr_end = ((last_row + kDefaultTileSize) / kDefaultTileSize) * kDefaultTileSize;
    const keel::u64 tc_start = (first_col / kDefaultTileSize) * kDefaultTileSize;
    const keel::u64 tc_end = ((last_col + kDefaultTileSize) / kDefaultTileSize) * kDefaultTileSize;

    for (keel::u64 tr = tr_start; tr <= tr_end && tr < total_rows; tr += kDefaultTileSize) {
        for (keel::u64 tc = tc_start; tc <= tc_end && tc < total_cols; tc += kDefaultTileSize) {
            if (!st.cache.canIssueRequest()) {
                return;
            }
            if (st.cache.findTile(slice_key, tr, tc) != nullptr || st.cache.isPending(slice_key, tr, tc)) {
                continue;
            }

            VarTileRequest req;
            req.root_name = keel::String::from(root_name);
            req.path.reserve(path.size());
            for (keel::usize i = 0u; i < path.size(); ++i) {
                req.path.push_back(path[i].clone());
            }
            req.page = page;
            req.row0 = tr;
            req.col0 = tc;
            req.rows = kDefaultTileSize;
            req.cols = kDefaultTileSize;
            req.slice = slice.clone();

            keel::Arc<bool> alive = st.alive;
            MatrixGridState* st_ptr = &st;
            const keel::u32 req_id = session.requestTile(
                req,
                [alive, st_ptr](keel::u32 rid, bool ok, VarTileResponse tile, keel::StringRef err) {
                    keel::unused(err);
                    if (!*alive) return;
                    if (ok) {
                        st_ptr->cache.completeRequest(rid, keel::move(tile));
                    } else {
                        st_ptr->cache.clearPending(rid);
                    }
                }
            );
            if (req_id != 0u) {
                st.cache.markPending(req_id, slice_key, tr, tc);
            }
        }
    }
}

void flushPendingClipboard(guikit::Context& ui, MatrixGridState& st) {
    if (st.pending_clipboard_text.has_value()) {
        ui.SetClipboardText(st.pending_clipboard_text->as_ref());
        st.pending_clipboard_text.reset();
    }
}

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
) {
    if (total_rows == 0u || total_cols == 0u) {
        return;
    }

    keel::u64 r0 = 0u;
    keel::u64 r1 = total_rows - 1u;
    keel::u64 c0 = 0u;
    keel::u64 c1 = total_cols - 1u;

    if (scope != CopyScope::WholeMatrix && st.has_selection) {
        const keel::u64 sr0 = keel::min(st.sel_anchor_row, st.sel_active_row);
        const keel::u64 sr1 = keel::max(st.sel_anchor_row, st.sel_active_row);
        const keel::u64 sc0 = keel::min(st.sel_anchor_col, st.sel_active_col);
        const keel::u64 sc1 = keel::max(st.sel_anchor_col, st.sel_active_col);
        const bool multi = (sr1 > sr0) || (sc1 > sc0);
        if (scope == CopyScope::Selection || multi) {
            r0 = sr0;
            r1 = sr1;
            c0 = sc0;
            c1 = sc1;
        }
    }

    const keel::u64 copy_rows = r1 - r0 + 1u;
    const keel::u64 copy_cols = c1 - c0 + 1u;
    if (copy_cols > 0u && copy_rows > MatrixGridView::kMaxClipboardCells / copy_cols) {
        st.mutation_error = keel::format(
            "Too large for clipboard ({}x{} > {} cells) — select range or use Export",
            copy_rows,
            copy_cols,
            MatrixGridView::kMaxClipboardCells
        );
        return;
    }

    const keel::u64 req_seq = ++st.copy_seq;
    st.pending_clipboard_text.reset();

    // Fast synchronous path when every tile covering [r0..r1] x [c0..c1] is already cached.
    if (isRectFullyCached(st, slice_key, r0, r1, c0, c1)) {
        const keel::ArrayRef<TableColumnMeta> copy_table_cols = sliceTableColMeta(st, c0, copy_cols);
        const MatrixCellLookupFn cache_lookup = [&st, slice_key, r0, c0](keel::u64 dr, keel::u64 dc) noexcept -> MatrixCellLocation {
            keel::u32 lr = 0u;
            keel::u32 lc = 0u;
            const VarTileResponse* tile = lookupCellInCache(st, slice_key, r0 + dr, c0 + dc, lr, lc);
            return MatrixCellLocation{tile, lr, lc};
        };
        const keel::String out = serializeMatrixRect(
            copy_rows, copy_cols, dtype, cache_lookup, st.notation, st.precision, settings, copy_table_cols
        );
        ui.SetClipboardText(out.as_ref());
        st.mutation_error.clear();
        return;
    }

    if (!session.isConnected()) {
        st.mutation_error = keel::String::from("Engine disconnected — cannot fetch uncached cells");
        return;
    }

    // Async IPC path: fetch exact [r0..r1] x [c0..c1] sub-rectangle from worker.
    VarTileRequest req;
    req.root_name = keel::String::from(root_name);
    req.path.reserve(path.size());
    for (keel::usize i = 0u; i < path.size(); ++i) {
        req.path.push_back(path[i].clone());
    }
    req.page = page;
    req.row0 = r0;
    req.col0 = c0;
    req.rows = keel::as<keel::u32>(copy_rows);
    req.cols = keel::as<keel::u32>(copy_cols);
    req.slice = slice.clone();

    keel::Arc<bool> alive = st.alive;
    MatrixGridState* st_ptr = &st;
    const NotationMode notation_snap = st.notation;
    const keel::i32 display_prec_snap = st.precision;
    const MatrixCopySettings settings_snap = settings;
    keel::Array<TableColumnMeta> cols_snap = cloneTableColMeta(st, c0, copy_cols);

    const keel::u32 rid = session.requestTile(
        req,
        [alive, st_ptr, req_seq, notation_snap, display_prec_snap, settings_snap,
         cols_snap = keel::move(cols_snap)](
            keel::u32,
            bool ok,
            VarTileResponse tile,
            keel::StringRef err
        ) {
            if (!*alive || req_seq != st_ptr->copy_seq) {
                return;
            }
            if (!ok) {
                st_ptr->mutation_error = keel::format("Copy failed: {}", err);
                return;
            }
            st_ptr->mutation_error.clear();
            st_ptr->pending_clipboard_text = serializeTileForClipboard(
                tile, notation_snap, display_prec_snap, settings_snap, cols_snap.as_ref()
            );
        }
    );

    if (rid != 0u) {
        st.mutation_error.clear();
    } else {
        st.mutation_error = keel::String::from("Copy failed: could not send request");
    }
}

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
) {
    MutateVarRequest mreq;
    mreq.kind = MutateKind::SetCellExpr;
    mreq.root_name = keel::String::from(root_name);
    mreq.path.reserve(path.size());
    for (keel::usize i = 0u; i < path.size(); ++i) {
        mreq.path.push_back(path[i].clone());
    }
    mreq.page = page;
    mreq.row = row;
    mreq.col = col;
    mreq.new_name = keel::String::from(expr);
    mreq.slice = slice.clone();

    keel::Arc<bool> alive = st.alive;
    MatrixGridState* st_ptr = &st;
    keel::discard(session.mutateVar(mreq, [alive, st_ptr](keel::u32, MutateVarResponse mr) {
        if (!*alive) return;
        if (mr.ok) {
            st_ptr->mutation_error.clear();
            st_ptr->cache.invalidateAll();
            ++st_ptr->stats_req_seq;
            st_ptr->stats_fetched_key = MatrixGridState::kInvalidSliceKey;
            st_ptr->stats_pending_key = MatrixGridState::kInvalidSliceKey;
            st_ptr->stats_fetched_page = MatrixGridState::kInvalidPage;
        } else {
            st_ptr->mutation_error = keel::move(mr.error_msg);
        }
    }));
}

void clearInlineEdit(MatrixGridState& st) noexcept {
    st.editing_cell = false;
    st.focus_edit_next = false;
    st.edit_was_focused = false;
}

void beginInlineEdit(
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 page,
    keel::u64 row,
    keel::u64 col
) {
    keel::u32 lr = 0u;
    keel::u32 lc = 0u;
    const VarTileResponse* tile = lookupCellInCache(st, slice_key, row, col, lr, lc);
    if (!tile) {
        return;
    }
    st.edit_row = row;
    st.edit_col = col;
    st.edit_page = page;
    st.edit_slice = st.slice.clone();
    st.edit_buf = formatTileCellForEdit(*tile, lr, lc);
    st.edit_initial = st.edit_buf.clone();
    st.editing_cell = true;
    st.focus_edit_next = true;
    st.edit_was_focused = false;
    ++st.edit_session_id;
    st.mutation_error.clear();
}

void applySliceAxes(
    MatrixGridState& st,
    const WorkspaceVarEntry& meta,
    keel::u32 new_row,
    keel::u32 new_col,
    bool swap_scroll
) noexcept {
    st.slice.row_dim = new_row;
    st.slice.col_dim = new_col;
    st.slice = normalize_slice_spec(st.slice, meta.dims.as_ref(), 0u);
    syncPageFromSlice(st, meta);
    if (swap_scroll) {
        const keel::f64 tmp = st.scroll_row;
        st.scroll_row = st.scroll_col;
        st.scroll_col = tmp;
    } else {
        st.scroll_row = 0.0;
        st.scroll_col = 0.0;
    }
    st.col_widths.clear();
    clearAutoFitCache(st);
    clearInlineEdit(st);
}

} // namespace matrix_grid_detail

keel::f32 measureInspectorMonoCharPx(guikit::ICanvas* canvas, keel::f32 fallback) noexcept {
    if (canvas != nullptr) {
        const keel::f32 m = canvas->MeasureTextStyled("0", 12.0f, guikit::FontStyle::Monospace).x;
        if (m > 2.0f && m < 64.0f) {
            return m;
        }
    }
    return (fallback > 2.0f) ? fallback : 7.2f;
}

MatrixGridView::~MatrixGridView() noexcept {
    if (m_state.alive) {
        *m_state.alive = false;
    }
}

void MatrixGridView::resetForTarget() noexcept {
    m_state.cache.invalidateAll();
    m_state.scroll_row = 0.0;
    m_state.scroll_col = 0.0;
    m_state.slice = {};
    m_state.slice_dirty_from_page = false;
    m_state.current_page = 0u;
    ++m_state.stats_req_seq;
    m_state.stats_fetched_key = kInvalidSliceKey;
    m_state.stats_pending_key = kInvalidSliceKey;
    m_state.stats_fetched_page = kInvalidPage;
    m_state.stats_fetched_scope = VarStatsScope::None;
    m_state.stats_pending_scope = VarStatsScope::None;
    m_state.active_stats = {};
    m_state.synced_generation = 0u;
    m_state.has_selection = false;
    m_state.sel_anchor_row = 0u;
    m_state.sel_anchor_col = 0u;
    m_state.sel_active_row = 0u;
    m_state.sel_active_col = 0u;
    m_state.dragging_selection = false;
    matrix_grid_detail::clearInlineEdit(m_state);
    m_state.edit_slice = {};
    m_state.edit_buf.clear();
    m_state.edit_initial.clear();
    m_state.mutation_error.clear();
    ++m_state.copy_seq;
    m_state.pending_clipboard_text.reset();
    m_state.col_widths.clear();
    m_state.auto_fit_columns = false;
    matrix_grid_detail::clearAutoFitCache(m_state);
    m_state.vscroll = {};
    m_state.hscroll = {};
    clearTableMeta();
}

void MatrixGridView::clearTableMeta() noexcept {
    m_state.table_mode = false;
    m_state.table_is_timetable = false;
    m_state.table_has_row_names = false;
    m_state.table_total_rows = 0u;
    m_state.table_columns.clear();
    m_state.context_header_col.reset();
}

void MatrixGridView::setTableMeta(const InspectPathResponse& inspect) {
    if (inspect.node_kind != InspectNodeKind::Table) {
        clearTableMeta();
        return;
    }
    const keel::u64 rows = !inspect.self_meta.dims.empty() ? inspect.self_meta.dims[0u] : 0u;
    if (m_state.table_mode &&
        m_state.table_is_timetable == inspect.is_timetable &&
        m_state.table_has_row_names == inspect.has_row_names &&
        m_state.table_total_rows == rows &&
        m_state.table_columns.size() == inspect.table_columns.size()) {
        bool same = true;
        for (keel::usize i = 0u; i < inspect.table_columns.size(); ++i) {
            const TableColumnMeta& a = m_state.table_columns[i];
            const TableColumnMeta& b = inspect.table_columns[i];
            if (a.name != b.name ||
                a.class_name != b.class_name ||
                a.units != b.units ||
                a.dtype != b.dtype ||
                a.sub_cols != b.sub_cols ||
                a.is_time_col != b.is_time_col ||
                a.is_numeric != b.is_numeric ||
                a.is_cell != b.is_cell ||
                a.is_editable != b.is_editable) {
                same = false;
                break;
            }
        }
        if (same) {
            return;
        }
    }
    m_state.table_mode = true;
    m_state.table_is_timetable = inspect.is_timetable;
    m_state.table_has_row_names = inspect.has_row_names;
    m_state.table_total_rows = rows;
    m_state.table_columns.clear();
    m_state.table_columns.reserve(inspect.table_columns.size());
    for (keel::usize i = 0u; i < inspect.table_columns.size(); ++i) {
        m_state.table_columns.push_back(inspect.table_columns[i].clone());
    }
    m_state.context_header_col.reset();
}

bool MatrixGridView::requestExportToFile(
    EngineSession& session,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    MatrixExportFormat fmt,
    keel::StringRef file_path
) {
    if (!session.isConnected() || file_path.empty()) {
        return false;
    }
    m_state.slice = normalize_slice_spec(m_state.slice, meta.dims.as_ref(), m_state.current_page);
    matrix_grid_detail::syncPageFromSlice(m_state, meta);
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    matrix_grid_detail::resolveSliceShape(m_state, meta, total_rows, total_cols, total_slices);
    if (total_rows == 0u || total_cols == 0u || total_rows * total_cols > kMaxExportCells) {
        m_state.mutation_error = keel::String::from("Export disabled for empty or huge matrices");
        return false;
    }

    VarTileRequest req;
    req.root_name = keel::String::from(root_name);
    req.path.reserve(path.size());
    for (keel::usize i = 0u; i < path.size(); ++i) {
        req.path.push_back(path[i].clone());
    }
    req.page = m_state.current_page;
    req.row0 = 0u;
    req.col0 = 0u;
    req.rows = keel::as<keel::u32>(total_rows);
    req.cols = keel::as<keel::u32>(total_cols);
    req.slice = m_state.slice.clone();

    keel::Arc<bool> alive = m_state.alive;
    State* st_ptr = &m_state;
    keel::String dest_path = keel::String::from(file_path);
    keel::String var_copy = keel::String::from(root_name);
    WorkspaceVarEntry meta_copy = meta.clone();
    keel::Array<TableColumnMeta> export_cols = matrix_grid_detail::cloneTableColMeta(m_state, 0u, total_cols);

    const keel::u32 rid = session.requestTile(
        req,
        [alive, st_ptr, fmt, dest_path = keel::move(dest_path), var_copy = keel::move(var_copy),
         meta_copy = keel::move(meta_copy), export_cols = keel::move(export_cols)](
            keel::u32, bool ok, VarTileResponse tile, keel::StringRef err
        ) {
            if (!*alive) return;
            if (!ok) {
                st_ptr->mutation_error = keel::String::from(err);
                return;
            }
            keel::String write_err;
            if (writeMatrixExportFile(
                    fmt, dest_path.as_ref(), var_copy.as_ref(), meta_copy, tile, write_err, export_cols.as_ref())) {
                st_ptr->mutation_error.clear();
            } else {
                st_ptr->mutation_error = keel::move(write_err);
            }
        }
    );
    return rid != 0u;
}

void MatrixGridView::prepareFrame(
    EngineSession& session,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta
) {
    State& st = m_state;
    if (st.slice_dirty_from_page) {
        st.slice = normalize_slice_spec(SliceSpec{}, meta.dims.as_ref(), st.current_page);
        st.slice_dirty_from_page = false;
    } else {
        st.slice = normalize_slice_spec(st.slice, meta.dims.as_ref(), st.current_page);
    }
    matrix_grid_detail::syncPageFromSlice(st, meta);

    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    matrix_grid_detail::resolveSliceShape(st, meta, total_rows, total_cols, total_slices);

    const keel::u64 slice_key = hash_slice_spec(st.slice);
    const keel::u64 ws_gen = session.workspaceGeneration();
    if (st.synced_generation != ws_gen) {
        st.synced_generation = ws_gen;
        st.cache.invalidateAll();
        ++st.stats_req_seq;
        st.stats_fetched_key = State::kInvalidSliceKey;
        st.stats_pending_key = State::kInvalidSliceKey;
        st.stats_fetched_page = State::kInvalidPage;
        st.stats_fetched_scope = VarStatsScope::None;
        st.stats_pending_scope = VarStatsScope::None;
        st.active_stats = {};
    }

    if (total_rows > 0u && total_cols > 0u) {
        if (!st.has_selection) {
            st.has_selection = true;
            st.sel_anchor_row = 0u;
            st.sel_anchor_col = 0u;
            st.sel_active_row = 0u;
            st.sel_active_col = 0u;
        } else {
            st.sel_anchor_row = keel::min(st.sel_anchor_row, total_rows - 1u);
            st.sel_anchor_col = keel::min(st.sel_anchor_col, total_cols - 1u);
            st.sel_active_row = keel::min(st.sel_active_row, total_rows - 1u);
            st.sel_active_col = keel::min(st.sel_active_col, total_cols - 1u);
        }
    } else {
        st.has_selection = false;
        matrix_grid_detail::clearInlineEdit(st);
    }

    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    const bool is_complex = (meta.dtype == WireDType::Complex64);
    const bool show_numeric_toolbar = !is_drillable && !st.table_mode && matrix_grid_detail::isNumericToolbarType(meta.dtype);
    st.current_is_cell_width_bucket = !show_numeric_toolbar;

    // Lazy statistics computation: do not request VarStatsReq unless the Stats bar or Heatmap is active!
    VarStatsScope required_stats_scope = VarStatsScope::None;
    if (show_numeric_toolbar && !is_complex && total_rows > 0u && total_cols > 0u) {
        const bool stats_bar_on = st.stats_settings.visible && (st.stats_settings.mask != 0u);
        if (stats_bar_on && (st.stats_settings.mask & kOrderStatBarMask) != 0u) {
            required_stats_scope = VarStatsScope::Full;
        } else if (stats_bar_on || st.heatmap) {
            required_stats_scope = VarStatsScope::BasicOnly;
        }
    }

    if (required_stats_scope != VarStatsScope::None) {
        const bool meta_satisfies =
            (total_slices <= 1u) &&
            meta.stats.has_basic &&
            (required_stats_scope == VarStatsScope::BasicOnly || meta.stats.has_order);
        const bool already_fetched =
            (st.stats_fetched_key == slice_key) &&
            (keel::to_underlying(st.stats_fetched_scope) >= keel::to_underlying(required_stats_scope));
        const bool already_pending =
            (st.stats_pending_key == slice_key) &&
            (keel::to_underlying(st.stats_pending_scope) >= keel::to_underlying(required_stats_scope));

        if (!already_fetched && meta_satisfies) {
            st.active_stats = meta.stats;
            st.stats_fetched_key = slice_key;
            st.stats_fetched_page = st.current_page;
            st.stats_fetched_scope = meta.stats.has_order ? VarStatsScope::Full : VarStatsScope::BasicOnly;
        } else if (!already_fetched && !already_pending && session.isConnected()) {
            st.stats_pending_key = slice_key;
            st.stats_pending_scope = required_stats_scope;
            const keel::u64 req_seq = ++st.stats_req_seq;
            VarStatsRequest sreq;
            sreq.root_name = keel::String::from(root_name);
            sreq.path.reserve(path.size());
            for (keel::usize i = 0u; i < path.size(); ++i) {
                sreq.path.push_back(path[i].clone());
            }
            sreq.page = keel::as<keel::i64>(st.current_page);
            sreq.slice = st.slice.clone();
            sreq.scope = required_stats_scope;
            keel::Arc<bool> alive = st.alive;
            State* st_ptr = &st;
            const keel::u64 req_key = slice_key;
            const keel::u64 req_page = st.current_page;
            const VarStatsScope req_scope = required_stats_scope;
            keel::discard(session.requestStats(
                sreq,
                [alive, st_ptr, req_seq, req_key, req_page, req_scope](keel::u32, bool ok, VarStatsResponse sr, keel::StringRef) {
                    if (!*alive || req_seq != st_ptr->stats_req_seq) return;
                    if (st_ptr->stats_pending_key == req_key) {
                        st_ptr->stats_pending_key = State::kInvalidSliceKey;
                        st_ptr->stats_pending_scope = VarStatsScope::None;
                    }
                    if (ok) {
                        st_ptr->active_stats = sr.stats;
                        st_ptr->stats_fetched_key = req_key;
                        st_ptr->stats_fetched_page = req_page;
                        st_ptr->stats_fetched_scope = req_scope;
                    }
                }
            ));
        }
    }
}

namespace matrix_grid_detail {

namespace {

[[nodiscard]] bool measureColumnFitPx(
    guikit::ICanvas* canvas,
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 col,
    keel::u64 first_row,
    keel::u64 scan_end_row,
    keel::f32 min_fit_px,
    keel::Arena& scratch,
    keel::f32& out_px
) {
    constexpr keel::f32 kGridCellPadTotal = 16.0f;
    auto measureTextWidth = [canvas](keel::StringRef text, keel::f32 font_size, guikit::FontStyle style) -> keel::f32 {
        return guikit::TextUtil::MeasureStyledWidth(text, font_size, canvas, style);
    };

    scratch.reset();
    keel::f32 best_w = 0.0f;
    if (st.table_mode && col < st.table_columns.size()) {
        const TableColumnMeta& tc = st.table_columns[keel::as<keel::usize>(col)];
        const keel::f32 name_w = measureTextWidth(tc.name.as_ref(), 11.5f, guikit::FontStyle::Bold) + kGridCellPadTotal;
        const keel::StringRef sub = formatTableColSubtitle(tc, scratch);
        const keel::f32 sub_w = measureTextWidth(sub, 10.0f, guikit::FontStyle::Regular) + kGridCellPadTotal;
        best_w = keel::max(name_w, sub_w);
    } else {
        const keel::StringRef hdr_lbl = keel::format_arena(scratch, "{}", col + 1u);
        best_w = measureTextWidth(hdr_lbl, 11.5f, guikit::FontStyle::Bold) + kGridCellPadTotal;
    }

    bool measured_any_cell = st.table_mode;
    for (keel::u64 r = first_row; r < scan_end_row; ++r) {
        keel::u32 lr = 0u;
        keel::u32 lc = 0u;
        const VarTileResponse* tile = lookupCellInCache(st, slice_key, r, col, lr, lc);
        if (tile == nullptr) {
            continue;
        }
        measured_any_cell = true;
        scratch.reset();
        const keel::StringRef cell_txt = formatTileCell(
            *tile, lr, lc, st.notation, st.precision, scratch
        );
        if (!cell_txt.empty()) {
            const keel::f32 cw = measureTextWidth(cell_txt, 12.0f, guikit::FontStyle::Monospace) + kGridCellPadTotal;
            best_w = keel::max(best_w, cw);
        }
    }

    if (!measured_any_cell) {
        return false;
    }
    out_px = keel::clamp(keel::ceil(best_w), min_fit_px, kMaxColWidth);
    return true;
}

} // namespace

void syncAutoFitColumns(
    guikit::ICanvas* canvas,
    const guikit::UiTheme& theme,
    MatrixGridState& st,
    const WorkspaceVarEntry& meta,
    bool force_now
) {
    if (!st.auto_fit_columns) {
        return;
    }
    st.slice = normalize_slice_spec(st.slice, meta.dims.as_ref(), st.current_page);
    syncPageFromSlice(st, meta);

    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    resolveSliceShape(st, meta, total_rows, total_cols, total_slices);
    if (total_rows == 0u || total_cols == 0u) {
        return;
    }

    refreshMonoCharWidth(canvas, st);
    const keel::u64 slice_key = hash_slice_spec(st.slice);
    const keel::f32 col_hdr_h = activeColHeaderHeight(st);
    const keel::u64 corner_rows = (st.table_mode && meta.dims.size() >= 2u) ? meta.dims[0u] : total_rows;
    const keel::u64 corner_cols = (st.table_mode && meta.dims.size() >= 2u) ? meta.dims[1u] : total_cols;
    const keel::f32 gutter_w = computeEffectiveGutterWidth(
        canvas, st, slice_key, total_rows, corner_rows, corner_cols
    );
    const guikit::ScrollbarMetrics sm = theme.GetScrollbar(guikit::UiSize::Sm);
    const keel::f32 sb_reserve = sm.trackWidth + sm.margin * 2.0f + 2.0f;
    const keel::f32 avail_h = (st.last_grid_bounds.h > col_hdr_h + 4.0f)
        ? (st.last_grid_bounds.h - col_hdr_h)
        : 400.0f;
    const keel::f64 est_vis_rows = keel::max(1.0, keel::as<keel::f64>(avail_h / kRowHeight));
    const bool need_v = total_rows > keel::as<keel::u64>(est_vis_rows);
    const keel::f32 avail_w = (st.last_grid_bounds.w > gutter_w + 4.0f)
        ? keel::max(1.0f, st.last_grid_bounds.w - gutter_w - (need_v ? sb_reserve : 0.0f))
        : 800.0f;

    const keel::f64 base_row_f = keel::floor(keel::clamp(
        st.scroll_row, 0.0, keel::as<keel::f64>(total_rows - 1u)
    ));
    const keel::u64 first_row = keel::as<keel::u64>(base_row_f);
    const keel::u64 max_vis_rows = keel::as<keel::u64>(keel::ceil(avail_h / kRowHeight)) + 2u;
    const keel::u64 scan_end_row = keel::min(total_rows, first_row + keel::min<keel::u64>(max_vis_rows, 128u));

    const keel::u64 epoch_hash = keel::hash_u64(keel::hash_args(
        st.cache.generation(),
        slice_key,
        keel::to_underlying(st.notation),
        st.precision,
        st.table_mode,
        st.table_columns.size(),
        keel::bit_cast<keel::u32>(st.mono_char_px)
    ));
    if (epoch_hash != st.auto_fit_epoch_hash) {
        st.auto_col_widths.clear();
        st.auto_fitted_sum_px = 0.0;
        st.auto_default_col_px = 0.0f;
        st.auto_fit_epoch_hash = epoch_hash;
        st.auto_fit_view_hash = 0u;
    }

    keel::u64 base_col = keel::min<keel::u64>(
        keel::as<keel::u64>(keel::max(0.0, st.scroll_col)),
        total_cols - 1u
    );
    const keel::f64 frac = keel::clamp(st.scroll_col - keel::as<keel::f64>(base_col), 0.0, 0.9999);
    const keel::u64 scroll_col_q = keel::as<keel::u64>(
        keel::max(0.0, keel::floor(st.scroll_col * 8.0))
    );
    const keel::u64 view_hash = keel::hash_u64(keel::hash_args(
        epoch_hash,
        st.cache.completedCount(),
        first_row,
        scan_end_row,
        scroll_col_q,
        keel::bit_cast<keel::u32>(avail_w),
        keel::bit_cast<keel::u32>(avail_h)
    ));
    if (!force_now && view_hash == st.auto_fit_view_hash) {
        return;
    }

    const keel::f32 min_fit_px = inspectorCharsToPx(kMinInspectorColChars, st.mono_char_px);
    keel::Arena scratch(8192u);
    auto fitOneCol = [&](keel::u64 c) {
        keel::f32 fitted = 0.0f;
        if (!measureColumnFitPx(canvas, st, slice_key, c, first_row, scan_end_row, min_fit_px, scratch, fitted)) {
            return;
        }
        if (const keel::f32* prev = st.auto_col_widths.get(c)) {
            const keel::f32 next_w = keel::max(*prev, fitted);
            st.auto_fitted_sum_px += keel::as<keel::f64>(next_w - *prev);
            st.auto_col_widths.put(c, next_w);
        } else {
            st.auto_fitted_sum_px += keel::as<keel::f64>(fitted);
            st.auto_col_widths.put(c, fitted);
        }
        st.auto_default_col_px = keel::clamp(
            keel::ceil(keel::as<keel::f32>(
                st.auto_fitted_sum_px / keel::as<keel::f64>(st.auto_col_widths.size())
            )),
            min_fit_px,
            kMaxColWidth
        );
    };

    // Greedy forward horizon scan accumulating newly fitted widths so revealed columns shrink immediately.
    keel::f32 accum_x = 0.0f;
    keel::u64 scanned = 0u;
    for (keel::u64 c = base_col; c < total_cols && scanned < 256u; ++c, ++scanned) {
        fitOneCol(c);
        const keel::f32 cw = getColWidth(st, c);
        if (c == base_col) {
            accum_x = -keel::as<keel::f32>(frac) * cw;
        }
        const bool was_beyond = (accum_x >= avail_w);
        accum_x += cw;
        if (was_beyond) {
            break;
        }
    }

    // Clamp scroll_col when shrinking revealed extra space, backfill newly exposed left columns, and re-clamp.
    bool need_h = false;
    keel::f64 est_vis_cols = 1.0;
    estimateHorizontalViewport(st, total_cols, avail_w, need_h, est_vis_cols);
    keel::f64 max_c = need_h ? keel::max(0.0, keel::as<keel::f64>(total_cols) - est_vis_cols) : 0.0;
    if (st.scroll_col > max_c) {
        st.scroll_col = max_c;
        const keel::u64 new_base = keel::min<keel::u64>(
            keel::as<keel::u64>(keel::max(0.0, st.scroll_col)),
            total_cols - 1u
        );
        if (new_base < base_col) {
            const keel::u64 backfill_start = (base_col - new_base > 256u) ? (base_col - 256u) : new_base;
            for (keel::u64 c = backfill_start; c < base_col; ++c) {
                fitOneCol(c);
            }
            estimateHorizontalViewport(st, total_cols, avail_w, need_h, est_vis_cols);
            max_c = need_h ? keel::max(0.0, keel::as<keel::f64>(total_cols) - est_vis_cols) : 0.0;
            if (st.scroll_col > max_c) {
                st.scroll_col = max_c;
            }
        }
    }

    const keel::u64 final_scroll_q = keel::as<keel::u64>(
        keel::max(0.0, keel::floor(st.scroll_col * 8.0))
    );
    st.auto_fit_view_hash = keel::hash_u64(keel::hash_args(
        epoch_hash,
        st.cache.completedCount(),
        first_row,
        scan_end_row,
        final_scroll_q,
        keel::bit_cast<keel::u32>(avail_w),
        keel::bit_cast<keel::u32>(avail_h)
    ));
}

} // namespace matrix_grid_detail

void MatrixGridView::resetColumnWidths() noexcept {
    m_state.auto_fit_columns = false;
    m_state.col_widths.clear();
    matrix_grid_detail::clearAutoFitCache(m_state);
}

void MatrixGridView::autoFitVisibleColumns(guikit::Context& ui, const WorkspaceVarEntry& meta) {
    m_state.col_widths.clear();
    matrix_grid_detail::clearAutoFitCache(m_state);
    m_state.auto_fit_columns = true;
    matrix_grid_detail::syncAutoFitColumns(ui.GetCanvas(), ui.GetTheme(), m_state, meta, /*force_now=*/true);
    ui.RequestRepaint(2);
}

void MatrixGridView::toggleAutoFitColumns(guikit::Context& ui, const WorkspaceVarEntry& meta) {
    if (m_state.auto_fit_columns) {
        resetColumnWidths();
        ui.RequestRepaint(2);
    } else {
        autoFitVisibleColumns(ui, meta);
    }
}

void MatrixGridView::autoFitSingleColumn(guikit::Context& ui, const WorkspaceVarEntry& meta, keel::u64 col) {
    using namespace matrix_grid_detail;
    State& st = m_state;
    st.slice = normalize_slice_spec(st.slice, meta.dims.as_ref(), st.current_page);
    syncPageFromSlice(st, meta);

    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    resolveSliceShape(st, meta, total_rows, total_cols, total_slices);
    if (total_rows == 0u || col >= total_cols) {
        return;
    }

    guikit::ICanvas* canvas = ui.GetCanvas();
    refreshMonoCharWidth(canvas, st);
    const keel::u64 slice_key = hash_slice_spec(st.slice);
    const keel::f32 col_hdr_h = activeColHeaderHeight(st);
    const keel::f32 avail_h = (st.last_grid_bounds.h > col_hdr_h + 4.0f)
        ? (st.last_grid_bounds.h - col_hdr_h)
        : 400.0f;
    const keel::f64 base_row_f = keel::floor(keel::clamp(
        st.scroll_row, 0.0, keel::as<keel::f64>(total_rows - 1u)
    ));
    const keel::u64 first_row = keel::as<keel::u64>(base_row_f);
    const keel::u64 max_vis_rows = keel::as<keel::u64>(keel::ceil(avail_h / kRowHeight)) + 2u;
    const keel::u64 scan_end_row = keel::min(total_rows, first_row + keel::min<keel::u64>(max_vis_rows, 128u));

    const keel::f32 min_fit_px = inspectorCharsToPx(kMinInspectorColChars, st.mono_char_px);
    keel::Arena scratch(8192u);
    keel::f32 fitted = 0.0f;
    if (measureColumnFitPx(canvas, st, slice_key, col, first_row, scan_end_row, min_fit_px, scratch, fitted)) {
        st.col_widths.put(col, fitted);
        st.resizing_col = false;
        ui.RequestRepaint(2);
    }
}

} // namespace numkit::ide
