#pragma once

#include <guikit/context.hpp>
#include <guikit/views/console.hpp>
#include <keel/core.h>
#include <keel/function_ref.h>
#include <keel/optional.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>

namespace numkit::ide {

/// Reusable MATLAB-style REPL console widget wrapping `guikit::Console` + `EngineSession::consoleBuffer()`.
/// Shared across `TerminalPanel` (dock), `TerminalModal` (overlay), and standalone `TerminalView` (`numkit_terminal`).
class TerminalConsoleWidget {
public:
    TerminalConsoleWidget() = default;
    ~TerminalConsoleWidget() noexcept {
        if (m_alive) {
            *m_alive = false;
        }
    }

    TerminalConsoleWidget(const TerminalConsoleWidget&) = delete;
    TerminalConsoleWidget& operator=(const TerminalConsoleWidget&) = delete;

    using LocationClickCallback = keel::FunctionRef<void(keel::StringRef file, keel::u32 line, keel::u32 col)>;
    using RestartCallback = keel::FunctionRef<void()>;
    using AutoExecuteChangedCallback = keel::FunctionRef<void(bool enabled)>;

    void render(
        guikit::Context& ui,
        EngineSession& session,
        LocationClickCallback on_location_click = {},
        RestartCallback on_restart_engine = {},
        bool show_disconnected_banner = true,
        AutoExecuteChangedCallback on_auto_execute_changed = {}
    );

    [[nodiscard]] guikit::Id terminalId() const noexcept { return m_lastResponse.id; }
    [[nodiscard]] keel::f32 terminalScrollX() const noexcept { return m_lastResponse.scrollX; }
    [[nodiscard]] keel::f32 terminalScrollY() const noexcept { return m_lastResponse.scrollY; }
    [[nodiscard]] keel::f32 terminalZoom() const noexcept {
        if (m_boundBuffer != nullptr) {
            return m_boundBuffer->Zoom();
        }
        if (m_pendingZoom.has_value()) {
            return *m_pendingZoom;
        }
        return (m_lastResponse.zoom > 0.0f) ? m_lastResponse.zoom : 1.0f;
    }
    [[nodiscard]] guikit::Rect zoomBadgeRect() const noexcept { return m_lastResponse.zoomBadgeRect; }
    [[nodiscard]] bool isSearchOpen() const noexcept { return m_lastResponse.searchOpen; }

    void setTerminalZoom(keel::f32 zoom_factor) noexcept {
        if (m_boundBuffer != nullptr) {
            m_boundBuffer->SetZoom(zoom_factor);
        } else {
            m_pendingZoom = zoom_factor;
        }
    }

    [[nodiscard]] keel::u8 filterMask() const noexcept { return m_filterMask; }
    void setFilterMask(keel::u8 mask) noexcept { m_filterMask = mask; }

    [[nodiscard]] bool wordWrap() const noexcept { return m_wordWrap; }
    void setWordWrap(bool enabled) noexcept { m_wordWrap = enabled; }

    [[nodiscard]] bool autoExecuteOnPaste() const noexcept { return m_autoExecuteOnPaste; }
    [[nodiscard]] bool& autoExecuteOnPasteRef() noexcept { return m_autoExecuteOnPaste; }
    void setAutoExecuteOnPaste(bool enabled) noexcept { m_autoExecuteOnPaste = enabled; }

private:
    void requestCompletion(EngineSession& session, keel::StringRef input, keel::usize cursor);

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    guikit::ConsoleBuffer* m_boundBuffer = nullptr;
    keel::Optional<keel::f32> m_pendingZoom{keel::kNullOpt};
    keel::u8 m_filterMask = guikit::kConsoleFilterAll;
    bool m_wordWrap = false;
    bool m_autoExecuteOnPaste = false;
    guikit::ConsoleResponse m_lastResponse{};
};

} // namespace numkit::ide
