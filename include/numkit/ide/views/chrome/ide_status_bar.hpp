#pragma once

#include <guikit/context.hpp>
#include <guikit/app/main_window.hpp>
#include <keel/core.h>
#include <keel/function_ref.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>

namespace numkit::ide {

/// Bottom IDE status bar showing engine state/telemetry on the left and UI frame metrics on the right.
class IdeStatusBar {
public:
    void render(
        guikit::Context& ui,
        const EngineSession& session,
        guikit::MainWindow* window,
        keel::FunctionRef<void()> on_restart_engine = {}
    ) const;
};

} // namespace numkit::ide
