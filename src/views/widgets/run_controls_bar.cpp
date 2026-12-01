#include <numkit/ide/views/widgets/run_controls_bar.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/separator.hpp>

namespace numkit::ide {

void RunControlsBar::render(
    guikit::Context& ui,
    const EngineSession& session,
    bool has_active_doc,
    bool can_save,
    bool& stop_on_error,
    const RunControlsCallbacks& cb
) const {
    const bool paused = session.isDebugPaused();
    const bool connected = session.isConnected();
    const bool busy = session.isBusy();

    if (guikit::Button(ui, {
        .icon = guikit::Icon::Plus(),
        .square = true,
        .tooltip = "New Script (Ctrl+N)",
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Ghost
    })) {
        if (cb.on_new_script) {
            cb.on_new_script();
        }
    }

    if (guikit::Button(ui, {
        .text = "Save",
        .icon = guikit::Icon::Save(),
        .disabled = !has_active_doc || !can_save,
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Outline
    })) {
        if (cb.on_save) {
            cb.on_save();
        }
    }

    guikit::Separator(ui, {.orientation = guikit::Orientation::Vertical, .extentRatio = 0.6f});

    auto send_debug = [&](WireDebugAction action) {
        if (cb.on_debug_action) {
            cb.on_debug_action(action);
        }
    };

    if (paused) {
        if (guikit::Button(ui, {
            .text = "Continue",
            .icon = guikit::Icon::DebugContinue(),
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Soft,
            .variant = guikit::UiVariant::Success
        })) {
            send_debug(WireDebugAction::Continue);
        }
        if (guikit::Button(ui, {
            .icon = guikit::Icon::StepOver(),
            .square = true,
            .tooltip = "Step Over (F10)",
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Outline
        })) {
            send_debug(WireDebugAction::StepOver);
        }
        if (guikit::Button(ui, {
            .icon = guikit::Icon::StepInto(),
            .square = true,
            .tooltip = "Step Into (F11)",
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Outline
        })) {
            send_debug(WireDebugAction::StepInto);
        }
        if (guikit::Button(ui, {
            .icon = guikit::Icon::StepOut(),
            .square = true,
            .tooltip = "Step Out (Shift+F11)",
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Outline
        })) {
            send_debug(WireDebugAction::StepOut);
        }
        if (guikit::Button(ui, {
            .text = "Stop",
            .icon = guikit::Icon::Stop(),
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Soft,
            .variant = guikit::UiVariant::Danger
        })) {
            send_debug(WireDebugAction::Stop);
        }
    } else {
        if (guikit::Button(ui, {
            .text = "Run",
            .icon = guikit::Icon::Play(),
            .disabled = !has_active_doc || !connected || busy,
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Soft,
            .variant = guikit::UiVariant::Primary
        })) {
            if (cb.on_run) {
                cb.on_run(false);
            }
        }
        if (guikit::Button(ui, {
            .text = "Run Section",
            .disabled = !has_active_doc || !connected || busy,
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Outline
        })) {
            if (cb.on_run_section) {
                cb.on_run_section();
            }
        }
        if (guikit::Button(ui, {
            .text = "Step In",
            .icon = guikit::Icon::StepInto(),
            .disabled = !has_active_doc || !connected || busy,
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Outline
        })) {
            if (cb.on_run) {
                cb.on_run(true);
            }
        }
    }

    if (guikit::Button(ui, {
        .text = "Stop on Error",
        .active = stop_on_error,
        .size = guikit::UiSize::Sm,
        .style = stop_on_error ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
        .variant = stop_on_error ? guikit::UiVariant::Warning : guikit::UiVariant::Default
    })) {
        stop_on_error = !stop_on_error;
    }
}

} // namespace numkit::ide
