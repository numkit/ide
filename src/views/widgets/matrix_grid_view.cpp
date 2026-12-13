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
#include <keel/bits.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/math.h>
#include <keel/memory.h>

namespace numkit::ide {

namespace {

using MatrixGridState = MatrixGridView::State;

inline constexpr keel::f32 kRowHeight = 24.0f;
inline constexpr keel::f32 kColHeaderHeight = 26.0f;
inline constexpr keel::f32 kDefaultColWidth = 92.0f;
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

[[nodiscard]] keel::f32 getColWidth(const MatrixGridState& st, keel::u64 col) noexcept {
    if (const keel::f32* found = st.col_widths.get(col)) {
        return *found;
    }
    return kDefaultColWidth;
}

void resolve2DShape(
    const WorkspaceVarEntry& meta,
    keel::u64& out_rows,
    keel::u64& out_cols,
    keel::u64& out_pages
) noexcept {
    if (meta.dims.empty()) {
        out_rows = 0u;
        out_cols = 0u;
        out_pages = 1u;
        return;
    }
    if (meta.dims.size() == 1u) {
        out_rows = meta.dims[0u];
        out_cols = 1u;
        out_pages = 1u;
        return;
    }
    out_rows = meta.dims[0u];
    out_cols = meta.dims[1u];
    out_pages = computePageCount(meta.dims);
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
    keel::u64 page,
    keel::u64 row,
    keel::u64 col,
    keel::u32& out_local_r,
    keel::u32& out_local_c
) noexcept {
    const keel::u64 tr0 = (row / kDefaultTileSize) * kDefaultTileSize;
    const keel::u64 tc0 = (col / kDefaultTileSize) * kDefaultTileSize;
    const VarTileResponse* tile = st.cache.findTile(page, tr0, tc0);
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
    const keel::f64 est_vis_cols = keel::max(1.0, keel::as<keel::f64>((b.w - gutter_w) / kDefaultColWidth));
    const bool need_v = total_rows > keel::as<keel::u64>(est_vis_rows);
    const bool need_h = total_cols > keel::as<keel::u64>(est_vis_cols);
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
            if (st.cache.findTile(page, tr, tc) != nullptr || st.cache.isPending(page, tr, tc)) {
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
                st.cache.markPending(req_id, page, tr, tc);
            }
        }
    }
}

void appendJsonEscaped(keel::String& out, keel::StringRef s) {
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

void appendCsvEscapedCell(keel::String& out, keel::StringRef cell, char sep_char, bool force_quote = false) {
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
        appendCsvEscapedCell(out, cell.as_ref(), sep_char, false);
        return;
    }
    const keel::i32 prec = (settings.precision_mode == MatrixCopyPrecisionMode::Custom)
        ? keel::clamp(settings.custom_precision, 0, 15)
        : keel::clamp(display_prec, 0, 15);
    scratch.reset();
    const keel::StringRef cell = formatTileCell(tile, lr, lc, notation, prec, scratch);
    appendCsvEscapedCell(out, cell, sep_char, false);
}

void appendCopyCellJson(
    keel::String& out,
    const VarTileResponse& tile,
    keel::u32 lr,
    keel::u32 lc,
    NotationMode notation,
    keel::i32 display_prec,
    const MatrixCopySettings& settings,
    keel::Arena& scratch
) {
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
                const keel::i32 prec = (settings.precision_mode == MatrixCopyPrecisionMode::Custom)
                    ? keel::clamp(settings.custom_precision, 0, 15)
                    : keel::clamp(display_prec, 0, 15);
                scratch.reset();
                out.append(formatTileCell(tile, lr, lc, notation, prec, scratch));
            }
            return;
        }
    }
    if (settings.precision_mode == MatrixCopyPrecisionMode::Full) {
        const keel::String cell = formatTileCellForEdit(tile, lr, lc);
        appendJsonEscaped(out, cell.as_ref());
        return;
    }
    const keel::i32 prec = (settings.precision_mode == MatrixCopyPrecisionMode::Custom)
        ? keel::clamp(settings.custom_precision, 0, 15)
        : keel::clamp(display_prec, 0, 15);
    scratch.reset();
    appendJsonEscaped(out, formatTileCell(tile, lr, lc, notation, prec, scratch));
}

