#include "matrix_grid_internal.hpp"

#include <guikit/actions/button.hpp>
#include <guikit/actions/menu_button.hpp>
#include <guikit/actions/segmented.hpp>
#include <guikit/actions/split_button.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/controls/slider.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/select.hpp>
#include <guikit/fields/spin_box.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/style/state_color.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/status_bar.hpp>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/math.h>

namespace numkit::ide {

namespace matrix_grid_detail {

void renderGridContextMenu(
    guikit::Context& ui,
    EngineSession& session,
    MatrixGridView& view,
    MatrixGridState& st,
    const guikit::Response& grid_res,
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    keel::u64 slice_key,
    keel::u64 page_val,
    keel::u64 total_rows,
    keel::u64 total_cols,
    bool is_drillable,
    bool effective_read_only,
    const MatrixGridView::DrillCallback& on_drill,
    const MatrixGridView::TableDrillCallbacks& table_drill
) {
    if (auto menu = guikit::ContextMenuOnRightClick(ui, grid_res, {.size = guikit::UiSize::Sm})) {
        if (st.table_mode) {
            const keel::Optional<keel::u64> ctx_col = st.grid.ContextHeaderCol();
            if (ctx_col.has_value() && *ctx_col < st.table_columns.size()) {
                const keel::usize col_idx = keel::as<keel::usize>(*ctx_col);
                const TableColumnMeta& tc = st.table_columns[col_idx];
                if (table_drill.on_drill_column) {
                    if (menu.Item(ui.Format("Inspect Column '{}'", tc.name), {.icon = guikit::Icon::ArrowRight()})) {
                        table_drill.on_drill_column(col_idx);
                    }
                }
                if (menu.Item("Copy Column", {
                    .icon = guikit::Icon::Copy(),
                    .disabled = (total_rows == 0u)
                })) {
                    st.grid.SetSelection(
                        0u,
                        col_idx,
                        (total_rows > 0u) ? (total_rows - 1u) : 0u,
                        col_idx
                    );
                    copyMatrixOrSelection(
                        ui, session, st, root, path, meta.dtype, st.slice, slice_key, page_val, total_rows, total_cols,
                        st.copy_settings, CopyScope::Selection
                    );
                }
            } else if (st.grid.HasSelection() && st.grid.ActiveCol() < st.table_columns.size()) {
                const keel::u64 active_row = st.grid.ActiveRow();
                const keel::u64 active_col = st.grid.ActiveCol();
                const keel::usize col_idx = keel::as<keel::usize>(active_col);
                const TableColumnMeta& tc = st.table_columns[col_idx];
                keel::u32 lr = 0u;
                keel::u32 lc = 0u;
                const VarTileResponse* tile = lookupCellInCache(
                    st, slice_key, active_row, active_col, lr, lc
                );
                const keel::u8 cflags = tile ? lookupTileCellFlags(*tile, lr, lc) : 0u;
                const bool can_edit_cell = !effective_read_only && (cflags & kTileCellEditable) != 0u;
                if (can_edit_cell) {
                    if (menu.Item("Edit Cell", {.shortcut = "Enter / F2", .icon = guikit::Icon::Edit()})) {
                        beginInlineEdit(st, slice_key, page_val, active_row, active_col);
                    }
                }
                if (tc.is_cell && table_drill.on_drill_cell) {
                    if (menu.Item(
                        ui.Format("Drill Into Cell '{}{{{}}}'", tc.name, active_row + 1u),
                        {.icon = guikit::Icon::ArrowRight()}
                    )) {
                        table_drill.on_drill_cell(active_row, col_idx);
                    }
                }
                if (table_drill.on_drill_column) {
                    if (menu.Item(ui.Format("Inspect Column '{}'", tc.name), {.icon = guikit::Icon::ArrowRight()})) {
                        table_drill.on_drill_column(col_idx);
                    }
                }
                menu.Separator();
                if (menu.Item("Copy Selection", {
                    .action = guikit::KeyAction::Copy,
                    .icon = guikit::Icon::Copy(),
                    .disabled = !st.grid.HasSelection()
                })) {
                    copyMatrixOrSelection(
                        ui, session, st, root, path, meta.dtype, st.slice, slice_key, page_val, total_rows, total_cols,
                        st.copy_settings, CopyScope::Selection
                    );
                }
                if (menu.Item("Copy All", {.icon = guikit::Icon::Copy(), .disabled = (total_rows == 0u || total_cols == 0u)})) {
                    copyMatrixOrSelection(
                        ui, session, st, root, path, meta.dtype, st.slice, slice_key, page_val, total_rows, total_cols,
                        st.copy_settings, CopyScope::WholeMatrix
                    );
                }
            }
            menu.Separator();
            if (menu.Item("Auto-Fit Columns", {
                .checked = st.grid.AutoFitColumns(),
                .hasCheck = true,
                .disabled = (total_rows == 0u || total_cols == 0u)
            })) {
                view.toggleAutoFitColumns(ui, meta);
            }
            if (menu.Item("Reset Column Widths")) {
                view.resetColumnWidths();
                ui.RequestRepaint(2);
            }
            return;
        }

        if (is_drillable && on_drill && st.grid.HasSelection()) {
            if (menu.Item("Drill Into Element", {.icon = guikit::Icon::ArrowRight()})) {
                on_drill(computeLinearCellIndex(
                    st.slice, meta.dims.as_ref(), st.grid.ActiveRow(), st.grid.ActiveCol(), total_rows
                ));
            }
        } else if (!effective_read_only) {
            if (menu.Item("Edit Cell", {.shortcut = "Enter / F2", .icon = guikit::Icon::Edit(), .disabled = !st.grid.HasSelection()})) {
                beginInlineEdit(st, slice_key, page_val, st.grid.ActiveRow(), st.grid.ActiveCol());
            }
        }
        if (menu.Item("Copy Selection", {
            .action = guikit::KeyAction::Copy,
            .icon = guikit::Icon::Copy(),
            .disabled = !st.grid.HasSelection()
        })) {
            copyMatrixOrSelection(
                ui, session, st, root, path, meta.dtype, st.slice, slice_key, page_val, total_rows, total_cols,
                st.copy_settings, CopyScope::Selection
            );
        }
        if (menu.Item("Copy All", {.icon = guikit::Icon::Copy(), .disabled = (total_rows == 0u || total_cols == 0u)})) {
            copyMatrixOrSelection(
                ui, session, st, root, path, meta.dtype, st.slice, slice_key, page_val, total_rows, total_cols,
                st.copy_settings, CopyScope::WholeMatrix
            );
        }
        menu.Separator();
        if (menu.Item("Auto-Fit Columns", {
            .checked = st.grid.AutoFitColumns(),
            .hasCheck = true,
            .disabled = (total_rows == 0u || total_cols == 0u)
        })) {
            view.toggleAutoFitColumns(ui, meta);
        }
        if (menu.Item("Reset Column Widths")) {
            view.resetColumnWidths();
            ui.RequestRepaint(2);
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
    bool can_escape_back,
    keel::StringRef window_metrics_text
) {
    if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
        keel::Arena& arena = ui.GetArena();

        // Left: active cell exact value OR multi-cell selection summary
        if (st.grid.HasSelection() && total_rows > 0u && total_cols > 0u) {
            const keel::u64 anchor_r = st.grid.AnchorRow();
            const keel::u64 anchor_c = st.grid.AnchorCol();
            const keel::u64 active_r = st.grid.ActiveRow();
            const keel::u64 active_c = st.grid.ActiveCol();
            const keel::u64 r0 = keel::min(anchor_r, active_r);
            const keel::u64 r1 = keel::max(anchor_r, active_r);
            const keel::u64 c0 = keel::min(anchor_c, active_c);
            const keel::u64 c1 = keel::max(anchor_c, active_c);
            const keel::u64 sr = r1 - r0 + 1u;
            const keel::u64 sc = c1 - c0 + 1u;

            if (sr > 1u || sc > 1u) {
                const keel::String p0 = st.table_mode && c0 < st.table_columns.size()
                    ? keel::format("{}({})", st.table_columns[keel::as<keel::usize>(c0)].name, r0 + 1u)
                    : formatSliceCoord(st.slice, meta.dims.as_ref(), r0, c0);
                const keel::String p1 = st.table_mode && c1 < st.table_columns.size()
                    ? keel::format("{}({})", st.table_columns[keel::as<keel::usize>(c1)].name, r1 + 1u)
                    : formatSliceCoord(st.slice, meta.dims.as_ref(), r1, c1);
                sb.Segment({.text = ui.Format("{}..{}", p0, p1), .priority = 10});
                sb.Separator();
                sb.Segment({.text = ui.Format("Sel {}x{}", sr, sc), .priority = 8});
            } else {
                keel::u32 lr = 0u;
                keel::u32 lc = 0u;
                const VarTileResponse* tile = lookupCellInCache(
                    st, slice_key, active_r, active_c, lr, lc
                );
                keel::String cell_info;
                if (st.table_mode && active_c < st.table_columns.size()) {
                    const TableColumnMeta& tc = st.table_columns[keel::as<keel::usize>(active_c)];
                    if (st.table_has_row_names && tile != nullptr && lr < tile->row_labels.size()) {
                        cell_info = keel::format("{}('{}')", tc.name, tile->row_labels[lr]);
                    } else if (tc.is_cell) {
                        cell_info = keel::format("{}{{{}}}", tc.name, active_r + 1u);
                    } else {
                        cell_info = keel::format("{}({})", tc.name, active_r + 1u);
                    }
                } else {
                    cell_info = formatSliceCoord(
                        st.slice, meta.dims.as_ref(), active_r, active_c
                    );
                }

                if (tile != nullptr) {
                    const keel::String exact_val = formatTileCellForEdit(*tile, lr, lc);
                    if (!exact_val.empty()) {
                        cell_info.append(" = ");
                        if (exact_val.size() > 48u) {
                            const keel::usize cut = keel::utf8_clamp_boundary(exact_val.as_ref(), 45u);
                            cell_info.append(exact_val.as_ref().substr(0u, cut));
                            cell_info.append("...");
                        } else {
                            cell_info.append(exact_val);
                        }
                    }
                }
                sb.Segment({.text = cell_info.as_ref(), .priority = 10});
            }
        } else {
            sb.Segment({.text = "(empty)", .priority = 10});
        }

        if (!st.mutation_error.empty()) {
            sb.Separator();
            sb.Segment({
                .text = st.mutation_error.as_ref(),
                .color = guikit::StateColor{ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Danger)},
                .priority = 9
            });
        }

        if (show_numeric_toolbar && st.active_stats.has_nan) {
            sb.Separator();
            sb.Segment({
                .text = "NaN",
                .color = guikit::StateColor{ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Warning)},
                .priority = 7
            });
        }

        sb.Separator();
        sb.Segment({
            .text = ui.Format("{} {}", formatDims(meta.dims, arena), meta.class_name),
            .priority = 5
        });
        sb.Separator();
        sb.Segment({
            .text = formatBytes(meta.bytes, arena),
            .priority = 4
        });
        sb.Separator();
        if (!session.isConnected()) {
            sb.Segment({
                .text = "Disconnected",
                .dotColor = ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Danger),
                .priority = 6
            });
        } else {
            sb.Segment({
                .text = effective_read_only ? "read-only" : "read/write",
                .priority = 6
            });
        }

