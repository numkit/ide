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

/// Workspace browser panel with live filter, sorting, and customizable stats columns.
class WorkspacePanel {
public:
    enum class SortKey : keel::u8 {
        Name = 0,
        Size = 1,
        Type = 2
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

private:
    void collectSortedFiltered(
        keel::ArrayRef<WorkspaceVarEntry> all,
        keel::Array<keel::usize>& out_indices
    ) const;

    keel::String m_filter{};
    SortKey m_sortKey = SortKey::Name;
    bool m_sortAsc = true;

    // Toggleable optional columns: Value, Size, Bytes, Class, Min, Max, Mean, Median, Mode, Std
    keel::StaticArray<bool, 10> m_showCols{};
    guikit::TableViewState m_tableState{};

    bool m_renameOpen = false;
    keel::String m_renameTarget{};
    keel::String m_renameNewName{};
};

} // namespace numkit::ide
