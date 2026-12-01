#include <numkit/ide/views/workspace_panel.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/actions/menu_button.hpp>
#include <guikit/actions/segmented.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/scroll_area.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/layout/wrap.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/surfaces/card.hpp>
#include <keel/algo.h>
#include <keel/format.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

namespace {

inline constexpr keel::usize kColCount = 10u;

enum class WsColId : keel::usize {
    Value = 0,
    Size = 1,
    Bytes = 2,
    Class = 3,
    Min = 4,
    Max = 5,
    Mean = 6,
    Median = 7,
    Mode = 8,
    Std = 9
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
        case WsColId::Mean:   return formatStat(e.stats.mean_val, e.stats.has_basic, arena);
        case WsColId::Median: return formatStat(e.stats.median_val, e.stats.has_order, arena);
        case WsColId::Mode:   return formatStat(e.stats.mode_val, e.stats.has_order, arena);
        case WsColId::Std:    return formatStat(e.stats.std_val, e.stats.has_basic, arena);
    }
    return {};
}

[[nodiscard]] keel::StringRef sortKeyLabel(WorkspacePanel::SortKey k) noexcept {
    switch (k) {
        case WorkspacePanel::SortKey::Name: return "Name";
        case WorkspacePanel::SortKey::Size: return "Size";
        case WorkspacePanel::SortKey::Type: return "Type";
    }
    return "Name";
}

} // namespace

WorkspacePanel::WorkspacePanel() {
    m_showCols.fill(false);
    m_showCols[0u] = true; // Value
    m_showCols[1u] = true; // Size
    m_showCols[3u] = true; // Class
    m_showCols[4u] = true; // Min
    m_showCols[5u] = true; // Max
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
            case SortKey::Size:
                if (a.bytes != b.bytes) cmp = (a.bytes < b.bytes) ? -1 : 1;
                break;
            case SortKey::Type:
                if (a.class_name != b.class_name) cmp = (a.class_name < b.class_name) ? -1 : 1;
                break;
            case SortKey::Name:
            default:
                break;
        }
        if (cmp == 0) {
            cmp = (a.name < b.name) ? -1 : ((b.name < a.name) ? 1 : 0);
        }
        return m_sortAsc ? (cmp < 0) : (cmp > 0);
    });
}

