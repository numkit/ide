#pragma once

#include <guikit/context.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/widgets/command_console_view.hpp>

namespace numkit::ide {

/// Interactive MATLAB-style Command Window panel wrapping `CommandConsoleView` and async Tab completion.
class CommandPanel {
public:
    CommandPanel() = default;
    ~CommandPanel() noexcept {
        if (m_alive) {
            *m_alive = false;
        }
    }

    CommandPanel(const CommandPanel&) = delete;
    CommandPanel& operator=(const CommandPanel&) = delete;

    void render(guikit::Context& ui, EngineSession& session);

    [[nodiscard]] CommandConsoleView& console() noexcept { return m_console; }
    [[nodiscard]] const CommandConsoleView& console() const noexcept { return m_console; }
    [[nodiscard]] guikit::Id consoleId() const noexcept { return m_console.widgetId(); }
    [[nodiscard]] keel::f32 consoleScrollX() const noexcept { return m_console.scrollX(); }
    [[nodiscard]] keel::f32 consoleScrollY() const noexcept { return m_console.scrollY(); }
    [[nodiscard]] keel::f32 consoleZoom() const noexcept { return m_console.zoom(); }
    void setConsoleZoom(keel::f32 zoom_factor) noexcept { m_console.setZoom(zoom_factor); }

private:
    void requestCompletion(EngineSession& session, keel::StringRef input, keel::usize cursor);

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    CommandConsoleView m_console{};
    keel::Array<keel::String> m_completions{};
    keel::String m_compHead{};
    keel::String m_compTail{};
};

} // namespace numkit::ide
