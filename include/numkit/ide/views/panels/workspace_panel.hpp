#pragma once

#include <guikit/context.hpp>
#include <guikit/views/table.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/value_formatter.hpp>
#include <numkit/ide/views/widgets/var_table_columns.hpp>

namespace numkit::ide {

/// Workspace browser panel with compact filter bar, clickable column sorting,
/// and right-click header/table context menus for columns & workspace actions.
class WorkspacePanel {
public:
    using SortKey = VarTableSortKey;

    using InspectCallback = keel::Function<void(keel::StringRef var_name)>;
    using DeleteNotifyCallback = keel::Function<void(keel::StringRef var_name)>;

    WorkspacePanel();

    void render(
        guikit::Context& ui,
        EngineSession& session,
        InspectCallback on_inspect,
        DeleteNotifyCallback on_deleted = {},
        InspectCallback on_inspect_in_window = {}
    );

    [[nodiscard]] SortKey sortKey() const noexcept { return m_sortKey; }
    void setSortKey(SortKey key) noexcept { m_sortKey = key; }

    [[nodiscard]] bool sortAscending() const noexcept { return m_sortAsc; }
    void setSortAscending(bool asc) noexcept { m_sortAsc = asc; }

    [[nodiscard]] keel::u32 columnsMask() const noexcept { return m_colsMask; }
    void setColumnsMask(keel::u32 mask) noexcept { m_colsMask = (mask & kAllVarTableColMask); }
    [[nodiscard]] VarStatsScope requiredStatsScope() const noexcept {
        return requiredVarTableStatsScope(m_colsMask, m_sortKey);
    }

    void resetDefaultColumns() noexcept;

private:
    void collectSortedFiltered(
        keel::ArrayRef<WorkspaceVarEntry> all,
        keel::Array<keel::usize>& out_indices
    ) const;

    keel::String m_filter{};
    SortKey m_sortKey = SortKey::Name;
    bool m_sortAsc = true;

    keel::u32 m_colsMask = kDefaultWorkspaceColMask;
    keel::u64 m_tableResetRev = 0u;
    guikit::TableViewState m_tableState{};

    bool m_renameOpen = false;
    keel::String m_renameTarget{};
    keel::String m_renameNewName{};
};

} // namespace numkit::ide
