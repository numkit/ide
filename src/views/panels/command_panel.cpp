#include <numkit/ide/views/panels/command_panel.hpp>

#include <keel/math.h>

namespace numkit::ide {

namespace {

[[nodiscard]] bool isIdentChar(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') ||
           (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9') ||
           ch == '_';
}

} // namespace

void CommandPanel::requestCompletion(EngineSession& session, keel::StringRef input, keel::usize cursor) {
    if (!session.isConnected()) {
        return;
    }
    const keel::usize safe_cur = keel::min(cursor, input.size());
    keel::usize start = safe_cur;
    while (start > 0u && isIdentChar(input[start - 1u])) {
        --start;
    }
    const keel::StringRef prefix = input.substr(start, safe_cur - start);
    const keel::u64 expected_input_rev = session.consoleBuffer().InputRevision();

    keel::Arc<bool> alive = m_alive;
    EngineSession* sess_ptr = &session;
    (void)session.requestComplete(
        prefix,
        [alive, sess_ptr, start, safe_cur, expected_input_rev](keel::u32, CompleteResponse cr) {
            if (!*alive) return;
            guikit::ConsoleBuffer& buf = sess_ptr->consoleBuffer();
            if (buf.InputRevision() != expected_input_rev) {
                return;
            }
            buf.SetCompletions(cr.matches.as_ref(), start, safe_cur);
        }
    );
}

void CommandPanel::render(
    guikit::Context& ui,
    EngineSession& session,
    LocationClickCallback on_location_click
) {
    guikit::ConsoleBuffer& buf = session.consoleBuffer();
    m_boundBuffer = &buf;
    if (m_pendingZoom.has_value()) {
        buf.SetZoom(*m_pendingZoom);
        m_pendingZoom = keel::kNullOpt;
    }

    const bool connected = session.isConnected();
    const bool paused = session.isDebugPaused();
    const bool busy = session.isBusy();

    m_lastResponse = guikit::Console(ui, buf, {
        .prompt = paused ? "K>> " : ">> ",
        .emptyPlaceholder = "Engine disconnected...",
        .promptVariant = paused ? guikit::UiVariant::Warning : guikit::UiVariant::Primary,
        .syntax = guikit::SyntaxConfig::Matlab(),
        .diagnosticStyle = guikit::ConsoleDiagnosticStyle::Callout,
        .showPrompt = connected && (!busy || paused),
        .busy = busy || paused,
        .size = guikit::UiSize::Sm
    });

    if (m_lastResponse.submitted) {
        (void)session.eval(m_lastResponse.submittedCommand, false, {}, {}, /*echo_command=*/false);
    }
    if (m_lastResponse.completionRequested) {
        requestCompletion(session, m_lastResponse.completionInput, m_lastResponse.completionCursor);
    }
    if (m_lastResponse.interruptRequested) {
        if (paused) {
            (void)session.debugStep({.action = WireDebugAction::Stop});
        } else {
            session.cancelEval();
        }
    }
    if (m_lastResponse.locationClicked && !m_lastResponse.clickedFile.empty() && on_location_click) {
        on_location_click(
            m_lastResponse.clickedFile,
            m_lastResponse.clickedLine,
            m_lastResponse.clickedColumn
        );
    }
}

} // namespace numkit::ide