[[nodiscard]] keel::String formatTileForClipboard(
    const VarTileResponse& tile,
    NotationMode notation,
    keel::i32 display_prec,
    const MatrixCopySettings& settings
) {
    const keel::u32 rows = tile.tile_rows;
    const keel::u32 cols = tile.tile_cols;
    keel::Arena scratch(8192u);
    keel::String out;
    out.reserve(keel::as<keel::usize>(rows) * keel::as<keel::usize>(cols) * 8u + 32u);

    if (settings.format == MatrixCopyFormat::Json) {
        out.append("[\n");
        for (keel::u32 r = 0u; r < rows; ++r) {
            out.append("  [");
            for (keel::u32 c = 0u; c < cols; ++c) {
                if (c > 0u) out.append(", ");
                appendCopyCellJson(out, tile, r, c, notation, display_prec, settings, scratch);
            }
            out.append((r + 1u < rows) ? "],\n" : "]\n");
        }
        out.append("]");
        return out;
    }

    const char sep_char = (settings.format == MatrixCopyFormat::Csv) ? ',' : '\t';
    for (keel::u32 r = 0u; r < rows; ++r) {
        if (r > 0u) out.push_back('\n');
        for (keel::u32 c = 0u; c < cols; ++c) {
            if (c > 0u) out.push_back(sep_char);
            appendCopyCellDelimited(out, tile, r, c, notation, display_prec, settings, sep_char, scratch);
        }
    }
    return out;
}

