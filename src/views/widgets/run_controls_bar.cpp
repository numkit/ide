#include <numkit/ide/views/widgets/run_controls_bar.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/separator.hpp>

namespace numkit::ide {

void RunControlsBar::render(
    guikit::Context& ui,
    const EngineSession& session,
    bool has_active_doc,
    bool can_save,
    const RunControlsCallbacks& cb
) {
    const bool paused = session.isDebugPaused();
    const bool connected = session.isConnected();
    const bool busy = session.isBusy();
    const bool can_run = has_active_doc && connected && !busy && !paused;
    const bool can_stop = busy || paused;

    // ── Group 1: File Actions (New, Save, Save As) ──────────────────────────
    const guikit::Response new_res = guikit::Button(ui, {
        .icon = guikit::Icon::Plus(),
        .square = true,
        .tooltip = "New Script (Ctrl+N)",
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Ghost
    });
    m_newId = new_res.id;
    if (new_res && cb.on_new_script) {
        cb.on_new_script();
    }

    const guikit::Response save_res = guikit::Button(ui, {
        .icon = guikit::Icon::Save(),
        .square = true,
        .tooltip = "Save Script (Ctrl+S)",
        .disabled = !has_active_doc || !can_save,
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Ghost
    });
    m_saveId = save_res.id;
    if (save_res && cb.on_save) {
        cb.on_save();
    }

    const guikit::Response save_as_res = guikit::Button(ui, {
        .icon = guikit::Icon::SaveAs(),
        .square = true,
        .tooltip = "Save Script As... (Ctrl+Shift+S)",
        .disabled = !has_active_doc,
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Ghost
    });
    m_saveAsId = save_as_res.id;
    if (save_as_res && cb.on_save_as) {
        cb.on_save_as();
    }

    guikit::Separator(ui, {.orientation = guikit::Orientation::Vertical, .extentRatio = 0.6f});

    // ── Group 2: Execution Controls (Run, Run Section, Stop) ────────────────
    const guikit::Response run_res = guikit::Button(ui, {
        .icon = guikit::Icon::Play(),
        .square = true,
        .tooltip = "Run Script (F5)",
        .disabled = !can_run,
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Soft,
        .variant = guikit::UiVariant::Primary
    });
    m_runId = run_res.id;
    if (run_res && cb.on_run) {
        cb.on_run();
    }

    const guikit::Response run_sec_res = guikit::Button(ui, {
        .icon = guikit::Icon::RunSection(),
        .square = true,
        .tooltip = "Run Section (Ctrl+Enter)",
        .disabled = !can_run,
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Ghost
    });
    m_runSectionId = run_sec_res.id;
    if (run_sec_res && cb.on_run_section) {
        cb.on_run_section();
    }

    const guikit::Response stop_res = guikit::Button(ui, {
        .icon = guikit::Icon::Stop(),
        .square = true,
        .tooltip = paused ? "Stop Debugging (Ctrl+C)" : "Interrupt Execution (Ctrl+C)",
        .disabled = !can_stop,
        .size = guikit::UiSize::Sm,
        .style = can_stop ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
        .variant = can_stop ? guikit::UiVariant::Danger : guikit::UiVariant::Default
    });
    m_stopId = stop_res.id;
    if (stop_res && cb.on_stop) {
        cb.on_stop();
    }

    if (cb.on_restart) {
        const guikit::Response restart_res = guikit::Button(ui, {
            .text = connected ? keel::StringRef{} : keel::StringRef("Restart"),
            .icon = guikit::Icon::Refresh(),
            .square = connected,
            .tooltip = connected
                ? "Restart Engine Process"
                : "Engine disconnected — click to restart NumKit engine",
            .size = guikit::UiSize::Sm,
            .style = connected ? guikit::ButtonStyle::Ghost : guikit::ButtonStyle::Soft,
            .variant = connected ? guikit::UiVariant::Default : guikit::UiVariant::Danger
        });
        m_restartId = restart_res.id;
        if (restart_res) {
            cb.on_restart();
        }
    } else {
        m_restartId = guikit::Id::Null();
    }
}

} // namespace numkit::ide
