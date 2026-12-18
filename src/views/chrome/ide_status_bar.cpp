#include <numkit/ide/views/chrome/ide_status_bar.hpp>

#include <guikit/surfaces/status_bar.hpp>
#include <keel/format.h>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::StringRef formatTelemetryRam(keel::u64 bytes, keel::Arena& arena) {
    constexpr keel::f64 kBytesPerMb = 1024.0 * 1024.0;
    constexpr keel::f64 kBytesPerGb = 1024.0 * 1024.0 * 1024.0;
    const keel::f64 gb = keel::as<keel::f64>(bytes) / kBytesPerGb;
    if (gb >= 1.0) {
        return keel::format_arena(arena, "{:.2f} GB", gb);
    }
    const keel::f64 mb = keel::as<keel::f64>(bytes) / kBytesPerMb;
    return keel::format_arena(arena, "{:.1f} MB", mb);
}

} // namespace

void IdeStatusBar::render(
    guikit::Context& ui,
    const EngineSession& session,
    guikit::MainWindow* window,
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

        if (!connected) {
            const keel::StringRef err = session.lastError();
            const keel::StringRef conn_text = err.empty()
                ? keel::StringRef("Engine: Disconnected")
                : (err.starts_with("Engine:")
                    ? err
                    : ui.Format("Engine: Disconnected ({})", err));
            sb.Segment({.text = conn_text, .dotColor = led, .priority = 10});
            if (on_restart_engine) {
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
        } else {
            const keel::StringRef state_text = paused
                ? keel::StringRef("Paused")
                : (session.isBusy() ? keel::StringRef("Busy") : keel::StringRef("Idle"));
            const EngineTelemetryEvent& tel = session.telemetry();
            const keel::StringRef ram_str = formatTelemetryRam(tel.ram_bytes, ui.GetArena());
            const keel::StringRef status_text = tel.has_gpu
                ? ui.Format(
                    "Engine: {} | CPU: {:.1f}% | GPU: {:.1f}% | RAM: {}",
                    state_text,
                    tel.cpu_percent,
                    tel.gpu_percent,
                    ram_str
                )
                : ui.Format(
                    "Engine: {} | CPU: {:.1f}% | RAM: {}",
                    state_text,
                    tel.cpu_percent,
                    ram_str
                );
            sb.Segment({.text = status_text, .dotColor = led, .priority = 10});
        }

        sb.Spacer();

        if (window != nullptr) {
            sb.Segment({.text = window->GetMetrics().GetStatusString(), .priority = -1});
        }
    }
}

} // namespace numkit::ide
