#include <numkit/ide/views/widgets/var_table_columns.hpp>

#include <guikit/actions/menu_button.hpp>
#include <guikit/actions/split_button.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <keel/algo.h>
#include <keel/format.h>
#include <keel/math.h>

namespace numkit::ide {

namespace {

struct VarColLayoutDef {
    VarTableSortKey sort_key;
    keel::f32 width;
    guikit::Alignment align;
};

inline constexpr VarColLayoutDef kVarColLayout[kVarTableColCount] = {
    {VarTableSortKey::Value,  96.0f, guikit::Alignment::Start},
    {VarTableSortKey::Size,   68.0f, guikit::Alignment::Start},
    {VarTableSortKey::Bytes,  68.0f, guikit::Alignment::End},
    {VarTableSortKey::Type,   68.0f, guikit::Alignment::Start},
    {VarTableSortKey::Min,    68.0f, guikit::Alignment::End},
    {VarTableSortKey::Max,    68.0f, guikit::Alignment::End},
    {VarTableSortKey::Range,  68.0f, guikit::Alignment::End},
    {VarTableSortKey::Mean,   68.0f, guikit::Alignment::End},
    {VarTableSortKey::Median, 68.0f, guikit::Alignment::End},
    {VarTableSortKey::Mode,   68.0f, guikit::Alignment::End},
    {VarTableSortKey::Var,    68.0f, guikit::Alignment::End},
    {VarTableSortKey::Std,    68.0f, guikit::Alignment::End},
    {VarTableSortKey::Count,  58.0f, guikit::Alignment::End},
};

[[nodiscard]] keel::u64 computeVarElementCount(const WorkspaceVarEntry& e) noexcept {
    if (e.dims.empty()) {
        return 0u;
    }
    keel::u64 prod = 1u;
    for (keel::usize i = 0u; i < e.dims.size(); ++i) {
        prod *= e.dims[i];
    }
    return prod;
}

[[nodiscard]] bool extractVarStatForSort(
    const WorkspaceVarEntry& e,
    VarTableSortKey key,
    keel::f64& out_val
) noexcept {
    switch (key) {
        case VarTableSortKey::Min:
            out_val = e.stats.min_val;
            return e.stats.has_basic && keel::is_finite(out_val);
        case VarTableSortKey::Max:
            out_val = e.stats.max_val;
            return e.stats.has_basic && keel::is_finite(out_val);
        case VarTableSortKey::Range:
            out_val = e.stats.max_val - e.stats.min_val;
            return e.stats.has_basic && keel::is_finite(out_val);
        case VarTableSortKey::Mean:
            out_val = e.stats.mean_val;
            return e.stats.has_basic && keel::is_finite(out_val);
        case VarTableSortKey::Median:
            out_val = e.stats.median_val;
            return e.stats.has_order && keel::is_finite(out_val);
        case VarTableSortKey::Mode:
            out_val = e.stats.mode_val;
            return e.stats.has_order && keel::is_finite(out_val);
        case VarTableSortKey::Var:
            out_val = e.stats.var_val;
            return e.stats.has_basic && keel::is_finite(out_val);
        case VarTableSortKey::Std:
            out_val = e.stats.std_val;
            return e.stats.has_basic && keel::is_finite(out_val);
        case VarTableSortKey::Count:
            out_val = keel::as<keel::f64>(e.stats.finite_count);
            return e.stats.has_basic;
        default:
            out_val = 0.0;
            return false;
    }
}

} // namespace

void buildVarTableColumns(
    const guikit::TableColumn& primary_col,
    keel::u32 col_mask,
    bool inspector_layout,
    VarTableBuiltColumns& out,
    const guikit::TableColumn* secondary_primary_col
) {
    out.columns.clear();
    out.active_col_indices.clear();
    out.sort_keys.clear();

    out.columns.push_back(primary_col);
    out.sort_keys.push_back(VarTableSortKey::Name);
    if (secondary_primary_col != nullptr) {
        out.columns.push_back(*secondary_primary_col);
        out.sort_keys.push_back(VarTableSortKey::Name);
    }

    for (keel::usize i = 0u; i < kVarTableColCount; ++i) {
        const keel::u32 bit = keel::to_underlying(kVarTableCols[i].flag);
        if ((col_mask & bit) == 0u) {
            continue;
        }
        keel::f32 col_w = kVarColLayout[i].width;
        keel::f32 min_w = 54.0f;
        if (inspector_layout) {
            switch (kVarTableCols[i].flag) {
                case VarTableColFlag::Value:
                    col_w = 220.0f;
                    min_w = 100.0f;
                    break;
                case VarTableColFlag::Size:
                case VarTableColFlag::Class:
                    col_w = 84.0f;
                    min_w = 60.0f;
                    break;
                case VarTableColFlag::Bytes:
                    col_w = 76.0f;
                    min_w = 56.0f;
                    break;
                case VarTableColFlag::Count:
                    col_w = 64.0f;
                    min_w = 48.0f;
                    break;
                default:
                    col_w = 82.0f;
                    min_w = 56.0f;
                    break;
            }
        }
        out.columns.push_back({
            .title = kVarTableCols[i].title,
            .width = col_w,
            .minWidth = min_w,
            .align = kVarColLayout[i].align,
            .sortable = true
        });
        out.active_col_indices.push_back(i);
        out.sort_keys.push_back(kVarColLayout[i].sort_key);
    }
}

void clampHiddenVarTableSortKey(keel::u32 col_mask, VarTableSortKey& sort_key) noexcept {
    if (sort_key == VarTableSortKey::Name) {
        return;
    }
    for (keel::usize i = 0u; i < kVarTableColCount; ++i) {
        if (kVarColLayout[i].sort_key == sort_key) {
            if ((col_mask & keel::to_underlying(kVarTableCols[i].flag)) == 0u) {
                sort_key = VarTableSortKey::Name;
            }
            return;
        }
    }
}

void ensureSortKeyColumnVisible(keel::u32& col_mask, VarTableSortKey sort_key) noexcept {
    if (sort_key == VarTableSortKey::Name) {
        return;
    }
    for (keel::usize i = 0u; i < kVarTableColCount; ++i) {
        if (kVarColLayout[i].sort_key == sort_key) {
            col_mask |= keel::to_underlying(kVarTableCols[i].flag);
            return;
        }
    }
}

keel::StringRef formatVarTableCell(
    const WorkspaceVarEntry& e,
    keel::usize col_idx,
    keel::Arena& arena
) {
    if (col_idx >= kVarTableColCount) {
        return {};
    }
    switch (kVarTableCols[col_idx].flag) {
        case VarTableColFlag::Value:  return e.preview.as_ref();
        case VarTableColFlag::Size:   return formatDims(e.dims, arena);
        case VarTableColFlag::Bytes:  return formatBytes(e.bytes, arena);
        case VarTableColFlag::Class:  return e.class_name.as_ref();
        case VarTableColFlag::Min:    return formatStat(e.stats.min_val, e.stats.has_basic, arena);
        case VarTableColFlag::Max:    return formatStat(e.stats.max_val, e.stats.has_basic, arena);
        case VarTableColFlag::Range:  return formatStat(e.stats.max_val - e.stats.min_val, e.stats.has_basic, arena);
        case VarTableColFlag::Mean:   return formatStat(e.stats.mean_val, e.stats.has_basic, arena);
        case VarTableColFlag::Median: return formatStat(e.stats.median_val, e.stats.has_order, arena);
        case VarTableColFlag::Mode:   return formatStat(e.stats.mode_val, e.stats.has_order, arena);
        case VarTableColFlag::Var:    return formatStat(e.stats.var_val, e.stats.has_basic, arena);
        case VarTableColFlag::Std:    return formatStat(e.stats.std_val, e.stats.has_basic, arena);
        case VarTableColFlag::Count:  return e.stats.has_basic
            ? keel::format_arena(arena, "{}", e.stats.finite_count)
            : keel::StringRef("-");
        case VarTableColFlag::None:
        default:
            return {};
    }
}

void sortVarEntryIndices(
    keel::ArrayRef<WorkspaceVarEntry> entries,
    keel::Array<keel::usize>& indices,
    VarTableSortKey sort_key,
    bool sort_asc,
    bool primary_by_index
) {
    keel::sort(indices.begin(), indices.end(), [&](keel::usize a_idx, keel::usize b_idx) {
        const WorkspaceVarEntry& a = entries[a_idx];
        const WorkspaceVarEntry& b = entries[b_idx];
        keel::i32 cmp = 0;

        switch (sort_key) {
            case VarTableSortKey::Value:
                if (a.preview != b.preview) {
                    cmp = (a.preview < b.preview) ? -1 : 1;
                }
                break;
            case VarTableSortKey::Size: {
                const keel::u64 na = computeVarElementCount(a);
                const keel::u64 nb = computeVarElementCount(b);
                if (na != nb) {
                    cmp = (na < nb) ? -1 : 1;
                } else if (a.bytes != b.bytes) {
                    cmp = (a.bytes < b.bytes) ? -1 : 1;
                }
                break;
            }
            case VarTableSortKey::Bytes:
                if (a.bytes != b.bytes) {
                    cmp = (a.bytes < b.bytes) ? -1 : 1;
                }
                break;
            case VarTableSortKey::Type:
                if (a.class_name != b.class_name) {
                    cmp = (a.class_name < b.class_name) ? -1 : 1;
                }
                break;
            case VarTableSortKey::Min:
            case VarTableSortKey::Max:
            case VarTableSortKey::Range:
            case VarTableSortKey::Mean:
            case VarTableSortKey::Median:
            case VarTableSortKey::Mode:
            case VarTableSortKey::Var:
            case VarTableSortKey::Std:
            case VarTableSortKey::Count: {
                keel::f64 va = 0.0;
                keel::f64 vb = 0.0;
                const bool ha = extractVarStatForSort(a, sort_key, va);
                const bool hb = extractVarStatForSort(b, sort_key, vb);
                if (ha != hb) {
                    // Entries with valid numeric statistics always precede non-numeric ones.
                    return ha;
                }
                if (ha && va != vb) {
                    cmp = (va < vb) ? -1 : 1;
                }
                break;
            }
            case VarTableSortKey::Name:
            default:
                break;
        }

        if (cmp != 0) {
            return sort_asc ? (cmp < 0) : (cmp > 0);
        }
        if (primary_by_index) {
            return (sort_key == VarTableSortKey::Name)
                ? (sort_asc ? (a_idx < b_idx) : (a_idx > b_idx))
                : (a_idx < b_idx);
        }
        const keel::i32 name_cmp = (a.name < b.name) ? -1 : ((b.name < a.name) ? 1 : 0);
        return (sort_key == VarTableSortKey::Name)
            ? (sort_asc ? (name_cmp < 0) : (name_cmp > 0))
            : (name_cmp < 0);
    });
}

void syncVarTableSortState(
    guikit::TableViewState& table_state,
    keel::ArrayRef<VarTableSortKey> sort_keys,
    VarTableSortKey sort_key,
    bool sort_asc
) noexcept {
    keel::i32 resolved = -1;
    for (keel::usize c = 0u; c < sort_keys.size(); ++c) {
        if (sort_keys[c] == sort_key) {
            resolved = keel::as<keel::i32>(c);
            break;
        }
    }
    table_state.sortColumn = resolved;
    table_state.sortDirection = (resolved >= 0)
        ? (sort_asc ? guikit::TableSortDirection::Ascending : guikit::TableSortDirection::Descending)
        : guikit::TableSortDirection::None;
}

VarStatsScope requiredVarTableStatsScope(
    keel::u32 col_mask,
    VarTableSortKey sort_key
) noexcept {
    if ((col_mask & kVarTableOrderStatsColMask) != 0u ||
        sort_key == VarTableSortKey::Median ||
        sort_key == VarTableSortKey::Mode) {
        return VarStatsScope::Full;
    }
    const bool sort_is_basic_stat =
        sort_key == VarTableSortKey::Min ||
        sort_key == VarTableSortKey::Max ||
        sort_key == VarTableSortKey::Range ||
        sort_key == VarTableSortKey::Mean ||
        sort_key == VarTableSortKey::Var ||
        sort_key == VarTableSortKey::Std ||
        sort_key == VarTableSortKey::Count;
    if ((col_mask & kVarTableStatsColMask) != 0u || sort_is_basic_stat) {
        return VarStatsScope::BasicOnly;
    }
    return VarStatsScope::None;
}

void emitVarTableCoreColumnsMenuItems(guikit::MenuScope& menu, keel::u32& col_mask) {
    for (keel::usize i = 0u; i < kVarTableCoreColCount; ++i) {
        const keel::u32 bit = keel::to_underlying(kVarTableCols[i].flag);
        bool checked = (col_mask & bit) != 0u;
        if (menu.Checkbox(kVarTableCols[i].title, checked, {.keepOpen = true})) {
            if (checked) {
                col_mask |= bit;
            } else {
                col_mask &= ~bit;
            }
        }
    }
}

void emitVarTableStatsMenuItems(guikit::MenuScope& menu, keel::u32& col_mask) {
    if (menu.Item("Select all", {.keepOpen = true})) {
        col_mask |= kVarTableStatsColMask;
    }
    if (menu.Item("Clear all", {.keepOpen = true})) {
        col_mask &= ~kVarTableStatsColMask;
    }
    menu.Separator();
    for (keel::usize i = kVarTableCoreColCount; i < kVarTableColCount; ++i) {
        const keel::u32 bit = keel::to_underlying(kVarTableCols[i].flag);
        bool checked = (col_mask & bit) != 0u;
        if (menu.Checkbox(kVarTableCols[i].title, checked, {.keepOpen = true})) {
            if (checked) {
                col_mask |= bit;
            } else {
                col_mask &= ~bit;
            }
        }
    }
}

void emitVarTableColumnsMenuItems(guikit::MenuScope& menu, keel::u32& col_mask) {
    emitVarTableCoreColumnsMenuItems(menu, col_mask);
    if (auto stats_sub = menu.SubMenu("Statistics")) {
        emitVarTableStatsMenuItems(stats_sub, col_mask);
    }
}

keel::StringRef varTableSortKeyLabel(
    VarTableSortKey key,
    keel::StringRef primary_label
) noexcept {
    if (key == VarTableSortKey::Name) {
        return primary_label;
    }
    for (keel::usize i = 0u; i < kVarTableColCount; ++i) {
        if (kVarColLayout[i].sort_key == key) {
            return kVarTableCols[i].title;
        }
    }
    return primary_label;
}

bool renderVarTableToolbarControls(
    guikit::Context& ui,
    keel::StringRef primary_sort_label,
    keel::u32& col_mask,
    keel::u32& saved_stats_mask,
    VarTableSortKey& sort_key,
    bool& sort_asc,
    keel::u32 default_col_mask
) {
    bool did_reset = false;
    auto tb_scope = ui.IdScope("var_table_toolbar");
    const keel::u32 mask_before = col_mask;

    // 1. Columns ▾ (core metadata columns + Reset Default Columns)
    if (auto cmenu = guikit::MenuButton(ui, {
        .text = "Columns",
        .trailingIcon = guikit::Icon::ChevronDown(),
        .tooltip = "Show or hide table columns",
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Outline
    })) {
        emitVarTableCoreColumnsMenuItems(cmenu, col_mask);
        cmenu.Separator();
        if (cmenu.Item("Reset Default Columns")) {
            col_mask = (default_col_mask & kAllVarTableColMask);
            did_reset = true;
        }
    }

    // 2. Statistics | ▾ (SplitButton: left = toggle stats on/off preserving metric selection; right = metric checklist)
    static constexpr keel::u32 kDefaultToggleStatsMask =
        keel::to_underlying(VarTableColFlag::Min) |
        keel::to_underlying(VarTableColFlag::Max) |
        keel::to_underlying(VarTableColFlag::Mean) |
        keel::to_underlying(VarTableColFlag::Count);

    const keel::u32 active_stats = (col_mask & kVarTableStatsColMask);
    if (active_stats != 0u) {
        saved_stats_mask = active_stats;
    }
    const bool stats_on = (active_stats != 0u);
    bool stats_toggle_clicked = false;
    if (auto smenu = guikit::SplitButton(ui, stats_toggle_clicked, {
        .text = "Statistics",
        .active = stats_on,
        .tooltip = stats_on
            ? "Hide statistics columns (arrow to choose metrics)"
            : "Show statistics columns (arrow to choose metrics)",
        .size = guikit::UiSize::Sm,
        .style = stats_on ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Outline,
        .variant = stats_on ? guikit::UiVariant::Primary : guikit::UiVariant::Default
    })) {
        emitVarTableStatsMenuItems(smenu, col_mask);
        const keel::u32 after_menu_stats = (col_mask & kVarTableStatsColMask);
        if (after_menu_stats != 0u) {
            saved_stats_mask = after_menu_stats;
        }
    }
    if (stats_toggle_clicked) {
        if (stats_on) {
            saved_stats_mask = active_stats;
            col_mask &= ~kVarTableStatsColMask;
        } else {
            const keel::u32 restore = (saved_stats_mask & kVarTableStatsColMask);
            col_mask |= (restore != 0u) ? restore : kDefaultToggleStatsMask;
        }
    }
    if ((mask_before & ~col_mask) != 0u) {
        clampHiddenVarTableSortKey(col_mask, sort_key);
    }

    // 3. Sort: <col> ▾ (Sort By menu; selecting a hidden column auto-enables it so the sort is visible)
    const keel::StringRef active_sort_lbl = varTableSortKeyLabel(sort_key, primary_sort_label);
    if (auto sort_menu = guikit::MenuButton(ui, {
        .text = ui.Format("Sort: {}", active_sort_lbl),
        .trailingIcon = guikit::Icon::ChevronDown(),
        .tooltip = "Choose sort column and direction",
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Outline
    })) {
        const VarTableSortKey prev_sort = sort_key;
        emitVarTableSortMenuItems(sort_menu, primary_sort_label, sort_key, sort_asc);
        if (sort_key != prev_sort) {
            ensureSortKeyColumnVisible(col_mask, sort_key);
            const keel::u32 stats_now = (col_mask & kVarTableStatsColMask);
            if (stats_now != 0u) {
                saved_stats_mask = stats_now;
            }
        }
    }

    return did_reset;
}

void emitVarTableSortMenuItems(
    guikit::MenuScope& menu,
    keel::StringRef primary_sort_label,
    VarTableSortKey& sort_key,
    bool& sort_asc
) {
    keel::discard(menu.Radio(primary_sort_label, sort_key, VarTableSortKey::Name));
    for (keel::usize i = 0u; i < kVarTableCoreColCount; ++i) {
        keel::discard(menu.Radio(kVarTableCols[i].title, sort_key, kVarColLayout[i].sort_key));
    }
    if (auto stats_sort = menu.SubMenu("Statistics")) {
        for (keel::usize i = kVarTableCoreColCount; i < kVarTableColCount; ++i) {
            keel::discard(stats_sort.Radio(kVarTableCols[i].title, sort_key, kVarColLayout[i].sort_key));
        }
    }
    menu.Separator();
    keel::discard(menu.Checkbox("Ascending", sort_asc, {.keepOpen = true}));
}

bool renderVarTableHeaderContextMenu(
    guikit::Context& ui,
    guikit::Id tbl_id,
    guikit::Rect tbl_rect,
    keel::f32 header_height,
    bool row_right_clicked,
    keel::StringRef primary_sort_label,
    keel::u32& col_mask,
    VarTableSortKey& sort_key,
    bool& sort_asc,
    keel::u32 default_col_mask,
    bool* out_header_right_clicked
) {
    bool did_reset = false;
    const keel::f32 hdr_h = keel::min(header_height, tbl_rect.h);
    const guikit::Rect hdr_rect{tbl_rect.x, tbl_rect.y, tbl_rect.w, hdr_h};
    guikit::Response hdr_res{};
    hdr_res.rect = hdr_rect;
    hdr_res.rightClicked = !row_right_clicked &&
                           hdr_rect.w > 1.0f &&
                           hdr_rect.h > 1.0f &&
                           ui.IsRectHovered(tbl_id, hdr_rect) &&
                           ui.IsRightMouseClicked();
    if (out_header_right_clicked != nullptr) {
        *out_header_right_clicked = hdr_res.rightClicked;
    }

    if (auto hdr_menu = guikit::ContextMenuOnRightClick(ui, hdr_res, {.size = guikit::UiSize::Sm})) {
        const keel::u32 mask_before = col_mask;
        emitVarTableColumnsMenuItems(hdr_menu, col_mask);
        hdr_menu.Separator();
        if (auto sort_sub = hdr_menu.SubMenu("Sort By")) {
            const VarTableSortKey prev_sort = sort_key;
            emitVarTableSortMenuItems(sort_sub, primary_sort_label, sort_key, sort_asc);
            if (sort_key != prev_sort) {
                ensureSortKeyColumnVisible(col_mask, sort_key);
            }
        }
        hdr_menu.Separator();
        if (hdr_menu.Item("Reset Default Columns")) {
            col_mask = (default_col_mask & kAllVarTableColMask);
            did_reset = true;
        }
        if ((mask_before & ~col_mask) != 0u) {
            clampHiddenVarTableSortKey(col_mask, sort_key);
        }
    }
    return did_reset;
}

} // namespace numkit::ide
