#include <numkit/ide/views/widgets/struct_inspector_view.hpp>

#include <guikit/surfaces/toolbar.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/actions/menu_button.hpp>
#include <guikit/actions/segmented.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/overlays/toast.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/header_bar.hpp>
#include <guikit/text/text_util.hpp>
#include <keel/bits.h>
#include <keel/format.h>
#include <keel/hash.h>
#include <keel/math.h>
#include <numkit/ide/value_formatter.hpp>
#include <numkit/ide/views/widgets/matrix_grid_view.hpp>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::u64 computeStructArrayFitHash(
    const InspectPathResponse& inspect,
    keel::f32 mono_char_px
) noexcept {
    const keel::usize n_fields = inspect.fields.size();
    const keel::usize n_elems = (n_fields > 0u)
        ? (inspect.children.size() / n_fields)
        : keel::as<keel::usize>(inspect.self_meta.numel);
    const keel::usize scan_elems = keel::min<keel::usize>(n_elems, 256u);
    keel::u64 h = keel::hash_u64(keel::hash_args(
        n_fields,
        inspect.self_meta.numel,
        inspect.children.size(),
        keel::bit_cast<keel::u32>(mono_char_px)
    ));
    for (keel::usize f = 0u; f < n_fields; ++f) {
        h = keel::hash_u64(keel::hash_args(h, inspect.fields[f].as_ref()));
    }
    const keel::usize scan_children = keel::min<keel::usize>(scan_elems * n_fields, inspect.children.size());
    for (keel::usize ci = 0u; ci < scan_children; ++ci) {
        h = keel::hash_u64(keel::hash_args(h, inspect.children[ci].preview.as_ref()));
    }
    return h;
}

[[nodiscard]] keel::StringRef resolvePrimaryColumnTitle(
    const InspectRoot& root,
    const InspectPathResponse& inspect
) noexcept {
    switch (inspect.primary_column) {
        case InspectPrimaryColumn::Variables:
            return "Variable";
        case InspectPrimaryColumn::Children:
            return "Name";
        case InspectPrimaryColumn::Fields:
        default:
            return root.isDataFile() ? "Field" : "Field";
    }
}

[[nodiscard]] keel::StringRef formatEntryDisplayName(
    const WorkspaceVarEntry& entry,
    keel::Arena& arena
) {
    switch (entry.step_kind) {
        case StepKind::Attribute:
            return keel::format_arena(arena, "@{}", entry.name);
        case StepKind::DecodedView:
            return keel::format_arena(arena, "{} [JSON]", entry.name);
        case StepKind::Field:
        case StepKind::ChildNode:
        case StepKind::StructElem:
        case StepKind::CellElem:
        default:
            return entry.name.as_ref();
    }
}

[[nodiscard]] InspectStep buildEntryDrillStep(const WorkspaceVarEntry& entry) {
    InspectStep st;
    st.kind = entry.step_kind;
    st.index = 0u;
    st.field_name = entry.name.clone();
    return st;
}

} // namespace

StructInspectorView::~StructInspectorView() noexcept {
    if (m_alive) {
        *m_alive = false;
    }
}

void StructInspectorView::resetForTarget() noexcept {
    m_sortKey = VarTableSortKey::Name;
    m_sortAsc = true;
    m_errorMsg.clear();
    m_structArrayAutoWidths.clear();
    m_structArrayAutoFit = false;
    m_structArrayAutoFitHash = 0u;
    m_structArrayHiddenFields.clear();
    m_tableState.columnOrder.clear();
    ++m_structArrayColRev;
    ++m_tableResetRev;
}

bool StructInspectorView::isStructArrayFieldHidden(keel::StringRef field_name) const noexcept {
    for (keel::usize i = 0u; i < m_structArrayHiddenFields.size(); ++i) {
        if (m_structArrayHiddenFields[i].as_ref() == field_name) {
            return true;
        }
    }
    return false;
}

void StructInspectorView::setStructArrayFieldHidden(keel::StringRef field_name, bool hidden) {
    for (keel::usize i = 0u; i < m_structArrayHiddenFields.size(); ++i) {
        if (m_structArrayHiddenFields[i].as_ref() == field_name) {
            if (!hidden) {
                m_structArrayHiddenFields.erase(i);
            }
            return;
        }
    }
    if (hidden) {
        m_structArrayHiddenFields.push_back(keel::String::from(field_name));
    }
}

