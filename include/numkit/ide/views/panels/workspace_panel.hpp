#pragma once

#include <guikit/context.hpp>
#include <guikit/views/table.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/static_array.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide {

/// Workspace browser panel with compact filter bar, clickable column sorting,
/// and right-click header/table context menus for columns & workspace actions.
class WorkspacePanel {
public:
    enum class SortKey : keel::u8 {
        Name = 0,
        Value = 1,
        Size = 2,
        Bytes = 3,
        Type = 4,
        Min = 5,
        Max = 6,
        Range = 7,
        Mean = 8,
        Median = 9,
        Mode = 10,
        Var = 11,
        Std = 12,
        Count = 13
    };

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

    void resetDefaultColumns() noexcept;

private:
    void collectSortedFiltered(
        keel::ArrayRef<WorkspaceVarEntry> all,
        keel::Array<keel::usize>& out_indices
    ) const;

    keel::String m_filter{};
    SortKey m_sortKey = SortKey::Name;
    bool m_sortAsc = true;

    // Toggleable optional columns: Value, Size, Bytes, Class, Min, Max, Range, Mean, Median, Mode, Var, Std, N
    keel::StaticArray<bool, 13> m_showCols{};
    guikit::TableViewState m_tableState{};

    bool m_renameOpen = false;
    keel::String m_renameTarget{};
    keel::String m_renameNewName{};
};

} // namespace numkit::ide
