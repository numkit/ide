#include <numkit/ide/views/widgets/workspace_table_widget.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/header_bar.hpp>
#include <guikit/surfaces/status_bar.hpp>
#include <keel/format.h>
#include <keel/math.h>
#include <keel/utf8.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

namespace {

[[nodiscard]] bool containsCaseInsensitiveWs(keel::StringRef hay, keel::StringRef needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    return keel::utf8_find_case_insensitive(hay, needle) != keel::kInvalidIndex;
}

[[nodiscard]] keel::StringRef trimAsciiWs(keel::StringRef s) noexcept {
    keel::usize lo = 0u;
    keel::usize hi = s.size();
    while (lo < hi && (s[lo] == ' ' || s[lo] == '\t' || s[lo] == '\r' || s[lo] == '\n')) {
        ++lo;
    }
    while (hi > lo && (s[hi - 1u] == ' ' || s[hi - 1u] == '\t' || s[hi - 1u] == '\r' || s[hi - 1u] == '\n')) {
        --hi;
    }
    return s.substr(lo, hi - lo);
}

[[nodiscard]] constexpr bool isAsciiAlphaWs(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

[[nodiscard]] constexpr bool isAsciiDigitWs(char c) noexcept {
    return c >= '0' && c <= '9';
}

[[nodiscard]] bool isValidMatlabIdentifierWs(keel::StringRef s) noexcept {
    if (s.empty() || s.size() > 63u || !isAsciiAlphaWs(s[0u])) {
        return false;
    }
    for (keel::usize i = 1u; i < s.size(); ++i) {
        const char c = s[i];
        if (!isAsciiAlphaWs(c) && !isAsciiDigitWs(c) && c != '_') {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool workspaceContainsNameWs(keel::ArrayRef<WorkspaceVarEntry> all, keel::StringRef name) noexcept {
    for (keel::usize i = 0u; i < all.size(); ++i) {
        if (all[i].name.as_ref() == name) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] keel::String makeUniqueDuplicateNameWs(
    keel::ArrayRef<WorkspaceVarEntry> all,
    keel::StringRef base_name
) {
    keel::String cand = keel::format("{}_copy", base_name);
    if (!workspaceContainsNameWs(all, cand.as_ref())) {
        return cand;
    }
    for (keel::u32 suffix = 2u; suffix <= 999u; ++suffix) {
        cand = keel::format("{}_copy{}", base_name, suffix);
        if (!workspaceContainsNameWs(all, cand.as_ref())) {
            return cand;
        }
    }
    return cand;
}

} // namespace

void WorkspaceTableWidget::collectSortedFiltered(
    keel::ArrayRef<WorkspaceVarEntry> all,
    keel::Array<keel::usize>& out_indices
) const {
    out_indices.clear();
    out_indices.reserve(all.size());
    const keel::StringRef filter_q = trimAsciiWs(m_filter.as_ref());
    for (keel::usize i = 0u; i < all.size(); ++i) {
        if (filter_q.empty() ||
            containsCaseInsensitiveWs(all[i].name.as_ref(), filter_q) ||
            containsCaseInsensitiveWs(all[i].class_name.as_ref(), filter_q)) {
            out_indices.push_back(i);
        }
    }
    sortVarEntryIndices(all, out_indices, m_sortKey, m_sortAsc, false);
}

void WorkspaceTableWidget::renderFilterAndActionControls(
    guikit::Context& ui,
    EngineSession& session,
    guikit::AxisSize filter_width
) {
    const keel::ArrayRef<WorkspaceVarEntry> all_vars = session.workspace();

    guikit::InputFieldOptions filter_opts;
    filter_opts.placeholder = "Filter variables...";
    filter_opts.prefix.icon = guikit::Icon::Search();
    filter_opts.clearable = true;
    filter_opts.blurOnCancel = m_filter.empty();
    filter_opts.size = guikit::UiSize::Sm;
    filter_opts.width = filter_width;
    const guikit::Response filter_res = guikit::InputField(ui, m_filter, filter_opts);
    if (filter_res.focused && !m_filter.empty() && ui.ConsumeKey(guikit::Key::Escape)) {
        m_filter.clear();
        ui.SetTextEditBuffer(filter_res.id, "");
        ui.SetTextEditCursor(filter_res.id, 0u, 0u);
        ui.RequestRepaint(2);
    }

    if (guikit::Button(ui, {
        .icon = guikit::Icon::Refresh(),
        .square = true,
        .tooltip = "Refresh workspace",
        .disabled = !session.isConnected(),
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Ghost
    })) {
        keel::discard(session.refreshWorkspace());
    }

    if (guikit::Button(ui, {
        .icon = guikit::Icon::Trash(),
        .square = true,
        .tooltip = "Clear all workspace variables",
        .disabled = !session.isConnected() || session.isBusy() || all_vars.empty(),
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Ghost,
        .variant = guikit::UiVariant::Danger
    })) {
        keel::discard(session.resetWorkspace());
    }
}

bool WorkspaceTableWidget::renderTable(
    guikit::Context& ui,
    EngineSession& session,
    keel::u32& cols_mask,
    keel::u32 default_cols_mask,
    bool inspector_layout,
    InspectCallback on_inspect,
    DeleteNotifyCallback on_deleted,
    InspectCallback on_inspect_in_window
) {
    const keel::ArrayRef<WorkspaceVarEntry> all_vars = session.workspace();
    keel::Array<keel::usize> visible_idx;
    collectSortedFiltered(all_vars, visible_idx);

    keel::Arena& arena = ui.GetArena();
    keel::String pending_inspect;
    keel::String pending_inspect_window;
    keel::String pending_dup;
    keel::String pending_del;

    const bool connected = session.isConnected();
    const bool can_mutate = connected && !session.isBusy();
    bool pending_open_ws_inspector = false;

    auto emitVarContextMenu = [&](guikit::MenuScope& menu, const WorkspaceVarEntry& entry) {
        if (menu.Item("Inspect Variable", {
            .icon = guikit::Icon::ArrowRight(),
            .disabled = !connected
        })) {
            pending_inspect = entry.name.clone();
        }
        if (on_inspect_in_window) {
            if (menu.Item("Open in Separate Window", {
                .icon = guikit::Icon::ExternalLink(),
                .disabled = !connected
            })) {
                pending_inspect_window = entry.name.clone();
            }
        }
        if (menu.Item("Rename...", {
            .icon = guikit::Icon::Edit(),
            .disabled = !can_mutate
        })) {
            m_renameTarget = entry.name.clone();
            m_renameNewName = entry.name.clone();
            m_renameOpen = true;
            m_renameNeedsFocus = true;
        }
        if (menu.Item("Duplicate", {
            .icon = guikit::Icon::Copy(),
            .disabled = !can_mutate
        })) {
            pending_dup = entry.name.clone();
        }
        menu.Separator();
        if (menu.Item("Delete", {
            .icon = guikit::Icon::Trash(),
            .variant = guikit::UiVariant::Danger,
            .disabled = !can_mutate
        })) {
            pending_del = entry.name.clone();
        }
    };

    bool did_reset_defaults = false;
    {
        VarTableBuiltColumns built{};
        buildVarTableColumns(
            {
                .title = "Name",
                .width = inspector_layout ? 140.0f : 86.0f,
                .minWidth = inspector_layout ? 80.0f : 60.0f,
                .sortable = true
            },
            cols_mask,
            inspector_layout,
            built
        );
        syncVarTableSortState(m_tableState, built.sort_keys.as_ref(), m_sortKey, m_sortAsc);

        guikit::TableOptions topts;
        topts.totalRows = visible_idx.size();
        topts.headerHeight = kVarTableHeaderHeight;
        topts.size = guikit::UiSize::Sm;
        topts.stickyHeader = true;
        topts.striped = true;
        topts.gridLines = true;
        topts.selectable = false;
        topts.hoverableRows = true;
        topts.emptyText = !session.isConnected()
            ? "Engine disconnected"
            : (all_vars.empty() ? "Workspace is empty" : "No matching variables");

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
                    const WorkspaceVarEntry& entry = all_vars[visible_idx[row.RowIndex()]];
                    tbl.TextCellAt(0u, entry.name.as_ref(), {});
                    for (keel::usize c = 0u; c < built.active_col_indices.size(); ++c) {
                        tbl.TextCellAt(1u + c, formatVarTableCell(entry, built.active_col_indices[c], arena), {});
                    }
                    if (row.DoubleClicked()) {
                        pending_inspect = entry.name.clone();
                    }
                    const guikit::Response row_res = row.GetResponse();
                    if (row_res.rightClicked) {
                        row_right_clicked = true;
                    }
                    if (auto menu = guikit::ContextMenuOnRightClick(ui, row_res, {.size = guikit::UiSize::Sm})) {
                        tbl.HighlightRow(row.RowIndex());
                        emitVarContextMenu(menu, entry);
                    }
                }
            }
        }

        // Right-click on the sticky column header opens column chooser & Sort By context menu.
        bool hdr_right_clicked = false;
        if (renderVarTableHeaderContextMenu(
            ui, tbl_id, tbl_rect, kVarTableHeaderHeight, row_right_clicked,
            "Name", cols_mask, m_sortKey, m_sortAsc, default_cols_mask, &hdr_right_clicked
        )) {
            cols_mask = default_cols_mask;
            resetTableColumnsState();
            did_reset_defaults = true;
        }

        // Right-click on empty table space below rows opens Workspace actions + Columns / Sort submenus.
        const keel::f32 hdr_h = keel::min(kVarTableHeaderHeight, tbl_rect.h);
        const guikit::Rect body_rect{
            tbl_rect.x,
            tbl_rect.y + hdr_h,
            tbl_rect.w,
            keel::max(0.0f, tbl_rect.h - hdr_h)
        };
        guikit::Response body_res{};
        body_res.rect = body_rect;
        body_res.rightClicked = !row_right_clicked &&
                                !hdr_right_clicked &&
                                body_rect.w > 1.0f &&
                                body_rect.h > 1.0f &&
                                ui.IsRectHovered(tbl_id, body_rect) &&
                                ui.IsRightMouseClicked();
        if (auto body_menu = guikit::ContextMenuOnRightClick(ui, body_res, {.size = guikit::UiSize::Sm})) {
            if (!inspector_layout && on_inspect) {
                if (body_menu.Item("Open Workspace", {
                    .icon = guikit::Icon::Table(),
                    .disabled = !connected
                })) {
                    pending_open_ws_inspector = true;
                }
                body_menu.Separator();
            }
            if (body_menu.Item("Refresh Workspace", {
                .icon = guikit::Icon::Refresh(),
                .disabled = !connected
            })) {
                keel::discard(session.refreshWorkspace());
            }
            if (auto col_sub = body_menu.SubMenu("Columns")) {
                emitVarTableColumnsMenuItems(col_sub, cols_mask);
                clampHiddenVarTableSortKey(cols_mask, m_sortKey);
            }
            if (auto sort_sub = body_menu.SubMenu("Sort By")) {
                const SortKey prev_sort = m_sortKey;
                emitVarTableSortMenuItems(sort_sub, "Name", m_sortKey, m_sortAsc);
                if (m_sortKey != prev_sort) {
                    ensureSortKeyColumnVisible(cols_mask, m_sortKey);
                }
            }
            body_menu.Separator();
            if (body_menu.Item("Clear Workspace", {
                .icon = guikit::Icon::Trash(),
                .variant = guikit::UiVariant::Danger,
                .disabled = !can_mutate || all_vars.empty()
            })) {
                keel::discard(session.resetWorkspace());
            }
        }
    }

    if (pending_open_ws_inspector && on_inspect) {
        on_inspect({});
    }
    if (!pending_inspect.empty() && on_inspect) {
        on_inspect(pending_inspect.as_ref());
    }
    if (!pending_inspect_window.empty() && on_inspect_in_window) {
        on_inspect_in_window(pending_inspect_window.as_ref());
    }
    if (!pending_dup.empty() && can_mutate) {
        MutateVarRequest req;
        req.kind = MutateKind::DuplicateVar;
        req.target_name = pending_dup.clone();
        req.new_name = makeUniqueDuplicateNameWs(all_vars, pending_dup.as_ref());
        keel::discard(session.mutateVar(req));
    }
    if (!pending_del.empty() && can_mutate) {
        MutateVarRequest req;
        req.kind = MutateKind::DeleteVar;
        req.target_name = pending_del.clone();
        keel::discard(session.mutateVar(req));
        if (on_deleted) {
            on_deleted(pending_del.as_ref());
        }
    }

    if (m_renameOpen) {
        if (auto modal = guikit::Modal(ui, m_renameOpen)) {
            if (auto card = guikit::Card(ui, {
                .gap = 0.0f,
                .padding = guikit::Padding::All(0.0f),
                .width = 360.0f,
                .surface = guikit::SurfaceRole::Window,
                .clipChildren = true
            })) {
                if (auto hb = guikit::HeaderBar(ui, {
                    .title = ui.Format("Rename variable '{}'", m_renameTarget),
                    .showWindowTitle = false,
                    .showWindowControls = false,
                    .bindToWindow = false,
                    .allowDrag = false,
                    .allowDoubleClickMaximize = false,
                    .size = guikit::UiSize::Sm
                })) {
                    hb.Spacer();
                    if (hb.CaptionButton({.kind = guikit::WindowControlKind::Close, .tooltip = "Close (Esc)"})) {
                        m_renameOpen = false;
                    }
                }
                if (auto body = guikit::Column(ui, {.gap = 10.0f, .padding = guikit::Padding::All(14.0f), .width = guikit::SizeMode::Stretch})) {

                const keel::StringRef trimmed_new = trimAsciiWs(m_renameNewName.as_ref());
                const bool valid_ident = isValidMatlabIdentifierWs(trimmed_new);
                const bool unchanged = (trimmed_new == m_renameTarget.as_ref());
                const bool name_collision = !unchanged && workspaceContainsNameWs(all_vars, trimmed_new);
                const bool has_error = !trimmed_new.empty() && (!valid_ident || name_collision);
                const bool can_commit = can_mutate && valid_ident && !unchanged && !name_collision;

                const guikit::Response rn_res = guikit::InputField(ui, m_renameNewName, {
                    .placeholder = "New variable name...",
                    .selectAllOnFocus = true,
                    .status = has_error ? guikit::UiVariant::Danger : guikit::UiVariant::Default
                });
                if (m_renameNeedsFocus && rn_res.id.IsValid()) {
                    ui.RequestFocus(rn_res.id);
                    m_renameNeedsFocus = false;
                }
                if (!trimmed_new.empty() && !valid_ident) {
                    guikit::Text(
                        ui,
                        "Use a valid identifier (letter followed by letters, digits, or '_', max 63 chars).",
                        {.role = guikit::TextRole::BodySmall, .variant = guikit::UiVariant::Danger}
                    );
                } else if (name_collision) {
                    guikit::Text(
                        ui,
                        ui.Format("Variable '{}' already exists in the workspace.", trimmed_new),
                        {.role = guikit::TextRole::BodySmall, .variant = guikit::UiVariant::Danger}
                    );
                }

                bool commit = rn_res.submitted && can_commit;
                if (auto btns = guikit::Row(ui, {.gap = 8.0f, .justify = guikit::Justify::End})) {
                    if (guikit::Button(ui, "Cancel", {.style = guikit::ButtonStyle::Ghost})) {
                        m_renameOpen = false;
                        m_renameNeedsFocus = false;
                    }
                    if (guikit::Button(ui, "Rename", {.disabled = !can_commit, .variant = guikit::UiVariant::Primary})) {
                        commit = true;
                    }
                }
                if (commit && can_commit) {
                    MutateVarRequest req;
                    req.kind = MutateKind::RenameVar;
                    req.target_name = m_renameTarget.clone();
                    req.new_name = keel::String::from(trimmed_new);
                    keel::discard(session.mutateVar(req));
                    if (on_deleted) {
                        on_deleted(m_renameTarget.as_ref());
                    }
                    m_renameOpen = false;
                    m_renameNeedsFocus = false;
                }
                }
            }
        }
        if (!m_renameOpen) {
            m_renameNeedsFocus = false;
        }
    }

    return did_reset_defaults;
}

void WorkspaceTableWidget::renderStatusBar(
    guikit::Context& ui,
    const EngineSession& session,
    keel::StringRef window_metrics_text
) const {
    const keel::ArrayRef<WorkspaceVarEntry> all_vars = session.workspace();
    keel::Array<keel::usize> visible_idx;
    collectSortedFiltered(all_vars, visible_idx);

    keel::u64 total_bytes = 0u;
    for (keel::usize i = 0u; i < all_vars.size(); ++i) {
        total_bytes += all_vars[i].bytes;
    }
    keel::u64 vis_bytes = 0u;
    for (keel::usize i = 0u; i < visible_idx.size(); ++i) {
        vis_bytes += all_vars[visible_idx[i]].bytes;
    }

    keel::Arena& arena = ui.GetArena();
    if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
        if (!session.isConnected()) {
            sb.Segment({
                .text = "Disconnected",
                .dotColor = ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Danger),
                .priority = 10
            });
            sb.Separator();
        }
        const keel::usize total_n = all_vars.size();
        const keel::usize vis_n = visible_idx.size();
        const bool filtered = !m_filter.empty();

        if (filtered) {
            sb.Segment({
                .text = ui.Format("{} of {} {}", vis_n, total_n, total_n == 1u ? "variable" : "variables"),
                .priority = 10
            });
        } else {
            sb.Segment({
                .text = ui.Format("{} {}", total_n, total_n == 1u ? "variable" : "variables"),
                .priority = 10
            });
        }

        sb.Separator();
        if (filtered && vis_n != total_n) {
            sb.Segment({
                .text = ui.Format("{} ({} total)", formatBytes(vis_bytes, arena), formatBytes(total_bytes, arena)),
                .priority = 5
            });
        } else {
            sb.Segment({
                .text = formatBytes(total_bytes, arena),
                .priority = 5
            });
        }

        if (m_tableState.selectedRow >= 0 &&
            keel::as<keel::usize>(m_tableState.selectedRow) < vis_n) {
            const WorkspaceVarEntry& sel = all_vars[visible_idx[keel::as<keel::usize>(m_tableState.selectedRow)]];
            const keel::StringRef dims_str = formatDims(sel.dims, arena);
            sb.Separator();
            sb.Segment({
                .text = dims_str.empty()
                    ? ui.Format("{} ({})", sel.name, sel.class_name)
                    : ui.Format("{} ({} {}, {})", sel.name, dims_str, sel.class_name, formatBytes(sel.bytes, arena)),
                .priority = 0
            });
        }

        sb.Spacer();
        if (!window_metrics_text.empty()) {
            sb.Segment({
                .text = window_metrics_text,
                .priority = -1
            });
        }
    }
}

} // namespace numkit::ide
