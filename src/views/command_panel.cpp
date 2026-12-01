#include <numkit/ide/views/command_panel.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/fields/text_area.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <keel/format.h>

namespace numkit::ide {

namespace {

[[nodiscard]] bool isIdentChar(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') ||
           (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9') ||
           ch == '_';
}

} // namespace

void CommandPanel::submitCommand(EngineSession& session) {
    if (m_promptBuf.empty() || !session.isConnected()) {
        return;
    }
    const keel::String cmd = m_promptBuf.clone();
    if (m_history.empty() || m_history.back() != cmd) {
        m_history.push_back(cmd.clone());
        if (m_history.size() > 200u) {
            m_history.erase(0u);
        }
    }
    m_historyIdx = m_history.size();
    m_promptBuf.clear();
    m_completions.clear();
    (void)session.eval(cmd.as_ref(), false);
}

void CommandPanel::requestCompletion(EngineSession& session) {
    if (!session.isConnected()) {
        return;
    }
    const keel::StringRef s = m_promptBuf.as_ref();
    keel::usize start = s.size();
    while (start > 0u && isIdentChar(s[start - 1u])) {
        --start;
    }
    const keel::StringRef prefix = s.substr(start);
    m_lastPrefix = keel::String::from(prefix);

    keel::Arc<bool> alive = m_alive;
    CommandPanel* self = this;
    const keel::usize prefix_start = start;
    keel::String head = keel::String::from(s.substr(0u, prefix_start));
    (void)session.requestComplete(prefix, [alive, self, head = keel::move(head)](keel::u32, CompleteResponse cr) {
        if (!*alive) return;
        self->m_completions = keel::move(cr.matches);
        if (self->m_completions.size() == 1u) {
            self->m_promptBuf = keel::format("{}{}", head, self->m_completions[0u]);
        }
    });
}

void CommandPanel::render(guikit::Context& ui, EngineSession& session, RestartCallback on_restart) {
    if (auto root = guikit::Column(ui, {
        .gap = 6.0f,
        .padding = guikit::Padding::All(6.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        // ── 1. Engine Controls Strip ────────────────────────────────────────
        if (auto tb = guikit::Row(ui, {.gap = 6.0f, .align = guikit::Alignment::Center})) {
            const bool paused = session.isDebugPaused();
            if (!session.isConnected()) {
                guikit::Tag(ui, "Disconnected", {.size = guikit::UiSize::Sm, .variant = guikit::UiVariant::Danger});
            } else if (paused) {
                keel::String pause_lbl = keel::format("Paused L{}", session.debugState().line);
                guikit::Tag(ui, pause_lbl, {.size = guikit::UiSize::Sm, .variant = guikit::UiVariant::Warning});
            } else if (session.isBusy()) {
                guikit::Tag(ui, "Running", {.size = guikit::UiSize::Sm, .variant = guikit::UiVariant::Warning});
            } else {
                guikit::Tag(ui, "Ready", {.size = guikit::UiSize::Sm, .variant = guikit::UiVariant::Success});
            }

            if (!session.cwd().empty()) {
                guikit::Text(ui, session.cwd(), {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Muted});
            }

            guikit::Spacer(ui);

            if (paused || session.isBusy()) {
                if (guikit::Button(ui, {
                    .text = "Stop",
                    .icon = guikit::Icon::Stop(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Soft,
                    .variant = guikit::UiVariant::Danger
                })) {
                    if (paused) {
                        session.debugStep({.action = WireDebugAction::Stop});
                    } else {
                        session.cancelEval();
                    }
                }
            }

            if (guikit::Button(ui, {
                .text = "Clear",
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                session.clearTranscript();
            }

            if (on_restart) {
                if (guikit::Button(ui, {
                    .text = session.isConnected() ? "Restart" : "Connect",
                    .icon = guikit::Icon::Refresh(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline
                })) {
                    on_restart();
                }
            }
        }

        // ── 2. Read-only MATLAB Transcript ──────────────────────────────────
        guikit::CodeEditor(ui, session.transcript(), {
            .placeholder = "Engine output will appear here...",
            .readOnly = true,
            .showLineNumbers = false,
            .wordWrap = true,
            .syntax = guikit::SyntaxConfig::Matlab(),
            .size = guikit::UiSize::Sm,
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Stretch
        });

        // ── 3. Completion Suggestions Strip (if multiple) ───────────────────
        if (m_completions.size() > 1u) {
            if (auto comp_row = guikit::Row(ui, {.gap = 4.0f, .align = guikit::Alignment::Center})) {
                const keel::usize limit = keel::min<keel::usize>(8u, m_completions.size());
                for (keel::usize i = 0u; i < limit; ++i) {
                    if (guikit::Button(ui, {
                        .text = m_completions[i].as_ref(),
                        .size = guikit::UiSize::Xs,
                        .style = guikit::ButtonStyle::Soft
                    })) {
                        const keel::StringRef s = m_promptBuf.as_ref();
                        const keel::usize keep = (s.size() >= m_lastPrefix.size())
                            ? (s.size() - m_lastPrefix.size())
                            : s.size();
                        m_promptBuf = keel::format("{}{}", s.substr(0u, keep), m_completions[i]);
                        m_completions.clear();
                    }
                }
            }
        }

        // ── 4. Prompt Input Row ─────────────────────────────────────────────
        if (auto prompt_row = guikit::Row(ui, {.gap = 6.0f, .align = guikit::Alignment::Center})) {
            const bool paused = session.isDebugPaused();
            guikit::Tag(ui, paused ? "K>>" : ">>", {
                .size = guikit::UiSize::Sm,
                .variant = paused ? guikit::UiVariant::Warning : guikit::UiVariant::Primary
            });

            const guikit::Response in_res = guikit::InputField(ui, m_promptBuf, {
                .placeholder = "Enter expression or script snippet (Enter to run, Tab to complete)...",
                .disabled = !session.isConnected(),
                .size = guikit::UiSize::Sm,
                .width = guikit::SizeMode::Stretch
            });

            if (in_res.focused && !m_history.empty()) {
                if (ui.ConsumeKey(guikit::Key::Up)) {
                    if (m_historyIdx > 0u) --m_historyIdx;
                    if (m_historyIdx < m_history.size()) {
                        m_promptBuf = m_history[m_historyIdx].clone();
                    }
                } else if (ui.ConsumeKey(guikit::Key::Down)) {
                    if (m_historyIdx + 1u < m_history.size()) {
                        ++m_historyIdx;
                        m_promptBuf = m_history[m_historyIdx].clone();
                    } else {
                        m_historyIdx = m_history.size();
                        m_promptBuf.clear();
                    }
                } else if (ui.ConsumeKey(guikit::Key::Tab)) {
                    requestCompletion(session);
                }
            }

            const bool run_click = guikit::Button(ui, {
                .text = "Run",
                .icon = guikit::Icon::Play(),
                .disabled = !session.isConnected() || m_promptBuf.empty(),
                .size = guikit::UiSize::Sm,
                .variant = guikit::UiVariant::Primary
            });

            if (in_res.submitted || run_click) {
                submitCommand(session);
            }
        }
    }
}

} // namespace numkit::ide
