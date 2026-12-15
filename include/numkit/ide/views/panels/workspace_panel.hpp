#pragma once

#include <guikit/context.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/ref.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/value_formatter.hpp>
#include <numkit/ide/views/widgets/var_table_columns.hpp>
#include <numkit/ide/views/widgets/workspace_table_widget.hpp>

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

    [[nodiscard]] SortKey sortKey() const noexcept { return m_table.sortKey(); }
    void setSortKey(SortKey key) noexcept { m_table.setSortKey(key); }

    [[nodiscard]] bool sortAscending() const noexcept { return m_table.sortAscending(); }
    void setSortAscending(bool asc) noexcept { m_table.setSortAscending(asc); }

    [[nodiscard]] keel::u32 columnsMask() const noexcept { return m_colsMask; }
    void setColumnsMask(keel::u32 mask) noexcept { m_colsMask = (mask & kAllVarTableColMask); }
    [[nodiscard]] VarStatsScope requiredStatsScope() const noexcept {
        return requiredVarTableStatsScope(m_colsMask, m_table.sortKey());
    }

    void resetDefaultColumns() noexcept;

private:
    keel::u32 m_colsMask = kDefaultWorkspaceColMask;
    WorkspaceTableWidget m_table{};
};

} // namespace numkit::ide
