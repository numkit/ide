#include "matrix_grid_internal.hpp"

#include <guikit/text/text_util.hpp>
#include <keel/bits.h>
#include <keel/format.h>
#include <keel/fs.h>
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

keel::f32 computeEffectiveGutterWidth(
    guikit::ICanvas* canvas,
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 total_rows,
    keel::u64 corner_rows,
    keel::u64 corner_cols
) noexcept {
    char corner_buf[64]{};
    const keel::StringRef corner_str = keel::format_buf(corner_buf, "{}x{}", corner_rows, corner_cols);
    keel::f32 gutter_w = guikit::DataGrid::ComputeGutterWidth(canvas, corner_rows, corner_str);
    if (st.table_mode && st.table_has_row_names && total_rows > 0u) {
        const keel::u64 scan_r0 = keel::min<keel::u64>(
            keel::as<keel::u64>(keel::max(0.0, keel::floor(st.grid.ScrollRow()))),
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

keel::f32 getBaseSliderColWidth(const MatrixGridState& st) noexcept {
    const keel::i32 raw_chars = st.current_is_cell_width_bucket
        ? st.col_width_settings.cell_chars
        : st.col_width_settings.numeric_chars;
    return inspectorCharsToPx(raw_chars, st.mono_char_px);
}

keel::f32 getColWidth(const MatrixGridState& st, keel::u64 col) noexcept {
    return st.grid.ColumnWidthFor(col, getBaseSliderColWidth(st));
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

bool measureMatrixColumnFitPx(
    guikit::ICanvas* canvas,
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 col,
    keel::u64 first_row,
    keel::u64 scan_end_row,
    keel::Arena& scratch,
    keel::f32& out_px
) {
    constexpr keel::f32 kGridCellPadTotal = 16.0f;
    scratch.reset();
    keel::f32 best_w = 0.0f;
    if (st.table_mode && col < st.table_columns.size()) {
        const TableColumnMeta& tc = st.table_columns[keel::as<keel::usize>(col)];
        const keel::f32 name_w = guikit::TextUtil::MeasureStyledWidth(
            tc.name.as_ref(), 11.5f, canvas, guikit::FontStyle::Bold
        ) + kGridCellPadTotal;
        const keel::StringRef sub = formatTableColSubtitle(tc, scratch);
        const keel::f32 sub_w = guikit::TextUtil::MeasureStyledWidth(
            sub, 10.0f, canvas, guikit::FontStyle::Regular
        ) + kGridCellPadTotal;
        best_w = keel::max(name_w, sub_w);
    } else {
        const keel::StringRef hdr_lbl = keel::format_arena(scratch, "{}", col + 1u);
        best_w = guikit::TextUtil::MeasureStyledWidth(
            hdr_lbl, 11.5f, canvas, guikit::FontStyle::Bold
        ) + kGridCellPadTotal;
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
            const keel::f32 cw = guikit::TextUtil::MeasureStyledWidth(
                cell_txt, 12.0f, canvas, guikit::FontStyle::Monospace
            ) + kGridCellPadTotal;
            best_w = keel::max(best_w, cw);
        }
    }
    if (!measured_any_cell) {
        return false;
    }
    out_px = best_w;
    return true;
}

guikit::DataGridColHeader formatMatrixColHeader(
    const MatrixGridState& st,
    keel::u64 col,
    keel::Arena& arena
) {
    if (st.table_mode && col < st.table_columns.size()) {
        const TableColumnMeta& tc = st.table_columns[keel::as<keel::usize>(col)];
        return guikit::DataGridColHeader{
            .title = tc.name.as_ref(),
            .subtitle = formatTableColSubtitle(tc, arena),
            .accentHighlight = tc.is_time_col,
            .titleAlign = guikit::Alignment::Start
        };
    }
    return guikit::DataGridColHeader{
        .title = keel::format_arena(arena, "{}", col + 1u),
        .titleAlign = guikit::Alignment::End
    };
}

guikit::DataGridRowHeader formatMatrixRowHeader(
    MatrixGridState& st,
    keel::u64 slice_key,
    keel::u64 row,
    keel::u64 first_col,
    keel::Arena& arena
) {
    if (st.table_mode && st.table_has_row_names) {
        keel::u32 lr = 0u;
        keel::u32 lc = 0u;
        const VarTileResponse* rtile = lookupCellInCache(st, slice_key, row, first_col, lr, lc);
        if (rtile != nullptr && lr < rtile->row_labels.size()) {
            return guikit::DataGridRowHeader{
                .label = rtile->row_labels[lr].as_ref(),
                .customName = true
            };
        }
    }
    return guikit::DataGridRowHeader{
        .label = keel::format_arena(arena, "{}", row + 1u),
        .customName = false
    };
}

guikit::DataGridCellView queryMatrixCell(
    MatrixGridState& st,
    const guikit::UiTheme& theme,
    keel::u64 slice_key,
    bool is_complex,
    keel::u64 row,
    keel::u64 col,
    keel::Arena& arena
) {
    const guikit::ThemePalette& pal = theme.palette;
    keel::u32 lr = 0u;
    keel::u32 lc = 0u;
    const VarTileResponse* tile = lookupCellInCache(st, slice_key, row, col, lr, lc);
    if (tile == nullptr) {
        return guikit::DataGridCellView{.loaded = false};
    }

    guikit::DataGridCellView out{};
    out.loaded = true;
    out.fontStyle = guikit::FontStyle::Monospace;
    out.textColor = pal.textPrimary;

    const TableColumnMeta* tc_ptr = (st.table_mode && col < st.table_columns.size())
        ? &st.table_columns[keel::as<keel::usize>(col)]
        : nullptr;
    const keel::u8 cflags = st.table_mode ? lookupTileCellFlags(*tile, lr, lc) : 0u;
    const bool heat_ready = st.heatmap && !is_complex && st.active_stats.has_basic;

    if (tc_ptr != nullptr) {
        if (tc_ptr->is_time_col) {
            out.bgColor = pal.accent.WithAlpha(12u);
        }
        if ((cflags & kTileCellMissing) != 0u) {
            out.bgColor = theme.GetVariant(guikit::UiVariant::Warning).bg.WithAlpha(44u);
            out.textColor = pal.textMuted;
        } else if ((cflags & kTileCellDrillable) != 0u && (cflags & kTileCellEditable) == 0u) {
            out.textColor = pal.textSecondary;
        }
    } else {
        keel::f64 scalar = 0.0;
        bool is_nan = false;
        bool is_inf = false;
        const bool has_num = extractTileNumericScalar(*tile, lr, lc, scalar, is_nan, is_inf);
        if (heat_ready && has_num) {
            if (is_nan) {
                out.bgColor = theme.GetVariant(guikit::UiVariant::Warning).bg.WithAlpha(96u);
            } else if (!is_inf) {
                out.bgColor = computeSoftHeatColor(scalar, st.active_stats.min_val, st.active_stats.max_val);
            }
        } else if (is_nan) {
            out.bgColor = theme.GetVariant(guikit::UiVariant::Warning).bg.WithAlpha(64u);
        } else if (is_inf) {
            out.bgColor = theme.GetVariant(guikit::UiVariant::Info).bg.WithAlpha(64u);
        }
    }

    out.text = formatTileCell(*tile, lr, lc, st.notation, st.precision, arena);
    const bool left_align = (tc_ptr != nullptr)
        ? !tc_ptr->is_numeric
        : (tile->dtype == WireDType::String || tile->dtype == WireDType::Char ||
           tile->dtype == WireDType::Cell || tile->dtype == WireDType::Struct ||
           tile->dtype == WireDType::Object);
    out.align = left_align ? guikit::Alignment::Start : guikit::Alignment::End;
    return out;
}

guikit::DataGridOptions buildBaseDataGridOptions(
    guikit::Context& ui,
    MatrixGridState& st,
    const WorkspaceVarEntry& meta,
    keel::u64 slice_key,
    keel::u64 total_rows,
    keel::u64 total_cols,
    bool render_internal_chrome,
    bool effective_read_only
) {
    const keel::u64 corner_rows = (st.table_mode && meta.dims.size() >= 2u) ? meta.dims[0u] : total_rows;
    const keel::u64 corner_cols = (st.table_mode && meta.dims.size() >= 2u) ? meta.dims[1u] : total_cols;
    const keel::f32 gutter_w = computeEffectiveGutterWidth(
        ui.GetCanvas(), st, slice_key, total_rows, corner_rows, corner_cols
    );

    guikit::DataGridOptions opts{};
    opts.rowCount = total_rows;
    opts.colCount = total_cols;
    opts.rowHeight = kRowHeight;
    opts.colHeaderHeight = activeColHeaderHeight(st);
    opts.twoLineColHeader = st.table_mode;
    opts.minColWidth = kMinColWidth;
    opts.maxColWidth = kMaxColWidth;
    opts.minAutoFitColWidth = inspectorCharsToPx(kMinInspectorColChars, st.mono_char_px);
    opts.defaultColWidth = getBaseSliderColWidth(st);
    opts.gutterWidth = gutter_w;
    opts.cornerText = keel::format_arena(ui.GetArena(), "{}x{}", corner_rows, corner_cols);
    opts.emptyText = st.table_mode ? "Empty table" : "Empty matrix";
    opts.renderOuterBorder = render_internal_chrome;
    opts.zebraStripes = !(st.heatmap && meta.dtype != WireDType::Complex64 && st.active_stats.has_basic);
    opts.readOnly = effective_read_only;
    opts.allowHeaderContextSelection = st.table_mode;
    opts.requireFocusForKeys = false;
    opts.contentEpochHash = keel::hash_u64(keel::hash_args(
        st.cache.generation(),
        slice_key,
        keel::to_underlying(st.notation),
        st.precision,
        st.table_mode,
        st.table_columns.size()
    ));
    opts.completedDataToken = st.cache.completedCount();
    return opts;
}

void requestVisibleTiles(
    EngineSession& session,
    MatrixGridState& st,
    const InspectRoot& root,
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
            req.root = root.clone();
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
    const InspectRoot& root,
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

    if (scope != CopyScope::WholeMatrix && st.grid.HasSelection()) {
        const keel::u64 sr0 = keel::min(st.grid.AnchorRow(), st.grid.ActiveRow());
        const keel::u64 sr1 = keel::max(st.grid.AnchorRow(), st.grid.ActiveRow());
        const keel::u64 sc0 = keel::min(st.grid.AnchorCol(), st.grid.ActiveCol());
        const keel::u64 sc1 = keel::max(st.grid.AnchorCol(), st.grid.ActiveCol());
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

    VarTileRequest req;
    req.root = root.clone();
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
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    const SliceSpec& slice,
    keel::u64 page,
    keel::u64 row,
    keel::u64 col,
    keel::StringRef expr
) {
    if (root.isDataFile()) {
        return;
    }
    MutateVarRequest mreq;
    mreq.kind = MutateKind::SetCellExpr;
    mreq.root = root.clone();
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
    st.grid.CancelCellEdit();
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
    st.edit_page = page;
    st.edit_slice = st.slice.clone();
    const keel::String init_txt = formatTileCellForEdit(*tile, lr, lc);
    st.grid.BeginCellEdit(row, col, init_txt.as_ref());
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
        const keel::f64 tmp = st.grid.ScrollRow();
        st.grid.SetScrollRow(st.grid.ScrollCol());
        st.grid.SetScrollCol(tmp);
    } else {
        st.grid.SetScrollRow(0.0);
        st.grid.SetScrollCol(0.0);
    }
    st.grid.ResetColumnState(/*keepAutoFitFlag=*/true);
    clearInlineEdit(st);
}

} // namespace matrix_grid_detail

keel::f32 measureInspectorMonoCharPx(guikit::ICanvas* canvas, keel::f32 fallback) noexcept {
    return guikit::DataGrid::MeasureMonoCharPx(canvas, fallback);
}

MatrixGridView::~MatrixGridView() noexcept {
    if (m_state.alive) {
        *m_state.alive = false;
    }
}

void MatrixGridView::resetForTarget() noexcept {
    m_state.cache.invalidateAll();
    m_state.grid.Reset();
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
    m_state.edit_slice = {};
    m_state.mutation_error.clear();
    ++m_state.copy_seq;
    m_state.pending_clipboard_text.reset();
    clearTableMeta();
}

void MatrixGridView::clearTableMeta() noexcept {
    m_state.table_mode = false;
    m_state.table_is_timetable = false;
    m_state.table_has_row_names = false;
    m_state.table_total_rows = 0u;
    m_state.table_columns.clear();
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
}

bool MatrixGridView::requestExportToFile(
    EngineSession& session,
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    MatrixExportFormat fmt,
    keel::StringRef file_path,
    keel::Function<void(bool ok, keel::StringRef file_path)> on_done
) {
    if (!session.isConnected() || file_path.empty()) {
        if (on_done) {
            on_done(false, file_path);
        }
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
        if (on_done) {
            on_done(false, file_path);
        }
        return false;
    }

    VarTileRequest req;
    req.root = root.clone();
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
    const keel::StringRef stem_lbl = root.isDataFile()
        ? keel::path_stem(root.target.as_ref())
        : root.target.as_ref();
    keel::String var_copy = keel::String::from(stem_lbl.empty() ? keel::StringRef("data") : stem_lbl);
    WorkspaceVarEntry meta_copy = meta.clone();
    keel::Array<TableColumnMeta> export_cols = matrix_grid_detail::cloneTableColMeta(m_state, 0u, total_cols);

    const keel::u32 rid = session.requestTile(
        req,
        [alive, st_ptr, fmt, dest_path = keel::move(dest_path), var_copy = keel::move(var_copy),
         meta_copy = keel::move(meta_copy), export_cols = keel::move(export_cols),
         on_done = keel::move(on_done)](
            keel::u32, bool ok, VarTileResponse tile, keel::StringRef err
        ) mutable {
            if (!*alive) return;
            if (!ok) {
                st_ptr->mutation_error = keel::String::from(err);
                if (on_done) {
                    on_done(false, dest_path.as_ref());
                }
                return;
            }
            keel::String write_err;
            const bool wrote = writeMatrixExportFile(
                fmt, dest_path.as_ref(), var_copy.as_ref(), meta_copy, tile, write_err, export_cols.as_ref());
            if (wrote) {
                st_ptr->mutation_error.clear();
            } else {
                st_ptr->mutation_error = keel::move(write_err);
            }
            if (on_done) {
                on_done(wrote, dest_path.as_ref());
            }
        }
    );
    return rid != 0u;
}

void MatrixGridView::prepareFrame(
    EngineSession& session,
    const InspectRoot& root,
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
    const keel::u64 target_gen = session.inspectTargetGeneration(root);
    if (st.synced_generation != target_gen) {
        st.synced_generation = target_gen;
        st.cache.invalidateAll();
        ++st.stats_req_seq;
        st.stats_fetched_key = State::kInvalidSliceKey;
        st.stats_pending_key = State::kInvalidSliceKey;
        st.stats_fetched_page = State::kInvalidPage;
        st.stats_fetched_scope = VarStatsScope::None;
        st.stats_pending_scope = VarStatsScope::None;
        st.active_stats = {};
    }

    st.grid.ClampSelection(total_rows, total_cols);

    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    const bool is_complex = (meta.dtype == WireDType::Complex64);
    const bool show_numeric_toolbar = !is_drillable && !st.table_mode && matrix_grid_detail::isNumericToolbarType(meta.dtype);
    st.current_is_cell_width_bucket = !show_numeric_toolbar;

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
            sreq.root = root.clone();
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

void MatrixGridView::resetColumnWidths() noexcept {
    m_state.grid.ResetColumnWidths();
}

void MatrixGridView::autoFitVisibleColumns(guikit::Context& ui, const WorkspaceVarEntry& meta) {
    using namespace matrix_grid_detail;
    m_state.slice = normalize_slice_spec(m_state.slice, meta.dims.as_ref(), m_state.current_page);
    syncPageFromSlice(m_state, meta);
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    resolveSliceShape(m_state, meta, total_rows, total_cols, total_slices);
    if (total_rows == 0u || total_cols == 0u) {
        m_state.grid.SetAutoFitColumns(true);
        return;
    }
    refreshMonoCharWidth(ui.GetCanvas(), m_state);
    const keel::u64 slice_key = hash_slice_spec(m_state.slice);
    guikit::DataGridOptions opts = buildBaseDataGridOptions(
        ui, m_state, meta, slice_key, total_rows, total_cols, true, false
    );
    auto measurer = [this, slice_key](
        keel::u64 col,
        keel::u64 first_row,
        keel::u64 scan_end_row,
        guikit::ICanvas* canvas,
        keel::Arena& scratch,
        keel::f32& out_px
    ) -> bool {
        return measureMatrixColumnFitPx(canvas, m_state, slice_key, col, first_row, scan_end_row, scratch, out_px);
    };
    opts.measureColumnContent = measurer;
    m_state.grid.AutoFitVisibleColumns(ui, opts);
}

void MatrixGridView::toggleAutoFitColumns(guikit::Context& ui, const WorkspaceVarEntry& meta) {
    if (m_state.grid.AutoFitColumns()) {
        resetColumnWidths();
        ui.RequestRepaint(2);
    } else {
        autoFitVisibleColumns(ui, meta);
    }
}

void MatrixGridView::autoFitSingleColumn(guikit::Context& ui, const WorkspaceVarEntry& meta, keel::u64 col) {
    using namespace matrix_grid_detail;
    m_state.slice = normalize_slice_spec(m_state.slice, meta.dims.as_ref(), m_state.current_page);
    syncPageFromSlice(m_state, meta);
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    resolveSliceShape(m_state, meta, total_rows, total_cols, total_slices);
    if (total_rows == 0u || col >= total_cols) {
        return;
    }
    refreshMonoCharWidth(ui.GetCanvas(), m_state);
    const keel::u64 slice_key = hash_slice_spec(m_state.slice);
    guikit::DataGridOptions opts = buildBaseDataGridOptions(
        ui, m_state, meta, slice_key, total_rows, total_cols, true, false
    );
    auto measurer = [this, slice_key](
        keel::u64 c,
        keel::u64 first_row,
        keel::u64 scan_end_row,
        guikit::ICanvas* canvas,
        keel::Arena& scratch,
        keel::f32& out_px
    ) -> bool {
        return measureMatrixColumnFitPx(canvas, m_state, slice_key, c, first_row, scan_end_row, scratch, out_px);
    };
    opts.measureColumnContent = measurer;
    m_state.grid.AutoFitSingleColumn(ui, opts, col);
}

} // namespace numkit::ide