void WorkspacePanel::render(
    guikit::Context& ui,
    EngineSession& session,
    InspectCallback on_inspect,
    DeleteNotifyCallback on_deleted
) {
    if (auto root = guikit::Column(ui, {
        .gap = 6.0f,
        .padding = guikit::Padding::All(6.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        // ── 1. Search & View Mode Controls ──────────────────────────────────
        if (auto top_row = guikit::Row(ui, {.gap = 6.0f, .align = guikit::Alignment::Center})) {
            guikit::InputFieldOptions filter_opts;
            filter_opts.placeholder = "Filter variables...";
            filter_opts.prefix.icon = guikit::Icon::Search();
            filter_opts.clearable = true;
            filter_opts.size = guikit::UiSize::Sm;
            filter_opts.width = guikit::SizeMode::Stretch;
            guikit::InputField(ui, m_filter, filter_opts);

            const keel::StringRef modes[] = {"List", "Cards"};
            guikit::Segmented(ui, m_viewMode, modes, {.size = guikit::UiSize::Sm});
        }

        if (auto act_row = guikit::Row(ui, {.gap = 6.0f, .align = guikit::Alignment::Center})) {
            if (auto sort_menu = guikit::MenuButton(ui, {
                .text = ui.Format("Sort: {}", sortKeyLabel(m_sortKey)),
                .trailingIcon = guikit::Icon::ChevronDown(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Outline
            })) {
                sort_menu.Radio("Name", m_sortKey, SortKey::Name);
                sort_menu.Radio("Bytes / Size", m_sortKey, SortKey::Size);
                sort_menu.Radio("Class / Type", m_sortKey, SortKey::Type);
                sort_menu.Separator();
                sort_menu.Checkbox("Ascending", m_sortAsc, {.keepOpen = true});
            }

            if (m_viewMode == 0) {
                if (auto col_menu = guikit::MenuButton(ui, {
                    .text = "Columns",
                    .trailingIcon = guikit::Icon::ChevronDown(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline
                })) {
                    const keel::StringRef col_names[kColCount] = {
                        "Value", "Size", "Bytes", "Class", "Min", "Max", "Mean", "Median", "Mode", "Std"
                    };
                    for (keel::usize i = 0u; i < kColCount; ++i) {
                        col_menu.Checkbox(col_names[i], m_showCols[i], {.keepOpen = true});
                    }
                }
            }

            guikit::Spacer(ui);

            if (guikit::Button(ui, {
                .icon = guikit::Icon::Refresh(),
                .square = true,
                .tooltip = "Refresh workspace",
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                (void)session.refreshWorkspace();
            }
            if (guikit::Button(ui, {
                .text = "Clear",
                .icon = guikit::Icon::Trash(),
                .tooltip = "Clear all workspace variables",
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost,
                .variant = guikit::UiVariant::Danger
            })) {
                (void)session.resetWorkspace();
            }
        }

        const keel::ArrayRef<WorkspaceVarEntry> all_vars = session.workspace();
        keel::Array<keel::usize> visible_idx;
        collectSortedFiltered(all_vars, visible_idx);

        keel::Arena& arena = ui.GetArena();
        keel::String pending_inspect;
        keel::String pending_dup;
        keel::String pending_del;

        auto emitVarContextMenu = [&](guikit::MenuScope& menu, const WorkspaceVarEntry& entry) {
            if (menu.Item("Inspect Variable", {.icon = guikit::Icon::ArrowRight()})) {
                pending_inspect = entry.name.clone();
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

        if (m_viewMode == 0) {
            // ── List Table View ─────────────────────────────────────────────
            keel::Array<guikit::TableColumn> cols;
            keel::Array<WsColId> active_col_ids;
            cols.push_back({.title = "Name", .width = 112.0f, .minWidth = 70.0f});

            const struct {
                WsColId id;
                keel::StringRef title;
                keel::f32 width;
                guikit::Align align;
            } defs[kColCount] = {
                {WsColId::Value,  "Value",  130.0f, guikit::Align::Start},
                {WsColId::Size,   "Size",   84.0f,  guikit::Align::Start},
                {WsColId::Bytes,  "Bytes",  78.0f,  guikit::Align::End},
                {WsColId::Class,  "Class",  86.0f,  guikit::Align::Start},
                {WsColId::Min,    "Min",    76.0f,  guikit::Align::End},
                {WsColId::Max,    "Max",    76.0f,  guikit::Align::End},
                {WsColId::Mean,   "Mean",   76.0f,  guikit::Align::End},
                {WsColId::Median, "Median", 76.0f,  guikit::Align::End},
                {WsColId::Mode,   "Mode",   76.0f,  guikit::Align::End},
                {WsColId::Std,    "Std",    76.0f,  guikit::Align::End},
            };

            for (keel::usize i = 0u; i < kColCount; ++i) {
                if (m_showCols[i]) {
                    cols.push_back({
                        .title = defs[i].title,
                        .width = defs[i].width,
                        .minWidth = 54.0f,
                        .align = defs[i].align
                    });
                    active_col_ids.push_back(defs[i].id);
                }
            }

            guikit::TableOptions topts;
            topts.totalRows = visible_idx.size();
            topts.size = guikit::UiSize::Sm;
            topts.stickyHeader = true;
            topts.striped = true;
            topts.gridLines = true;
            topts.hoverableRows = true;
            topts.emptyText = session.isConnected() ? "(workspace empty)" : "(engine disconnected)";

            if (auto tbl = guikit::Table(ui, m_tableState, cols.as_ref(), topts)) {
                while (auto row = tbl.NextRow()) {
                    const WorkspaceVarEntry& entry = all_vars[visible_idx[row.RowIndex()]];
                    tbl.TextCellAt(0u, entry.name.as_ref(), {});
                    for (keel::usize c = 0u; c < active_col_ids.size(); ++c) {
                        tbl.TextCellAt(1u + c, cellTextForColumn(entry, active_col_ids[c], arena), {});
                    }
                    if (row.DoubleClicked()) {
                        pending_inspect = entry.name.clone();
                    }
                    if (auto menu = guikit::ContextMenuOnRightClick(ui, row.GetResponse())) {
                        emitVarContextMenu(menu, entry);
                    }
                }
            }
        } else {
            // ── Cards Grid View ─────────────────────────────────────────────
            if (auto scroll = guikit::ScrollArea(ui, {
                .gap = 6.0f,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch
            })) {
                if (visible_idx.empty()) {
                    guikit::Text(
                        ui,
                        session.isConnected() ? "(workspace empty)" : "(engine disconnected)",
                        {.role = guikit::TextRole::BodySmall, .variant = guikit::UiVariant::Muted}
                    );
                } else if (auto wrap = guikit::Wrap(ui, {
                    .gap = 8.0f,
                    .runGap = 8.0f,
                    .align = guikit::Alignment::Stretch,
                    .width = guikit::SizeMode::Stretch,
                    .height = guikit::SizeMode::Fit
                })) {
                    for (keel::usize vi = 0u; vi < visible_idx.size(); ++vi) {
                        const WorkspaceVarEntry& entry = all_vars[visible_idx[vi]];
                        auto id_scope = ui.IdScope(entry.name.as_ref());
                        if (auto card = guikit::Card(ui, {
                            .gap = 4.0f,
                            .padding = guikit::Padding::All(10.0f),
                            .width = 210.0f,
                            .height = guikit::SizeMode::Fit,
                            .surface = guikit::SurfaceRole::Raised
                        })) {
                            if (auto hdr = guikit::Row(ui, {.gap = 6.0f, .align = guikit::Alignment::Center})) {
                                guikit::Text(ui, entry.name.as_ref(), {.role = guikit::TextRole::LabelLarge});
                                guikit::Spacer(ui);
                                guikit::Tag(ui, entry.class_name.as_ref(), {.size = guikit::UiSize::Xs, .variant = guikit::UiVariant::Info});
                            }
                            guikit::Text(
                                ui,
                                ui.Format("{}  ({})", formatDims(entry.dims, arena), formatBytes(entry.bytes, arena)),
                                {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Secondary}
                            );
                            if (!entry.preview.empty()) {
                                guikit::Text(ui, entry.preview.as_ref(), {.role = guikit::TextRole::CodeSmall});
                            }
                            if (entry.stats.has_basic) {
                                guikit::Text(
                                    ui,
                                    ui.Format("[{} .. {}]",
                                              formatStat(entry.stats.min_val, true, arena),
                                              formatStat(entry.stats.max_val, true, arena)),
                                    {.role = guikit::TextRole::BodySmall, .variant = guikit::UiVariant::Muted}
                                );
                            }
                            if (auto foot = guikit::Row(ui, {.gap = 4.0f, .justify = guikit::Justify::End})) {
                                if (guikit::Button(ui, {
                                    .text = "Inspect",
                                    .size = guikit::UiSize::Xs,
                                    .style = guikit::ButtonStyle::Soft,
                                    .variant = guikit::UiVariant::Primary
                                })) {
                                    pending_inspect = entry.name.clone();
                                }
                            }
                            if (auto menu = guikit::ContextMenuOnRightClick(ui)) {
                                emitVarContextMenu(menu, entry);
                            }
                        }
                    }
                }
            }
        }

        if (!pending_inspect.empty() && on_inspect) {
            on_inspect(pending_inspect.as_ref());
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
