#include <numkit/ide/views/panels/terminal_panel.hpp>

namespace numkit::ide {

void TerminalPanel::render(
    guikit::Context& ui,
    EngineSession& session,
    LocationClickCallback on_location_click,
    RestartCallback on_restart_engine,
    AutoExecuteChangedCallback on_auto_execute_changed
) {
    m_console.render(
        ui,
        session,
        on_location_click,
        on_restart_engine,
        /*show_disconnected_banner=*/true,
        on_auto_execute_changed
    );
}

} // namespace numkit::ide
