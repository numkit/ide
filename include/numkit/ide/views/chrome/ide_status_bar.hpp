#pragma once

#include <guikit/context.hpp>
#include <guikit/app/main_window.hpp>
#include <keel/core.h>
#include <keel/function_ref.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>

namespace numkit::ide {

/// Bottom IDE status bar showing engine connection state, workspace footprint, CWD, frame metrics, and backend.
class IdeStatusBar {
public:
    void render(
        guikit::Context& ui,
        const EngineSession& session,
        guikit::MainWindow* window,
        keel::StringRef backend_summary,
        keel::FunctionRef<void()> on_restart_engine = {},
        keel::FunctionRef<void()> on_open_workspace_inspector = {},
        keel::FunctionRef<void()> on_open_files_browser = {}
    ) const;
};

} // namespace numkit::ide
