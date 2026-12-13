#include <numkit/ide/views/widgets/matrix_grid_view.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/actions/menu_button.hpp>
#include <guikit/actions/segmented.hpp>
#include <guikit/actions/split_button.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/controls/slider.hpp>
#include <guikit/display/canvas_widget.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/fields/select.hpp>
#include <guikit/fields/spin_box.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/layout/split_view.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/overlays/popover.hpp>
#include <guikit/style/metrics.hpp>
#include <guikit/style/palette.hpp>
#include <guikit/style/state_color.hpp>
#include <guikit/surfaces/box.hpp>
#include <keel/arena.h>
#include <keel/format.h>
#include <keel/math.h>
#include <keel/memory.h>

namespace numkit::ide {

namespace {

using MatrixGridState = MatrixGridView::State;

inline constexpr keel::f32 kRowHeight = 24.0f;
inline constexpr keel::f32 kColHeaderHeight = 26.0f;
inline constexpr keel::f32 kMinColWidth = 44.0f;
inline constexpr keel::f32 kMaxColWidth = 480.0f;

[[nodiscard]] keel::f32 computeGutterWidth(keel::u64 total_rows, keel::u64 total_cols) noexcept {
    auto countDigits = [](keel::u64 n) noexcept -> keel::u64 {
        keel::u64 d = 1u;
        while (n >= 10u) {
            n /= 10u;
            ++d;
        }
        return d;
    };
    const keel::u64 row_d = countDigits(total_rows);
    const keel::u64 corner_chars = row_d + 1u + countDigits(total_cols);
    const keel::f32 for_rows = 18.0f + keel::as<keel::f32>(row_d) * 8.5f;
    const keel::f32 for_corner = 14.0f + keel::as<keel::f32>(corner_chars) * 6.8f;
    return keel::max(54.0f, keel::max(for_rows, for_corner));
}

void refreshMonoCharWidth(guikit::ICanvas* canvas, MatrixGridState& st) noexcept {
    st.mono_char_px = measureInspectorMonoCharPx(canvas, st.mono_char_px);
}

[[nodiscard]] keel::f32 getDefaultColWidth(const MatrixGridState& st) noexcept {
    const keel::i32 raw_chars = st.current_is_cell_width_bucket
        ? st.col_width_settings.cell_chars
        : st.col_width_settings.numeric_chars;
    return inspectorCharsToPx(raw_chars, st.mono_char_px);
}

[[nodiscard]] keel::f32 getColWidth(const MatrixGridState& st, keel::u64 col) noexcept {
    if (const keel::f32* found = st.col_widths.get(col)) {
        return *found;
    }
    return getDefaultColWidth(st);
}

[[nodiscard]] keel::u64 computeLinearCellIndex(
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
    resolve_slice_shape(st.slice, meta.dims.as_ref(), out_rows, out_cols, out_slices);
}

[[nodiscard]] keel::String formatSliceCoord(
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

[[nodiscard]] keel::StringRef formatSliceFormula(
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

[[nodiscard]] bool isNumericToolbarType(WireDType dt) noexcept {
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

[[nodiscard]] guikit::Color computeSoftHeatColor(keel::f64 val, keel::f64 mn, keel::f64 mx) noexcept {
    const keel::f64 span = mx - mn;
    if (span <= 1e-18) {
        return guikit::Color::Transparent();
    }
    const keel::f64 t = keel::clamp((val - mn) / span, 0.0, 1.0);
    // Soft perceptual blue (low) -> teal (mid) -> warm terracotta/amber (high),
    // keeping cell text crisp and readable on both dark and light themes.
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
    const keel::f64 edge_weight = keel::abs(t - 0.5) * 2.0; // 0 at mid, 1 at extremes
    const keel::f64 alpha_f = 0.16 + 0.22 * edge_weight;    // 0.16 .. 0.38
    return guikit::Color(
        keel::as<keel::u8>(keel::clamp(r, 0.0, 255.0)),
        keel::as<keel::u8>(keel::clamp(g, 0.0, 255.0)),
        keel::as<keel::u8>(keel::clamp(b, 0.0, 255.0)),
        keel::as<keel::u8>(keel::clamp(alpha_f * 255.0, 0.0, 255.0))
    );
}

[[nodiscard]] const VarTileResponse* lookupCellInCache(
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
    if (st.col_widths.empty()) {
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

[[nodiscard]] bool findColAtX(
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

[[nodiscard]] bool computeCellScreenRect(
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
    if (b.w <= gutter_w + 4.0f || b.h <= kColHeaderHeight + 4.0f || total_rows == 0u || total_cols == 0u) {
        return false;
    }
    const keel::f64 est_vis_rows = keel::max(1.0, keel::as<keel::f64>((b.h - kColHeaderHeight) / kRowHeight));
    const bool need_v = total_rows > keel::as<keel::u64>(est_vis_rows);
    bool need_h = false;
    keel::f64 est_vis_cols = 1.0;
    estimateHorizontalViewport(
        st, total_cols, keel::max(1.0f, b.w - gutter_w - (need_v ? sb_reserve : 0.0f)), need_h, est_vis_cols
    );
    const guikit::Rect body_rect{
        b.x + gutter_w,
        b.y + kColHeaderHeight,
        keel::max(1.0f, b.w - gutter_w - (need_v ? sb_reserve : 0.0f)),
        keel::max(1.0f, b.h - kColHeaderHeight - (need_h ? sb_reserve : 0.0f))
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

[[nodiscard]] guikit::ScrollbarGeometry computeNormalizedScrollbar(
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

void flushPendingClipboard(guikit::Context& ui, MatrixGridState& st) {
    if (st.pending_clipboard_text.has_value()) {
        ui.SetClipboardText(st.pending_clipboard_text->as_ref());
        st.pending_clipboard_text.reset();
    }
}

enum class CopyScope : keel::u8 {
    Selection = 0,
    SelectionOrAll = 1,
    WholeMatrix = 2
};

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
        const MatrixCellLookupFn cache_lookup = [&st, slice_key, r0, c0](keel::u64 dr, keel::u64 dc) noexcept -> MatrixCellLocation {
            keel::u32 lr = 0u;
            keel::u32 lc = 0u;
            const VarTileResponse* tile = lookupCellInCache(st, slice_key, r0 + dr, c0 + dc, lr, lc);
            return MatrixCellLocation{tile, lr, lc};
        };
        const keel::String out = serializeMatrixRect(
            copy_rows, copy_cols, dtype, cache_lookup, st.notation, st.precision, settings
        );
        ui.SetClipboardText(out.as_ref());
        st.mutation_error.clear();
        return;
    }

    if (!session.isConnected()) {
        st.mutation_error = keel::String::from("Engine disconnected — cannot fetch uncached cells");
        return;
    }

    // Async IPC path: fetch exact [r0..r1] x [c0..c1] sub-rectangle from worker without truncating or emitting empty commas.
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

    const keel::u32 rid = session.requestTile(
        req,
        [alive, st_ptr, req_seq, notation_snap, display_prec_snap, settings_snap](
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
                tile, notation_snap, display_prec_snap, settings_snap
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

[[nodiscard]] keel::f32 computeInlineEditorWidth(
    guikit::Context& ui,
    keel::f32 cell_w,
    keel::StringRef text
) noexcept {
    const keel::f32 min_w = keel::max(cell_w, kMinColWidth);
    const auto& m = ui.GetTheme().GetMetrics(guikit::UiSize::Xs);
    keel::f32 text_w = 0.0f;
    if (guikit::ICanvas* canvas = ui.GetCanvas(); canvas != nullptr && !text.empty()) {
        text_w = canvas->MeasureText(text, m.fontSize).x;
    } else {
        text_w = keel::as<keel::f32>(text.size()) * (m.fontSize * 0.6f);
    }
    const keel::f32 desired_w = text_w + m.paddingX * 2.0f + 16.0f;
    return keel::clamp(keel::max(min_w, desired_w), min_w, keel::max(min_w, 340.0f));
}

void renderInlineCellEditor(
    guikit::Context& ui,
    EngineSession& session,
    MatrixGridState& st,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    keel::u64 total_rows,
    keel::u64 total_cols,
    keel::f32 gutter_w,
    keel::f32 sb_reserve,
    bool effective_read_only,
    guikit::Id grid_id
) {
    guikit::Rect cell_rect{};
    if (st.editing_cell &&
        (effective_read_only ||
         !computeCellScreenRect(st, total_rows, total_cols, gutter_w, sb_reserve, st.edit_row, st.edit_col, cell_rect))) {
        clearInlineEdit(st);
    }

    const keel::f32 ed_w = st.editing_cell
        ? computeInlineEditorWidth(ui, cell_rect.w, st.edit_buf.as_ref())
        : 0.0f;
    const guikit::Rect anchor{cell_rect.x, cell_rect.y, ed_w, cell_rect.h};
    bool commit_now = false;
    bool cancel_now = false;

    {
        auto pop = guikit::Popover(ui, st.editing_cell, {
            .anchorRect = anchor,
            .placement = guikit::PopoverPlacement::Overlay,
            .offset = 0.0f,
            .closeOnClickOutside = true,
            .closeOnEscape = false
        });
        if (pop) {
            auto edit_scope = ui.IdScope(st.edit_session_id);
            guikit::Response ed_res = guikit::InputField(ui, st.edit_buf, {
                .selectAllOnFocus = true,
                .size = guikit::UiSize::Xs,
                .width = ed_w,
                .height = kRowHeight,
                .status = guikit::UiVariant::Primary
            });
            if (st.focus_edit_next) {
                st.focus_edit_next = false;
                ed_res.Focus();
                ui.RequestRepaint(2);
            }
            if (ed_res.submitted) {
                commit_now = true;
            } else if (ui.ConsumeKey(guikit::Key::Escape)) {
                cancel_now = true;
            } else if (st.edit_was_focused && !ed_res.focused) {
                if (st.edit_buf != st.edit_initial) {
                    commit_now = true;
                } else {
                    cancel_now = true;
                }
            }
            if (ed_res.focused) {
                st.edit_was_focused = true;
            }
        } else if (pop.closedByUser) {
            // Clicking outside commits changes (matches MATLAB / Excel onBlur behavior).
            if (st.edit_buf != st.edit_initial) {
                commit_now = true;
            } else {
                cancel_now = true;
            }
        }
    }

    if (commit_now) {
        const keel::String rhs = formatCellInputToRhs(st.edit_buf.as_ref(), meta.dtype);
        if (!rhs.empty()) {
            submitCellMutation(
                session, st, root_name, path, st.edit_slice, st.edit_page, st.edit_row, st.edit_col, rhs.as_ref()
            );
        }
        clearInlineEdit(st);
        ui.RequestFocus(grid_id, guikit::FocusReason::Programmatic);
    } else if (cancel_now) {
        clearInlineEdit(st);
        ui.RequestFocus(grid_id, guikit::FocusReason::Programmatic);
    }
}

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
    const MatrixGridView::DrillCallback& on_drill
) {
    if (auto menu = guikit::ContextMenuOnRightClick(ui, grid_res, {.size = guikit::UiSize::Sm})) {
        if (is_drillable && on_drill && st.has_selection) {
            if (menu.Item("Drill Into Element", {.icon = guikit::Icon::ArrowRight()})) {
                on_drill(computeLinearCellIndex(
                    st.slice, meta.dims.as_ref(), st.sel_active_row, st.sel_active_col, total_rows
                ));
            }
        } else if (!effective_read_only) {
            if (menu.Item("Edit Cell", {.shortcut = "Enter / F2", .icon = guikit::Icon::Edit(), .disabled = !st.has_selection})) {
                beginInlineEdit(st, slice_key, page_val, st.sel_active_row, st.sel_active_col);
            }
        }
        if (menu.Item("Copy Selection", {
            .action = guikit::KeyAction::Copy,
            .icon = guikit::Icon::Copy(),
            .disabled = !st.has_selection
        })) {
            copyMatrixOrSelection(
                ui, session, st, root_name, path, meta.dtype, st.slice, slice_key, page_val, total_rows, total_cols,
                st.copy_settings, CopyScope::Selection
            );
        }
        if (menu.Item("Copy All", {.icon = guikit::Icon::Copy(), .disabled = (total_rows == 0u || total_cols == 0u)})) {
            copyMatrixOrSelection(
                ui, session, st, root_name, path, meta.dtype, st.slice, slice_key, page_val, total_rows, total_cols,
                st.copy_settings, CopyScope::WholeMatrix
            );
        }
        menu.Separator();
        if (menu.Item("Auto-Fit Visible Columns", {.disabled = (total_rows == 0u || total_cols == 0u)})) {
            view.autoFitVisibleColumns(ui, meta);
        }
        if (menu.Item("Reset Column Widths")) {
            st.col_widths.clear();
        }
    }
}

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
    bool can_escape_back
) {
    guikit::Separator(ui);
    if (auto sbar = guikit::Row(ui, {
        .gap = 8.0f,
        .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
        .align = guikit::Alignment::Center,
        .width = guikit::SizeMode::Stretch
    })) {
        keel::Arena& arena = ui.GetArena();

        // Left: active cell exact value OR multi-cell selection summary
        if (st.has_selection && total_rows > 0u && total_cols > 0u) {
            const keel::u64 r0 = keel::min(st.sel_anchor_row, st.sel_active_row);
            const keel::u64 r1 = keel::max(st.sel_anchor_row, st.sel_active_row);
            const keel::u64 c0 = keel::min(st.sel_anchor_col, st.sel_active_col);
            const keel::u64 c1 = keel::max(st.sel_anchor_col, st.sel_active_col);
            const keel::u64 sr = r1 - r0 + 1u;
            const keel::u64 sc = c1 - c0 + 1u;

            if (sr > 1u || sc > 1u) {
                const keel::String p0 = formatSliceCoord(st.slice, meta.dims.as_ref(), r0, c0);
                const keel::String p1 = formatSliceCoord(st.slice, meta.dims.as_ref(), r1, c1);
                guikit::Text(
                    ui,
                    ui.Format("{}..{}", p0, p1),
                    {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Secondary}
                );
                guikit::Text(ui, "|", {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Muted});
                guikit::Text(
                    ui,
                    ui.Format("Sel {}x{}", sr, sc),
                    {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Secondary}
                );
            } else {
                keel::String cell_info = formatSliceCoord(
                    st.slice, meta.dims.as_ref(), st.sel_active_row, st.sel_active_col
                );

                keel::u32 lr = 0u;
                keel::u32 lc = 0u;
                if (const VarTileResponse* tile = lookupCellInCache(
                        st, slice_key, st.sel_active_row, st.sel_active_col, lr, lc)) {
                    const keel::String exact_val = formatTileCellForEdit(*tile, lr, lc);
                    if (!exact_val.empty()) {
                        cell_info.append(" = ");
                        if (exact_val.size() > 48u) {
                            cell_info.append(exact_val.as_ref().substr(0u, 45u));
                            cell_info.append("...");
                        } else {
                            cell_info.append(exact_val);
                        }
                    }
                }
                guikit::Text(ui, cell_info.as_ref(), {
                    .role = guikit::TextRole::CodeSmall,
                    .variant = guikit::UiVariant::Secondary
                });
            }
        } else {
            guikit::Text(ui, "(empty)", {
                .role = guikit::TextRole::CodeSmall,
                .variant = guikit::UiVariant::Muted
            });
        }

        if (!st.mutation_error.empty()) {
            guikit::Tag(ui, st.mutation_error.as_ref(), {
                .size = guikit::UiSize::Xs,
                .variant = guikit::UiVariant::Danger
            });
        }

        guikit::Spacer(ui);

        // Right: NaN warning (when present) | dims & class | bytes | read/write or Disconnected | shortcuts tooltip
        if (show_numeric_toolbar && st.active_stats.has_nan) {
            guikit::Tag(ui, "NaN", {
                .size = guikit::UiSize::Xs,
                .variant = guikit::UiVariant::Warning
            });
        }

        guikit::Text(
            ui,
            ui.Format("{} {}", formatDims(meta.dims, arena), meta.class_name),
            {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Muted}
        );
        guikit::Text(ui, "|", {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Muted});
        guikit::Text(
            ui,
            formatBytes(meta.bytes, arena),
            {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Muted}
        );
        guikit::Text(ui, "|", {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Muted});
        if (!session.isConnected()) {
            guikit::Tag(ui, "Disconnected", {
                .size = guikit::UiSize::Xs,
                .variant = guikit::UiVariant::Danger
            });
        } else {
            guikit::Text(
                ui,
                effective_read_only ? "read-only" : "read/write",
                {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Muted}
            );
        }

        const keel::StringRef copy_sc = ui.ActionShortcut(guikit::KeyAction::Copy);
        const keel::StringRef copy_key = copy_sc.empty() ? keel::StringRef("Ctrl+C") : copy_sc;
        const keel::StringRef shortcut_tip = is_drillable
            ? (can_escape_back
                ? ui.Format("Arrows: navigate | Enter / Double-click: drill in | {}: copy | Esc: back", copy_key)
                : ui.Format("Arrows: navigate | Enter / Double-click: drill in | {}: copy | Esc: close", copy_key))
            : (can_escape_back
                ? ui.Format("Arrows: navigate | Enter / F2 / Double-click: edit | {}: copy | Esc: back", copy_key)
                : ui.Format("Arrows: navigate | Enter / F2 / Double-click: edit | {}: copy | Esc: close", copy_key));
        keel::discard(guikit::Button(ui, {
            .icon = guikit::Icon::Info(),
            .square = true,
            .tooltip = shortcut_tip,
            .size = guikit::UiSize::Xs,
            .style = guikit::ButtonStyle::Ghost
        }));
    }
}

void renderInlinePlotStub(
    guikit::Context& ui,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    MatrixGridState& st
) {
    const guikit::ThemePalette& pal = ui.GetTheme().palette;
    if (auto panel = guikit::Box(ui, {
        .direction = guikit::FlexDirection::Column,
        .gap = 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch,
        .background = guikit::StateColor{pal.surface},
        .border = {.width = 1.0f, .radius = 0.0f, .color = guikit::StateColor{pal.borderSubtle}}
    })) {
        if (auto hdr = guikit::Row(ui, {
            .gap = 8.0f,
            .padding = guikit::Padding::Symmetric(10.0f, 6.0f),
            .align = guikit::Alignment::Center,
            .width = guikit::SizeMode::Stretch
        })) {
            guikit::Text(ui, "INLINE PLOT", {
                .role = guikit::TextRole::LabelSmall,
                .variant = guikit::UiVariant::Secondary
            });
            guikit::Tag(ui, "Stub", {
                .size = guikit::UiSize::Xs,
                .variant = guikit::UiVariant::Muted
            });
            guikit::Spacer(ui);
            if (guikit::Button(ui, {
                .icon = guikit::Icon::Close(),
                .square = true,
                .tooltip = "Close inline plot",
                .size = guikit::UiSize::Xs,
                .style = guikit::ButtonStyle::Ghost
            })) {
                st.show_plot = false;
            }
        }

        guikit::Separator(ui);

        if (auto center = guikit::Column(ui, {
            .gap = 8.0f,
            .padding = guikit::Padding::All(20.0f),
            .align = guikit::Alignment::Center,
            .justify = guikit::Justify::Center,
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Stretch
        })) {
            const keel::String target_title = formatInspectTargetTitle(root_name, path);
            const keel::StringRef dims_s = formatDims(meta.dims, ui.GetArena());
            guikit::Tag(ui, "Inline Plot", {
                .icon = guikit::Icon::LineChart(),
                .size = guikit::UiSize::Md,
                .variant = guikit::UiVariant::Info
            });
            guikit::Text(ui, ui.Format("{} ({} {})", target_title, dims_s, meta.class_name), {
                .role = guikit::TextRole::CodeSmall,
                .variant = guikit::UiVariant::Secondary
            });
            guikit::Text(ui, "Interactive 1D / 2D / 3D plots will be implemented separately.", {
                .role = guikit::TextRole::BodySmall,
                .variant = guikit::UiVariant::Muted
            });
        }
    }
}

void triggerSaveAsDialogAndExport(
    guikit::Context& ui,
    EngineSession& session,
    MatrixGridView& view,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    MatrixExportFormat fmt
) {
    keel::StringRef title = "Export CSV";
    keel::StringRef ext = "csv";
    guikit::FileDialogFilter filter{"CSV Files", "*.csv"};
    switch (fmt) {
        case MatrixExportFormat::Csv:
            title = "Export as CSV";
            ext = "csv";
            filter = {"CSV Files (*.csv)", "*.csv"};
            break;
        case MatrixExportFormat::Tsv:
            title = "Export as TSV";
            ext = "tsv";
            filter = {"TSV Files (*.tsv)", "*.tsv"};
            break;
        case MatrixExportFormat::Json:
            title = "Export as JSON";
            ext = "json";
            filter = {"JSON Files (*.json)", "*.json"};
            break;
        case MatrixExportFormat::NumkitScript:
            title = "Export as NumKit Script";
            ext = "m";
            filter = {"NumKit / MATLAB Scripts (*.m)", "*.m"};
            break;
        case MatrixExportFormat::NumpyNpy:
            title = "Export as NumPy .npy";
            ext = "npy";
            filter = {"NumPy Binary (*.npy)", "*.npy"};
            break;
    }

    const keel::String def_name = keel::format("{}.{}", root_name, ext);
    const guikit::FileDialogFilter filters[2] = {
        filter,
        {"All Files (*.*)", "*.*"}
    };
    guikit::FileDialogOptions opts;
    opts.kind = guikit::FileDialogKind::SaveFile;
    opts.title = title;
    opts.defaultPath = session.cwd();
    opts.defaultName = def_name.as_ref();
    opts.filters = keel::ArrayRef<guikit::FileDialogFilter>(filters, 2u);

    const guikit::FileDialogResult sel = guikit::ShowSaveFileDialog(ui, opts);
    if (sel.accepted && !sel.paths.empty()) {
        keel::discard(view.requestExportToFile(session, root_name, path, meta, fmt, sel.paths[0u].as_ref()));
    }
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
    clearInlineEdit(st);
}

} // namespace

keel::f32 measureInspectorMonoCharPx(guikit::ICanvas* canvas, keel::f32 fallback) noexcept {
    if (canvas != nullptr) {
        const keel::f32 m = canvas->MeasureTextStyled("0", 12.0f, guikit::FontStyle::Monospace).x;
        if (m > 2.0f && m < 64.0f) {
            return m;
        }
    }
    return (fallback > 2.0f) ? fallback : 7.2f;
}

InspectorColWidthToolbarResult renderInspectorColWidthControls(
    guikit::Context& ui,
    keel::i32& width_chars,
    bool compact_labels,
    bool fit_disabled,
    keel::StringRef slider_tooltip,
    keel::StringRef fit_tooltip
) {
    InspectorColWidthToolbarResult res{};
    auto cw_scope = ui.IdScope("col_width_controls");
    if (!compact_labels) {
        guikit::Text(ui, "WIDTH", {
            .role = guikit::TextRole::LabelSmall,
            .variant = guikit::UiVariant::Muted
        });
    }
    const guikit::Response sl_res = guikit::Slider(
        ui,
        width_chars,
        kMinInspectorColChars,
        kMaxInspectorColChars,
        {
            .step = 1.0,
            .showValue = false,
            .tooltip = slider_tooltip,
            .size = guikit::UiSize::Sm,
            .width = 76.0f
        }
    );
    if (sl_res.changed) {
        width_chars = keel::clamp(width_chars, kMinInspectorColChars, kMaxInspectorColChars);
        res.width_changed = true;
    }
    guikit::Text(ui, ui.Format("{}", width_chars), {
        .role = guikit::TextRole::CodeSmall,
        .variant = guikit::UiVariant::Secondary
    });
    if (guikit::Button(ui, {
        .text = "Fit",
        .tooltip = fit_tooltip,
        .disabled = fit_disabled,
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Outline
    })) {
        res.fit_clicked = true;
    }
    return res;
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
    clearInlineEdit(m_state);
    m_state.edit_slice = {};
    m_state.edit_buf.clear();
    m_state.edit_initial.clear();
    m_state.mutation_error.clear();
    ++m_state.copy_seq;
    m_state.pending_clipboard_text.reset();
    m_state.col_widths.clear();
    m_state.vscroll = {};
    m_state.hscroll = {};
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
    syncPageFromSlice(m_state, meta);
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    resolveSliceShape(m_state, meta, total_rows, total_cols, total_slices);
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
    MatrixGridState* st_ptr = &m_state;
    keel::String dest_path = keel::String::from(file_path);
    keel::String var_copy = keel::String::from(root_name);
    WorkspaceVarEntry meta_copy = meta.clone();

    const keel::u32 rid = session.requestTile(
        req,
        [alive, st_ptr, fmt, dest_path = keel::move(dest_path), var_copy = keel::move(var_copy),
         meta_copy = keel::move(meta_copy)](keel::u32, bool ok, VarTileResponse tile, keel::StringRef err) {
            if (!*alive) return;
            if (!ok) {
                st_ptr->mutation_error = keel::String::from(err);
                return;
            }
            keel::String write_err;
            if (writeMatrixExportFile(fmt, dest_path.as_ref(), var_copy.as_ref(), meta_copy, tile, write_err)) {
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
    syncPageFromSlice(st, meta);

    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    resolveSliceShape(st, meta, total_rows, total_cols, total_slices);

    const keel::u64 slice_key = hash_slice_spec(st.slice);
    const keel::u64 ws_gen = session.workspaceGeneration();
    if (st.synced_generation != ws_gen) {
        st.synced_generation = ws_gen;
        st.cache.invalidateAll();
        ++st.stats_req_seq;
        st.stats_fetched_key = MatrixGridState::kInvalidSliceKey;
        st.stats_pending_key = MatrixGridState::kInvalidSliceKey;
        st.stats_fetched_page = MatrixGridState::kInvalidPage;
        st.stats_fetched_scope = VarStatsScope::None;
        st.stats_pending_scope = VarStatsScope::None;
        st.active_stats = {};
    }

    // Default active cell to (1, 1) when matrix is non-empty, matching reference screenshots.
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
        clearInlineEdit(st);
    }

    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    const bool is_complex = (meta.dtype == WireDType::Complex64);
    const bool show_numeric_toolbar = !is_drillable && isNumericToolbarType(meta.dtype);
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
            MatrixGridState* st_ptr = &st;
            const keel::u64 req_key = slice_key;
            const keel::u64 req_page = st.current_page;
            const VarStatsScope req_scope = required_stats_scope;
            keel::discard(session.requestStats(
                sreq,
                [alive, st_ptr, req_seq, req_key, req_page, req_scope](keel::u32, bool ok, VarStatsResponse sr, keel::StringRef) {
                    if (!*alive || req_seq != st_ptr->stats_req_seq) return;
                    if (st_ptr->stats_pending_key == req_key) {
                        st_ptr->stats_pending_key = MatrixGridState::kInvalidSliceKey;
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

bool MatrixGridView::hasToolbarControls(const WorkspaceVarEntry& meta) const noexcept {
    keel::unused(meta);
    return true;
}

bool MatrixGridView::hasSliceControls(const WorkspaceVarEntry& meta) const noexcept {
    return meta.dims.size() > 2u;
}

void MatrixGridView::autoFitVisibleColumns(guikit::Context& ui, const WorkspaceVarEntry& meta) {
    State& st = m_state;
    st.slice = normalize_slice_spec(st.slice, meta.dims.as_ref(), st.current_page);
    syncPageFromSlice(st, meta);

    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    resolveSliceShape(st, meta, total_rows, total_cols, total_slices);
    if (total_rows == 0u || total_cols == 0u) {
        return;
    }

    const keel::u64 slice_key = hash_slice_spec(st.slice);
    const keel::f32 gutter_w = computeGutterWidth(total_rows, total_cols);
    const keel::f32 avail_w = (st.last_grid_bounds.w > gutter_w + 4.0f)
        ? (st.last_grid_bounds.w - gutter_w)
        : 800.0f;
    const keel::f32 avail_h = (st.last_grid_bounds.h > kColHeaderHeight + 4.0f)
        ? (st.last_grid_bounds.h - kColHeaderHeight)
        : 400.0f;

    const keel::f64 base_row_f = keel::floor(keel::clamp(
        st.scroll_row, 0.0, keel::as<keel::f64>(total_rows - 1u)
    ));
    const keel::u64 first_row = keel::as<keel::u64>(base_row_f);
    const keel::u64 max_vis_rows = keel::as<keel::u64>(keel::ceil(avail_h / kRowHeight)) + 2u;
    const keel::u64 scan_end_row = keel::min(total_rows, first_row + keel::min<keel::u64>(max_vis_rows, 128u));

    keel::u64 first_col = 0u;
    keel::u64 last_col = 0u;
    keel::f32 dummy_off = 0.0f;
    computeColumnRangeX(st, total_cols, avail_w, first_col, last_col, dummy_off);

    guikit::ICanvas* canvas = ui.GetCanvas();
    refreshMonoCharWidth(canvas, st);
    const keel::f32 min_fit_px = inspectorCharsToPx(kMinInspectorColChars, st.mono_char_px);
    auto measureTextWidth = [canvas](keel::StringRef text, keel::f32 font_size, guikit::FontStyle style) -> keel::f32 {
        if (text.empty()) {
            return 0.0f;
        }
        if (canvas != nullptr) {
            return canvas->MeasureTextStyled(text, font_size, style).x;
        }
        return keel::as<keel::f32>(text.size()) * (font_size * 0.62f);
    };

    keel::Arena scratch(8192u);
    for (keel::u64 c = first_col; c <= last_col && c < total_cols; ++c) {
        scratch.reset();
        const keel::StringRef hdr_lbl = keel::format_arena(scratch, "{}", c + 1u);
        keel::f32 best_w = measureTextWidth(hdr_lbl, 11.5f, guikit::FontStyle::Bold) + 18.0f;

        bool measured_any_cell = false;
        for (keel::u64 r = first_row; r < scan_end_row; ++r) {
            keel::u32 lr = 0u;
            keel::u32 lc = 0u;
            const VarTileResponse* tile = lookupCellInCache(st, slice_key, r, c, lr, lc);
            if (tile == nullptr) {
                continue;
            }
            measured_any_cell = true;
            scratch.reset();
            const keel::StringRef cell_txt = formatTileCell(
                *tile, lr, lc, st.notation, st.precision, scratch
            );
            if (!cell_txt.empty()) {
                const keel::f32 cw = measureTextWidth(cell_txt, 12.0f, guikit::FontStyle::Monospace) + 18.0f;
                best_w = keel::max(best_w, cw);
            }
        }

        if (measured_any_cell) {
            const keel::f32 fitted = keel::clamp(
                keel::ceil(best_w),
                min_fit_px,
                kMaxColWidth
            );
            st.col_widths.put(c, fitted);
        }
    }
    ui.RequestRepaint(2);
}

bool MatrixGridView::hasVisibleStats(const WorkspaceVarEntry& meta) const noexcept {
    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    const bool is_complex = (meta.dtype == WireDType::Complex64);
    const bool show_numeric_toolbar = !is_drillable && isNumericToolbarType(meta.dtype);
    return show_numeric_toolbar &&
           !is_complex &&
           m_state.active_stats.has_basic &&
           m_state.stats_settings.visible &&
           m_state.stats_settings.mask != 0u;
}

void MatrixGridView::renderSliceControls(
    guikit::Context& ui,
    const WorkspaceVarEntry& meta
) {
    if (meta.dims.size() <= 2u) {
        return;
    }

    State& st = m_state;
    st.slice = normalize_slice_spec(st.slice, meta.dims.as_ref(), st.current_page);
    syncPageFromSlice(st, meta);

    const keel::usize ndim = meta.dims.size();
    keel::SmallArray<keel::StringRef, 8> dim_labels;
    dim_labels.reserve(ndim);
    for (keel::usize d = 0u; d < ndim; ++d) {
        dim_labels.push_back(ui.Format("d{} ({})", d + 1u, meta.dims[d]));
    }

    static constexpr keel::f32 kSliceFieldWidth = 124.0f;

    if (auto sgrp = guikit::Row(ui, {
        .gap = 6.0f,
        .align = guikit::Alignment::Center,
        .width = guikit::SizeMode::Stretch
    })) {
        guikit::Text(ui, "Slice:", {
            .role = guikit::TextRole::LabelSmall,
            .variant = guikit::UiVariant::Muted
        });

        // ── Row / Col Axis Selectors + Swap Button ──────────────────────────
        keel::usize row_dim = st.slice.row_dim;
        {
            auto r_scope = ui.IdScope("slice_row_axis");
            const guikit::Response r_sel = guikit::Select(ui, row_dim, dim_labels.as_ref(), {
                .tooltip = "Dimension mapped to grid rows",
                .size = guikit::UiSize::Xs,
                .width = kSliceFieldWidth
            });
            if (r_sel.changed && row_dim < ndim && row_dim != st.slice.row_dim) {
                const keel::u32 new_row = keel::as<keel::u32>(row_dim);
                const keel::u32 new_col = (new_row == st.slice.col_dim) ? st.slice.row_dim : st.slice.col_dim;
                applySliceAxes(st, meta, new_row, new_col, false);
                ui.RequestRepaint(2);
            }
        }

        if (guikit::Button(ui, {
            .icon = guikit::Icon::Swap(),
            .square = true,
            .tooltip = "Swap row and column dimensions (transpose slice)",
            .size = guikit::UiSize::Xs,
            .style = guikit::ButtonStyle::Ghost
        })) {
            applySliceAxes(st, meta, st.slice.col_dim, st.slice.row_dim, true);
            ui.RequestRepaint(2);
        }

        keel::usize col_dim = st.slice.col_dim;
        {
            auto c_scope = ui.IdScope("slice_col_axis");
            const guikit::Response c_sel = guikit::Select(ui, col_dim, dim_labels.as_ref(), {
                .tooltip = "Dimension mapped to grid columns",
                .size = guikit::UiSize::Xs,
                .width = kSliceFieldWidth
            });
            if (c_sel.changed && col_dim < ndim && col_dim != st.slice.col_dim) {
                const keel::u32 new_col = keel::as<keel::u32>(col_dim);
                const keel::u32 new_row = (new_col == st.slice.row_dim) ? st.slice.col_dim : st.slice.row_dim;
                applySliceAxes(st, meta, new_row, new_col, false);
                ui.RequestRepaint(2);
            }
        }

        // ── Fixed-Dimension SpinBox + Stretched Slider Controls ─────────────
        guikit::Text(ui, "|", {
            .role = guikit::TextRole::CodeSmall,
            .variant = guikit::UiVariant::Muted
        });

        bool has_stretched_slider = false;
        for (keel::usize d = 0u; d < ndim; ++d) {
            if (d == st.slice.row_dim || d == st.slice.col_dim) {
                continue;
            }
            auto dim_scope = ui.IdScope(keel::as<keel::u64>(d));
            const keel::u64 dlen = keel::max<keel::u64>(1u, meta.dims[d]);
            const keel::u64 cur_idx = (d < st.slice.indices.size()) ? st.slice.indices[d] : 0u;
            keel::u64 one_based = keel::clamp<keel::u64>(cur_idx + 1u, 1u, dlen);

            guikit::Text(ui, ui.Format("d{}:", d + 1u), {
                .role = guikit::TextRole::LabelSmall,
                .variant = guikit::UiVariant::Muted
            });

            bool changed = false;
            const guikit::Response sp_res = guikit::SpinBox(
                ui,
                one_based,
                1.0,
                keel::as<keel::f64>(dlen),
                1.0,
                {
                    .suffix = ui.Format("/{}", dlen),
                    .stepStyle = guikit::SpinBoxStepStyle::Inline,
                    .tooltip = ui.Format("Slice index along dimension {} (1..{})", d + 1u, dlen),
                    .size = guikit::UiSize::Xs,
                    .width = kSliceFieldWidth
                }
            );
            if (sp_res.changed) {
                changed = true;
            }

            if (dlen > 1u) {
                has_stretched_slider = true;
                const guikit::Response sl_res = guikit::Slider(
                    ui,
                    one_based,
                    keel::as<keel::u64>(1u),
                    dlen,
                    {
                        .step = 1.0,
                        .showValue = false,
                        .tooltip = ui.Format("Scrub dimension {} (1..{})", d + 1u, dlen),
                        .size = guikit::UiSize::Xs,
                        .width = guikit::SizeMode::Stretch,
                        .minWidth = 64.0f
                    }
                );
                if (sl_res.changed) {
                    changed = true;
                }
            }

            if (changed) {
                const keel::u64 clamped = keel::clamp<keel::u64>(one_based, 1u, dlen);
                if (d < st.slice.indices.size()) {
                    st.slice.indices[d] = clamped - 1u;
                }
                syncPageFromSlice(st, meta);
                clearInlineEdit(st);
                ui.RequestRepaint(2);
            }
        }

        if (!has_stretched_slider) {
            guikit::Spacer(ui);
        }

        // ── Live MATLAB Slice Formula Badge (`(:, 5, :)` / `(:, 5, :)'`) ───
        const keel::StringRef formula = formatSliceFormula(st.slice, meta.dims.as_ref(), ui.GetArena());
        guikit::Tag(ui, formula, {
            .size = guikit::UiSize::Xs,
            .variant = guikit::UiVariant::Secondary
        });
    }
}

void MatrixGridView::renderToolbarControls(
    guikit::Context& ui,
    EngineSession& session,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    bool compact_labels
) {
    State& st = m_state;
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    resolveSliceShape(st, meta, total_rows, total_cols, total_slices);
    const keel::u64 slice_key = hash_slice_spec(st.slice);

    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    const bool is_complex = (meta.dtype == WireDType::Complex64);
    const bool show_numeric_toolbar = !is_drillable && isNumericToolbarType(meta.dtype);
    st.current_is_cell_width_bucket = !show_numeric_toolbar;
    const bool export_disabled = !session.isConnected() || total_rows == 0u || total_cols == 0u ||
                                 (total_rows * total_cols > kMaxExportCells);

    if (show_numeric_toolbar) {
        if (!compact_labels) {
            guikit::Text(ui, "NOTATION", {
                .role = guikit::TextRole::LabelSmall,
                .variant = guikit::UiVariant::Muted
            });
        }
        const keel::StringRef notation_labels[3] = {"fixed", "exp", "auto"};
        keel::discard(guikit::Segmented(
            ui,
            st.notation,
            keel::ArrayRef<keel::StringRef>(notation_labels, 3u),
            {.equalWidth = false, .size = guikit::UiSize::Sm, .width = guikit::SizeMode::Fit}
        ));

        if (!compact_labels) {
            guikit::Text(ui, "PRECISION", {
                .role = guikit::TextRole::LabelSmall,
                .variant = guikit::UiVariant::Muted
            });
        }
        keel::discard(guikit::Slider(ui, st.precision, 0, 8, {
            .step = 1.0,
            .showValue = false,
            .tooltip = "Decimal digits precision (0..8)",
            .size = guikit::UiSize::Sm,
            .width = 76.0f
        }));
        guikit::Text(ui, ui.Format("{}", st.precision), {
            .role = guikit::TextRole::CodeSmall,
            .variant = guikit::UiVariant::Secondary
        });
    }

    // Global Column Width slider (in characters, persisted per bucket: numeric vs cell/text) + transient Auto-Fit
    {
        refreshMonoCharWidth(ui.GetCanvas(), st);
        keel::i32& active_col_chars = st.current_is_cell_width_bucket
            ? st.col_width_settings.cell_chars
            : st.col_width_settings.numeric_chars;
        const InspectorColWidthToolbarResult cw_res = renderInspectorColWidthControls(
            ui,
            active_col_chars,
            compact_labels,
            (total_rows == 0u || total_cols == 0u)
        );
        if (cw_res.width_changed) {
            st.col_widths.clear();
            ui.RequestRepaint(2);
        }
        if (cw_res.fit_clicked) {
            autoFitVisibleColumns(ui, meta);
        }
    }

    if (show_numeric_toolbar) {

        // Σ | ▾ Statistics SplitButton (left = toggle on/off preserving metric selection; right = metric checklist)
        const bool stats_disabled = is_complex || total_rows == 0u || total_cols == 0u;
        const bool stats_on = !stats_disabled && st.stats_settings.visible && st.stats_settings.mask != 0u;
        bool stats_toggle_clicked = false;
        if (auto smenu = guikit::SplitButton(ui, stats_toggle_clicked, {
            .text = "\xCE\xA3",
            .active = stats_on,
            .tooltip = stats_disabled
                ? "Statistics unavailable"
                : (stats_on
                    ? "Hide statistics bar (arrow to choose metrics)"
                    : "Show statistics bar (arrow to choose metrics)"),
            .disabled = stats_disabled,
            .size = guikit::UiSize::Sm,
            .style = stats_on ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Outline,
            .variant = stats_on ? guikit::UiVariant::Primary : guikit::UiVariant::Default
        })) {
            if (smenu.Item("Select all", {.keepOpen = true})) {
                st.stats_settings.mask = kAllStatBarMask;
                st.stats_settings.visible = true;
            }
            if (smenu.Item("Clear all", {.keepOpen = true})) {
                st.stats_settings.mask = 0u;
                st.stats_settings.visible = false;
            }
            smenu.Separator();
            for (keel::usize si = 0u; si < 9u; ++si) {
                const keel::u32 bit = keel::to_underlying(kStatBarMetrics[si].flag);
                bool checked = (st.stats_settings.mask & bit) != 0u;
                if (smenu.Checkbox(kStatBarMetrics[si].key, checked, {.keepOpen = true})) {
                    if (checked) {
                        st.stats_settings.mask |= bit;
                        st.stats_settings.visible = true;
                    } else {
                        st.stats_settings.mask &= ~bit;
                        if (st.stats_settings.mask == 0u) {
                            st.stats_settings.visible = false;
                        }
                    }
                }
            }
        }
        if (stats_toggle_clicked && !stats_disabled) {
            if (stats_on) {
                st.stats_settings.visible = false;
            } else {
                if (st.stats_settings.mask == 0u) {
                    st.stats_settings.mask = kDefaultStatBarMask;
                }
                st.stats_settings.visible = true;
            }
        }

        // Toggle Value Heatmap (soft readable tint)
        if (guikit::Button(ui, {
            .icon = guikit::Icon::Heatmap(),
            .active = st.heatmap,
            .square = true,
            .tooltip = is_complex ? "Heatmap is disabled for complex numbers" : "Toggle value heatmap",
            .disabled = is_complex,
            .size = guikit::UiSize::Sm,
            .style = st.heatmap ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Outline,
            .variant = st.heatmap ? guikit::UiVariant::Primary : guikit::UiVariant::Default
        })) {
            st.heatmap = !st.heatmap;
        }

        // Toggle Inline Plot (split pane stub)
        if (guikit::Button(ui, {
            .icon = guikit::Icon::LineChart(),
            .active = st.show_plot,
            .square = true,
            .tooltip = is_complex ? "Inline plot is disabled for complex numbers" : "Toggle inline plot",
            .disabled = is_complex,
            .size = guikit::UiSize::Sm,
            .style = st.show_plot ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Outline,
            .variant = st.show_plot ? guikit::UiVariant::Primary : guikit::UiVariant::Default
        })) {
            st.show_plot = !st.show_plot;
        }
    }

    if (is_drillable) {
        return;
    }

    // Copy SplitButton (left = copy now with active settings; right = Format & Precision menu)
    flushPendingClipboard(ui, st);
    bool copy_now = false;
    const keel::StringRef fmt_label = matrixCopyFormatLabel(st.copy_settings.format);
    keel::StringRef prec_summary = "Full";
    if (st.copy_settings.precision_mode == MatrixCopyPrecisionMode::Display) {
        prec_summary = ui.Format("Display ({})", st.precision);
    } else if (st.copy_settings.precision_mode == MatrixCopyPrecisionMode::Custom) {
        prec_summary = ui.Format("Custom ({})", st.copy_settings.custom_precision);
    }
    const keel::StringRef copy_tooltip = ui.Format("Copy as {} ({})", fmt_label, prec_summary);

    if (auto cmenu = guikit::SplitButton(ui, copy_now, {
        .text = compact_labels ? keel::StringRef{} : fmt_label,
        .icon = guikit::Icon::Copy(),
        .tooltip = copy_tooltip,
        .disabled = (total_rows == 0u || total_cols == 0u),
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Outline
    })) {
        cmenu.Section("Format");
        keel::discard(cmenu.Radio("CSV", st.copy_settings.format, MatrixCopyFormat::Csv, {
            .shortcut = "comma-separated",
            .keepOpen = true
        }));
        keel::discard(cmenu.Radio("TSV", st.copy_settings.format, MatrixCopyFormat::Tsv, {
            .shortcut = "tab-separated",
            .keepOpen = true
        }));
        keel::discard(cmenu.Radio("JSON", st.copy_settings.format, MatrixCopyFormat::Json, {
            .shortcut = "2D array",
            .keepOpen = true
        }));
        keel::discard(cmenu.Radio("Code", st.copy_settings.format, MatrixCopyFormat::Code, {
            .shortcut = "NumKit / MATLAB",
            .keepOpen = true
        }));

        cmenu.Separator();
        cmenu.Section("Precision");
        keel::discard(cmenu.Radio("Full (Lossless)", st.copy_settings.precision_mode, MatrixCopyPrecisionMode::Full, {
            .shortcut = "15 digits",
            .keepOpen = true
        }));
        keel::discard(cmenu.Radio("Match Display", st.copy_settings.precision_mode, MatrixCopyPrecisionMode::Display, {
            .shortcut = ui.Format("{} digits", st.precision),
            .keepOpen = true
        }));
        const bool is_custom_prec = (st.copy_settings.precision_mode == MatrixCopyPrecisionMode::Custom);
        if (auto psub = cmenu.SubMenu(
            ui.Format("Custom ({} digits)", st.copy_settings.custom_precision),
            {.checked = is_custom_prec, .hasCheck = true, .isRadio = true}
        )) {
            static constexpr keel::i32 kCustomPrecOptions[11] = {0, 1, 2, 3, 4, 5, 6, 8, 10, 12, 15};
            for (keel::usize pi = 0u; pi < 11u; ++pi) {
                const keel::i32 d = kCustomPrecOptions[pi];
                const bool active_d = is_custom_prec && (st.copy_settings.custom_precision == d);
                if (psub.Item(ui.Format("{} digits", d), {
                    .checked = active_d,
                    .hasCheck = true,
                    .isRadio = true,
                    .keepOpen = true
                })) {
                    st.copy_settings.precision_mode = MatrixCopyPrecisionMode::Custom;
                    st.copy_settings.custom_precision = d;
                }
            }
        }

        cmenu.Separator();
        if (cmenu.Item("Copy Now", {
            .action = guikit::KeyAction::Copy,
            .icon = guikit::Icon::Copy()
        })) {
            copy_now = true;
        }
    }
    if (copy_now) {
        copyMatrixOrSelection(
            ui, session, st, root_name, path, meta.dtype, st.slice, slice_key, st.current_page, total_rows, total_cols,
            st.copy_settings, CopyScope::SelectionOrAll
        );
    }

    // Export ▾ (CSV / TSV / JSON / Numkit .m / NumPy .npy)
    if (auto emenu = guikit::MenuButton(ui, {
        .icon = guikit::Icon::Download(),
        .trailingIcon = guikit::Icon::ChevronDown(),
        .tooltip = export_disabled ? "Export disabled for empty or huge matrices" : "Export variable data",
        .disabled = export_disabled,
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Outline
    })) {
        if (emenu.Item("CSV", {.shortcut = "comma-separated"})) {
            triggerSaveAsDialogAndExport(ui, session, *this, root_name, path, meta, MatrixExportFormat::Csv);
        }
        if (emenu.Item("TSV", {.shortcut = "tab-separated"})) {
            triggerSaveAsDialogAndExport(ui, session, *this, root_name, path, meta, MatrixExportFormat::Tsv);
        }
        if (emenu.Item("JSON", {.shortcut = "with metadata"})) {
            triggerSaveAsDialogAndExport(ui, session, *this, root_name, path, meta, MatrixExportFormat::Json);
        }
        if (emenu.Item("Numkit script", {.shortcut = ".m"})) {
            triggerSaveAsDialogAndExport(ui, session, *this, root_name, path, meta, MatrixExportFormat::NumkitScript);
        }
        if (emenu.Item("NumPy .npy", {.shortcut = "float64", .disabled = !show_numeric_toolbar || is_complex})) {
            triggerSaveAsDialogAndExport(ui, session, *this, root_name, path, meta, MatrixExportFormat::NumpyNpy);
        }
    }
}

void MatrixGridView::renderStatsStripItems(
    guikit::Context& ui,
    const WorkspaceVarEntry& meta
) {
    if (!hasVisibleStats(meta)) {
        return;
    }

    State& st = m_state;
    keel::Arena& arena = ui.GetArena();
    const VarStatsData& sd = st.active_stats;
    auto emitStat = [&](StatBarFlag flag, keel::StringRef lbl, keel::StringRef val_txt) {
        if ((st.stats_settings.mask & keel::to_underlying(flag)) == 0u) return;
        if (auto pair = guikit::Row(ui, {
            .gap = 5.0f,
            .align = guikit::Alignment::Center,
            .width = guikit::SizeMode::Fit
        })) {
            guikit::Text(ui, lbl, {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Muted});
            guikit::Text(ui, val_txt, {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Secondary});
        }
    };
    emitStat(StatBarFlag::Min,    "min",    formatStat(sd.min_val, true, arena));
    emitStat(StatBarFlag::Max,    "max",    formatStat(sd.max_val, true, arena));
    emitStat(StatBarFlag::Range,  "range",  formatStat(sd.max_val - sd.min_val, true, arena));
    emitStat(StatBarFlag::Mean,   "mean",   formatStat(sd.mean_val, true, arena));
    emitStat(StatBarFlag::Median, "median", formatStat(sd.median_val, sd.has_order, arena));
    emitStat(StatBarFlag::Mode,   "mode",   formatStat(sd.mode_val, sd.has_order, arena));
    emitStat(StatBarFlag::Var,    "var",    formatStat(sd.var_val, true, arena));
    emitStat(StatBarFlag::Std,    "std",    formatStat(sd.std_val, true, arena));
    emitStat(StatBarFlag::Count,  "n",      ui.Format("{}", sd.finite_count));
}

void MatrixGridView::render(
    guikit::Context& ui,
    EngineSession& session,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    DrillCallback on_drill,
    bool can_escape_back,
    bool read_only,
    bool render_internal_chrome
) {
    prepareFrame(session, root_name, path, meta);

    State& st = m_state;
    refreshMonoCharWidth(ui.GetCanvas(), st);
    flushPendingClipboard(ui, st);
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    resolveSliceShape(st, meta, total_rows, total_cols, total_slices);

    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    const bool effective_read_only = read_only || is_drillable;
    const bool is_complex = (meta.dtype == WireDType::Complex64);
    const bool show_numeric_toolbar = !is_drillable && isNumericToolbarType(meta.dtype);

    if (auto col_root = guikit::Column(ui, {
        .gap = render_internal_chrome ? 4.0f : 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        // ── 1 & 2. Optional Internal Toolbar + StatsBar (when hosted standalone outside VariableInspectorView) ─
        if (render_internal_chrome) {
            if (hasToolbarControls(meta)) {
                if (auto tb = guikit::Row(ui, {
                    .gap = 8.0f,
                    .padding = guikit::Padding::Symmetric(6.0f, 3.0f),
                    .align = guikit::Alignment::Center,
                    .width = guikit::SizeMode::Stretch
                })) {
                    renderToolbarControls(ui, session, root_name, path, meta, false);
                    guikit::Spacer(ui);
                }
            }

            if (hasSliceControls(meta)) {
                if (auto slrow = guikit::Row(ui, {
                    .gap = 6.0f,
                    .padding = guikit::Padding::Symmetric(6.0f, 2.0f),
                    .align = guikit::Alignment::Center,
                    .width = guikit::SizeMode::Stretch
                })) {
                    renderSliceControls(ui, meta);
                }
                // Re-resolve in case renderSliceControls switched axes or slice index this frame.
                resolveSliceShape(st, meta, total_rows, total_cols, total_slices);
            }

            if (hasVisibleStats(meta)) {
                if (auto srow = guikit::Row(ui, {
                    .gap = 14.0f,
                    .padding = guikit::Padding::Symmetric(8.0f, 1.0f),
                    .align = guikit::Alignment::Center,
                    .width = guikit::SizeMode::Stretch
                })) {
                    renderStatsStripItems(ui, meta);
                    guikit::Spacer(ui);
                }
            }
        }

        // ── 3. Main Body (Grid Canvas or SplitView[Grid | InlinePlot Stub]) ─
        const keel::u64 page_val = st.current_page;
        const keel::u64 slice_key = hash_slice_spec(st.slice);
        const keel::f32 gutter_w = computeGutterWidth(total_rows, total_cols);
        const guikit::UiTheme& theme_pre = ui.GetTheme();
        const guikit::ScrollbarMetrics sb_metrics = theme_pre.GetScrollbar(guikit::UiSize::Sm);
        const guikit::ScrollbarStyleTokens sb_style = theme_pre.scrollbarStyle;
        const keel::f32 sb_reserve = sb_metrics.trackWidth + sb_metrics.margin * 2.0f + 2.0f;

        // Pre-request visible tiles using previous frame grid bounds so tiles arrive ASAP.
        if (st.last_grid_bounds.w > gutter_w + 4.0f && st.last_grid_bounds.h > kColHeaderHeight + 4.0f) {
            const keel::f32 data_w = keel::max(1.0f, st.last_grid_bounds.w - gutter_w - sb_reserve);
            const keel::f32 data_h = keel::max(1.0f, st.last_grid_bounds.h - kColHeaderHeight - sb_reserve);
            const keel::f64 vis_rows = keel::as<keel::f64>(data_h / kRowHeight);
            const keel::u64 r0 = (total_rows > 0u) ? keel::min<keel::u64>(keel::as<keel::u64>(keel::max(0.0, st.scroll_row)), total_rows - 1u) : 0u;
            const keel::u64 r1 = (total_rows > 0u) ? keel::min<keel::u64>(total_rows - 1u, r0 + keel::as<keel::u64>(keel::ceil(vis_rows)) + 1u) : 0u;
            keel::u64 c0 = 0u;
            keel::u64 c1 = 0u;
            keel::f32 dummy_off = 0.0f;
            computeColumnRangeX(st, total_cols, data_w, c0, c1, dummy_off);
            requestVisibleTiles(session, st, root_name, path, st.slice, slice_key, page_val, r0, r1, c0, c1, total_rows, total_cols);
        }

        guikit::Response grid_res{};
        auto emitGridCanvas = [&]() {
            MatrixGridState* st_ptr = &st;
            grid_res = guikit::CanvasWidget(
                ui,
                {
                    .intrinsicSize = {320.0f, 220.0f},
                    .focusable = !st.editing_cell,
                    .clip = true,
                    .contentHash = keel::as<keel::u64>(st.cache.generation() * 1315423911ULL) ^
                                   keel::as<keel::u64>(slice_key * 2654435761ULL) ^
                                   keel::as<keel::u64>(keel::to_underlying(st.notation) * 31u + keel::as<keel::u32>(st.precision)),
                    .alwaysDirty = true,
                    .width = guikit::SizeMode::Stretch,
                    .height = guikit::SizeMode::Stretch
                },
                [st_ptr, slice_key, total_rows, total_cols, gutter_w, is_complex, render_internal_chrome](
                    guikit::ICanvas& canvas,
                    guikit::Rect bounds,
                    const guikit::Response& state,
                    const guikit::UiTheme& theme
                ) {
                    keel::unused(state);
                    refreshMonoCharWidth(&canvas, *st_ptr);
                    const guikit::ThemePalette& pal = theme.palette;
                    if (render_internal_chrome) {
                        const keel::f32 corner_r = theme.GetMetrics(guikit::UiSize::Sm).cornerRadius;
                        canvas.DrawRoundRect(bounds, corner_r, pal.inputBackground, pal.borderSubtle, 1.0f);
                    } else {
                        canvas.DrawRect(bounds, pal.inputBackground);
                    }

                    if (total_rows == 0u || total_cols == 0u) {
                        canvas.DrawTextBox(
                            "(empty matrix)",
                            bounds,
                            13.0f,
                            pal.textMuted,
                            0.5f,
                            0.5f,
                            guikit::FontStyle::Monospace
                        );
                        return;
                    }

                    const guikit::ScrollbarMetrics sm = theme.GetScrollbar(guikit::UiSize::Sm);
                    const guikit::ScrollbarStyleTokens ss = theme.scrollbarStyle;
                    const keel::f32 sb_thick = sm.trackWidth + sm.margin * 2.0f + 2.0f;
                    const keel::f64 est_vis_rows = keel::max(1.0, keel::as<keel::f64>((bounds.h - kColHeaderHeight) / kRowHeight));
                    const bool need_v = total_rows > keel::as<keel::u64>(est_vis_rows);
                    bool need_h = false;
                    keel::f64 est_vis_cols = 1.0;
                    estimateHorizontalViewport(
                        *st_ptr,
                        total_cols,
                        keel::max(1.0f, bounds.w - gutter_w - (need_v ? sb_thick : 0.0f)),
                        need_h,
                        est_vis_cols
                    );

                    const guikit::Rect body_rect{
                        bounds.x + gutter_w,
                        bounds.y + kColHeaderHeight,
                        keel::max(1.0f, bounds.w - gutter_w - (need_v ? sb_thick : 0.0f)),
                        keel::max(1.0f, bounds.h - kColHeaderHeight - (need_h ? sb_thick : 0.0f))
                    };

                    const keel::f64 base_row_f = keel::floor(keel::clamp(
                        st_ptr->scroll_row, 0.0, keel::as<keel::f64>(total_rows - 1u)));
                    const keel::u64 first_row = keel::as<keel::u64>(base_row_f);
                    const keel::f32 row_sub_off = -keel::as<keel::f32>(st_ptr->scroll_row - base_row_f) * kRowHeight;
                    const keel::u64 max_vis_rows = keel::as<keel::u64>(keel::ceil(body_rect.h / kRowHeight)) + 2u;
                    const keel::u64 end_row = keel::min(total_rows, first_row + max_vis_rows);

                    keel::u64 first_col = 0u;
                    keel::u64 last_col = 0u;
                    keel::f32 col_sub_off = 0.0f;
                    computeColumnRangeX(*st_ptr, total_cols, body_rect.w, first_col, last_col, col_sub_off);

                    const keel::u64 sel_r0 = st_ptr->has_selection ? keel::min(st_ptr->sel_anchor_row, st_ptr->sel_active_row) : 0u;
                    const keel::u64 sel_r1 = st_ptr->has_selection ? keel::max(st_ptr->sel_anchor_row, st_ptr->sel_active_row) : 0u;
                    const keel::u64 sel_c0 = st_ptr->has_selection ? keel::min(st_ptr->sel_anchor_col, st_ptr->sel_active_col) : 0u;
                    const keel::u64 sel_c1 = st_ptr->has_selection ? keel::max(st_ptr->sel_anchor_col, st_ptr->sel_active_col) : 0u;
                    const bool multi_sel = st_ptr->has_selection && (sel_r1 > sel_r0 || sel_c1 > sel_c0);

                    const bool heat_ready = st_ptr->heatmap && !is_complex && st_ptr->active_stats.has_basic;
                    const keel::f64 stat_min = st_ptr->active_stats.min_val;
                    const keel::f64 stat_max = st_ptr->active_stats.max_val;

                    keel::Arena draw_arena(16384u);
                    const guikit::Color grid_line = pal.borderSubtle;
                    const guikit::Color stripe_bg = pal.surface.WithAlpha(90u);
                    const guikit::Color header_bg = pal.surfaceElevated;
                    const guikit::Color sel_fill = pal.accent.WithAlpha(44u);
                    const guikit::Color active_cell_bg = pal.accent.WithAlpha(24u);

                    // ── Cells & Soft Value Heatmap ──────────────────────────
                    canvas.PushClip(body_rect);
                    keel::f32 y = body_rect.y + row_sub_off;
                    for (keel::u64 r = first_row; r < end_row; ++r) {
                        const guikit::Rect row_band{body_rect.x, y, body_rect.w, kRowHeight};
                        if (!heat_ready && (r % 2u == 1u)) {
                            canvas.DrawRect(row_band, stripe_bg);
                        }

                        keel::f32 x = body_rect.x + col_sub_off;
                        for (keel::u64 c = first_col; c <= last_col && c < total_cols; ++c) {
                            const keel::f32 cw = getColWidth(*st_ptr, c);
                            const guikit::Rect cell_rect{x, y, cw, kRowHeight};

                            keel::u32 lr = 0u;
                            keel::u32 lc = 0u;
                            const VarTileResponse* tile = lookupCellInCache(*st_ptr, slice_key, r, c, lr, lc);

                            const guikit::Color text_col = pal.textPrimary;
                            if (tile) {
                                keel::f64 scalar = 0.0;
                                bool is_nan = false;
                                bool is_inf = false;
                                const bool has_num = extractTileNumericScalar(*tile, lr, lc, scalar, is_nan, is_inf);
                                if (heat_ready && has_num) {
                                    if (is_nan) {
                                        const guikit::Color warn_bg = theme.GetVariant(guikit::UiVariant::Warning).bg;
                                        canvas.DrawRect(cell_rect, warn_bg.WithAlpha(96u));
                                    } else if (!is_inf) {
                                        const guikit::Color hcol = computeSoftHeatColor(scalar, stat_min, stat_max);
                                        if (hcol.a > 0u) {
                                            canvas.DrawRect(cell_rect, hcol);
                                        }
                                    }
                                } else if (is_nan) {
                                    canvas.DrawRect(cell_rect, theme.GetVariant(guikit::UiVariant::Warning).bg.WithAlpha(64u));
                                } else if (is_inf) {
                                    canvas.DrawRect(cell_rect, theme.GetVariant(guikit::UiVariant::Info).bg.WithAlpha(64u));
                                }
                            }

                            const bool in_sel = st_ptr->has_selection && r >= sel_r0 && r <= sel_r1 && c >= sel_c0 && c <= sel_c1;
                            const bool is_active = st_ptr->has_selection && r == st_ptr->sel_active_row && c == st_ptr->sel_active_col;
                            if (in_sel && multi_sel) {
                                canvas.DrawRect(cell_rect, sel_fill);
                            } else if (is_active) {
                                canvas.DrawRect(cell_rect, active_cell_bg);
                            }

                            if (is_active) {
                                canvas.DrawRoundRect(
                                    {cell_rect.x + 0.5f, cell_rect.y + 0.5f, cell_rect.w - 1.0f, cell_rect.h - 1.0f},
                                    2.0f,
                                    guikit::Color::Transparent(),
                                    pal.accent,
                                    1.5f
                                );
                            }

                            if (tile) {
                                draw_arena.reset();
                                const keel::StringRef cell_txt = formatTileCell(
                                    *tile, lr, lc, st_ptr->notation, st_ptr->precision, draw_arena
                                );
                                if (!cell_txt.empty()) {
                                    const guikit::Rect text_box{
                                        cell_rect.x + 6.0f,
                                        cell_rect.y,
                                        keel::max(2.0f, cell_rect.w - 12.0f),
                                        cell_rect.h
                                    };
                                    const keel::f32 ax = (tile->dtype == WireDType::String || tile->dtype == WireDType::Char ||
                                                          tile->dtype == WireDType::Cell || tile->dtype == WireDType::Struct)
                                        ? 0.0f
                                        : 1.0f;
                                    canvas.DrawTextBox(
                                        cell_txt,
                                        text_box,
                                        12.0f,
                                        text_col,
                                        ax,
                                        0.5f,
                                        guikit::FontStyle::Monospace
                                    );
                                }
                            } else {
                                canvas.DrawRect(
                                    {cell_rect.x + 8.0f, cell_rect.y + 8.0f, keel::max(4.0f, cell_rect.w - 16.0f), 8.0f},
                                    pal.borderSubtle.WithAlpha(80u)
                                );
                            }

                            canvas.DrawLine({cell_rect.Right(), cell_rect.y}, {cell_rect.Right(), cell_rect.Bottom()}, grid_line, 1.0f);
                            x += cw;
                        }

                        canvas.DrawLine({body_rect.x, y + kRowHeight}, {body_rect.Right(), y + kRowHeight}, grid_line, 1.0f);
                        y += kRowHeight;
                    }
                    canvas.PopClip();

                    // ── Sticky Column Headers ───────────────────────────────
                    const guikit::Rect col_hdr_rect{body_rect.x, bounds.y, body_rect.w, kColHeaderHeight};
                    canvas.DrawRect(col_hdr_rect, header_bg);
                    canvas.PushClip(col_hdr_rect);
                    {
                        keel::f32 x = body_rect.x + col_sub_off;
                        for (keel::u64 c = first_col; c <= last_col && c < total_cols; ++c) {
                            const keel::f32 cw = getColWidth(*st_ptr, c);
                            const guikit::Rect hdr_cell{x, bounds.y, cw, kColHeaderHeight};
                            const bool col_sel = st_ptr->has_selection && c >= sel_c0 && c <= sel_c1;
                            if (col_sel) {
                                canvas.DrawRect(hdr_cell, pal.accent.WithAlpha(34u));
                            }
                            draw_arena.reset();
                            const keel::StringRef label = keel::format_arena(draw_arena, "{}", c + 1u);
                            canvas.DrawTextBox(
                                label,
                                {hdr_cell.x + 4.0f, hdr_cell.y, keel::max(2.0f, hdr_cell.w - 10.0f), hdr_cell.h},
                                11.5f,
                                col_sel ? pal.accent : pal.textMuted,
                                1.0f,
                                0.5f,
                                col_sel ? guikit::FontStyle::Bold : guikit::FontStyle::Monospace
                            );
                            canvas.DrawLine({hdr_cell.Right(), bounds.y}, {hdr_cell.Right(), col_hdr_rect.Bottom()}, pal.borderSubtle, 1.0f);
                            x += cw;
                        }
                    }
                    canvas.PopClip();
                    canvas.DrawLine({bounds.x, col_hdr_rect.Bottom()}, {body_rect.Right(), col_hdr_rect.Bottom()}, pal.border, 1.0f);

                    // ── Sticky Row Headers ──────────────────────────────────
                    const guikit::Rect row_hdr_rect{bounds.x, body_rect.y, gutter_w, body_rect.h};
                    canvas.DrawRect(row_hdr_rect, header_bg);
                    canvas.PushClip(row_hdr_rect);
                    {
                        keel::f32 ry = body_rect.y + row_sub_off;
                        for (keel::u64 r = first_row; r < end_row; ++r) {
                            const guikit::Rect hdr_cell{bounds.x, ry, gutter_w, kRowHeight};
                            const bool row_sel = st_ptr->has_selection && r >= sel_r0 && r <= sel_r1;
                            if (row_sel) {
                                canvas.DrawRect(hdr_cell, pal.accent.WithAlpha(34u));
                            }
                            draw_arena.reset();
                            const keel::StringRef label = keel::format_arena(draw_arena, "{}", r + 1u);
                            canvas.DrawTextBox(
                                label,
                                {hdr_cell.x, hdr_cell.y, hdr_cell.w - 6.0f, hdr_cell.h},
                                11.5f,
                                row_sel ? pal.accent : pal.textMuted,
                                1.0f,
                                0.5f,
                                row_sel ? guikit::FontStyle::Bold : guikit::FontStyle::Monospace
                            );
                            canvas.DrawLine({bounds.x, ry + kRowHeight}, {row_hdr_rect.Right(), ry + kRowHeight}, grid_line, 1.0f);
                            ry += kRowHeight;
                        }
                    }
                    canvas.PopClip();
                    canvas.DrawLine({row_hdr_rect.Right(), bounds.y}, {row_hdr_rect.Right(), body_rect.Bottom()}, pal.border, 1.0f);

                    // ── Top-Left Corner with 2D Slice Shape (`24x24`) ───────
                    const guikit::Rect corner_box{bounds.x, bounds.y, gutter_w, kColHeaderHeight};
                    canvas.DrawRect(corner_box, header_bg);
                    draw_arena.reset();
                    const keel::StringRef corner_txt = keel::format_arena(draw_arena, "{}x{}", total_rows, total_cols);
                    canvas.DrawTextBox(
                        corner_txt,
                        corner_box,
                        10.5f,
                        pal.textMuted,
                        0.5f,
                        0.5f,
                        guikit::FontStyle::Monospace
                    );
                    canvas.DrawLine({bounds.x, bounds.y + kColHeaderHeight}, {bounds.x + gutter_w, bounds.y + kColHeaderHeight}, pal.border, 1.0f);
                    canvas.DrawLine({bounds.x + gutter_w, bounds.y}, {bounds.x + gutter_w, bounds.y + kColHeaderHeight}, pal.border, 1.0f);

                    // ── Scrollbars ──────────────────────────────────────────
                    if (need_v) {
                        const guikit::Rect v_vp{bounds.x, body_rect.y, bounds.w, body_rect.h};
                        const guikit::ScrollbarGeometry vg = computeNormalizedScrollbar(
                            v_vp,
                            keel::as<keel::f64>(total_rows),
                            keel::as<keel::f64>(body_rect.h / kRowHeight),
                            st_ptr->scroll_row,
                            false,
                            sm,
                            ss,
                            need_h ? sb_thick : 0.0f
                        );
                        guikit::Scrollbar::DrawAxis(
                            canvas, vg, false, st_ptr->vscroll.hovered, st_ptr->vscroll.dragging,
                            st_ptr->vscroll.hoveredPart, st_ptr->vscroll.pressedPart, sm, theme, pal.accent
                        );
                    }
                    if (need_h) {
                        const guikit::Rect h_vp{body_rect.x, bounds.y, body_rect.w, bounds.h};
                        const guikit::ScrollbarGeometry hg = computeNormalizedScrollbar(
                            h_vp,
                            keel::as<keel::f64>(total_cols),
                            est_vis_cols,
                            st_ptr->scroll_col,
                            true,
                            sm,
                            ss,
                            need_v ? sb_thick : 0.0f
                        );
                        guikit::Scrollbar::DrawAxis(
                            canvas, hg, true, st_ptr->hscroll.hovered, st_ptr->hscroll.dragging,
                            st_ptr->hscroll.hoveredPart, st_ptr->hscroll.pressedPart, sm, theme, pal.accent
                        );
                    }
                }
            );
        };

        if (st.show_plot && show_numeric_toolbar && !is_complex) {
            if (auto sv = guikit::SplitView(ui, st.plot_split_ratio, {
                .orientation = guikit::Orientation::Horizontal,
                .defaultRatio = 0.56f,
                .minRatio = 0.25f,
                .maxRatio = 0.80f,
                .minFirstSize = 220.0f,
                .minSecondSize = 240.0f,
                .sashSize = 6.0f,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch
            })) {
                if (auto left = sv.First()) {
                    emitGridCanvas();
                }
                if (auto right = sv.Second()) {
                    renderInlinePlotStub(ui, root_name, path, meta, st);
                }
            }
        } else {
            emitGridCanvas();
        }

        // ── 4. Grid Pointer, Scrollbar, Wheel & Keyboard Interaction ─────────
        const guikit::Rect b = grid_res.rect;
        st.last_grid_bounds = b;
        st.last_grid_id = grid_res.id;

        if (b.w > gutter_w + 4.0f && b.h > kColHeaderHeight + 4.0f && total_rows > 0u && total_cols > 0u) {
            const keel::f64 est_vis_rows = keel::max(1.0, keel::as<keel::f64>((b.h - kColHeaderHeight) / kRowHeight));
            const bool need_v = total_rows > keel::as<keel::u64>(est_vis_rows);
            bool need_h = false;
            keel::f64 est_vis_cols = 1.0;
            estimateHorizontalViewport(
                st,
                total_cols,
                keel::max(1.0f, b.w - gutter_w - (need_v ? sb_reserve : 0.0f)),
                need_h,
                est_vis_cols
            );
            const guikit::Rect body_rect{
                b.x + gutter_w,
                b.y + kColHeaderHeight,
                keel::max(1.0f, b.w - gutter_w - (need_v ? sb_reserve : 0.0f)),
                keel::max(1.0f, b.h - kColHeaderHeight - (need_h ? sb_reserve : 0.0f))
            };
            const keel::f64 vis_rows_exact = keel::max(1.0, keel::as<keel::f64>(body_rect.h / kRowHeight));

            if (need_v) {
                updateAxisScrollbar(
                    ui, grid_res.id, {b.x, body_rect.y, b.w, body_rect.h},
                    keel::as<keel::f64>(total_rows), vis_rows_exact,
                    st.scroll_row, st.vscroll, false, sb_metrics, sb_style, need_h ? sb_reserve : 0.0f
                );
            } else {
                st.scroll_row = 0.0;
            }
            if (need_h) {
                updateAxisScrollbar(
                    ui, grid_res.id, {body_rect.x, b.y, body_rect.w, b.h},
                    keel::as<keel::f64>(total_cols), est_vis_cols,
                    st.scroll_col, st.hscroll, true, sb_metrics, sb_style, need_v ? sb_reserve : 0.0f
                );
            } else {
                st.scroll_col = 0.0;
            }

            const guikit::Vec2 mouse = ui.GetMousePos();
            const bool mouse_in_widget = b.Contains(mouse) && !ui.IsMouseOccluded(grid_res.id, mouse);

            // Mouse wheel 2D scroll
            if (mouse_in_widget && !st.editing_cell) {
                const guikit::Vec2 wheel = ui.GetMouseWheel();
                if (wheel.y != 0.0f || wheel.x != 0.0f) {
                    const guikit::KeyModifiers mods = ui.GetKeyModifiers();
                    if (mods.shift || wheel.x != 0.0f) {
                        const keel::f64 dx = keel::as<keel::f64>(wheel.x != 0.0f ? wheel.x : wheel.y);
                        const keel::f64 max_c = keel::max(0.0, keel::as<keel::f64>(total_cols) - est_vis_cols);
                        st.scroll_col = keel::clamp(st.scroll_col - dx * 2.0, 0.0, max_c);
                    }
                    if (!mods.shift && wheel.y != 0.0f) {
                        const keel::f64 max_r = keel::max(0.0, keel::as<keel::f64>(total_rows) - vis_rows_exact);
                        st.scroll_row = keel::clamp(st.scroll_row - keel::as<keel::f64>(wheel.y) * 3.0, 0.0, max_r);
                    }
                    ui.ConsumeMouseWheel();
                    ui.RequestRepaint(2);
                }
            }

            keel::u64 first_col = 0u;
            keel::u64 last_col = 0u;
            keel::f32 col_sub_off = 0.0f;
            computeColumnRangeX(st, total_cols, body_rect.w, first_col, last_col, col_sub_off);
            keel::unused(last_col);

            const keel::u64 first_row = keel::min<keel::u64>(keel::as<keel::u64>(keel::max(0.0, keel::floor(st.scroll_row))), total_rows - 1u);
            const keel::f32 row_sub_off = -keel::as<keel::f32>(st.scroll_row - keel::floor(st.scroll_row)) * kRowHeight;

            if (st.resizing_col) {
                if (ui.IsMouseDown()) {
                    const keel::f32 new_w = keel::clamp(
                        st.resize_start_width + (mouse.x - st.resize_start_mouse_x),
                        kMinColWidth,
                        kMaxColWidth
                    );
                    st.col_widths.put(st.resize_col_idx, new_w);
                    ui.SetCursor(guikit::CursorType::ResizeEW);
                    ui.RequestRepaint(1);
                } else {
                    st.resizing_col = false;
                }
            }

            const guikit::Rect col_hdr_rect{body_rect.x, b.y, body_rect.w, kColHeaderHeight};
            const guikit::Rect row_hdr_rect{b.x, body_rect.y, gutter_w, body_rect.h};
            const guikit::Rect corner_rect{b.x, b.y, gutter_w, kColHeaderHeight};

            if (!st.vscroll.dragging && !st.hscroll.dragging && !st.resizing_col && !st.editing_cell && mouse_in_widget) {
                if (col_hdr_rect.Contains(mouse)) {
                    keel::u64 hit_c = 0u;
                    keel::f32 cl = 0.0f;
                    keel::f32 cr = 0.0f;
                    if (findColAtX(st, mouse.x - body_rect.x, first_col, total_cols, col_sub_off, hit_c, cl, cr)) {
                        const keel::f32 abs_right = body_rect.x + cr;
                        if (keel::abs(mouse.x - abs_right) <= 4.0f) {
                            ui.SetCursor(guikit::CursorType::ResizeEW);
                            if (ui.IsMouseClicked()) {
                                st.resizing_col = true;
                                st.resize_col_idx = hit_c;
                                st.resize_start_mouse_x = mouse.x;
                                st.resize_start_width = getColWidth(st, hit_c);
                                ui.ConsumeMouseClick();
                            }
                        } else if (ui.IsMouseClicked()) {
                            st.has_selection = true;
                            st.sel_anchor_row = 0u;
                            st.sel_anchor_col = hit_c;
                            st.sel_active_row = total_rows - 1u;
                            st.sel_active_col = hit_c;
                            ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                        }
                    }
                } else if (row_hdr_rect.Contains(mouse) && ui.IsMouseClicked()) {
                    const keel::f32 rel_y = mouse.y - (body_rect.y + row_sub_off);
                    if (rel_y >= 0.0f) {
                        const keel::u64 hit_r = keel::min<keel::u64>(total_rows - 1u, first_row + keel::as<keel::u64>(rel_y / kRowHeight));
                        st.has_selection = true;
                        st.sel_anchor_row = hit_r;
                        st.sel_anchor_col = 0u;
                        st.sel_active_row = hit_r;
                        st.sel_active_col = total_cols - 1u;
                        ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                    }
                } else if (corner_rect.Contains(mouse) && ui.IsMouseClicked()) {
                    st.has_selection = true;
                    st.sel_anchor_row = 0u;
                    st.sel_anchor_col = 0u;
                    st.sel_active_row = total_rows - 1u;
                    st.sel_active_col = total_cols - 1u;
                    ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                } else if (body_rect.Contains(mouse)) {
                    const keel::f32 rel_y = mouse.y - (body_rect.y + row_sub_off);
                    keel::u64 hit_c = 0u;
                    keel::f32 cl = 0.0f;
                    keel::f32 cr = 0.0f;
                    const bool got_col = findColAtX(st, mouse.x - body_rect.x, first_col, total_cols, col_sub_off, hit_c, cl, cr);
                    if (rel_y >= 0.0f && got_col) {
                        const keel::u64 hit_r = keel::min<keel::u64>(total_rows - 1u, first_row + keel::as<keel::u64>(rel_y / kRowHeight));
                        if (ui.IsMouseDoubleClicked()) {
                            st.has_selection = true;
                            st.sel_anchor_row = hit_r;
                            st.sel_anchor_col = hit_c;
                            st.sel_active_row = hit_r;
                            st.sel_active_col = hit_c;
                            st.dragging_selection = false;
                            ui.ConsumeMouseClick();
                            if (is_drillable && on_drill) {
                                ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                                on_drill(computeLinearCellIndex(
                                    st.slice, meta.dims.as_ref(), hit_r, hit_c, total_rows
                                ));
                            } else if (!effective_read_only) {
                                beginInlineEdit(st, slice_key, page_val, hit_r, hit_c);
                                ui.RequestRepaint(2);
                            } else {
                                ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                            }
                        } else if (ui.IsMouseClicked()) {
                            const bool shift = ui.GetKeyModifiers().shift;
                            if (!shift || !st.has_selection) {
                                st.sel_anchor_row = hit_r;
                                st.sel_anchor_col = hit_c;
                            }
                            st.sel_active_row = hit_r;
                            st.sel_active_col = hit_c;
                            st.has_selection = true;
                            st.dragging_selection = true;
                            st.mutation_error.clear();
                            ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                        } else if (ui.IsRightMouseClicked()) {
                            const keel::u64 r0 = keel::min(st.sel_anchor_row, st.sel_active_row);
                            const keel::u64 r1 = keel::max(st.sel_anchor_row, st.sel_active_row);
                            const keel::u64 c0 = keel::min(st.sel_anchor_col, st.sel_active_col);
                            const keel::u64 c1 = keel::max(st.sel_anchor_col, st.sel_active_col);
                            const bool inside = st.has_selection && hit_r >= r0 && hit_r <= r1 && hit_c >= c0 && hit_c <= c1;
                            if (!inside) {
                                st.has_selection = true;
                                st.sel_anchor_row = hit_r;
                                st.sel_anchor_col = hit_c;
                                st.sel_active_row = hit_r;
                                st.sel_active_col = hit_c;
                            }
                        }
                    }
                }
            }

            if (st.dragging_selection) {
                if (ui.IsMouseDown()) {
                    const keel::f32 rel_y = keel::max(0.0f, mouse.y - (body_rect.y + row_sub_off));
                    const keel::u64 hit_r = keel::min<keel::u64>(total_rows - 1u, first_row + keel::as<keel::u64>(rel_y / kRowHeight));
                    keel::u64 hit_c = st.sel_active_col;
                    keel::f32 cl = 0.0f;
                    keel::f32 cr = 0.0f;
                    if (findColAtX(st, keel::clamp(mouse.x - body_rect.x, 0.0f, body_rect.w - 1.0f),
                                   first_col, total_cols, col_sub_off, hit_c, cl, cr)) {
                        st.sel_active_row = hit_r;
                        st.sel_active_col = hit_c;
                    }
                } else {
                    st.dragging_selection = false;
                }
            }

            // Keyboard navigation (works whenever no text field/popup has focus)
            const bool allow_grid_keys = !st.editing_cell && !ui.WantsTextInput() && !ui.GetOpenPopupId().IsValid();
            if (allow_grid_keys) {
                const bool shift = ui.GetKeyModifiers().shift;
                auto moveActive = [&](keel::u64 nr, keel::u64 nc) {
                    st.has_selection = true;
                    st.sel_active_row = nr;
                    st.sel_active_col = nc;
                    if (!shift) {
                        st.sel_anchor_row = nr;
                        st.sel_anchor_col = nc;
                    }
                    if (keel::as<keel::f64>(nr) < st.scroll_row) {
                        st.scroll_row = keel::as<keel::f64>(nr);
                    } else if (keel::as<keel::f64>(nr + 1u) > st.scroll_row + vis_rows_exact) {
                        st.scroll_row = keel::max(0.0, keel::as<keel::f64>(nr + 1u) - vis_rows_exact);
                    }
                    if (keel::as<keel::f64>(nc) < st.scroll_col) {
                        st.scroll_col = keel::as<keel::f64>(nc);
                    } else if (keel::as<keel::f64>(nc + 1u) > st.scroll_col + est_vis_cols) {
                        st.scroll_col = keel::max(0.0, keel::as<keel::f64>(nc + 1u) - est_vis_cols);
                    }
                    ui.RequestRepaint(2);
                };

                const keel::u64 cur_r = st.has_selection ? st.sel_active_row : 0u;
                const keel::u64 cur_c = st.has_selection ? st.sel_active_col : 0u;

                if (ui.ConsumeKey(guikit::Key::Up)) {
                    moveActive((cur_r > 0u) ? (cur_r - 1u) : 0u, cur_c);
                } else if (ui.ConsumeKey(guikit::Key::Down)) {
                    moveActive(keel::min(total_rows - 1u, cur_r + 1u), cur_c);
                } else if (ui.ConsumeKey(guikit::Key::Left)) {
                    moveActive(cur_r, (cur_c > 0u) ? (cur_c - 1u) : 0u);
                } else if (ui.ConsumeKey(guikit::Key::Right)) {
                    moveActive(cur_r, keel::min(total_cols - 1u, cur_c + 1u));
                } else if (ui.ConsumeKey(guikit::Key::PageUp)) {
                    const keel::u64 step = keel::max<keel::u64>(1u, keel::as<keel::u64>(vis_rows_exact));
                    moveActive((cur_r > step) ? (cur_r - step) : 0u, cur_c);
                } else if (ui.ConsumeKey(guikit::Key::PageDown)) {
                    const keel::u64 step = keel::max<keel::u64>(1u, keel::as<keel::u64>(vis_rows_exact));
                    moveActive(keel::min(total_rows - 1u, cur_r + step), cur_c);
                } else if (ui.ConsumeKey(guikit::Key::Home)) {
                    moveActive(cur_r, 0u);
                } else if (ui.ConsumeKey(guikit::Key::End)) {
                    moveActive(cur_r, total_cols - 1u);
                } else if (ui.ConsumeKey(guikit::Key::F2) || ui.ConsumeKey(guikit::Key::Enter)) {
                    if (is_drillable && on_drill && st.has_selection) {
                        on_drill(computeLinearCellIndex(
                            st.slice, meta.dims.as_ref(), cur_r, cur_c, total_rows
                        ));
                    } else if (!effective_read_only && st.has_selection) {
                        beginInlineEdit(st, slice_key, page_val, cur_r, cur_c);
                    }
                } else if (ui.ConsumeAction(guikit::KeyAction::Copy)) {
                    copyMatrixOrSelection(
                        ui, session, st, root_name, path, meta.dtype, st.slice, slice_key, page_val, total_rows, total_cols,
                        st.copy_settings, CopyScope::Selection
                    );
                }
            }
        }

        // ── 5. Inline Cell Editor Overlay (Popover pinned directly over cell) ──
        renderInlineCellEditor(
            ui, session, st, root_name, path, meta,
            total_rows, total_cols, gutter_w, sb_reserve,
            effective_read_only, grid_res.id
        );

        // Right-click context menu on grid
        renderGridContextMenu(
            ui, session, *this, st, grid_res, root_name, path, meta,
            slice_key, page_val, total_rows, total_cols,
            is_drillable, effective_read_only, on_drill
        );

        // ── 6. Bottom Status Bar (active cell exact value / selection | shape · bytes · mode · ?) ─
        renderGridStatusBar(
            ui, session, st, meta,
            slice_key, total_rows, total_cols,
            show_numeric_toolbar, is_drillable, effective_read_only, can_escape_back
        );
    }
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
    clearInlineEdit(st);
}

} // namespace numkit::ide
