#pragma once

#include <guikit/context.hpp>
#include <guikit/core/sizing.hpp>
#include <guikit/views/table.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function_ref.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/var_table_columns.hpp>

namespace numkit::ide {

/// Shared interactive Workspace variable table (filtering, column sorting, header/body/row context menus,
/// and variable rename modal), reused across both the docked `WorkspacePanel` (`inspector_layout = false`)
/// and the root `Workspace` page inside `WorkspaceView` (`inspector_layout = true`).
class WorkspaceTableWidget {
public:
    using SortKey = VarTableSortKey;
    using InspectCallback = keel::FunctionRef<void(keel::StringRef var_name)>;
    using DeleteNotifyCallback = keel::FunctionRef<void(keel::StringRef var_name)>;

    WorkspaceTableWidget() = default;

    /// Renders the filter input and Refresh / Clear Workspace icon buttons inline in the active row/toolbar.
    void renderFilterAndActionControls(
        guikit::Context& ui,
        EngineSession& session,
        guikit::AxisSize filter_width = guikit::SizeMode::Stretch
    );

    /// Renders the virtualized variable table, right-click header/body/row menus, and rename modal.
    /// Returns true when `Reset Default Columns` was chosen from the header context menu.
    bool renderTable(
        guikit::Context& ui,
        EngineSession& session,
        keel::u32& cols_mask,
        keel::u32 default_cols_mask,
        bool inspector_layout,
        InspectCallback on_inspect,
        DeleteNotifyCallback on_deleted = {},
        InspectCallback on_inspect_in_window = {}
    );

    /// Renders a compact bottom summary status bar (variable count, filtered subset, byte footprint, selection).
    void renderStatusBar(
        guikit::Context& ui,
        const EngineSession& session,
        keel::StringRef window_metrics_text = {}
    ) const;

    [[nodiscard]] SortKey sortKey() const noexcept { return m_sortKey; }
    void setSortKey(SortKey key) noexcept { m_sortKey = key; }
    [[nodiscard]] SortKey& sortKeyRef() noexcept { return m_sortKey; }

    [[nodiscard]] bool sortAscending() const noexcept { return m_sortAsc; }
    void setSortAscending(bool asc) noexcept { m_sortAsc = asc; }
    [[nodiscard]] bool& sortAscendingRef() noexcept { return m_sortAsc; }

    [[nodiscard]] keel::StringRef filter() const noexcept { return m_filter.as_ref(); }
    void clearFilter() noexcept { m_filter.clear(); }

    [[nodiscard]] bool isRenameModalOpen() const noexcept { return m_renameOpen; }

    void resetTableColumnsState() noexcept {
        m_tableState.columnOrder.clear();
        ++m_tableResetRev;
    }

private:
    void collectSortedFiltered(
        keel::ArrayRef<WorkspaceVarEntry> all,
        keel::Array<keel::usize>& out_indices
    ) const;

    keel::String m_filter{};
    SortKey m_sortKey = SortKey::Name;
    bool m_sortAsc = true;
    keel::u64 m_tableResetRev = 0u;
    guikit::TableViewState m_tableState{};

    bool m_renameOpen = false;
    bool m_renameNeedsFocus = false;
    keel::String m_renameTarget{};
    keel::String m_renameNewName{};
};

} // namespace numkit::ide