void StructInspectorView::autoFitStructArrayColumns(guikit::Context& ui, const InspectPathResponse& inspect) {
    const keel::usize n_fields = inspect.fields.size();
    const keel::usize n_elems = (n_fields > 0u)
        ? (inspect.children.size() / n_fields)
        : keel::as<keel::usize>(inspect.self_meta.numel);
    const keel::usize total_cols = 2u + n_fields;

    guikit::ICanvas* canvas = ui.GetCanvas();
    m_monoCharPx = measureInspectorMonoCharPx(canvas, m_monoCharPx);
    const keel::f32 min_fit_px = inspectorCharsToPx(kMinInspectorColChars, m_monoCharPx);
    const guikit::UiTheme& theme = ui.GetTheme();
    const keel::f32 hdr_fs = theme.ResolveFontSize(
        guikit::UiText{}, guikit::TextRole::LabelMedium, guikit::UiSize::Sm
    );
    const keel::f32 body_fs = theme.ResolveFontSize(
        guikit::UiText{}, guikit::TextRole::BodySmall, guikit::UiSize::Sm
    );
    constexpr keel::f32 kTableHeaderSlackPx = 22.0f;
    constexpr keel::f32 kTableBodyPadPx = 18.0f;

    m_structArrayAutoWidths.clear();
    m_structArrayAutoWidths.reserve(total_cols);

    keel::Arena scratch(4096u);
    const keel::usize scan_elems = keel::min<keel::usize>(n_elems, 256u);

    // Column 0: Linear index `#` (`1` .. `N`)
    keel::f32 lin_w = guikit::TextUtil::MeasureStyledWidth("#", hdr_fs, canvas, guikit::FontStyle::Bold)
        + kTableHeaderSlackPx;
    if (n_elems > 0u) {
        scratch.reset();
        const keel::StringRef last_lin = keel::format_arena(scratch, "{}", n_elems);
        lin_w = keel::max(
            lin_w,
            guikit::TextUtil::MeasureStyledWidth(last_lin, body_fs, canvas, guikit::FontStyle::Regular) + kTableBodyPadPx
        );
    }
    m_structArrayAutoWidths.push_back(keel::clamp(keel::ceil(lin_w), 44.0f, 120.0f));

    // Column 1: Multi-dimensional subscript `Index` (`(1,1)` .. `(M,N)`)
    keel::f32 sub_w = guikit::TextUtil::MeasureStyledWidth("Index", hdr_fs, canvas, guikit::FontStyle::Bold)
        + kTableHeaderSlackPx;
    if (n_elems > 0u) {
        scratch.reset();
        const keel::StringRef last_sub = formatMultiDimSubscript(
            keel::as<keel::u64>(n_elems - 1u),
            inspect.self_meta.dims.as_ref(),
            '(',
            ')',
            scratch
        );
        sub_w = keel::max(
            sub_w,
            guikit::TextUtil::MeasureStyledWidth(last_sub, body_fs, canvas, guikit::FontStyle::Regular) + kTableBodyPadPx
        );
    }
    m_structArrayAutoWidths.push_back(keel::clamp(keel::ceil(sub_w), 64.0f, 180.0f));

    for (keel::usize f = 0u; f < n_fields; ++f) {
        keel::f32 best_w = guikit::TextUtil::MeasureStyledWidth(
            inspect.fields[f].as_ref(), hdr_fs, canvas, guikit::FontStyle::Bold
        ) + kTableHeaderSlackPx;
        for (keel::usize e = 0u; e < scan_elems; ++e) {
            const keel::usize ci = e * n_fields + f;
            if (ci < inspect.children.size()) {
                const keel::f32 cw = guikit::TextUtil::MeasureStyledWidth(
                    inspect.children[ci].preview.as_ref(), body_fs, canvas, guikit::FontStyle::Regular
                ) + kTableBodyPadPx;
                best_w = keel::max(best_w, cw);
            }
        }
        m_structArrayAutoWidths.push_back(keel::clamp(
            keel::ceil(best_w),
            min_fit_px,
            480.0f
        ));
    }
    m_structArrayAutoFit = true;
    m_structArrayAutoFitHash = computeStructArrayFitHash(inspect, m_monoCharPx);
    ++m_structArrayColRev;
    ui.RequestRepaint(2);
}

void StructInspectorView::resetStructArrayColumnWidths() noexcept {
    m_structArrayAutoFit = false;
    m_structArrayAutoFitHash = 0u;
    m_structArrayAutoWidths.clear();
    ++m_structArrayColRev;
}

void StructInspectorView::toggleStructArrayAutoFit(guikit::Context& ui, const InspectPathResponse& inspect) {
    if (m_structArrayAutoFit) {
        resetStructArrayColumnWidths();
        ui.RequestRepaint(2);
    } else {
        autoFitStructArrayColumns(ui, inspect);
    }
}

keel::f32 StructInspectorView::structArrayColumnWidthFor(
    keel::usize col,
    const InspectorColumnWidthSettings& col_widths
) const noexcept {
    if (col < m_structArrayAutoWidths.size()) {
        return m_structArrayAutoWidths[col];
    }
    if (col == 0u) {
        return 52.0f;
    }
    if (col == 1u) {
        return 84.0f;
    }
    return inspectorCharsToPx(col_widths.cell_chars, m_monoCharPx);
}

void StructInspectorView::emitStructArrayColumnsMenuItems(
    guikit::Context& ui,
    guikit::MenuScope& menu,
    const InspectPathResponse& inspect
) {
    const keel::usize n_fields = inspect.fields.size();
    for (keel::usize f = 0u; f < n_fields; ++f) {
        bool shown = !isStructArrayFieldHidden(inspect.fields[f].as_ref());
        if (menu.Checkbox(inspect.fields[f].as_ref(), shown, {.keepOpen = true})) {
            setStructArrayFieldHidden(inspect.fields[f].as_ref(), !shown);
            ++m_structArrayColRev;
        }
    }
    if (n_fields > 0u) {
        menu.Separator();
    }
    if (menu.Item("Show All Fields", {.disabled = m_structArrayHiddenFields.empty()})) {
        m_structArrayHiddenFields.clear();
        ++m_structArrayColRev;
    }
    if (menu.Item("Auto-Fit Columns", {
        .checked = m_structArrayAutoFit,
        .hasCheck = true,
        .disabled = (n_fields == 0u)
    })) {
        toggleStructArrayAutoFit(ui, inspect);
    }
    menu.Separator();
    if (menu.Item("Reset Default Columns")) {
        m_structArrayHiddenFields.clear();
        resetStructArrayColumnWidths();
        m_tableState.columnOrder.clear();
    }
}

