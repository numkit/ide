#include <numkit/ide/views/panels/workspace_panel.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/surfaces/card.hpp>
#include <keel/algo.h>
#include <keel/format.h>
#include <keel/math.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

namespace {

inline constexpr keel::usize kColCount = 13u;
inline constexpr keel::usize kCoreColCount = 4u;
inline constexpr keel::f32 kTableHeaderHeight = 26.0f;

enum class WsColId : keel::usize {
    Value = 0,
    Size = 1,
    Bytes = 2,
    Class = 3,
    Min = 4,
    Max = 5,
    Range = 6,
    Mean = 7,
    Median = 8,
    Mode = 9,
    Var = 10,
    Std = 11,
    Count = 12
};

struct WsColDef {
    WsColId id;
    WorkspacePanel::SortKey sort_key;
    keel::StringRef title;
    keel::f32 width;
    guikit::Alignment align;
};

inline constexpr WsColDef kColDefs[kColCount] = {
    {WsColId::Value,  WorkspacePanel::SortKey::Value,  "Value",  96.0f, guikit::Alignment::Start},
    {WsColId::Size,   WorkspacePanel::SortKey::Size,   "Size",   68.0f, guikit::Alignment::Start},
    {WsColId::Bytes,  WorkspacePanel::SortKey::Bytes,  "Bytes",  68.0f, guikit::Alignment::End},
    {WsColId::Class,  WorkspacePanel::SortKey::Type,   "Class",  68.0f, guikit::Alignment::Start},
    {WsColId::Min,    WorkspacePanel::SortKey::Min,    "Min",    68.0f, guikit::Alignment::End},
    {WsColId::Max,    WorkspacePanel::SortKey::Max,    "Max",    68.0f, guikit::Alignment::End},
    {WsColId::Range,  WorkspacePanel::SortKey::Range,  "Range",  68.0f, guikit::Alignment::End},
    {WsColId::Mean,   WorkspacePanel::SortKey::Mean,   "Mean",   68.0f, guikit::Alignment::End},
    {WsColId::Median, WorkspacePanel::SortKey::Median, "Median", 68.0f, guikit::Alignment::End},
    {WsColId::Mode,   WorkspacePanel::SortKey::Mode,   "Mode",   68.0f, guikit::Alignment::End},
    {WsColId::Var,    WorkspacePanel::SortKey::Var,    "Var",    68.0f, guikit::Alignment::End},
    {WsColId::Std,    WorkspacePanel::SortKey::Std,    "Std",    68.0f, guikit::Alignment::End},
    {WsColId::Count,  WorkspacePanel::SortKey::Count,  "N",      58.0f, guikit::Alignment::End},
};

[[nodiscard]] bool containsCaseInsensitive(keel::StringRef hay, keel::StringRef needle) noexcept {
    if (needle.empty()) return true;
    if (needle.size() > hay.size()) return false;
    auto lowerAscii = [](char ch) noexcept -> char {
        return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
    };
    const keel::usize limit = hay.size() - needle.size();
    for (keel::usize i = 0u; i <= limit; ++i) {
        bool match = true;
        for (keel::usize j = 0u; j < needle.size(); ++j) {
            if (lowerAscii(hay[i + j]) != lowerAscii(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

[[nodiscard]] keel::StringRef cellTextForColumn(
    const WorkspaceVarEntry& e,
    WsColId col_id,
    keel::Arena& arena
) {
    switch (col_id) {
        case WsColId::Value:  return e.preview.as_ref();
        case WsColId::Size:   return formatDims(e.dims, arena);
        case WsColId::Bytes:  return formatBytes(e.bytes, arena);
        case WsColId::Class:  return e.class_name.as_ref();
        case WsColId::Min:    return formatStat(e.stats.min_val, e.stats.has_basic, arena);
        case WsColId::Max:    return formatStat(e.stats.max_val, e.stats.has_basic, arena);
        case WsColId::Range:  return formatStat(e.stats.max_val - e.stats.min_val, e.stats.has_basic, arena);
        case WsColId::Mean:   return formatStat(e.stats.mean_val, e.stats.has_basic, arena);
        case WsColId::Median: return formatStat(e.stats.median_val, e.stats.has_order, arena);
        case WsColId::Mode:   return formatStat(e.stats.mode_val, e.stats.has_order, arena);
        case WsColId::Var:    return formatStat(e.stats.var_val, e.stats.has_basic, arena);
        case WsColId::Std:    return formatStat(e.stats.std_val, e.stats.has_basic, arena);
        case WsColId::Count:  return e.stats.has_basic
            ? keel::format_arena(arena, "{}", e.stats.finite_count)
            : keel::StringRef("-");
    }
    return {};
}

[[nodiscard]] keel::u64 computeElementCount(const WorkspaceVarEntry& e) noexcept {
    if (e.dims.empty()) {
        return 0u;
    }
    keel::u64 prod = 1u;
    for (keel::usize i = 0u; i < e.dims.size(); ++i) {
        prod *= e.dims[i];
    }
    return prod;
}

[[nodiscard]] bool extractStatForSort(
    const WorkspaceVarEntry& e,
    WorkspacePanel::SortKey key,
    keel::f64& out_val
) noexcept {
    switch (key) {
        case WorkspacePanel::SortKey::Min:
            out_val = e.stats.min_val;
            return e.stats.has_basic && keel::is_finite(out_val);
        case WorkspacePanel::SortKey::Max:
            out_val = e.stats.max_val;
            return e.stats.has_basic && keel::is_finite(out_val);
        case WorkspacePanel::SortKey::Range:
            out_val = e.stats.max_val - e.stats.min_val;
            return e.stats.has_basic && keel::is_finite(out_val);
        case WorkspacePanel::SortKey::Mean:
            out_val = e.stats.mean_val;
            return e.stats.has_basic && keel::is_finite(out_val);
        case WorkspacePanel::SortKey::Median:
            out_val = e.stats.median_val;
            return e.stats.has_order && keel::is_finite(out_val);
        case WorkspacePanel::SortKey::Mode:
            out_val = e.stats.mode_val;
            return e.stats.has_order && keel::is_finite(out_val);
        case WorkspacePanel::SortKey::Var:
            out_val = e.stats.var_val;
            return e.stats.has_basic && keel::is_finite(out_val);
        case WorkspacePanel::SortKey::Std:
            out_val = e.stats.std_val;
            return e.stats.has_basic && keel::is_finite(out_val);
        case WorkspacePanel::SortKey::Count:
            out_val = keel::as<keel::f64>(e.stats.finite_count);
            return e.stats.has_basic;
        default:
            out_val = 0.0;
            return false;
    }
}

} // namespace

WorkspacePanel::WorkspacePanel() {
    resetDefaultColumns();
}

void WorkspacePanel::resetDefaultColumns() noexcept {
    m_showCols.fill(false);
    m_showCols[0u] = true; // Value
    m_showCols[1u] = true; // Size
    m_showCols[3u] = true; // Class
    m_showCols[4u] = true; // Min
    m_showCols[5u] = true; // Max
    m_tableState.columnOrder.clear();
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

    keel::sort(out_indices.begin(), out_indices.end(), [&](keel::usize a_idx, keel::usize b_idx) {
        const WorkspaceVarEntry& a = all[a_idx];
        const WorkspaceVarEntry& b = all[b_idx];
        keel::i32 cmp = 0;

        switch (m_sortKey) {
            case SortKey::Value:
                if (a.preview != b.preview) {
                    cmp = (a.preview < b.preview) ? -1 : 1;
                }
                break;
            case SortKey::Size: {
                const keel::u64 na = computeElementCount(a);
                const keel::u64 nb = computeElementCount(b);
                if (na != nb) {
                    cmp = (na < nb) ? -1 : 1;
                } else if (a.bytes != b.bytes) {
                    cmp = (a.bytes < b.bytes) ? -1 : 1;
                }
                break;
            }
            case SortKey::Bytes:
                if (a.bytes != b.bytes) {
                    cmp = (a.bytes < b.bytes) ? -1 : 1;
                }
                break;
            case SortKey::Type:
                if (a.class_name != b.class_name) {
                    cmp = (a.class_name < b.class_name) ? -1 : 1;
                }
                break;
            case SortKey::Min:
            case SortKey::Max:
            case SortKey::Range:
            case SortKey::Mean:
            case SortKey::Median:
            case SortKey::Mode:
            case SortKey::Var:
            case SortKey::Std:
            case SortKey::Count: {
                keel::f64 va = 0.0;
                keel::f64 vb = 0.0;
                const bool ha = extractStatForSort(a, m_sortKey, va);
                const bool hb = extractStatForSort(b, m_sortKey, vb);
                if (ha != hb) {
                    // Variables with valid numeric statistics always precede non-numeric ones.
                    return ha;
                }
                if (ha && va != vb) {
                    cmp = (va < vb) ? -1 : 1;
                }
                break;
            }
            case SortKey::Name:
            default:
                break;
        }

        if (cmp != 0) {
            return m_sortAsc ? (cmp < 0) : (cmp > 0);
        }
        const keel::i32 name_cmp = (a.name < b.name) ? -1 : ((b.name < a.name) ? 1 : 0);
        return (m_sortKey == SortKey::Name)
            ? (m_sortAsc ? (name_cmp < 0) : (name_cmp > 0))
            : (name_cmp < 0);
    });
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
            (void)guikit::InputField(ui, m_filter, filter_opts);

            if (guikit::Button(ui, {
                .icon = guikit::Icon::Refresh(),
                .square = true,
                .tooltip = "Refresh workspace",
                .disabled = !session.isConnected(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                (void)session.refreshWorkspace();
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
                (void)session.resetWorkspace();
            }
        }

        keel::Array<keel::usize> visible_idx;
        collectSortedFiltered(all_vars, visible_idx);

        keel::Arena& arena = ui.GetArena();
        keel::String pending_inspect;
        keel::String pending_inspect_window;
        keel::String pending_dup;
        keel::String pending_del;

        auto emitColumnsMenuItems = [&](guikit::MenuScope& menu) {
            // Core columns (Value, Size, Bytes, Class) directly at top level;
            // all 9 statistics (Min, Max, Range, Mean, Median, Mode, Var, Std, N) in Statistics submenu.
            for (keel::usize i = 0u; i < kCoreColCount; ++i) {
                (void)menu.Checkbox(kColDefs[i].title, m_showCols[i], {.keepOpen = true});
            }
            if (auto stats_sub = menu.SubMenu("Statistics")) {
                for (keel::usize i = kCoreColCount; i < kColCount; ++i) {
                    (void)stats_sub.Checkbox(kColDefs[i].title, m_showCols[i], {.keepOpen = true});
                }
            }
        };

        auto emitSortMenuItems = [&](guikit::MenuScope& menu) {
            (void)menu.Radio("Name", m_sortKey, SortKey::Name);
            for (keel::usize i = 0u; i < kCoreColCount; ++i) {
                (void)menu.Radio(kColDefs[i].title, m_sortKey, kColDefs[i].sort_key);
            }
            if (auto stats_sub = menu.SubMenu("Statistics")) {
                for (keel::usize i = kCoreColCount; i < kColCount; ++i) {
                    (void)stats_sub.Radio(kColDefs[i].title, m_sortKey, kColDefs[i].sort_key);
                }
            }
            menu.Separator();
            (void)menu.Checkbox("Ascending", m_sortAsc, {.keepOpen = true});
        };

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
            keel::Array<guikit::TableColumn> cols;
            keel::Array<WsColId> active_col_ids;
            keel::Array<SortKey> col_sort_keys;

            cols.push_back({
                .title = "Name",
                .width = 86.0f,
                .minWidth = 60.0f,
                .sortable = true
            });
            col_sort_keys.push_back(SortKey::Name);

            for (keel::usize i = 0u; i < kColCount; ++i) {
                if (m_showCols[i]) {
                    cols.push_back({
                        .title = kColDefs[i].title,
                        .width = kColDefs[i].width,
                        .minWidth = 54.0f,
                        .align = kColDefs[i].align,
                        .sortable = true
                    });
                    active_col_ids.push_back(kColDefs[i].id);
                    col_sort_keys.push_back(kColDefs[i].sort_key);
                }
            }

            // Synchronize bound TableViewState sort indicator with active SortKey & direction.
            keel::i32 resolved_sort_col = -1;
            for (keel::usize c = 0u; c < col_sort_keys.size(); ++c) {
                if (col_sort_keys[c] == m_sortKey) {
                    resolved_sort_col = keel::as<keel::i32>(c);
                    break;
                }
            }
            m_tableState.sortColumn = resolved_sort_col;
            m_tableState.sortDirection = (resolved_sort_col >= 0)
                ? (m_sortAsc ? guikit::TableSortDirection::Ascending : guikit::TableSortDirection::Descending)
                : guikit::TableSortDirection::None;

            guikit::TableOptions topts;
            topts.totalRows = visible_idx.size();
            topts.headerHeight = kTableHeaderHeight;
            topts.size = guikit::UiSize::Sm;
            topts.stickyHeader = true;
            topts.striped = true;
            topts.gridLines = true;
            topts.hoverableRows = true;
            topts.emptyText = session.isConnected() ? "(workspace empty)" : "(engine disconnected)";

            guikit::Rect tbl_rect{};
            guikit::Id tbl_id{guikit::Id::Null()};
            bool row_right_clicked = false;

            if (auto tbl = guikit::Table(ui, m_tableState, cols.as_ref(), topts)) {
                tbl_rect = tbl.GetResponse().rect;
                tbl_id = tbl.GetResponse().id;

                if (tbl.SortChanged() &&
                    tbl.SortedColumn() >= 0 &&
                    keel::as<keel::usize>(tbl.SortedColumn()) < col_sort_keys.size()) {
                    m_sortKey = col_sort_keys[keel::as<keel::usize>(tbl.SortedColumn())];
                    m_sortAsc = (tbl.SortDirection() != guikit::TableSortDirection::Descending);
                }

                while (auto row = tbl.NextRow()) {
                    const WorkspaceVarEntry& entry = all_vars[visible_idx[row.RowIndex()]];
                    tbl.TextCellAt(0u, entry.name.as_ref(), {});
                    for (keel::usize c = 0u; c < active_col_ids.size(); ++c) {
                        tbl.TextCellAt(1u + c, cellTextForColumn(entry, active_col_ids[c], arena), {});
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

            // Right-click on the sticky column header opens column chooser & Sort By context menu.
            const keel::f32 hdr_h = keel::min(kTableHeaderHeight, tbl_rect.h);
            const guikit::Rect hdr_rect{tbl_rect.x, tbl_rect.y, tbl_rect.w, hdr_h};
            guikit::Response hdr_res{};
            hdr_res.rect = hdr_rect;
            hdr_res.rightClicked = !row_right_clicked &&
                                   hdr_rect.w > 1.0f &&
                                   hdr_rect.h > 1.0f &&
                                   ui.IsRectHovered(tbl_id, hdr_rect) &&
                                   ui.IsRightMouseClicked();
            if (auto hdr_menu = guikit::ContextMenuOnRightClick(ui, hdr_res, {.size = guikit::UiSize::Sm})) {
                emitColumnsMenuItems(hdr_menu);
                hdr_menu.Separator();
                if (auto sort_sub = hdr_menu.SubMenu("Sort By")) {
                    emitSortMenuItems(sort_sub);
                }
                hdr_menu.Separator();
                if (hdr_menu.Item("Reset Default Columns")) {
                    resetDefaultColumns();
                }
            }

            // Right-click on empty table space below rows opens Workspace actions + Columns / Sort submenus.
            const guikit::Rect body_rect{
                tbl_rect.x,
                tbl_rect.y + hdr_h,
                tbl_rect.w,
                keel::max(0.0f, tbl_rect.h - hdr_h)
            };
            guikit::Response body_res{};
            body_res.rect = body_rect;
            body_res.rightClicked = !row_right_clicked &&
                                    !hdr_res.rightClicked &&
                                    body_rect.w > 1.0f &&
                                    body_rect.h > 1.0f &&
                                    ui.IsRectHovered(tbl_id, body_rect) &&
                                    ui.IsRightMouseClicked();
            if (auto body_menu = guikit::ContextMenuOnRightClick(ui, body_res, {.size = guikit::UiSize::Sm})) {
                if (body_menu.Item("Refresh Workspace", {
                    .icon = guikit::Icon::Refresh(),
                    .disabled = !session.isConnected()
                })) {
                    (void)session.refreshWorkspace();
                }
                if (auto col_sub = body_menu.SubMenu("Columns")) {
                    emitColumnsMenuItems(col_sub);
                }
                if (auto sort_sub = body_menu.SubMenu("Sort By")) {
                    emitSortMenuItems(sort_sub);
                }
                body_menu.Separator();
                if (body_menu.Item("Clear Workspace", {
                    .icon = guikit::Icon::Trash(),
                    .variant = guikit::UiVariant::Danger,
                    .disabled = !session.isConnected() || all_vars.empty()
                })) {
                    (void)session.resetWorkspace();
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
            (void)session.mutateVar(req);
        }
        if (!pending_del.empty()) {
            MutateVarRequest req;
            req.kind = MutateKind::DeleteVar;
            req.target_name = pending_del.clone();
            (void)session.mutateVar(req);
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
                        (void)session.mutateVar(req);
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