        const keel::StringRef copy_sc = ui.ActionShortcut(guikit::KeyAction::Copy);
        const keel::StringRef copy_key = copy_sc.empty() ? keel::StringRef("Ctrl+C") : copy_sc;
        const keel::StringRef shortcut_tip = st.table_mode
            ? (can_escape_back
                ? ui.Format("Arrows: navigate | Enter / F2: edit | Double-click header: inspect column | {}: copy | Esc: back", copy_key)
                : ui.Format("Arrows: navigate | Enter / F2: edit | Double-click header: inspect column | {}: copy | Esc: close", copy_key))
            : (is_drillable
                ? (can_escape_back
                    ? ui.Format("Arrows: navigate | Enter / Double-click: drill in | {}: copy | Esc: back", copy_key)
                    : ui.Format("Arrows: navigate | Enter / Double-click: drill in | {}: copy | Esc: close", copy_key))
                : (can_escape_back
                    ? ui.Format("Arrows: navigate | Enter / F2 / Double-click: edit | {}: copy | Esc: back", copy_key)
                    : ui.Format("Arrows: navigate | Enter / F2 / Double-click: edit | {}: copy | Esc: close", copy_key)));
        sb.Separator();
        sb.Segment({
            .icon = guikit::Icon::Info(),
            .tooltip = shortcut_tip,
            .priority = 1
        });