void StructInspectorView::renderToolbarControls(
    guikit::ToolbarScope& tb,
    const InspectRoot& root,
    const InspectPathResponse& inspect,
    InspectorColumnWidthSettings& col_widths,
    InspectorArrayViewMode& cell_view_mode,
    InspectorArrayViewMode& struct_view_mode,
    InspectorTableViewMode& table_view_mode,
    keel::u32& list_cols_mask,
    keel::u32& saved_list_stats_mask
) {
    guikit::Context& ui = tb.Ctx();
    switch (inspect.node_kind) {
        case InspectNodeKind::StructScalar: {
            const keel::StringRef primary_col_label = resolvePrimaryColumnTitle(root, inspect);
            if (renderVarTableToolbarControls(
                ui, primary_col_label, list_cols_mask, saved_list_stats_mask, m_sortKey, m_sortAsc, kDefaultInspectorListColMask
            )) {
                m_tableState.columnOrder.clear();
                ++m_tableResetRev;
            }
            if (!m_errorMsg.empty()) {
                guikit::Tag(ui, m_errorMsg.as_ref(), {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
                });
            }
            break;
        }
        case InspectNodeKind::StructArray: {
            const keel::StringRef modes[2] = {"Grid", "List"};
            keel::i32 mode_idx = (struct_view_mode == InspectorArrayViewMode::List) ? 1 : 0;
            keel::discard(guikit::Segmented(
                ui,
                mode_idx,
                keel::ArrayRef<keel::StringRef>(modes, 2u),
                {.equalWidth = false, .size = guikit::UiSize::Sm, .width = guikit::SizeMode::Fit}
            ));
            struct_view_mode = (mode_idx == 1) ? InspectorArrayViewMode::List : InspectorArrayViewMode::Grid;
            if (struct_view_mode == InspectorArrayViewMode::List) {
                const keel::usize n_fields = inspect.fields.size();
                m_monoCharPx = measureInspectorMonoCharPx(ui.GetCanvas(), m_monoCharPx);
                const InspectorColWidthToolbarResult cw_res = renderInspectorColWidthControls(
                    tb,
                    col_widths.cell_chars,
                    (n_fields == 0u),
                    "Default field column width in characters (6..48)",
                    m_structArrayAutoFit
                        ? "Disable auto-fit and restore default column width"
                        : "Auto-fit field columns to content",
                    m_structArrayAutoFit
                );
                if (cw_res.width_changed) {
                    resetStructArrayColumnWidths();
                    ui.RequestRepaint(2);
                }
                if (cw_res.fit_clicked) {
                    toggleStructArrayAutoFit(ui, inspect);
                }
                if (auto cmenu = guikit::MenuButton(ui, {
                    .text = "Columns",
                    .trailingIcon = guikit::Icon::ChevronDown(),
                    .tooltip = "Show or hide struct fields",
                    .disabled = (n_fields == 0u),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    emitStructArrayColumnsMenuItems(ui, cmenu, inspect);
                }
                if (inspect.truncated) {
                    guikit::Tag(ui, "Truncated", {
                        .size = guikit::UiSize::Sm,
                        .variant = guikit::UiVariant::Warning
                    });
                }
            }
            break;
        }
        case InspectNodeKind::CellArray: {
            const keel::StringRef modes[2] = {"Grid", "List"};
            keel::i32 mode_idx = (cell_view_mode == InspectorArrayViewMode::List) ? 1 : 0;
            keel::discard(guikit::Segmented(
                ui,
                mode_idx,
                keel::ArrayRef<keel::StringRef>(modes, 2u),
                {.equalWidth = false, .size = guikit::UiSize::Sm, .width = guikit::SizeMode::Fit}
            ));
            cell_view_mode = (mode_idx == 1) ? InspectorArrayViewMode::List : InspectorArrayViewMode::Grid;
            if (cell_view_mode == InspectorArrayViewMode::List) {
                if (renderVarTableToolbarControls(
                    ui, "Index", list_cols_mask, saved_list_stats_mask, m_sortKey, m_sortAsc, kDefaultInspectorListColMask
                )) {
                    m_tableState.columnOrder.clear();
                    ++m_tableResetRev;
                }
            }
            break;
        }
        case InspectNodeKind::Table: {
            const keel::StringRef modes[2] = {"Data", "Columns"};
            keel::i32 mode_idx = (table_view_mode == InspectorTableViewMode::Columns) ? 1 : 0;
            keel::discard(guikit::Segmented(
                ui,
                mode_idx,
                keel::ArrayRef<keel::StringRef>(modes, 2u),
                {.equalWidth = false, .size = guikit::UiSize::Sm, .width = guikit::SizeMode::Fit}
            ));
            table_view_mode = (mode_idx == 1) ? InspectorTableViewMode::Columns : InspectorTableViewMode::Data;
            if (table_view_mode == InspectorTableViewMode::Columns) {
                if (renderVarTableToolbarControls(
                    ui, "Column", list_cols_mask, saved_list_stats_mask, m_sortKey, m_sortAsc, kDefaultInspectorListColMask
                )) {
                    m_tableState.columnOrder.clear();
                    ++m_tableResetRev;
                }
            }
            break;
        }
        case InspectNodeKind::MatrixOrScalar:
        default:
            break;
    }
}

void StructInspectorView::issueStructMutate(
    EngineSession& session,
    MutateKind kind,
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    keel::StringRef target_name,
    keel::StringRef new_name
) {
    if (root.isDataFile()) {
        return;
    }
    MutateVarRequest req;
    req.kind = kind;
    req.root = root.clone();
    req.path.reserve(path.size());
    for (keel::usize i = 0u; i < path.size(); ++i) {
        req.path.push_back(path[i].clone());
    }
    req.target_name = keel::String::from(target_name);
    req.new_name = keel::String::from(new_name);

    keel::Arc<bool> alive = m_alive;
    StructInspectorView* self = this;
    keel::discard(session.mutateVar(req, [alive, self](keel::u32, MutateVarResponse mr) {
        if (!*alive) return;
        if (mr.ok) {
            self->m_errorMsg.clear();
        } else {
            self->m_errorMsg = keel::move(mr.error_msg);
        }
    }));
}

void StructInspectorView::renderStructScalar(
    guikit::Context& ui,
    EngineSession& session,
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    const InspectPathResponse& inspect,
    keel::u32& list_cols_mask,
    const DrillStepCallback& on_drill
) {
    const bool is_read_only = inspect.read_only || root.isDataFile();
    const keel::StringRef primary_col_label = resolvePrimaryColumnTitle(root, inspect);
    const keel::f32 primary_col_w = (inspect.primary_column == InspectPrimaryColumn::Fields) ? 160.0f : 220.0f;
    // ── Fields / Container Members Table (shared Workspace-style columns, sorting, and header RMB menu) ─
    VarTableBuiltColumns built{};
    buildVarTableColumns(
        {.title = primary_col_label, .width = primary_col_w, .minWidth = 80.0f, .sortable = true},
        list_cols_mask,
        true,
        built
    );
    syncVarTableSortState(m_tableState, built.sort_keys.as_ref(), m_sortKey, m_sortAsc);

    keel::Array<keel::usize> row_order;
    row_order.reserve(inspect.children.size());
    for (keel::usize i = 0u; i < inspect.children.size(); ++i) {
        row_order.push_back(i);
    }
    sortVarEntryIndices(inspect.children.as_ref(), row_order, m_sortKey, m_sortAsc, false);

    guikit::TableOptions topts;
    topts.totalRows = row_order.size();
    topts.headerHeight = kVarTableHeaderHeight;
    topts.size = guikit::UiSize::Sm;
    topts.stickyHeader = true;
    topts.striped = true;
    topts.gridLines = true;
    topts.selectable = false;
    topts.hoverableRows = true;
    topts.emptyText = (inspect.primary_column == InspectPrimaryColumn::Variables)
        ? "No variables in file"
        : ((inspect.primary_column == InspectPrimaryColumn::Children) ? "Empty group" : "Empty struct");
    topts.border = {.width = 0.0f, .radius = 0.0f};

    keel::Arena& arena = ui.GetArena();
    keel::Optional<InspectStep> pending_drill;
    keel::Optional<MutateKind> pending_mut;
    keel::String pending_target;

    guikit::Rect tbl_rect{};
    guikit::Id tbl_id{guikit::Id::Null()};
    bool row_right_clicked = false;

    {
        auto rev_scope = ui.IdScope(m_tableResetRev);
        if (auto tbl = guikit::Table(ui, m_tableState, built.columns.as_ref(), topts)) {
            tbl_rect = tbl.GetResponse().rect;
            tbl_id = tbl.GetResponse().id;

            if (tbl.SortChanged() &&
                tbl.SortedColumn() >= 0 &&
                keel::as<keel::usize>(tbl.SortedColumn()) < built.sort_keys.size()) {
                m_sortKey = built.sort_keys[keel::as<keel::usize>(tbl.SortedColumn())];
                m_sortAsc = (tbl.SortDirection() != guikit::TableSortDirection::Descending);
            }

            while (auto row = tbl.NextRow()) {
                const keel::usize orig_idx = row_order[row.RowIndex()];
                const WorkspaceVarEntry& entry = inspect.children[orig_idx];

                tbl.TextCellAt(0u, formatEntryDisplayName(entry, arena), {});
                for (keel::usize c = 0u; c < built.active_col_indices.size(); ++c) {
                    tbl.TextCellAt(1u + c, formatVarTableCell(entry, built.active_col_indices[c], arena), {});
                }

                if (row.DoubleClicked() && entry.can_drill) {
                    pending_drill = buildEntryDrillStep(entry);
                }

                const guikit::Response row_res = row.GetResponse();
                if (row_res.rightClicked) {
                    row_right_clicked = true;
                }
                if (auto menu = guikit::ContextMenuOnRightClick(ui, row_res, {.size = guikit::UiSize::Sm})) {
                    tbl.HighlightRow(row.RowIndex());
                    if (entry.can_drill && menu.Item(is_read_only ? "Inspect" : "Inspect Field", {.icon = guikit::Icon::ArrowRight()})) {
                        pending_drill = buildEntryDrillStep(entry);
                    }
                    if (inspect.children_can_import) {
                        if (menu.Item("Load into Workspace", {
                            .icon = guikit::Icon::Download(),
                            .disabled = !session.isConnected()
                        })) {
                            ImportInspectedNodeRequest ireq;
                            ireq.root = root.clone();
                            ireq.path.reserve(path.size() + 1u);
                            for (keel::usize pi = 0u; pi < path.size(); ++pi) {
                                ireq.path.push_back(path[pi].clone());
                            }
                            ireq.path.push_back(buildEntryDrillStep(entry));
                            keel::Arc<bool> alive = m_alive;
                            StructInspectorView* self = this;
                            guikit::Context* ui_ptr = &ui;
                            keel::discard(session.importInspectedNode(
                                ireq,
                                [alive, self, ui_ptr](keel::u32, ImportInspectedNodeResponse ir) {
                                    if (!*alive) return;
                                    if (ir.ok) {
                                        self->m_errorMsg.clear();
                                        keel::discard(guikit::ShowToast(*ui_ptr, {
                                            .title = "Loaded to Workspace",
                                            .message = ui_ptr->AllocString(
                                                ir.status_msg.empty()
                                                    ? keel::StringRef("Imported into Workspace")
                                                    : ir.status_msg.as_ref()
                                            ),
                                            .variant = guikit::UiVariant::Success,
                                            .duration = 3.0f
                                        }));
                                    } else {
                                        self->m_errorMsg = ir.error_msg.clone();
                                        keel::discard(guikit::ShowToast(*ui_ptr, {
                                            .title = "Import Failed",
                                            .message = ui_ptr->AllocString(ir.error_msg.as_ref()),
                                            .variant = guikit::UiVariant::Danger,
                                            .duration = 4.0f
                                        }));
                                    }
                                    ui_ptr->RequestRepaint(2);
                                }
                            ));
                        }
                    }
                    if (!is_read_only) {
                        if (menu.Item("Rename Field...", {.icon = guikit::Icon::Edit()})) {
                            m_renameTargetField = entry.name.clone();
                            m_renameNewField = entry.name.clone();
                            m_renameFieldOpen = true;
                        }
                        if (menu.Item("Duplicate Field", {.icon = guikit::Icon::Copy()})) {
                            pending_mut = MutateKind::StructDuplicateField;
                            pending_target = entry.name.clone();
                        }
                        menu.Separator();
                        if (menu.Item("Delete Field", {.icon = guikit::Icon::Trash(), .variant = guikit::UiVariant::Danger})) {
                            pending_mut = MutateKind::StructDeleteField;
                            pending_target = entry.name.clone();
                        }
                    }
                }
            }
        }
    }

    if (renderVarTableHeaderContextMenu(
        ui, tbl_id, tbl_rect, kVarTableHeaderHeight, row_right_clicked,
        primary_col_label, list_cols_mask, m_sortKey, m_sortAsc, kDefaultInspectorListColMask
    )) {
        m_tableState.columnOrder.clear();
        ++m_tableResetRev;
    }

    if (pending_mut.has_value()) {
        if (*pending_mut == MutateKind::StructDuplicateField) {
            const keel::String dup_name = keel::format("{}_copy", pending_target);
            issueStructMutate(session, *pending_mut, root, path, pending_target.as_ref(), dup_name.as_ref());
        } else {
            issueStructMutate(session, *pending_mut, root, path, pending_target.as_ref(), {});
        }
    }

    if (m_renameFieldOpen) {
        if (auto modal = guikit::Modal(ui, m_renameFieldOpen)) {
            if (auto card = guikit::Card(ui, {
                .gap = 0.0f,
                .padding = guikit::Padding::All(0.0f),
                .width = 360.0f,
                .surface = guikit::SurfaceRole::Window,
                .clipChildren = true
            })) {
                if (auto hb = guikit::HeaderBar(ui, {
                    .title = ui.Format("Rename field '{}'", m_renameTargetField),
                    .showWindowTitle = false,
                    .showWindowControls = false,
                    .bindToWindow = false,
                    .allowDrag = false,
                    .allowDoubleClickMaximize = false,
                    .size = guikit::UiSize::Sm
                })) {
                    hb.Spacer();
                    if (hb.CaptionButton({.kind = guikit::WindowControlKind::Close, .tooltip = "Close (Esc)"})) {
                        m_renameFieldOpen = false;
                    }
                }
                if (auto body = guikit::Column(ui, {.gap = 10.0f, .padding = guikit::Padding::All(14.0f), .width = guikit::SizeMode::Stretch})) {
                const guikit::Response rn_res = guikit::InputField(ui, m_renameNewField, {
                    .placeholder = "New field name...",
                    .selectAllOnFocus = true
                });
                bool commit = rn_res.submitted;
                if (auto row = guikit::Row(ui, {.gap = 8.0f, .justify = guikit::Justify::End})) {
                    if (guikit::Button(ui, "Cancel", {.style = guikit::ButtonStyle::Ghost})) {
                        m_renameFieldOpen = false;
                    }
                    if (guikit::Button(ui, "Rename", {.disabled = m_renameNewField.empty(), .variant = guikit::UiVariant::Primary})) {
                        commit = true;
                    }
                }
                if (commit && !m_renameNewField.empty()) {
                    issueStructMutate(session, MutateKind::StructRenameField, root, path,
                                      m_renameTargetField.as_ref(), m_renameNewField.as_ref());
                    m_renameFieldOpen = false;
                }
                }
            }
        }
    }

    if (pending_drill.has_value() && on_drill) {
        on_drill(keel::move(*pending_drill));
    }
}

void StructInspectorView::renderStructArray(
    guikit::Context& ui,
    const InspectPathResponse& inspect,
    const InspectorColumnWidthSettings& col_widths,
    const DrillStepCallback& on_drill
) {
    keel::Arena& arena = ui.GetArena();
    const keel::usize n_fields = inspect.fields.size();
    const keel::usize n_elems = (n_fields > 0u)
        ? (inspect.children.size() / n_fields)
        : keel::as<keel::usize>(inspect.self_meta.numel);

    if (m_structArrayAutoFit) {
        m_monoCharPx = measureInspectorMonoCharPx(ui.GetCanvas(), m_monoCharPx);
        const keel::u64 cur_hash = computeStructArrayFitHash(inspect, m_monoCharPx);
        if (cur_hash != m_structArrayAutoFitHash || m_structArrayAutoWidths.size() != 2u + n_fields) {
            autoFitStructArrayColumns(ui, inspect);
        }
    }

    keel::Array<guikit::TableColumn> cols;
    keel::Array<keel::usize> visible_field_indices;
    cols.reserve(2u + n_fields);
    visible_field_indices.reserve(n_fields);
    cols.push_back({
        .title = "#",
        .width = structArrayColumnWidthFor(0u, col_widths),
        .minWidth = 44.0f,
        .align = guikit::Alignment::End
    });
    cols.push_back({
        .title = "Index",
        .width = structArrayColumnWidthFor(1u, col_widths),
        .minWidth = 60.0f
    });
    for (keel::usize f = 0u; f < n_fields; ++f) {
        if (isStructArrayFieldHidden(inspect.fields[f].as_ref())) {
            continue;
        }
        visible_field_indices.push_back(f);
        cols.push_back({
            .title = inspect.fields[f].as_ref(),
            .width = structArrayColumnWidthFor(2u + f, col_widths),
            .minWidth = inspectorCharsToPx(kMinInspectorColChars, m_monoCharPx)
        });
    }

    guikit::TableOptions topts;
    topts.totalRows = n_elems;
    topts.headerHeight = kVarTableHeaderHeight;
    topts.size = guikit::UiSize::Sm;
    topts.stickyHeader = true;
    topts.striped = true;
    topts.gridLines = true;
    topts.selectable = false;
    topts.hoverableRows = true;
    topts.emptyText = "Empty struct array";
    topts.border = {.width = 0.0f, .radius = 0.0f};

    guikit::Rect tbl_rect{};
    guikit::Id tbl_id{guikit::Id::Null()};
    bool row_right_clicked = false;
    keel::Optional<InspectStep> pending_drill;
    {
        auto rev_scope = ui.IdScope(m_structArrayColRev);
        if (auto tbl = guikit::Table(ui, m_tableState, cols.as_ref(), topts)) {
            tbl_rect = tbl.GetResponse().rect;
            tbl_id = tbl.GetResponse().id;
            while (auto row = tbl.NextRow()) {
                const keel::usize e = row.RowIndex();
                const keel::StringRef sub_lbl = formatMultiDimSubscript(
                    keel::as<keel::u64>(e),
                    inspect.self_meta.dims.as_ref(),
                    '(',
                    ')',
                    arena
                );
                tbl.TextCellAt(0u, ui.Format("{}", e + 1u), {});
                tbl.TextCellAt(1u, sub_lbl, {});
                for (keel::usize vc = 0u; vc < visible_field_indices.size(); ++vc) {
                    const keel::usize f = visible_field_indices[vc];
                    const keel::usize ci = e * n_fields + f;
                    if (ci < inspect.children.size()) {
                        tbl.TextCellAt(2u + vc, inspect.children[ci].preview.as_ref(), {});
                    }
                }
                if (row.DoubleClicked()) {
                    pending_drill = InspectStep{StepKind::StructElem, keel::as<keel::u64>(e), {}};
                }
                const guikit::Response row_res = row.GetResponse();
                if (row_res.rightClicked) {
                    row_right_clicked = true;
                }
                if (auto menu = guikit::ContextMenuOnRightClick(ui, row_res, {.size = guikit::UiSize::Sm})) {
                    tbl.HighlightRow(row.RowIndex());
                    if (menu.Item(ui.Format("Inspect Element {}", sub_lbl), {.icon = guikit::Icon::ArrowRight()})) {
                        pending_drill = InspectStep{StepKind::StructElem, keel::as<keel::u64>(e), {}};
                    }
                }
            }
        }
    }

    // Header right-click context menu: toggle individual struct fields, Auto-Fit, or Reset Default Columns.
    const keel::f32 hdr_h = keel::min(kVarTableHeaderHeight, tbl_rect.h);
    const guikit::Rect hdr_rect{tbl_rect.x, tbl_rect.y, tbl_rect.w, hdr_h};
    guikit::Response hdr_res{};
    hdr_res.rect = hdr_rect;
    hdr_res.rightClicked = !row_right_clicked &&
                           hdr_rect.w > 1.0f &&
                           hdr_rect.h > 1.0f &&
                           ui.IsRectHovered(tbl_id, hdr_rect) &&
                           ui.IsRightMouseClicked();
    if (auto hdr_menu = guikit::ContextMenuOnRightClick(ui, hdr_res, {.size = guikit::UiSize::Sm})) {
        emitStructArrayColumnsMenuItems(ui, hdr_menu, inspect);
    }

    if (pending_drill.has_value() && on_drill) {
        on_drill(keel::move(*pending_drill));
    }
}

void StructInspectorView::renderCellElementList(
    guikit::Context& ui,
    const InspectPathResponse& inspect,
    keel::u32& list_cols_mask,
    const DrillStepCallback& on_drill
) {
    keel::Arena& arena = ui.GetArena();

    VarTableBuiltColumns built{};
    const guikit::TableColumn linear_col = {
        .title = "#",
        .width = 52.0f,
        .minWidth = 44.0f,
        .align = guikit::Alignment::End,
        .sortable = true
    };
    const guikit::TableColumn sub_col = {
        .title = "Index",
        .width = 88.0f,
        .minWidth = 60.0f,
        .sortable = false
    };
    buildVarTableColumns(
        linear_col,
        list_cols_mask,
        true,
        built,
        &sub_col
    );
    syncVarTableSortState(m_tableState, built.sort_keys.as_ref(), m_sortKey, m_sortAsc);

    keel::Array<keel::usize> row_order;
    row_order.reserve(inspect.children.size());
    for (keel::usize i = 0u; i < inspect.children.size(); ++i) {
        row_order.push_back(i);
    }
    sortVarEntryIndices(inspect.children.as_ref(), row_order, m_sortKey, m_sortAsc, true);

    guikit::TableOptions topts;
    topts.totalRows = row_order.size();
    topts.headerHeight = kVarTableHeaderHeight;
    topts.size = guikit::UiSize::Sm;
    topts.stickyHeader = true;
    topts.striped = true;
    topts.gridLines = true;
    topts.selectable = false;
    topts.hoverableRows = true;
    topts.emptyText = "Empty cell array";
    topts.border = {.width = 0.0f, .radius = 0.0f};

    guikit::Rect tbl_rect{};
    guikit::Id tbl_id{guikit::Id::Null()};
    bool row_right_clicked = false;
    keel::Optional<InspectStep> pending_drill;
    {
        auto rev_scope = ui.IdScope(m_tableResetRev);
        if (auto tbl = guikit::Table(ui, m_tableState, built.columns.as_ref(), topts)) {
            tbl_rect = tbl.GetResponse().rect;
            tbl_id = tbl.GetResponse().id;

            if (tbl.SortChanged() &&
                tbl.SortedColumn() >= 0 &&
                keel::as<keel::usize>(tbl.SortedColumn()) < built.sort_keys.size()) {
                m_sortKey = built.sort_keys[keel::as<keel::usize>(tbl.SortedColumn())];
                m_sortAsc = (tbl.SortDirection() != guikit::TableSortDirection::Descending);
            }

            while (auto row = tbl.NextRow()) {
                const keel::usize orig_idx = row_order[row.RowIndex()];
                const WorkspaceVarEntry& entry = inspect.children[orig_idx];
                const keel::StringRef sub_lbl = formatMultiDimSubscript(
                    keel::as<keel::u64>(orig_idx),
                    inspect.self_meta.dims.as_ref(),
                    '{',
                    '}',
                    arena
                );

                tbl.TextCellAt(0u, ui.Format("{}", orig_idx + 1u), {});
                tbl.TextCellAt(1u, sub_lbl, {});
                for (keel::usize col = 0u; col < built.active_col_indices.size(); ++col) {
                    tbl.TextCellAt(2u + col, formatVarTableCell(entry, built.active_col_indices[col], arena), {});
                }

                if (row.DoubleClicked() && entry.can_drill) {
                    pending_drill = InspectStep{StepKind::CellElem, keel::as<keel::u64>(orig_idx), {}};
                }

                const guikit::Response row_res = row.GetResponse();
                if (row_res.rightClicked) {
                    row_right_clicked = true;
                }
                if (auto menu = guikit::ContextMenuOnRightClick(ui, row_res, {.size = guikit::UiSize::Sm})) {
                    tbl.HighlightRow(row.RowIndex());
                    if (menu.Item(ui.Format("Inspect Cell {}", sub_lbl), {
                        .icon = guikit::Icon::ArrowRight(),
                        .disabled = !entry.can_drill
                    })) {
                        pending_drill = InspectStep{StepKind::CellElem, keel::as<keel::u64>(orig_idx), {}};
                    }
                }
            }
        }
    }

    if (renderVarTableHeaderContextMenu(
        ui, tbl_id, tbl_rect, kVarTableHeaderHeight, row_right_clicked,
        "Index", list_cols_mask, m_sortKey, m_sortAsc, kDefaultInspectorListColMask
    )) {
        m_tableState.columnOrder.clear();
        ++m_tableResetRev;
    }

    if (pending_drill.has_value() && on_drill) {
        on_drill(keel::move(*pending_drill));
    }
}

void StructInspectorView::renderTableColumnSummary(
    guikit::Context& ui,
    const InspectPathResponse& inspect,
    keel::u32& list_cols_mask,
    const DrillStepCallback& on_drill
) {
    VarTableBuiltColumns built{};
    buildVarTableColumns(
        {.title = "Column", .width = 160.0f, .minWidth = 80.0f, .sortable = true},
        list_cols_mask,
        true,
        built
    );
    syncVarTableSortState(m_tableState, built.sort_keys.as_ref(), m_sortKey, m_sortAsc);

    keel::Array<keel::usize> row_order;
    row_order.reserve(inspect.children.size());
    for (keel::usize i = 0u; i < inspect.children.size(); ++i) {
        row_order.push_back(i);
    }
    sortVarEntryIndices(inspect.children.as_ref(), row_order, m_sortKey, m_sortAsc, false);

    guikit::TableOptions topts;
    topts.totalRows = row_order.size();
    topts.headerHeight = kVarTableHeaderHeight;
    topts.size = guikit::UiSize::Sm;
    topts.stickyHeader = true;
    topts.striped = true;
    topts.gridLines = true;
    topts.selectable = false;
    topts.hoverableRows = true;
    topts.emptyText = "Empty table";
    topts.border = {.width = 0.0f, .radius = 0.0f};

    keel::Arena& arena = ui.GetArena();
    keel::Optional<InspectStep> pending_drill;
    guikit::Rect tbl_rect{};
    guikit::Id tbl_id{guikit::Id::Null()};
    bool row_right_clicked = false;

    {
        auto rev_scope = ui.IdScope(m_tableResetRev);
        if (auto tbl = guikit::Table(ui, m_tableState, built.columns.as_ref(), topts)) {
            tbl_rect = tbl.GetResponse().rect;
            tbl_id = tbl.GetResponse().id;

            if (tbl.SortChanged() &&
                tbl.SortedColumn() >= 0 &&
                keel::as<keel::usize>(tbl.SortedColumn()) < built.sort_keys.size()) {
                m_sortKey = built.sort_keys[keel::as<keel::usize>(tbl.SortedColumn())];
                m_sortAsc = (tbl.SortDirection() != guikit::TableSortDirection::Descending);
            }

            while (auto row = tbl.NextRow()) {
                const keel::usize orig_idx = row_order[row.RowIndex()];
                const WorkspaceVarEntry& entry = inspect.children[orig_idx];

                tbl.TextCellAt(0u, entry.name.as_ref(), {});
                for (keel::usize c = 0u; c < built.active_col_indices.size(); ++c) {
                    tbl.TextCellAt(1u + c, formatVarTableCell(entry, built.active_col_indices[c], arena), {});
                }

                if (row.DoubleClicked() && entry.can_drill) {
                    pending_drill = InspectStep{StepKind::Field, 0u, entry.name.clone()};
                }

                const guikit::Response row_res = row.GetResponse();
                if (row_res.rightClicked) {
                    row_right_clicked = true;
                }
                if (auto menu = guikit::ContextMenuOnRightClick(ui, row_res, {.size = guikit::UiSize::Sm})) {
                    tbl.HighlightRow(row.RowIndex());
                    if (entry.can_drill &&
                        menu.Item(ui.Format("Inspect Column '{}'", entry.name), {.icon = guikit::Icon::ArrowRight()})) {
                        pending_drill = InspectStep{StepKind::Field, 0u, entry.name.clone()};
                    }
                    if (menu.Item("Inspect Properties", {.icon = guikit::Icon::ArrowRight()})) {
                        pending_drill = InspectStep{StepKind::Field, 0u, keel::String::from("Properties")};
                    }
                }
            }
        }
    }

    if (renderVarTableHeaderContextMenu(
        ui, tbl_id, tbl_rect, kVarTableHeaderHeight, row_right_clicked,
        "Column", list_cols_mask, m_sortKey, m_sortAsc, kDefaultInspectorListColMask
    )) {
        m_tableState.columnOrder.clear();
        ++m_tableResetRev;
    }

    if (pending_drill.has_value() && on_drill) {
        on_drill(keel::move(*pending_drill));
    }
}

void StructInspectorView::render(
    guikit::Context& ui,
    EngineSession& session,
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    const InspectPathResponse& inspect,
    const InspectorColumnWidthSettings& col_widths,
    keel::u32& list_cols_mask,
    DrillStepCallback on_drill
) {
    if (auto col_root = guikit::Column(ui, {
        .gap = 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        switch (inspect.node_kind) {
            case InspectNodeKind::StructScalar:
                renderStructScalar(ui, session, root, path, inspect, list_cols_mask, on_drill);
                break;
            case InspectNodeKind::StructArray:
                renderStructArray(ui, inspect, col_widths, on_drill);
                break;
            case InspectNodeKind::CellArray:
                renderCellElementList(ui, inspect, list_cols_mask, on_drill);
                break;
            case InspectNodeKind::Table:
                renderTableColumnSummary(ui, inspect, list_cols_mask, on_drill);
                break;
            case InspectNodeKind::MatrixOrScalar:
            default:
                break;
        }
    }
}

} // namespace numkit::ide
