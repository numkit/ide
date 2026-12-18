#include <numkit/ide/views/widgets/terminal_console_widget.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/style/syntax.hpp>
#include <guikit/surfaces/box.hpp>
#include <keel/math.h>

namespace numkit::ide {

void TerminalConsoleWidget::requestCompletion(EngineSession& session, keel::StringRef input, keel::usize cursor) {
    if (!session.isConnected()) {
        return;
    }
    const guikit::SyntaxConfig matlab_syntax = guikit::SyntaxConfig::Matlab();
    const keel::usize safe_cur = keel::min(cursor, input.size());
    keel::usize start = safe_cur;
    while (start > 0u && matlab_syntax.IsIdentifierChar(input[start - 1u])) {
        --start;
    }
    const keel::StringRef prefix = input.substr(start, safe_cur - start);
    const keel::u64 expected_input_rev = session.consoleBuffer().InputRevision();

    keel::Arc<bool> alive = m_alive;
    EngineSession* sess_ptr = &session;
    keel::discard(session.requestComplete(
        prefix,
        [alive, sess_ptr, start, safe_cur, expected_input_rev](keel::u32, CompleteResponse cr) {
            if (!*alive) return;
            guikit::ConsoleBuffer& buf = sess_ptr->consoleBuffer();
            if (buf.InputRevision() != expected_input_rev) {
                return;
            }
            buf.SetCompletions(cr.matches.as_ref(), start, safe_cur);
        }
    ));
}

void TerminalConsoleWidget::render(
    guikit::Context& ui,
    EngineSession& session,
    LocationClickCallback on_location_click,
    RestartCallback on_restart_engine,
    bool show_disconnected_banner,
    AutoExecuteChangedCallback on_auto_execute_changed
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
    const bool prev_auto_paste = m_autoExecuteOnPaste;

    auto renderConsole = [&]() {
        auto onContextMenu = [&](guikit::MenuScope& menu) {
            menu.Separator();
            menu.Checkbox("Auto-Execute on Paste", m_autoExecuteOnPaste, {.keepOpen = true});
        };
        m_lastResponse = guikit::Console(ui, buf, {
            .prompt = paused ? "K>> " : ">> ",
            .emptyPlaceholder = "Engine disconnected...",
            .promptVariant = paused ? guikit::UiVariant::Warning : guikit::UiVariant::Primary,
            .syntax = guikit::SyntaxConfig::Matlab(),
            .diagnosticStyle = guikit::ConsoleDiagnosticStyle::Callout,
            .filterMask = m_filterMask,
            .showPrompt = connected && (!busy || paused),
            .busy = busy || paused,
            .wordWrap = m_wordWrap,
            .autoEchoCommand = true,
            .submitEmpty = session.hasTerminalReplDelegate(),
            .multilineMode = guikit::ConsoleMultilineMode::Auto,
            .pasteMode = m_autoExecuteOnPaste
                ? guikit::ConsolePasteMode::ExecuteCompleteBlocks
                : guikit::ConsolePasteMode::InsertBlock,
            .contextMenu = onContextMenu,
            .size = guikit::UiSize::Sm
        });
    };

    const keel::u64 ord_before = buf.BaseOrdinal() + buf.LineCount();
    if (show_disconnected_banner && !connected && on_restart_engine) {
        const guikit::ThemePalette& pal = ui.GetTheme().palette;
        if (auto col = guikit::Column(ui, {
            .gap = 0.0f,
            .padding = guikit::Padding::All(0.0f),
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Stretch
        })) {
            if (auto banner = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Row,
                .gap = 8.0f,
                .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Fit,
                .background = guikit::StateColor{pal.surface}
            })) {
                guikit::Tag(ui, "Engine disconnected", {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
                });
                if (!session.lastError().empty()) {
                    guikit::Text(ui, session.lastError(), {
                        .role = guikit::TextRole::BodySmall,
                        .variant = guikit::UiVariant::Muted
                    });
                }
                guikit::Spacer(ui);
                if (guikit::Button(ui, {
                    .text = "Restart Engine",
                    .icon = guikit::Icon::Refresh(),
                    .tooltip = "Restart the NumKit engine process",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Soft,
                    .variant = guikit::UiVariant::Primary
                })) {
                    on_restart_engine();
                }
            }
            guikit::Separator(ui);
            renderConsole();
        }
    } else {
        renderConsole();
    }

    if (m_autoExecuteOnPaste != prev_auto_paste && on_auto_execute_changed) {
        on_auto_execute_changed(m_autoExecuteOnPaste);
    }
    if (m_lastResponse.submitted) {
        const keel::u64 ord_after = buf.BaseOrdinal() + buf.LineCount();
        const keel::usize echoed_count = (ord_after > ord_before)
            ? keel::min<keel::usize>(keel::as<keel::usize>(ord_after - ord_before), buf.LineCount())
            : 0u;
        session.submitTerminalCommand(m_lastResponse.submittedCommand, echoed_count);
        ui.RequestRepaint(2);
    }
    if (m_lastResponse.completionRequested) {
        requestCompletion(session, m_lastResponse.completionInput, m_lastResponse.completionCursor);
    }
    if (m_lastResponse.interruptRequested) {
        session.interruptTerminalExecution();
    }
    if (m_lastResponse.cleared) {
        session.clearTerminalTranscript();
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
