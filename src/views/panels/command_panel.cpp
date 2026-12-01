#include <numkit/ide/views/panels/command_panel.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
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
    m_compHead = keel::String::from(input.substr(0u, start));
    m_compTail = keel::String::from(input.substr(safe_cur));

    keel::Arc<bool> alive = m_alive;
    CommandPanel* self = this;
    keel::String head = m_compHead.clone();
    keel::String tail = m_compTail.clone();
    (void)session.requestComplete(
        prefix,
        [alive, self, head = keel::move(head), tail = keel::move(tail)](keel::u32, CompleteResponse cr) {
            if (!*alive) return;
            self->m_completions = keel::move(cr.matches);
            if (self->m_completions.size() == 1u) {
                const keel::String completed = keel::format("{}{}{}", head, self->m_completions[0u], tail);
                const keel::usize new_cur = head.size() + self->m_completions[0u].size();
                self->m_completions.clear();
                self->m_console.setInput(completed.as_ref(), new_cur);
                self->m_console.requestFocusNextFrame();
            }
        }
    );
}

void CommandPanel::render(guikit::Context& ui, EngineSession& session) {
    if (auto root = guikit::Column(ui, {
        .gap = 4.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        CommandConsoleCallbacks cb{};
        cb.on_submit = [this, &session](keel::StringRef cmd) {
            m_completions.clear();
            (void)session.eval(cmd, false);
        };
        cb.on_complete = [this, &session](keel::StringRef input, keel::usize cursor) {
            requestCompletion(session, input, cursor);
        };
        cb.on_interrupt = [&session]() {
            if (session.isDebugPaused()) {
                (void)session.debugStep({.action = WireDebugAction::Stop});
            } else {
                session.cancelEval();
            }
        };
        cb.on_clear = [this, &session]() {
            m_completions.clear();
            session.clearTranscript();
        };
        cb.on_input_edited = [this]() {
            m_completions.clear();
        };

        m_console.render(
            ui,
            session.transcript(),
            session.transcriptRevision(),
            session.isConnected(),
            session.isBusy(),
            session.isDebugPaused(),
            cb
        );

        // Optional compact Tab-completion suggestion bar when multiple matches exist
        if (m_completions.size() > 1u) {
            if (auto comp_row = guikit::Row(ui, {
                .gap = 4.0f,
                .padding = guikit::Padding::Symmetric(8.0f, 4.0f),
                .align = guikit::Alignment::Center
            })) {
                const keel::usize limit = keel::min<keel::usize>(8u, m_completions.size());
                for (keel::usize i = 0u; i < limit; ++i) {
                    if (guikit::Button(ui, {
                        .text = m_completions[i].as_ref(),
                        .size = guikit::UiSize::Xs,
                        .style = guikit::ButtonStyle::Soft
                    })) {
                        const keel::String completed = keel::format("{}{}{}", m_compHead, m_completions[i], m_compTail);
                        const keel::usize new_cur = m_compHead.size() + m_completions[i].size();
                        m_completions.clear();
                        m_console.setInput(completed.as_ref(), new_cur);
                        m_console.requestFocusNextFrame();
                    }
                }
            }
        }
    }
}

} // namespace numkit::ide
