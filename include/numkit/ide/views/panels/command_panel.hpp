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

/// Interactive MATLAB-style Command Window panel backed by `guikit::Console` + `EngineSession::consoleBuffer()`.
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

    using LocationClickCallback = keel::FunctionRef<void(keel::StringRef file, keel::u32 line, keel::u32 col)>;
    using RestartCallback = keel::FunctionRef<void()>;

    void render(
        guikit::Context& ui,
        EngineSession& session,
        LocationClickCallback on_location_click = {},
        RestartCallback on_restart_engine = {}
    );

    [[nodiscard]] guikit::Id consoleId() const noexcept { return m_lastResponse.id; }
    [[nodiscard]] keel::f32 consoleScrollX() const noexcept { return m_lastResponse.scrollX; }
    [[nodiscard]] keel::f32 consoleScrollY() const noexcept { return m_lastResponse.scrollY; }
    [[nodiscard]] keel::f32 consoleZoom() const noexcept {
        if (m_boundBuffer != nullptr) {
            return m_boundBuffer->Zoom();
        }
        if (m_pendingZoom.has_value()) {
            return *m_pendingZoom;
        }
        return (m_lastResponse.zoom > 0.0f) ? m_lastResponse.zoom : 1.0f;
    }
    [[nodiscard]] guikit::Rect zoomBadgeRect() const noexcept { return m_lastResponse.zoomBadgeRect; }
    void setConsoleZoom(keel::f32 zoom_factor) noexcept {
        if (m_boundBuffer != nullptr) {
            m_boundBuffer->SetZoom(zoom_factor);
        } else {
            m_pendingZoom = zoom_factor;
        }
    }

    [[nodiscard]] bool autoExecuteOnPaste() const noexcept { return m_autoExecuteOnPaste; }
    [[nodiscard]] bool& autoExecuteOnPasteRef() noexcept { return m_autoExecuteOnPaste; }
    void setAutoExecuteOnPaste(bool enabled) noexcept { m_autoExecuteOnPaste = enabled; }

private:
    void requestCompletion(EngineSession& session, keel::StringRef input, keel::usize cursor);

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    guikit::ConsoleBuffer* m_boundBuffer = nullptr;
    keel::Optional<keel::f32> m_pendingZoom{keel::kNullOpt};
    bool m_autoExecuteOnPaste = false;
    guikit::ConsoleResponse m_lastResponse{};
};

} // namespace numkit::ide
