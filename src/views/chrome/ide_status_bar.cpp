#include <numkit/ide/views/chrome/ide_status_bar.hpp>

#include <guikit/surfaces/status_bar.hpp>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

void IdeStatusBar::render(
    guikit::Context& ui,
    const EngineSession& session,
    guikit::MainWindow* window,
    keel::StringRef backend_summary
) const {
    if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
        const bool paused = session.isDebugPaused();
        const guikit::Color led = !session.isConnected()
            ? ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Danger)
            : ((paused || session.isBusy())
                ? ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Warning)
                : ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Success));

        const keel::StringRef conn_text = !session.isConnected()
            ? (!session.lastError().empty() ? session.lastError() : keel::StringRef("Disconnected"))
            : (paused
                ? keel::StringRef("Paused (Debug)")
                : (session.isBusy() ? keel::StringRef("Engine Busy") : keel::StringRef("Engine Connected (IPC)")));
        sb.Segment({.text = conn_text, .dotColor = led});
        sb.Separator();

        keel::u64 total_bytes = 0u;
        const auto ws = session.workspace();
        for (keel::usize i = 0u; i < ws.size(); ++i) {
            total_bytes += ws[i].bytes;
        }
        sb.Segment({
            .text = ui.Format("{} vars ({})", ws.size(), formatBytes(total_bytes, ui.GetArena()))
        });

        if (!session.cwd().empty()) {
            sb.Separator();
            sb.Segment({.text = session.cwd(), .priority = -1});
        }

        sb.Spacer();

        if (window != nullptr) {
            sb.Segment({.text = window->GetMetrics().GetStatusString(), .priority = -1});
            sb.Separator();
        }
        sb.Segment({.text = backend_summary, .priority = -2});
    }
}

} // namespace numkit::ide
