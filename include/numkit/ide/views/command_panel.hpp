#pragma once

#include <guikit/context.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>

namespace numkit::ide {

/// Interactive NumKit REPL / Command Window with streaming stdout, history navigation, Tab completion, and Cancel.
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

    using RestartCallback = keel::Function<void()>;

    void render(guikit::Context& ui, EngineSession& session, RestartCallback on_restart = {});

private:
    void submitCommand(EngineSession& session);
    void requestCompletion(EngineSession& session);

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    keel::String m_promptBuf{};
    keel::Array<keel::String> m_history{};
    keel::usize m_historyIdx = 0u;
    keel::Array<keel::String> m_completions{};
    keel::String m_lastPrefix{};
};

} // namespace numkit::ide
