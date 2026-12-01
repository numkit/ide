#pragma once

#include <guikit/context.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide {

/// Callbacks dispatched by `RunControlsBar` when the user triggers file, execution, or debugger actions.
struct RunControlsCallbacks {
    keel::Function<void()> on_new_script{};
    keel::Function<void()> on_save{};
    keel::Function<void(bool force_debug_step)> on_run{};
    keel::Function<void()> on_run_section{};
    keel::Function<void(WireDebugAction action)> on_debug_action{};
};

/// Inline script & debugger action controls (`+`, `Save`, `Run`, `Run Section`, `Step In`, debug steps, `Stop on Error`).
class RunControlsBar {
public:
    void render(
        guikit::Context& ui,
        const EngineSession& session,
        bool has_active_doc,
        bool can_save,
        bool& stop_on_error,
        const RunControlsCallbacks& cb
    ) const;
};

} // namespace numkit::ide
