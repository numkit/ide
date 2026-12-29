#include "matrix_grid_internal.hpp"

#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/layout/split_view.hpp>
#include <guikit/surfaces/toolbar.hpp>
#include <keel/math.h>

namespace numkit::ide {

void MatrixGridView::render(
    guikit::Context& ui,
    EngineSession& session,
    const InspectRoot& root,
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
    prepareFrame(session, root, path, meta);

    State& st = m_state;
    refreshMonoCharWidth(ui.GetCanvas(), st);
    flushPendingClipboard(ui, st);
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_slices = 1u;
    resolveSliceShape(st, meta, total_rows, total_cols, total_slices);

    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);
    const bool effective_read_only = read_only || is_drillable || root.isDataFile();
    const bool is_complex = (meta.dtype == WireDType::Complex64);
    const bool show_numeric_toolbar = !is_drillable && !st.table_mode && isNumericToolbarType(meta.dtype);

    if (auto col_root = guikit::Column(ui, {
        .gap = render_internal_chrome ? 4.0f : 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        if (render_internal_chrome) {
            if (hasToolbarControls(meta)) {
                if (auto tb = guikit::Toolbar(ui, {
                    .style = guikit::ToolbarStyle::Inline,
                    .overflow = guikit::ToolbarOverflow::AutoCompact,
                    .gap = 8.0f,
                    .padding = guikit::Padding::Symmetric(6.0f, 3.0f),
                    .size = guikit::UiSize::Sm
                })) {
                    renderToolbarControls(tb, session, root, path, meta);
                    tb.Spacer();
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

        const keel::u64 page_val = st.current_page;
        const keel::u64 slice_key = hash_slice_spec(st.slice);

        guikit::Response grid_res{};
        auto emitGrid = [&]() {
            guikit::DataGridOptions opts = buildBaseDataGridOptions(
                ui, st, meta, slice_key, total_rows, total_cols, render_internal_chrome, effective_read_only
            );
            const guikit::UiTheme& theme = ui.GetTheme();

            auto onVisibleRangeFn = [&session, &st, &root, path, slice_key, page_val, total_rows, total_cols](
                keel::u64 r0, keel::u64 r1, keel::u64 c0, keel::u64 c1
            ) {
                requestVisibleTiles(session, st, root, path, st.slice, slice_key, page_val, r0, r1, c0, c1, total_rows, total_cols);
            };
            auto fmtColHdrFn = [&st](keel::u64 c, keel::Arena& arena) -> guikit::DataGridColHeader {
                return formatMatrixColHeader(st, c, arena);
            };
            auto fmtRowHdrFn = [&st, slice_key](keel::u64 r, keel::u64 first_col, keel::Arena& arena) -> guikit::DataGridRowHeader {
                return formatMatrixRowHeader(st, slice_key, r, first_col, arena);
            };
            auto queryCellFn = [&st, &theme, slice_key, is_complex](keel::u64 r, keel::u64 c, keel::Arena& arena) -> guikit::DataGridCellView {
                return queryMatrixCell(st, theme, slice_key, is_complex, r, c, arena);
            };
            auto measureColFn = [&st, slice_key](
                keel::u64 c, keel::u64 first_row, keel::u64 scan_end_row,
                guikit::ICanvas* canvas, keel::Arena& scratch, keel::f32& out_px
            ) -> bool {
                return measureMatrixColumnFitPx(canvas, st, slice_key, c, first_row, scan_end_row, scratch, out_px);
            };
            auto onHdrDblClickFn = [&st, &table_drill](keel::u64 col) {
                if (st.table_mode && table_drill.on_drill_column) {
                    table_drill.on_drill_column(keel::as<keel::usize>(col));
                }
            };
            auto onActivateFn = [&ui, &st, &meta, slice_key, page_val, total_rows, is_drillable, effective_read_only, &on_drill, &table_drill](
                keel::u64 r, keel::u64 c
            ) {
                if (st.table_mode) {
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
                } else if (is_drillable && on_drill) {
                    on_drill(computeLinearCellIndex(
                        st.slice, meta.dims.as_ref(), r, c, total_rows
                    ));
                } else if (!effective_read_only) {
                    beginInlineEdit(st, slice_key, page_val, r, c);
                    ui.RequestRepaint(2);
                }
            };
            auto onCommitEditFn = [&session, &st, &root, path, &meta](
                keel::u64 edit_row, keel::u64 edit_col, keel::StringRef new_text
            ) {
                const WireDType edit_dtype = (st.table_mode && edit_col < st.table_columns.size())
                    ? st.table_columns[keel::as<keel::usize>(edit_col)].dtype
                    : meta.dtype;
                const keel::String rhs = formatCellInputToRhs(new_text, edit_dtype);
                if (!rhs.empty()) {
                    submitCellMutation(
                        session, st, root, path, st.edit_slice, st.edit_page, edit_row, edit_col, rhs.as_ref()
                    );
                }
            };
            auto onSelInteractFn = [&st]() {
                st.mutation_error.clear();
            };
            auto onCopyFn = [&ui, &session, &st, &root, path, &meta, slice_key, page_val, total_rows, total_cols]() {
                copyMatrixOrSelection(
                    ui, session, st, root, path, meta.dtype, st.slice, slice_key, page_val, total_rows, total_cols,
                    st.copy_settings, CopyScope::Selection
                );
            };

            opts.onVisibleRange = onVisibleRangeFn;
            opts.formatColHeader = fmtColHdrFn;
            opts.formatRowHeader = fmtRowHdrFn;
            opts.queryCell = queryCellFn;
            opts.measureColumnContent = measureColFn;
            opts.onHeaderDoubleClick = onHdrDblClickFn;
            opts.onActivateCell = onActivateFn;
            opts.onCommitCellEdit = onCommitEditFn;
            opts.onSelectionInteracted = onSelInteractFn;
            opts.onCopyRequested = onCopyFn;

            const guikit::DataGridResult gres = st.grid.Render(ui, opts);
            grid_res = gres.response;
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
                    emitGrid();
                }
                if (auto right = sv.Second()) {
                    renderInlinePlotStub(ui, root, path, meta, st);
                }
            }
        } else {
            emitGrid();
        }

        renderGridContextMenu(
            ui, session, *this, st, grid_res, root, path, meta,
            slice_key, page_val, total_rows, total_cols,
            is_drillable, effective_read_only, on_drill, table_drill
        );

        renderGridStatusBar(
            ui, session, st, meta,
            slice_key, total_rows, total_cols,
            show_numeric_toolbar, is_drillable, effective_read_only, can_escape_back,
            window_metrics_text
        );
    }
}

} // namespace numkit::ide
