#include <numkit/ide/views/panels/workspace_panel.hpp>

#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>

namespace numkit::ide {

WorkspacePanel::WorkspacePanel() {
    resetDefaultColumns();
}

void WorkspacePanel::resetDefaultColumns() noexcept {
    m_colsMask = kDefaultWorkspaceColMask;
    m_table.resetTableColumnsState();
}

void WorkspacePanel::render(
    guikit::Context& ui,
    EngineSession& session,
    InspectCallback on_inspect,
    DeleteNotifyCallback on_deleted,
    InspectCallback on_inspect_in_window
) {
    if (auto root = guikit::Column(ui, {
        .gap = 6.0f,
        .padding = guikit::Padding::All(6.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        if (auto filter_row = guikit::Row(ui, {
            .gap = 4.0f,
            .align = guikit::Alignment::Center,
            .width = guikit::SizeMode::Stretch
        })) {
            m_table.renderFilterAndActionControls(ui, session, guikit::SizeMode::Stretch);
        }

        auto inspect_fn = [&on_inspect](keel::StringRef name) { on_inspect(name); };
        auto del_fn = [&on_deleted](keel::StringRef name) { on_deleted(name); };
        auto win_fn = [&on_inspect_in_window](keel::StringRef name) { on_inspect_in_window(name); };

        keel::discard(m_table.renderTable(
            ui,
            session,
            m_colsMask,
            kDefaultWorkspaceColMask,
            /*inspector_layout=*/false,
            on_inspect ? WorkspaceTableWidget::InspectCallback(inspect_fn) : WorkspaceTableWidget::InspectCallback{},
            on_deleted ? WorkspaceTableWidget::DeleteNotifyCallback(del_fn) : WorkspaceTableWidget::DeleteNotifyCallback{},
            on_inspect_in_window ? WorkspaceTableWidget::InspectCallback(win_fn) : WorkspaceTableWidget::InspectCallback{}
        ));
    }
}

} // namespace numkit::ide
