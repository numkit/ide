#include <numkit/ide/views/panels/workspace_panel.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/surfaces/card.hpp>
#include <keel/format.h>
#include <keel/math.h>
#include <keel/utf8.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

namespace {

[[nodiscard]] bool containsCaseInsensitive(keel::StringRef hay, keel::StringRef needle) noexcept {
    if (needle.empty()) return true;
    return keel::utf8_find_case_insensitive(hay, needle) != keel::kInvalidIndex;
}

} // namespace

WorkspacePanel::WorkspacePanel() {
    resetDefaultColumns();
}

void WorkspacePanel::resetDefaultColumns() noexcept {
    m_colsMask = kDefaultWorkspaceColMask;
    m_tableState.columnOrder.clear();
    ++m_tableResetRev;
}

void WorkspacePanel::collectSortedFiltered(
    keel::ArrayRef<WorkspaceVarEntry> all,
    keel::Array<keel::usize>& out_indices
) const {
    out_indices.clear();
    out_indices.reserve(all.size());
    for (keel::usize i = 0u; i < all.size(); ++i) {
        if (m_filter.empty() ||
            containsCaseInsensitive(all[i].name.as_ref(), m_filter.as_ref()) ||
            containsCaseInsensitive(all[i].class_name.as_ref(), m_filter.as_ref())) {
            out_indices.push_back(i);
        }
    }
    sortVarEntryIndices(all, out_indices, m_sortKey, m_sortAsc, false);
}