[[nodiscard]] bool isRectFullyCached(
    MatrixGridState& st,
    keel::u64 page,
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
            const VarTileResponse* tile = st.cache.findTile(page, tr, tc);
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

[[nodiscard]] keel::String formatCachedRectForClipboard(
    MatrixGridState& st,
    keel::u64 page,
    keel::u64 r0,
    keel::u64 r1,
    keel::u64 c0,
    keel::u64 c1,
    const MatrixCopySettings& settings
) {
    const keel::u64 copy_rows = r1 - r0 + 1u;
    const keel::u64 copy_cols = c1 - c0 + 1u;
    keel::Arena scratch(8192u);
    keel::String out;
    out.reserve(keel::as<keel::usize>(copy_rows) * keel::as<keel::usize>(copy_cols) * 8u + 32u);

    if (settings.format == MatrixCopyFormat::Json) {
        out.append("[\n");
        for (keel::u64 r = r0; r <= r1; ++r) {
            out.append("  [");
            for (keel::u64 c = c0; c <= c1; ++c) {
                if (c > c0) out.append(", ");
                keel::u32 lr = 0u;
                keel::u32 lc = 0u;
                if (const VarTileResponse* tile = lookupCellInCache(st, page, r, c, lr, lc)) {
                    appendCopyCellJson(out, *tile, lr, lc, st.notation, st.precision, settings, scratch);
                } else {
                    out.append("null");
                }
            }
            out.append((r < r1) ? "],\n" : "]\n");
        }
        out.append("]");
        return out;
    }

    const char sep_char = (settings.format == MatrixCopyFormat::Csv) ? ',' : '\t';
    for (keel::u64 r = r0; r <= r1; ++r) {
        if (r > r0) out.push_back('\n');
        for (keel::u64 c = c0; c <= c1; ++c) {
            if (c > c0) out.push_back(sep_char);
            keel::u32 lr = 0u;
            keel::u32 lc = 0u;
            if (const VarTileResponse* tile = lookupCellInCache(st, page, r, c, lr, lc)) {
                appendCopyCellDelimited(out, *tile, lr, lc, st.notation, st.precision, settings, sep_char, scratch);
            }
        }
    }
    return out;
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
    keel::u64 page,
    keel::u64 total_rows,
    keel::u64 total_cols,
    const MatrixCopySettings& settings,
    bool force_whole_if_single
) {
    if (total_rows == 0u || total_cols == 0u) {
        return;
    }

    keel::u64 r0 = 0u;
    keel::u64 r1 = total_rows - 1u;
    keel::u64 c0 = 0u;
    keel::u64 c1 = total_cols - 1u;

    if (st.has_selection) {
        const keel::u64 sr0 = keel::min(st.sel_anchor_row, st.sel_active_row);
        const keel::u64 sr1 = keel::max(st.sel_anchor_row, st.sel_active_row);
        const keel::u64 sc0 = keel::min(st.sel_anchor_col, st.sel_active_col);
        const keel::u64 sc1 = keel::max(st.sel_anchor_col, st.sel_active_col);
        const bool multi = (sr1 > sr0) || (sc1 > sc0);
        if (!force_whole_if_single || multi) {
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
    if (isRectFullyCached(st, page, r0, r1, c0, c1)) {
        const keel::String out = formatCachedRectForClipboard(st, page, r0, r1, c0, c1, settings);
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
            st_ptr->pending_clipboard_text = formatTileForClipboard(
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

[[nodiscard]] bool writeTileExportFile(
    MatrixExportFormat fmt,
    keel::StringRef file_path,
    keel::StringRef var_name,
    const WorkspaceVarEntry& meta,
    const VarTileResponse& tile,
    keel::String& err_out
) {
    const keel::u32 rows = tile.tile_rows;
    const keel::u32 cols = tile.tile_cols;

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
        for (keel::u32 r = 0u; r < rows; ++r) {
            if (r > 0u) text.push_back('\n');
            for (keel::u32 c = 0u; c < cols; ++c) {
                if (c > 0u) text.push_back(sep_char);
                const keel::String cell = formatTileCellForEdit(tile, r, c);
                appendCsvEscapedCell(text, cell.as_ref(), sep_char, force_quote);
            }
        }
    } else if (fmt == MatrixExportFormat::Json) {
        text.append("{\n  \"name\": ");
        appendJsonEscaped(text, var_name);
        text.append(",\n  \"class\": ");
        appendJsonEscaped(text, meta.class_name.as_ref());
        text.append(",\n  \"dims\": [");
        for (keel::usize i = 0u; i < meta.dims.size(); ++i) {
            if (i > 0u) text.append(", ");
            keel::format_into(text, "{}", meta.dims[i]);
        }
        text.append("],\n  \"data\": [\n");
        for (keel::u32 r = 0u; r < rows; ++r) {
            text.append("    [");
            for (keel::u32 c = 0u; c < cols; ++c) {
                if (c > 0u) text.append(", ");
                keel::f64 v = 0.0;
                bool is_nan = false;
                bool is_inf = false;
                if (tile.dtype != WireDType::Complex64 &&
                    tile.dtype != WireDType::Logical &&
                    extractTileNumericScalar(tile, r, c, v, is_nan, is_inf)) {
                    if (is_nan || is_inf) {
                        text.append("null");
                    } else {
                        keel::format_into(text, "{:.15g}", v);
                    }
                } else if (tile.dtype == WireDType::Logical) {
                    scratch.reset();
                    text.append(formatTileCell(tile, r, c, NotationMode::Auto, 4, scratch));
                } else {
                    const keel::String cell = formatTileCellForEdit(tile, r, c);
                    appendJsonEscaped(text, cell.as_ref());
                }
            }
            text.append((r + 1u < rows) ? "],\n" : "]\n");
        }
        text.append("  ]\n}\n");
    } else if (fmt == MatrixExportFormat::NumkitScript) {
        keel::format_into(text, "% NumKit export\n{} = [\n", var_name);
        for (keel::u32 r = 0u; r < rows; ++r) {
            text.append("  ");
            for (keel::u32 c = 0u; c < cols; ++c) {
                if (c > 0u) text.push_back(' ');
                const keel::String raw = formatTileCellForEdit(tile, r, c);
                text.append(formatCellInputToRhs(raw.as_ref(), tile.dtype));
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

void submitCellMutation(
    EngineSession& session,
    MatrixGridState& st,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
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

    keel::Arc<bool> alive = st.alive;
    MatrixGridState* st_ptr = &st;
    keel::discard(session.mutateVar(mreq, [alive, st_ptr](keel::u32, MutateVarResponse mr) {
        if (!*alive) return;
        if (mr.ok) {
            st_ptr->mutation_error.clear();
            st_ptr->cache.invalidateAll();
            st_ptr->stats_fetched_page = MatrixGridState::kInvalidPage;
        } else {
            st_ptr->mutation_error = keel::move(mr.error_msg);
        }
    }));
}

void beginInlineEdit(
    MatrixGridState& st,
    keel::u64 page,
    keel::u64 row,
    keel::u64 col
) {
    keel::u32 lr = 0u;
    keel::u32 lc = 0u;
    const VarTileResponse* tile = lookupCellInCache(st, page, row, col, lr, lc);
    if (!tile) {
        return;
    }
    st.edit_row = row;
    st.edit_col = col;
    st.edit_page = page;
    st.edit_buf = formatTileCellForEdit(*tile, lr, lc);
    st.edit_initial = st.edit_buf.clone();
    st.editing_cell = true;
    st.focus_edit_next = true;
    st.edit_was_focused = false;
    ++st.edit_session_id;
    st.mutation_error.clear();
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

} // namespace

MatrixGridView::~MatrixGridView() noexcept {
    if (m_state.alive) {
        *m_state.alive = false;
    }
}

void MatrixGridView::resetForTarget() noexcept {
    m_state.cache.invalidateAll();
    m_state.scroll_row = 0.0;
    m_state.scroll_col = 0.0;
    m_state.current_page = 0u;
    m_state.stats_fetched_page = kInvalidPage;
    m_state.stats_pending_page = kInvalidPage;
    m_state.synced_generation = 0u;
    m_state.has_selection = false;
    m_state.sel_anchor_row = 0u;
    m_state.sel_anchor_col = 0u;
    m_state.sel_active_row = 0u;
    m_state.sel_active_col = 0u;
    m_state.dragging_selection = false;
    m_state.editing_cell = false;
    m_state.focus_edit_next = false;
    m_state.edit_was_focused = false;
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
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_pages = 1u;
    resolve2DShape(meta, total_rows, total_cols, total_pages);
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
    req.page = (total_pages > 0u) ? keel::min(m_state.current_page, total_pages - 1u) : 0u;
    req.row0 = 0u;
    req.col0 = 0u;
    req.rows = keel::as<keel::u32>(total_rows);
    req.cols = keel::as<keel::u32>(total_cols);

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
            if (writeTileExportFile(fmt, dest_path.as_ref(), var_copy.as_ref(), meta_copy, tile, write_err)) {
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
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_pages = 1u;
    resolve2DShape(meta, total_rows, total_cols, total_pages);

    st.current_page = (total_pages > 0u) ? keel::min(st.current_page, total_pages - 1u) : 0u;
    const keel::u64 ws_gen = session.workspaceGeneration();
    if (st.synced_generation != ws_gen) {
        st.synced_generation = ws_gen;
        st.cache.invalidateAll();
        st.stats_fetched_page = MatrixGridState::kInvalidPage;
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
        st.editing_cell = false;
    }

    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    const bool show_numeric_toolbar = !is_drillable && isNumericToolbarType(meta.dtype);

    if (total_pages <= 1u && meta.stats.has_basic) {
        st.active_stats = meta.stats;
        st.stats_fetched_page = st.current_page;
    } else if (st.stats_fetched_page != st.current_page &&
               st.stats_pending_page != st.current_page &&
               session.isConnected() &&
               show_numeric_toolbar) {
        st.stats_pending_page = st.current_page;
        VarStatsRequest sreq;
        sreq.root_name = keel::String::from(root_name);
        sreq.path.reserve(path.size());
        for (keel::usize i = 0u; i < path.size(); ++i) {
            sreq.path.push_back(path[i].clone());
        }
        sreq.page = keel::as<keel::i64>(st.current_page);
        keel::Arc<bool> alive = st.alive;
        MatrixGridState* st_ptr = &st;
        const keel::u64 req_page = st.current_page;
        keel::discard(session.requestStats(
            sreq,
            [alive, st_ptr, req_page](keel::u32, bool ok, VarStatsResponse sr, keel::StringRef) {
                if (!*alive) return;
                if (st_ptr->stats_pending_page == req_page) {
                    st_ptr->stats_pending_page = MatrixGridState::kInvalidPage;
                }
                if (ok) {
                    st_ptr->active_stats = sr.stats;
                    st_ptr->stats_fetched_page = req_page;
                }
            }
        ));
    }
}

bool MatrixGridView::hasToolbarControls(const WorkspaceVarEntry& meta) const noexcept {
    return meta.dtype != WireDType::Cell && meta.dtype != WireDType::Struct;
}

bool MatrixGridView::hasSliceControls(const WorkspaceVarEntry& meta) const noexcept {
    if (!hasToolbarControls(meta)) {
        return false;
    }
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_pages = 1u;
    resolve2DShape(meta, total_rows, total_cols, total_pages);
    return total_pages > 1u && meta.dims.size() > 2u;
}

bool MatrixGridView::hasVisibleStats(const WorkspaceVarEntry& meta) const noexcept {
    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    const bool is_complex = (meta.dtype == WireDType::Complex64);
    const bool show_numeric_toolbar = !is_drillable && isNumericToolbarType(meta.dtype);
    return show_numeric_toolbar && !is_complex && m_state.active_stats.has_basic && m_state.stat_mask != 0u;
}

void MatrixGridView::renderSliceControls(
    guikit::Context& ui,
    const WorkspaceVarEntry& meta
) {
    State& st = m_state;
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_pages = 1u;
    resolve2DShape(meta, total_rows, total_cols, total_pages);
    if (total_pages <= 1u) {
        return;
    }

    keel::Array<keel::u64> slice_subs;
    pageToSliceSubs(st.current_page, meta.dims, slice_subs);
    if (slice_subs.empty()) {
        return;
    }

    if (auto sgrp = guikit::Row(ui, {
        .gap = 6.0f,
        .align = guikit::Alignment::Center,
        .width = guikit::SizeMode::Fit
    })) {
        guikit::Text(ui, "Slice:", {
            .role = guikit::TextRole::LabelSmall,
            .variant = guikit::UiVariant::Muted
        });

        for (keel::usize j = 0u; j < slice_subs.size(); ++j) {
            auto dim_scope = ui.IdScope(keel::as<keel::u64>(j));
            const keel::u64 dlen = keel::max<keel::u64>(1u, meta.dims[2u + j]);
            const keel::u64 k = slice_subs[j];
            if (j > 0u) {
                guikit::Text(ui, ",", {
                    .role = guikit::TextRole::CodeSmall,
                    .variant = guikit::UiVariant::Muted
                });
            }

            keel::u64 one_based = k + 1u;
            const guikit::Response sp_res = guikit::SpinBox(
                ui,
                one_based,
                1.0,
                keel::as<keel::f64>(dlen),
                1.0,
                {
                    .suffix = ui.Format("/{}", dlen),
                    .stepStyle = guikit::SpinBoxStepStyle::Inline,
                    .tooltip = ui.Format("Slice along dimension {} (1..{})", 3u + j, dlen),
                    .size = guikit::UiSize::Xs,
                    .width = guikit::SizeMode::Fit,
                    .minWidth = 88.0f
                }
            );
            if (sp_res.changed) {
                const keel::u64 clamped = keel::clamp<keel::u64>(one_based, 1u, dlen);
                slice_subs[j] = clamped - 1u;
                st.current_page = sliceSubsToPage(slice_subs, meta.dims);
                st.editing_cell = false;
            }
        }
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
    keel::u64 total_pages = 1u;
    resolve2DShape(meta, total_rows, total_cols, total_pages);

    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    if (is_drillable) {
        return;
    }

    const bool is_complex = (meta.dtype == WireDType::Complex64);
    const bool show_numeric_toolbar = isNumericToolbarType(meta.dtype);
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
            .width = 84.0f
        }));
        guikit::Text(ui, ui.Format("{}", st.precision), {
            .role = guikit::TextRole::CodeSmall,
            .variant = guikit::UiVariant::Secondary
        });

        // Σ ▾ Statistics Checklist Dropdown
        const bool stats_disabled = is_complex || !st.active_stats.has_basic;
        if (auto smenu = guikit::MenuButton(ui, {
            .text = "\xCE\xA3",
            .trailingIcon = guikit::Icon::ChevronDown(),
            .tooltip = stats_disabled ? "Statistics unavailable" : "Choose displayed statistics",
            .disabled = stats_disabled,
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Outline
        })) {
            if (smenu.Item("Select all", {.keepOpen = true})) {
                st.stat_mask = kAllStatBarMask;
            }
            if (smenu.Item("Clear all", {.keepOpen = true})) {
                st.stat_mask = 0u;
            }
            smenu.Separator();
            const struct {
                StatBarFlag flag;
                keel::StringRef label;
            } stat_defs[9] = {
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
            for (keel::usize si = 0u; si < 9u; ++si) {
                const keel::u32 bit = keel::to_underlying(stat_defs[si].flag);
                bool checked = (st.stat_mask & bit) != 0u;
                if (smenu.Checkbox(stat_defs[si].label, checked, {.keepOpen = true})) {
                    if (checked) st.stat_mask |= bit;
                    else st.stat_mask &= ~bit;
                }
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
        if (cmenu.Item(ui.Format("Copy Now ({})", fmt_label), {.icon = guikit::Icon::Copy()})) {
            copy_now = true;
        }
    }
    if (copy_now) {
        copyMatrixOrSelection(
            ui, session, st, root_name, path, st.current_page, total_rows, total_cols,
            st.copy_settings, true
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
        if ((st.stat_mask & keel::to_underlying(flag)) == 0u) return;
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
    flushPendingClipboard(ui, st);
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_pages = 1u;
    resolve2DShape(meta, total_rows, total_cols, total_pages);

    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    const bool effective_read_only = read_only || is_drillable;
    const bool is_complex = (meta.dtype == WireDType::Complex64);
    const bool show_numeric_toolbar = !is_drillable && isNumericToolbarType(meta.dtype);

    keel::Array<keel::u64> slice_subs;
    pageToSliceSubs(st.current_page, meta.dims, slice_subs);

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
                    renderSliceControls(ui, meta);
                    renderToolbarControls(ui, session, root_name, path, meta, false);
                    guikit::Spacer(ui);
                }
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
            requestVisibleTiles(session, st, root_name, path, page_val, r0, r1, c0, c1, total_rows, total_cols);
        }

        guikit::Response grid_res{};
        auto emitGridCanvas = [&]() {
            MatrixGridState* st_ptr = &st;
            grid_res = guikit::CanvasWidget(
                ui,
                {
                    .intrinsicSize = {320.0f, 220.0f},
                    .focusable = true,
                    .clip = true,
                    .contentHash = keel::as<keel::u64>(st.cache.generation() * 1315423911ULL) ^
                                   keel::as<keel::u64>(st.current_page * 2654435761ULL) ^
                                   keel::as<keel::u64>(keel::to_underlying(st.notation) * 31u + keel::as<keel::u32>(st.precision)),
                    .alwaysDirty = true,
                    .width = guikit::SizeMode::Stretch,
                    .height = guikit::SizeMode::Stretch
                },
                [st_ptr, page_val, total_rows, total_cols, gutter_w, is_complex, render_internal_chrome](
                    guikit::ICanvas& canvas,
                    guikit::Rect bounds,
                    const guikit::Response& state,
                    const guikit::UiTheme& theme
                ) {
                    keel::unused(state);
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
                    const keel::f64 est_vis_rows = keel::max(1.0, keel::as<keel::f64>((bounds.h - kColHeaderHeight) / kRowHeight));
                    const keel::f64 est_vis_cols = keel::max(1.0, keel::as<keel::f64>((bounds.w - gutter_w) / kDefaultColWidth));
                    const bool need_v = total_rows > keel::as<keel::u64>(est_vis_rows);
                    const bool need_h = total_cols > keel::as<keel::u64>(est_vis_cols);
                    const keel::f32 sb_thick = sm.trackWidth + sm.margin * 2.0f + 2.0f;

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
                            const VarTileResponse* tile = lookupCellInCache(*st_ptr, page_val, r, c, lr, lc);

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
            const keel::f64 est_vis_cols = keel::max(1.0, keel::as<keel::f64>((b.w - gutter_w) / kDefaultColWidth));
            const bool need_v = total_rows > keel::as<keel::u64>(est_vis_rows);
            const bool need_h = total_cols > keel::as<keel::u64>(est_vis_cols);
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
                            ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                            if (is_drillable && on_drill) {
                                on_drill(hit_c * total_rows + hit_r);
                            } else if (!effective_read_only) {
                                beginInlineEdit(st, page_val, hit_r, hit_c);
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
                        on_drill(cur_c * total_rows + cur_r);
                    } else if (!effective_read_only && st.has_selection) {
                        beginInlineEdit(st, page_val, cur_r, cur_c);
                    }
                } else if (ui.ConsumeShortcut(guikit::KeyChord::Primary(guikit::Key::C))) {
                    MatrixCopySettings tsv_settings = st.copy_settings;
                    tsv_settings.format = MatrixCopyFormat::Tsv;
                    copyMatrixOrSelection(
                        ui, session, st, root_name, path, page_val, total_rows, total_cols,
                        tsv_settings, false
                    );
                }
            }
        }

        // ── 5. Inline Cell Editor Overlay (Popover pinned directly over cell) ──
        if (st.editing_cell && !effective_read_only) {
            guikit::Rect cell_rect{};
            if (!computeCellScreenRect(st, total_rows, total_cols, gutter_w, sb_reserve, st.edit_row, st.edit_col, cell_rect)) {
                st.editing_cell = false;
            } else {
                const keel::f32 ed_w = keel::max(cell_rect.w, 112.0f);
                const guikit::Rect anchor{cell_rect.x, cell_rect.y, ed_w, 0.0f};
                bool commit_now = false;
                bool cancel_now = false;

                auto pop = guikit::Popover(ui, st.editing_cell, {
                    .anchorRect = anchor,
                    .placement = guikit::PopoverPlacement::BottomStart,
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
                        .height = kRowHeight + 2.0f,
                        .status = guikit::UiVariant::Primary
                    });
                    if (st.focus_edit_next) {
                        st.focus_edit_next = false;
                        ed_res.Focus();
                    }
                    if (ed_res.submitted) {
                        commit_now = true;
                    } else if (ui.ConsumeKey(guikit::Key::Escape) || (st.edit_was_focused && !ed_res.focused)) {
                        cancel_now = true;
                    }
                    if (ed_res.focused) {
                        st.edit_was_focused = true;
                    }
                } else if (pop.closedByUser) {
                    // Clicking outside commits changes (matches reference onBlur={commitEdit}).
                    if (st.edit_buf != st.edit_initial) {
                        commit_now = true;
                    }
                }

                if (commit_now) {
                    const keel::String rhs = formatCellInputToRhs(st.edit_buf.as_ref(), meta.dtype);
                    if (!rhs.empty()) {
                        submitCellMutation(
                            session, st, root_name, path, st.edit_page, st.edit_row, st.edit_col, rhs.as_ref()
                        );
                    }
                    st.editing_cell = false;
                    st.focus_edit_next = false;
                    st.edit_was_focused = false;
                    ui.RequestFocus(grid_res.id, guikit::FocusReason::Programmatic);
                } else if (cancel_now) {
                    st.editing_cell = false;
                    st.focus_edit_next = false;
                    st.edit_was_focused = false;
                    ui.RequestFocus(grid_res.id, guikit::FocusReason::Programmatic);
                }
            }
        }

        // Right-click context menu on grid
        if (auto menu = guikit::ContextMenuOnRightClick(ui, grid_res, {.size = guikit::UiSize::Sm})) {
            if (is_drillable && on_drill && st.has_selection) {
                if (menu.Item("Drill Into Element", {.icon = guikit::Icon::ArrowRight()})) {
                    on_drill(st.sel_active_col * total_rows + st.sel_active_row);
                }
            } else if (!effective_read_only) {
                if (menu.Item("Edit Cell", {.shortcut = "Enter / F2", .icon = guikit::Icon::Edit(), .disabled = !st.has_selection})) {
                    beginInlineEdit(st, page_val, st.sel_active_row, st.sel_active_col);
                }
            }
            if (menu.Item("Copy Selection (TSV)", {.shortcut = "Ctrl+C", .icon = guikit::Icon::Copy(), .disabled = !st.has_selection})) {
                MatrixCopySettings tsv_settings = st.copy_settings;
                tsv_settings.format = MatrixCopyFormat::Tsv;
                copyMatrixOrSelection(
                    ui, session, st, root_name, path, page_val, total_rows, total_cols,
                    tsv_settings, false
                );
            }
            const keel::StringRef ctx_fmt = matrixCopyFormatLabel(st.copy_settings.format);
            if (menu.Item(ui.Format("Copy as {}", ctx_fmt), {.icon = guikit::Icon::Copy(), .disabled = (total_rows == 0u || total_cols == 0u)})) {
                copyMatrixOrSelection(
                    ui, session, st, root_name, path, page_val, total_rows, total_cols,
                    st.copy_settings, true
                );
            }
            menu.Separator();
            if (menu.Item("Reset Column Widths")) {
                st.col_widths.clear();
            }
        }

        // ── 6. Bottom Status Bar (active cell exact value / selection | shape · bytes · mode · ?) ─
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
                    guikit::Text(
                        ui,
                        ui.Format("({},{})..({},{})", r0 + 1u, c0 + 1u, r1 + 1u, c1 + 1u),
                        {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Secondary}
                    );
                    guikit::Text(ui, "|", {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Muted});

                    keel::f64 sum = 0.0;
                    keel::u64 cnt = 0u;
                    const keel::u64 cap_r1 = keel::min(r1, r0 + 63u);
                    const keel::u64 cap_c1 = keel::min(c1, c0 + 63u);
                    for (keel::u64 c = c0; c <= cap_c1; ++c) {
                        for (keel::u64 r = r0; r <= cap_r1; ++r) {
                            keel::u32 lr = 0u;
                            keel::u32 lc = 0u;
                            if (const VarTileResponse* tile = lookupCellInCache(st, page_val, r, c, lr, lc)) {
                                keel::f64 v = 0.0;
                                bool isn = false;
                                bool isi = false;
                                if (extractTileNumericScalar(*tile, lr, lc, v, isn, isi) && !isn && !isi) {
                                    sum += v;
                                    ++cnt;
                                }
                            }
                        }
                    }
                    if (cnt > 0u && sr * sc <= 4096u) {
                        guikit::Text(
                            ui,
                            ui.Format("Sel {}x{}  sum {:.6g}  avg {:.6g}",
                                      sr, sc, sum, sum / keel::as<keel::f64>(cnt)),
                            {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Primary}
                        );
                    } else {
                        guikit::Text(
                            ui,
                            ui.Format("Sel {}x{}", sr, sc),
                            {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Primary}
                        );
                    }
                } else {
                    keel::String cell_info = keel::format("({},{}" , st.sel_active_row + 1u, st.sel_active_col + 1u);
                    for (keel::usize j = 0u; j < slice_subs.size(); ++j) {
                        keel::format_into(cell_info, ",{}", slice_subs[j] + 1u);
                    }
                    cell_info.push_back(')');

                    keel::u32 lr = 0u;
                    keel::u32 lc = 0u;
                    if (const VarTileResponse* tile = lookupCellInCache(
                            st, page_val, st.sel_active_row, st.sel_active_col, lr, lc)) {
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

            const keel::StringRef shortcut_tip = is_drillable
                ? (can_escape_back
                    ? "Arrows: navigate | Enter / Double-click: drill in | Ctrl+C: copy | Esc: back"
                    : "Arrows: navigate | Enter / Double-click: drill in | Ctrl+C: copy | Esc: close")
                : (can_escape_back
                    ? "Arrows: navigate | Enter / F2 / Double-click: edit | Ctrl+C: copy | Esc: back"
                    : "Arrows: navigate | Enter / F2 / Double-click: edit | Ctrl+C: copy | Esc: close");
            keel::discard(guikit::Button(ui, {
                .icon = guikit::Icon::Info(),
                .square = true,
                .tooltip = shortcut_tip,
                .size = guikit::UiSize::Xs,
                .style = guikit::ButtonStyle::Ghost
            }));
        }
    }
}

} // namespace numkit::ide
