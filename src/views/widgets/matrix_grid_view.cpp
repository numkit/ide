#include "matrix_grid_internal.hpp"

#include <guikit/display/canvas_widget.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/layout/split_view.hpp>
#include <guikit/overlays/popover.hpp>
#include <guikit/style/metrics.hpp>
#include <keel/arena.h>
#include <keel/format.h>
#include <keel/math.h>

namespace numkit::ide {

namespace {

using namespace matrix_grid_detail;

[[nodiscard]] keel::f32 computeInlineEditorWidth(
    guikit::Context& ui,
    keel::f32 cell_w,
    keel::StringRef text
) noexcept {
    const keel::f32 min_w = keel::max(cell_w, kMinColWidth);
    const keel::f32 max_w = keel::max(min_w, 340.0f);
    const guikit::InputFieldOptions measure_opts{
        .size = guikit::UiSize::Xs,
        .width = guikit::SizeMode::Fit,
        .minWidth = min_w,
        .maxWidth = max_w
    };
    return guikit::detail::InputField::Measure(
        text,
        measure_opts,
        guikit::UiSize::Xs,
        ui.GetCanvas(),
        ui.GetTheme()
    ).x;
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
        const WireDType edit_dtype = (st.table_mode && st.edit_col < st.table_columns.size())
            ? st.table_columns[keel::as<keel::usize>(st.edit_col)].dtype
            : meta.dtype;
        const keel::String rhs = formatCellInputToRhs(st.edit_buf.as_ref(), edit_dtype);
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

} // namespace

void MatrixGridView::render(
    guikit::Context& ui,
    EngineSession& session,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    DrillCallback on_drill,
    bool can_escape_back,
    bool read_only,
    bool render_internal_chrome,
    TableDrillCallbacks table_drill,
    keel::StringRef window_metrics_text
) {
    using namespace matrix_grid_detail;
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
    const bool show_numeric_toolbar = !is_drillable && !st.table_mode && isNumericToolbarType(meta.dtype);

    if (auto col_root = guikit::Column(ui, {
        .gap = render_internal_chrome ? 4.0f : 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        // ── 1 & 2. Optional Internal Toolbar + StatsBar (when hosted standalone outside WorkspaceView) ─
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

        // â”€â”€ 3. Main Body (Grid Canvas or SplitView[Grid | InlinePlot Stub]) â”€
        const keel::u64 page_val = st.current_page;
        const keel::u64 slice_key = hash_slice_spec(st.slice);
        const keel::f32 col_hdr_h = activeColHeaderHeight(st);
        const keel::u64 corner_rows = (st.table_mode && meta.dims.size() >= 2u) ? meta.dims[0u] : total_rows;
        const keel::u64 corner_cols = (st.table_mode && meta.dims.size() >= 2u) ? meta.dims[1u] : total_cols;
        const keel::f32 gutter_w = computeEffectiveGutterWidth(
            ui.GetCanvas(), st, slice_key, total_rows, corner_rows, corner_cols
        );
        const guikit::UiTheme& theme_pre = ui.GetTheme();
        const guikit::ScrollbarMetrics sb_metrics = theme_pre.GetScrollbar(guikit::UiSize::Sm);
        const guikit::ScrollbarStyleTokens sb_style = theme_pre.scrollbarStyle;
        const keel::f32 sb_reserve = sb_metrics.trackWidth + sb_metrics.margin * 2.0f + 2.0f;

        // Sync reactive auto-fit widths before requesting visible tiles or drawing so newly revealed columns fetch & render immediately.
        if (st.auto_fit_columns) {
            syncAutoFitColumns(ui.GetCanvas(), theme_pre, st, meta, /*force_now=*/false);
        }

        // Pre-request visible tiles using previous frame grid bounds so tiles arrive ASAP.
        if (st.last_grid_bounds.w > gutter_w + 4.0f && st.last_grid_bounds.h > col_hdr_h + 4.0f) {
            const keel::f32 data_w = keel::max(1.0f, st.last_grid_bounds.w - gutter_w - sb_reserve);
            const keel::f32 data_h = keel::max(1.0f, st.last_grid_bounds.h - col_hdr_h - sb_reserve);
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
                    .contentHash = keel::hash_u64(keel::hash_args(
                        st.cache.generation(),
                        st.cache.completedCount(),
                        slice_key,
                        keel::to_underlying(st.notation),
                        st.precision,
                        st.auto_fit_columns,
                        theme_pre.palette.inputBackground,
                        theme_pre.palette.accent
                    )),
                    .alwaysDirty = true,
                    .width = guikit::SizeMode::Stretch,
                    .height = guikit::SizeMode::Stretch
                },
                [st_ptr, slice_key, total_rows, total_cols, corner_rows, corner_cols, col_hdr_h, gutter_w, is_complex, render_internal_chrome](
                    guikit::ICanvas& canvas,
                    guikit::Rect bounds,
                    const guikit::Response& state,
                    const guikit::UiTheme& theme
                ) {
                    keel::unused(state);
                    refreshMonoCharWidth(&canvas, *st_ptr);
                    const guikit::ThemePalette& pal = theme.palette;
                    if (render_internal_chrome) {
                        const keel::f32 corner_r = theme.GetRadius(guikit::UiSize::Sm);
                        canvas.DrawRoundRect(bounds, corner_r, pal.inputBackground, pal.borderSubtle, 1.0f);
                    } else {
                        canvas.DrawRect(bounds, pal.inputBackground);
                    }

                    if (total_rows == 0u || total_cols == 0u) {
                        canvas.DrawTextBox(
                            st_ptr->table_mode ? "(empty table)" : "(empty matrix)",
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
                    const keel::f64 est_vis_rows = keel::max(1.0, keel::as<keel::f64>((bounds.h - col_hdr_h) / kRowHeight));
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
                        bounds.y + col_hdr_h,
                        keel::max(1.0f, bounds.w - gutter_w - (need_v ? sb_thick : 0.0f)),
                        keel::max(1.0f, bounds.h - col_hdr_h - (need_h ? sb_thick : 0.0f))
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
                    const guikit::Color base_surf = pal.inputBackground.WithAlpha(255u);
                    const guikit::Color stripe_bg = base_surf.IsDarkSurface()
                        ? ((base_surf.RelativeLuminance() < 0.008f) ? base_surf.Lighten(0.03f) : base_surf.Lighten(0.02f))
                        : base_surf.Darken(0.024f);
                    const guikit::Color header_bg = pal.surfaceElevated;
                    const guikit::Color sel_fill = pal.accent.WithAlpha(44u);
                    const guikit::Color active_cell_bg = pal.accent.WithAlpha(24u);

                    // â”€â”€ Cells & Soft Value Heatmap â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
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

                            const TableColumnMeta* tc_ptr = (st_ptr->table_mode && c < st_ptr->table_columns.size())
                                ? &st_ptr->table_columns[keel::as<keel::usize>(c)]
                                : nullptr;
                            const keel::u8 cflags = (tile && st_ptr->table_mode) ? lookupTileCellFlags(*tile, lr, lc) : 0u;
                            guikit::Color text_col = pal.textPrimary;
                            if (tc_ptr != nullptr) {
                                if (tc_ptr->is_time_col) {
                                    canvas.DrawRect(cell_rect, pal.accent.WithAlpha(12u));
                                }
                                if ((cflags & kTileCellMissing) != 0u) {
                                    canvas.DrawRect(cell_rect, theme.GetVariant(guikit::UiVariant::Warning).bg.WithAlpha(44u));
                                    text_col = pal.textMuted;
                                } else if ((cflags & kTileCellDrillable) != 0u && (cflags & kTileCellEditable) == 0u) {
                                    text_col = pal.textSecondary;
                                }
                            } else if (tile) {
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
                                    const keel::f32 ax = (tc_ptr != nullptr)
                                        ? (tc_ptr->is_numeric ? 1.0f : 0.0f)
                                        : ((tile->dtype == WireDType::String || tile->dtype == WireDType::Char ||
                                            tile->dtype == WireDType::Cell || tile->dtype == WireDType::Struct ||
                                            tile->dtype == WireDType::Object)
                                            ? 0.0f
                                            : 1.0f);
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

                            const guikit::Color vline_col = (tc_ptr != nullptr && tc_ptr->is_time_col)
                                ? pal.accent.WithAlpha(88u)
                                : grid_line;
                            canvas.DrawLine({cell_rect.Right(), cell_rect.y}, {cell_rect.Right(), cell_rect.Bottom()}, vline_col, 1.0f);
                            x += cw;
                        }

                        canvas.DrawLine({body_rect.x, y + kRowHeight}, {body_rect.Right(), y + kRowHeight}, grid_line, 1.0f);
                        y += kRowHeight;
                    }
                    canvas.PopClip();

                    // â”€â”€ Sticky Column Headers â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
                    const guikit::Rect col_hdr_rect{body_rect.x, bounds.y, body_rect.w, col_hdr_h};
                    canvas.DrawRect(col_hdr_rect, header_bg);
                    canvas.PushClip(col_hdr_rect);
                    {
                        keel::f32 x = body_rect.x + col_sub_off;
                        for (keel::u64 c = first_col; c <= last_col && c < total_cols; ++c) {
                            const keel::f32 cw = getColWidth(*st_ptr, c);
                            const guikit::Rect hdr_cell{x, bounds.y, cw, col_hdr_h};
                            const bool col_sel = st_ptr->has_selection && c >= sel_c0 && c <= sel_c1;
                            const TableColumnMeta* tc_ptr = (st_ptr->table_mode && c < st_ptr->table_columns.size())
                                ? &st_ptr->table_columns[keel::as<keel::usize>(c)]
                                : nullptr;
                            if (col_sel) {
                                canvas.DrawRect(hdr_cell, pal.accent.WithAlpha(34u));
                            } else if (tc_ptr != nullptr && tc_ptr->is_time_col) {
                                canvas.DrawRect(hdr_cell, pal.accent.WithAlpha(22u));
                            }
                            draw_arena.reset();
                            if (tc_ptr != nullptr) {
                                const guikit::Rect title_box{
                                    hdr_cell.x + 6.0f,
                                    hdr_cell.y + 2.0f,
                                    keel::max(2.0f, hdr_cell.w - 12.0f),
                                    18.0f
                                };
                                const guikit::Rect sub_box{
                                    hdr_cell.x + 6.0f,
                                    hdr_cell.y + 20.0f,
                                    keel::max(2.0f, hdr_cell.w - 12.0f),
                                    15.0f
                                };
                                canvas.DrawTextBox(
                                    tc_ptr->name.as_ref(),
                                    title_box,
                                    11.5f,
                                    (col_sel || tc_ptr->is_time_col) ? pal.accent : pal.textPrimary,
                                    0.0f,
                                    0.5f,
                                    guikit::FontStyle::Bold
                                );
                                canvas.DrawTextBox(
                                    formatTableColSubtitle(*tc_ptr, draw_arena),
                                    sub_box,
                                    10.0f,
                                    pal.textMuted,
                                    0.0f,
                                    0.5f,
                                    guikit::FontStyle::Regular
                                );
                            } else {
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
                            }
                            const guikit::Color sep_col = (tc_ptr != nullptr && tc_ptr->is_time_col)
                                ? pal.accent.WithAlpha(96u)
                                : pal.borderSubtle;
                            canvas.DrawLine({hdr_cell.Right(), bounds.y}, {hdr_cell.Right(), col_hdr_rect.Bottom()}, sep_col, 1.0f);
                            x += cw;
                        }
                    }
                    canvas.PopClip();
                    canvas.DrawLine({bounds.x, col_hdr_rect.Bottom()}, {body_rect.Right(), col_hdr_rect.Bottom()}, pal.border, 1.0f);

                    // â”€â”€ Sticky Row Headers â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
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
                            keel::StringRef label;
                            bool use_row_name = false;
                            if (st_ptr->table_mode && st_ptr->table_has_row_names) {
                                keel::u32 lr = 0u;
                                keel::u32 lc = 0u;
                                const VarTileResponse* rtile = lookupCellInCache(*st_ptr, slice_key, r, first_col, lr, lc);
                                if (rtile != nullptr && lr < rtile->row_labels.size()) {
                                    label = rtile->row_labels[lr].as_ref();
                                    use_row_name = true;
                                }
                            }
                            if (!use_row_name) {
                                label = keel::format_arena(draw_arena, "{}", r + 1u);
                            }
                            canvas.DrawTextBox(
                                label,
                                use_row_name
                                    ? guikit::Rect{hdr_cell.x + 6.0f, hdr_cell.y, keel::max(2.0f, hdr_cell.w - 12.0f), hdr_cell.h}
                                    : guikit::Rect{hdr_cell.x, hdr_cell.y, hdr_cell.w - 6.0f, hdr_cell.h},
                                11.5f,
                                row_sel ? pal.accent : pal.textMuted,
                                use_row_name ? 0.0f : 1.0f,
                                0.5f,
                                row_sel ? guikit::FontStyle::Bold : (use_row_name ? guikit::FontStyle::Regular : guikit::FontStyle::Monospace)
                            );
                            canvas.DrawLine({bounds.x, ry + kRowHeight}, {row_hdr_rect.Right(), ry + kRowHeight}, grid_line, 1.0f);
                            ry += kRowHeight;
                        }
                    }
                    canvas.PopClip();
                    canvas.DrawLine({row_hdr_rect.Right(), bounds.y}, {row_hdr_rect.Right(), body_rect.Bottom()}, pal.border, 1.0f);

                    // â”€â”€ Top-Left Corner with 2D Slice Shape (`24x24`) â”€â”€â”€â”€â”€â”€â”€
                    const guikit::Rect corner_box{bounds.x, bounds.y, gutter_w, col_hdr_h};
                    canvas.DrawRect(corner_box, header_bg);
                    draw_arena.reset();
                    const keel::StringRef corner_txt = keel::format_arena(draw_arena, "{}x{}", corner_rows, corner_cols);
                    canvas.DrawTextBox(
                        corner_txt,
                        corner_box,
                        10.5f,
                        pal.textMuted,
                        0.5f,
                        0.5f,
                        guikit::FontStyle::Monospace
                    );
                    canvas.DrawLine({bounds.x, bounds.y + col_hdr_h}, {bounds.x + gutter_w, bounds.y + col_hdr_h}, pal.border, 1.0f);
                    canvas.DrawLine({bounds.x + gutter_w, bounds.y}, {bounds.x + gutter_w, bounds.y + col_hdr_h}, pal.border, 1.0f);

                    // â”€â”€ Scrollbars â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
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

        // â”€â”€ 4. Grid Pointer, Scrollbar, Wheel & Keyboard Interaction â”€â”€â”€â”€â”€â”€â”€â”€â”€
        const guikit::Rect b = grid_res.rect;
        st.last_grid_bounds = b;
        st.last_grid_id = grid_res.id;

        if (b.w > gutter_w + 4.0f && b.h > col_hdr_h + 4.0f && total_rows > 0u && total_cols > 0u) {
            const keel::f64 est_vis_rows = keel::max(1.0, keel::as<keel::f64>((b.h - col_hdr_h) / kRowHeight));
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
                b.y + col_hdr_h,
                keel::max(1.0f, b.w - gutter_w - (need_v ? sb_reserve : 0.0f)),
                keel::max(1.0f, b.h - col_hdr_h - (need_h ? sb_reserve : 0.0f))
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
                if (ui.IsMouseDoubleClicked()) {
                    st.resizing_col = false;
                } else if (ui.IsMouseDown()) {
                    const keel::f32 delta_x = mouse.x - st.resize_start_mouse_x;
                    if (keel::abs(delta_x) > 0.5f || st.col_widths.get(st.resize_col_idx) != nullptr) {
                        const keel::f32 new_w = keel::clamp(
                            st.resize_start_width + delta_x,
                            kMinColWidth,
                            kMaxColWidth
                        );
                        st.col_widths.put(st.resize_col_idx, new_w);
                    }
                    ui.SetCursor(guikit::CursorType::ResizeEW);
                    ui.RequestRepaint(1);
                } else {
                    st.resizing_col = false;
                }
            }

            const guikit::Rect col_hdr_rect{body_rect.x, b.y, body_rect.w, col_hdr_h};
            const guikit::Rect row_hdr_rect{b.x, body_rect.y, gutter_w, body_rect.h};
            const guikit::Rect corner_rect{b.x, b.y, gutter_w, col_hdr_h};

            auto activateTableCell = [&](keel::u64 r, keel::u64 c) {
                keel::u32 lr = 0u;
                keel::u32 lc = 0u;
                const VarTileResponse* tile = lookupCellInCache(st, slice_key, r, c, lr, lc);
                const keel::u8 cflags = tile ? lookupTileCellFlags(*tile, lr, lc) : 0u;
                if (!effective_read_only && (cflags & kTileCellEditable) != 0u) {
                    beginInlineEdit(st, slice_key, page_val, r, c);
                    ui.RequestRepaint(2);
                } else if ((cflags & kTileCellDrillable) != 0u && c < st.table_columns.size()) {
                    const TableColumnMeta& tc = st.table_columns[keel::as<keel::usize>(c)];
                    if (tc.is_cell && table_drill.on_drill_cell) {
                        table_drill.on_drill_cell(r, keel::as<keel::usize>(c));
                    } else if (table_drill.on_drill_column) {
                        table_drill.on_drill_column(keel::as<keel::usize>(c));
                    }
                }
            };

            if (!st.vscroll.dragging && !st.hscroll.dragging && !st.resizing_col && !st.editing_cell && mouse_in_widget) {
                if (col_hdr_rect.Contains(mouse)) {
                    keel::u64 hit_c = 0u;
                    keel::f32 cl = 0.0f;
                    keel::f32 cr = 0.0f;
                    if (findColAtX(st, mouse.x - body_rect.x, first_col, total_cols, col_sub_off, hit_c, cl, cr)) {
                        const keel::f32 abs_left = body_rect.x + cl;
                        const keel::f32 abs_right = body_rect.x + cr;
                        const bool near_right = keel::abs(mouse.x - abs_right) <= 4.0f;
                        const bool near_left = (hit_c > first_col) && (abs_left >= body_rect.x) &&
                                               (keel::abs(mouse.x - abs_left) <= 4.0f);
                        if (near_right || near_left) {
                            const keel::u64 border_col = near_right ? hit_c : (hit_c - 1u);
                            ui.SetCursor(guikit::CursorType::ResizeEW);
                            if (ui.IsMouseDoubleClicked()) {
                                autoFitSingleColumn(ui, meta, border_col);
                                ui.ConsumeMouseClick();
                            } else if (ui.IsMouseClicked()) {
                                st.resizing_col = true;
                                st.resize_col_idx = border_col;
                                st.resize_start_mouse_x = mouse.x;
                                st.resize_start_width = getColWidth(st, border_col);
                                ui.ConsumeMouseClick();
                            }
                        } else if (st.table_mode && ui.IsMouseDoubleClicked() && table_drill.on_drill_column) {
                            ui.ConsumeMouseClick();
                            table_drill.on_drill_column(keel::as<keel::usize>(hit_c));
                        } else if (ui.IsMouseClicked()) {
                            st.has_selection = true;
                            st.sel_anchor_row = 0u;
                            st.sel_anchor_col = hit_c;
                            st.sel_active_row = total_rows - 1u;
                            st.sel_active_col = hit_c;
                            ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                        } else if (st.table_mode && ui.IsRightMouseClicked()) {
                            st.context_header_col = hit_c;
                            st.has_selection = true;
                            st.sel_anchor_row = 0u;
                            st.sel_anchor_col = hit_c;
                            st.sel_active_row = total_rows - 1u;
                            st.sel_active_col = hit_c;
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
                            if (st.table_mode) {
                                ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                                activateTableCell(hit_r, hit_c);
                            } else if (is_drillable && on_drill) {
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
                            st.context_header_col.reset();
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
                    if (st.table_mode && st.has_selection) {
                        activateTableCell(cur_r, cur_c);
                    } else if (is_drillable && on_drill && st.has_selection) {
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

        // â”€â”€ 5. Inline Cell Editor Overlay (Popover pinned directly over cell) â”€â”€
        renderInlineCellEditor(
            ui, session, st, root_name, path, meta,
            total_rows, total_cols, gutter_w, sb_reserve,
            effective_read_only, grid_res.id
        );

        // Right-click context menu on grid
        renderGridContextMenu(
            ui, session, *this, st, grid_res, root_name, path, meta,
            slice_key, page_val, total_rows, total_cols,
            is_drillable, effective_read_only, on_drill, table_drill
        );

        // â”€â”€ 6. Bottom Status Bar (active cell exact value / selection | shape Â· bytes Â· mode Â· ?) â”€
        renderGridStatusBar(
            ui, session, st, meta,
            slice_key, total_rows, total_cols,
            show_numeric_toolbar, is_drillable, effective_read_only, can_escape_back,
            window_metrics_text
        );
    }
}

} // namespace numkit::ide