        sb.Spacer();

        if (!window_metrics_text.empty()) {
            sb.Segment({.text = window_metrics_text, .priority = -1});
        }
    }
}

void renderInlinePlotStub(
    guikit::Context& ui,
    const InspectRoot& root,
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
            const keel::String target_title = formatInspectDisplayTitle(root, path);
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
    const InspectRoot& root,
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

    const keel::StringRef base_stem = root.isDataFile()
        ? keel::path_stem(root.target.as_ref())
        : root.target.as_ref();
    const keel::String def_name = keel::format(
        "{}.{}",
        base_stem.empty() ? keel::StringRef("data") : base_stem,
        ext
    );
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
    opts.suggestHostDownload = true;

    InspectRoot root_copy = root.clone();
    keel::Array<InspectStep> path_copy;
    path_copy.reserve(path.size());
    for (keel::usize i = 0u; i < path.size(); ++i) {
        path_copy.push_back(path[i].clone());
    }
    WorkspaceVarEntry meta_copy = meta.clone();
    MatrixGridView* view_ptr = &view;
    EngineSession* sess_ptr = &session;
    guikit::Context* ui_ptr = &ui;

    guikit::ShowFileDialogAsync(
        ui,
        opts,
        [view_ptr, sess_ptr, ui_ptr, fmt, root_copy = keel::move(root_copy),
         path_copy = keel::move(path_copy), meta_copy = keel::move(meta_copy)](guikit::FileDialogResult sel) mutable {
            if (!sel.accepted || sel.paths.empty()) {
                return;
            }
            const bool want_dl = sel.downloadToHost;
            keel::discard(view_ptr->requestExportToFile(
                *sess_ptr,
                root_copy,
                path_copy.as_ref(),
                meta_copy,
                fmt,
                sel.paths[0u].as_ref(),
                [sess_ptr, ui_ptr, want_dl](bool ok, keel::StringRef out_path) {
                    if (ok) {
                        sess_ptr->notifyLocalVfsMutated();
                        guikit::SyncVirtualFilesystem(*ui_ptr);
                        if (want_dl) {
                            keel::discard(guikit::DownloadVirtualFileToHost(*ui_ptr, out_path));
                        }
                    }
                    ui_ptr->RequestRepaint(2);
                }
            ));
        }
    );
}

} // namespace matrix_grid_detail

