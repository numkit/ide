#pragma once

#include <guikit/context.hpp>
#include <keel/core.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/widgets/terminal_console_widget.hpp>

namespace numkit::ide {

/// Dockable `Terminal` panel wrapping `TerminalConsoleWidget`.
class TerminalPanel {
public:
    using LocationClickCallback = TerminalConsoleWidget::LocationClickCallback;
    using RestartCallback = TerminalConsoleWidget::RestartCallback;
    using AutoExecuteChangedCallback = TerminalConsoleWidget::AutoExecuteChangedCallback;

    void render(
        guikit::Context& ui,
        EngineSession& session,
        LocationClickCallback on_location_click = {},
        RestartCallback on_restart_engine = {},
        AutoExecuteChangedCallback on_auto_execute_changed = {}
    );

    [[nodiscard]] TerminalConsoleWidget& console() noexcept { return m_console; }
    [[nodiscard]] const TerminalConsoleWidget& console() const noexcept { return m_console; }

    [[nodiscard]] guikit::Id terminalId() const noexcept { return m_console.terminalId(); }
    [[nodiscard]] keel::f32 terminalScrollX() const noexcept { return m_console.terminalScrollX(); }
    [[nodiscard]] keel::f32 terminalScrollY() const noexcept { return m_console.terminalScrollY(); }
    [[nodiscard]] keel::f32 terminalZoom() const noexcept { return m_console.terminalZoom(); }
    [[nodiscard]] guikit::Rect zoomBadgeRect() const noexcept { return m_console.zoomBadgeRect(); }
    void setTerminalZoom(keel::f32 zoom_factor) noexcept { m_console.setTerminalZoom(zoom_factor); }

    [[nodiscard]] bool autoExecuteOnPaste() const noexcept { return m_console.autoExecuteOnPaste(); }
    [[nodiscard]] bool& autoExecuteOnPasteRef() noexcept { return m_console.autoExecuteOnPasteRef(); }
    void setAutoExecuteOnPaste(bool enabled) noexcept { m_console.setAutoExecuteOnPaste(enabled); }

private:
    TerminalConsoleWidget m_console{};
};

} // namespace numkit::ide