void WorkspacePanel::render(
    guikit::Context& ui,
    EngineSession& session,
    InspectCallback on_inspect,
    DeleteNotifyCallback on_deleted,
    InspectCallback on_inspect_in_window
) {
    const keel::ArrayRef<WorkspaceVarEntry> all_vars = session.workspace();

    if (auto root = guikit::Column(ui, {
        .gap = 6.0f,
        .padding = guikit::Padding::All(6.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        // ── 1. Compact Single-Row Filter + Refresh / Clear Icon Actions ─────
        if (auto filter_row = guikit::Row(ui, {
            .gap = 4.0f,
            .align = guikit::Alignment::Center,
            .width = guikit::SizeMode::Stretch
        })) {
            guikit::InputFieldOptions filter_opts;
            filter_opts.placeholder = "Filter variables...";
            filter_opts.prefix.icon = guikit::Icon::Search();
            filter_opts.clearable = true;
            filter_opts.size = guikit::UiSize::Sm;
            filter_opts.width = guikit::SizeMode::Stretch;
            keel::discard(guikit::InputField(ui, m_filter, filter_opts));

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
                .disabled = !session.isConnected() || all_vars.empty(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost,
                .variant = guikit::UiVariant::Danger
            })) {
                keel::discard(session.resetWorkspace());
            }
        }

        keel::Array<keel::usize> visible_idx;
        collectSortedFiltered(all_vars, visible_idx);

        keel::Arena& arena = ui.GetArena();
        keel::String pending_inspect;
        keel::String pending_inspect_window;
        keel::String pending_dup;
        keel::String pending_del;

        auto emitVarContextMenu = [&](guikit::MenuScope& menu, const WorkspaceVarEntry& entry) {
            if (menu.Item("Inspect Variable", {.icon = guikit::Icon::ArrowRight()})) {
                pending_inspect = entry.name.clone();
            }
            if (on_inspect_in_window) {
                if (menu.Item("Inspect in New Window", {.icon = guikit::Icon::ExternalLink()})) {
                    pending_inspect_window = entry.name.clone();
                }
            }
            if (menu.Item("Rename...", {.icon = guikit::Icon::Edit()})) {
                m_renameTarget = entry.name.clone();
                m_renameNewName = entry.name.clone();
                m_renameOpen = true;
            }
            if (menu.Item("Duplicate", {.icon = guikit::Icon::Copy()})) {
                pending_dup = entry.name.clone();
            }
            menu.Separator();
            if (menu.Item("Delete", {.icon = guikit::Icon::Trash(), .variant = guikit::UiVariant::Danger})) {
                pending_del = entry.name.clone();
            }
        };

        // ── 2. Workspace Table View (clickable header sort + header/body RMB menus) ─
        {
            VarTableBuiltColumns built{};
            buildVarTableColumns(
                {.title = "Name", .width = 86.0f, .minWidth = 60.0f, .sortable = true},
                m_colsMask,
                false,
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
            topts.hoverableRows = true;
            topts.emptyText = session.isConnected() ? "(workspace empty)" : "(engine disconnected)";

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
                            emitVarContextMenu(menu, entry);
                        }
                    }

                    if (pending_inspect.empty() &&
                        ui.IsFocused(tbl_id) &&
                        !ui.WantsTextInput() &&
                        m_tableState.selectedRow >= 0 &&
                        keel::as<keel::usize>(m_tableState.selectedRow) < visible_idx.size() &&
                        ui.ConsumeKey(guikit::Key::Enter)) {
                        pending_inspect = all_vars[visible_idx[keel::as<keel::usize>(m_tableState.selectedRow)]].name.clone();
                    }
                }
            }

            // Right-click on the sticky column header opens column chooser & Sort By context menu.
            bool hdr_right_clicked = false;
            if (renderVarTableHeaderContextMenu(
                ui, tbl_id, tbl_rect, kVarTableHeaderHeight, row_right_clicked,
                "Name", m_colsMask, m_sortKey, m_sortAsc, kDefaultWorkspaceColMask, &hdr_right_clicked
            )) {
                resetDefaultColumns();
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
                if (body_menu.Item("Refresh Workspace", {
                    .icon = guikit::Icon::Refresh(),
                    .disabled = !session.isConnected()
                })) {
                    keel::discard(session.refreshWorkspace());
                }
                if (auto col_sub = body_menu.SubMenu("Columns")) {
                    emitVarTableColumnsMenuItems(col_sub, m_colsMask);
                    clampHiddenVarTableSortKey(m_colsMask, m_sortKey);
                }
                if (auto sort_sub = body_menu.SubMenu("Sort By")) {
                    const SortKey prev_sort = m_sortKey;
                    emitVarTableSortMenuItems(sort_sub, "Name", m_sortKey, m_sortAsc);
                    if (m_sortKey != prev_sort) {
                        ensureSortKeyColumnVisible(m_colsMask, m_sortKey);
                    }
                }
                body_menu.Separator();
                if (body_menu.Item("Clear Workspace", {
                    .icon = guikit::Icon::Trash(),
                    .variant = guikit::UiVariant::Danger,
                    .disabled = !session.isConnected() || all_vars.empty()
                })) {
                    keel::discard(session.resetWorkspace());
                }
            }
        }

        if (!pending_inspect.empty() && on_inspect) {
            on_inspect(pending_inspect.as_ref());
        }
        if (!pending_inspect_window.empty() && on_inspect_in_window) {
            on_inspect_in_window(pending_inspect_window.as_ref());
        }
        if (!pending_dup.empty()) {
            MutateVarRequest req;
            req.kind = MutateKind::DuplicateVar;
            req.target_name = pending_dup.clone();
            req.new_name = keel::format("{}_copy", pending_dup);
            keel::discard(session.mutateVar(req));
        }
        if (!pending_del.empty()) {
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
                    .gap = 10.0f,
                    .padding = guikit::Padding::All(16.0f),
                    .width = 340.0f,
                    .surface = guikit::SurfaceRole::Raised
                })) {
                    guikit::Heading(ui, {.label = ui.Format("Rename variable '{}'", m_renameTarget)});
                    const guikit::Response rn_res = guikit::InputField(ui, m_renameNewName, {
                        .placeholder = "New variable name...",
                        .selectAllOnFocus = true
                    });
                    bool commit = rn_res.submitted;
                    if (auto btns = guikit::Row(ui, {.gap = 8.0f, .justify = guikit::Justify::End})) {
                        if (guikit::Button(ui, "Cancel", {.style = guikit::ButtonStyle::Ghost})) {
                            m_renameOpen = false;
                        }
                        if (guikit::Button(ui, "Rename", {.disabled = m_renameNewName.empty(), .variant = guikit::UiVariant::Primary})) {
                            commit = true;
                        }
                    }
                    if (commit && !m_renameNewName.empty()) {
                        MutateVarRequest req;
                        req.kind = MutateKind::RenameVar;
                        req.target_name = m_renameTarget.clone();
                        req.new_name = m_renameNewName.clone();
                        keel::discard(session.mutateVar(req));
                        if (on_deleted) {
                            on_deleted(m_renameTarget.as_ref());
                        }
                        m_renameOpen = false;
                    }
                }
            }
        }
    }
}

} // namespace numkit::ide
