#include <numkit/ide/views/chrome/ide_status_bar.hpp>

#include <guikit/surfaces/status_bar.hpp>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

void IdeStatusBar::render(
    guikit::Context& ui,
    const EngineSession& session,
    guikit::MainWindow* window,
    keel::StringRef backend_summary,
    keel::FunctionRef<void()> on_restart_engine
) const {
    if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
        const bool connected = session.isConnected();
        const bool paused = session.isDebugPaused();
        const guikit::Color led = !connected
            ? ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Danger)
            : ((paused || session.isBusy())
                ? ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Warning)
                : ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Success));

        const keel::StringRef conn_text = !connected
            ? (!session.lastError().empty() ? session.lastError() : keel::StringRef("Disconnected"))
            : (paused
                ? keel::StringRef("Paused (Debug)")
                : (session.isBusy() ? keel::StringRef("Engine Busy") : keel::StringRef("Engine Connected (IPC)")));
        sb.Segment({.text = conn_text, .dotColor = led, .priority = 10});
        if (!connected && on_restart_engine) {
            if (sb.Action({
                .text = "Restart Engine",
                .icon = guikit::Icon::Refresh(),
                .color = guikit::StateColor{led},
                .tooltip = "Restart the NumKit engine process and reconnect IPC",
                .priority = 10
            })) {
                on_restart_engine();
            }
        }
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