InspectorColWidthToolbarResult renderInspectorColWidthControls(
    guikit::Context& ui,
    keel::i32& width_chars,
    bool compact_labels,
    bool fit_disabled,
    keel::StringRef slider_tooltip,
    keel::StringRef fit_tooltip,
    bool fit_active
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
    const bool active_on = fit_active && !fit_disabled;
    if (guikit::Button(ui, {
        .text = "Fit",
        .active = active_on,
        .tooltip = fit_tooltip,
        .disabled = fit_disabled,
        .size = guikit::UiSize::Sm,
        .style = active_on ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
        .variant = active_on ? guikit::UiVariant::Primary : guikit::UiVariant::Default
    })) {
        res.fit_clicked = true;
    }
    return res;
}

bool MatrixGridView::hasToolbarControls(const WorkspaceVarEntry& meta) const noexcept {
    keel::unused(meta);
    return true;
}

bool MatrixGridView::hasSliceControls(const WorkspaceVarEntry& meta) const noexcept {
    return !m_state.table_mode && meta.dims.size() > 2u;
}

bool MatrixGridView::hasVisibleStats(const WorkspaceVarEntry& meta) const noexcept {
    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    const bool is_complex = (meta.dtype == WireDType::Complex64);
    const bool show_numeric_toolbar = !is_drillable && !m_state.table_mode && matrix_grid_detail::isNumericToolbarType(meta.dtype);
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
    using namespace matrix_grid_detail;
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

    if (auto sgrp = guikit::Row(ui, {
        .gap = 6.0f,
        .align = guikit::Alignment::Center,
        .width = guikit::SizeMode::Stretch
    })) {
        guikit::Text(ui, "Slice:", {
            .role = guikit::TextRole::LabelSmall,
            .variant = guikit::UiVariant::Muted
        });

        keel::usize row_dim = st.slice.row_dim;
        {
            auto r_scope = ui.IdScope("slice_row_axis");
            const guikit::Response r_sel = guikit::Select(ui, row_dim, dim_labels.as_ref(), {
                .tooltip = "Dimension mapped to grid rows",
                .size = guikit::UiSize::Xs,
                .width = guikit::SizeMode::Fit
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
                .width = guikit::SizeMode::Fit
            });
            if (c_sel.changed && col_dim < ndim && col_dim != st.slice.col_dim) {
                const keel::u32 new_col = keel::as<keel::u32>(col_dim);
                const keel::u32 new_row = (new_col == st.slice.row_dim) ? st.slice.col_dim : st.slice.row_dim;
                applySliceAxes(st, meta, new_row, new_col, false);
                ui.RequestRepaint(2);
            }
        }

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
            const keel::StringRef max_dlen_str = ui.Format("{}", dlen);
            const guikit::Response sp_res = guikit::SpinBox(
                ui,
                one_based,
                1.0,
                keel::as<keel::f64>(dlen),
                1.0,
                {
                    .suffix = ui.Format("/{}", dlen),
                    .valueFormat = {keel::ArrayRef<keel::StringRef>(&max_dlen_str, 1u)},
                    .stepStyle = guikit::SpinBoxStepStyle::Inline,
                    .tooltip = ui.Format("Slice index along dimension {} (1..{})", d + 1u, dlen),
                    .size = guikit::UiSize::Xs,
                    .width = guikit::SizeMode::Fit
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
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    bool compact_labels
) {
    using namespace matrix_grid_detail;
    State& st = m_state;
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    resolveSliceShape(st, meta, total_rows, total_cols, total_slices);
    const keel::u64 slice_key = hash_slice_spec(st.slice);

    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    const bool is_complex = (meta.dtype == WireDType::Complex64);
    const bool show_numeric_toolbar = !is_drillable && !st.table_mode && isNumericToolbarType(meta.dtype);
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
            (total_rows == 0u || total_cols == 0u),
            "Default column width in characters (6..48)",
            st.grid.AutoFitColumns()
                ? "Disable auto-fit and restore slider column width"
                : "Auto-fit columns to content",
            st.grid.AutoFitColumns()
        );
        if (cw_res.width_changed) {
            resetColumnWidths();
            ui.RequestRepaint(2);
        }
        if (cw_res.fit_clicked) {
            toggleAutoFitColumns(ui, meta);
        }
    }

    if (show_numeric_toolbar) {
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
            .style = stats_on ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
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

        if (guikit::Button(ui, {
            .icon = guikit::Icon::Heatmap(),
            .active = st.heatmap,
            .square = true,
            .tooltip = is_complex ? "Heatmap is disabled for complex numbers" : "Toggle value heatmap",
            .disabled = is_complex,
            .size = guikit::UiSize::Sm,
            .style = st.heatmap ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
            .variant = st.heatmap ? guikit::UiVariant::Primary : guikit::UiVariant::Default
        })) {
            st.heatmap = !st.heatmap;
        }

        if (guikit::Button(ui, {
            .icon = guikit::Icon::LineChart(),
            .active = st.show_plot,
            .square = true,
            .tooltip = is_complex ? "Inline plot is disabled for complex numbers" : "Toggle inline plot",
            .disabled = is_complex,
            .size = guikit::UiSize::Sm,
            .style = st.show_plot ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
            .variant = st.show_plot ? guikit::UiVariant::Primary : guikit::UiVariant::Default
        })) {
            st.show_plot = !st.show_plot;
        }
    }

    if (is_drillable) {
        return;
    }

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
        .style = guikit::ButtonStyle::Ghost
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
            .shortcut = st.table_mode ? "row objects" : "2D array",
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
            ui, session, st, root, path, meta.dtype, st.slice, slice_key, st.current_page, total_rows, total_cols,
            st.copy_settings, CopyScope::SelectionOrAll
        );
    }

    if (auto emenu = guikit::MenuButton(ui, {
        .icon = guikit::Icon::Download(),
        .trailingIcon = guikit::Icon::ChevronDown(),
        .tooltip = export_disabled ? "Export disabled for empty or huge matrices" : "Export variable data",
        .disabled = export_disabled,
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Ghost
    })) {
        if (emenu.Item("CSV", {.shortcut = "comma-separated"})) {
            triggerSaveAsDialogAndExport(ui, session, *this, root, path, meta, MatrixExportFormat::Csv);
        }
        if (emenu.Item("TSV", {.shortcut = "tab-separated"})) {
            triggerSaveAsDialogAndExport(ui, session, *this, root, path, meta, MatrixExportFormat::Tsv);
        }
        if (emenu.Item("JSON", {.shortcut = "with metadata"})) {
            triggerSaveAsDialogAndExport(ui, session, *this, root, path, meta, MatrixExportFormat::Json);
        }
        if (emenu.Item("Numkit script", {.shortcut = ".m", .disabled = st.table_mode})) {
            triggerSaveAsDialogAndExport(ui, session, *this, root, path, meta, MatrixExportFormat::NumkitScript);
        }
        if (emenu.Item("NumPy .npy", {.shortcut = "float64", .disabled = !show_numeric_toolbar || is_complex})) {
            triggerSaveAsDialogAndExport(ui, session, *this, root, path, meta, MatrixExportFormat::NumpyNpy);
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

} // namespace numkit::ide
