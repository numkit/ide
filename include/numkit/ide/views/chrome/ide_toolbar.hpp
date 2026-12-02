#pragma once

#include <guikit/context.hpp>
#include <guikit/core/main_window.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/widgets/run_controls_bar.hpp>
#include <numkit/ide/views/widgets/working_dir_bar.hpp>

namespace numkit::ide {

/// Visibility and appearance toggles bound to the `View` menu inside `IdeToolbar`.
struct IdeViewToggles {
    bool* show_files = nullptr;
    bool* show_workspace = nullptr;
    bool* show_command = nullptr;
    bool* dark_theme = nullptr;
    bool* inspect_in_separate_window = nullptr;
    bool* figures_in_separate_window = nullptr;
};

/// Engine and debugger behavior toggles bound to the `Engine` menu inside `IdeToolbar`.
struct IdeEngineToggles {
    bool* stop_on_error = nullptr;
    bool* auto_open_paused_file = nullptr;
};

/// Action callbacks dispatched by `IdeToolbar` menus and embedded control widgets.
struct IdeToolbarCallbacks {
    keel::Function<void()> on_new_script{};
    keel::Function<void(keel::StringRef path)> on_open_script{};
    keel::Function<void()> on_save_script{};
    keel::Function<void()> on_save_script_as{};
    keel::Function<void(keel::StringRef exe_path)> on_select_engine_exe{};
    keel::Function<void()> on_restart_engine{};
    keel::Function<void()> on_exit{};
    keel::Function<void()> on_reset_layout{};
    keel::Function<void(bool force_debug_step)> on_run_script{};
    keel::Function<void()> on_run_section{};
    keel::Function<void(WireDebugAction action)> on_debug_action{};
    keel::Function<void(keel::StringRef current_dir)> on_open_virtual_folder_picker{};
    keel::Function<void(keel::StringRef new_dir)> on_cwd_changed{};
    keel::Function<void()> on_open_figures{};
};

/// Unified top IDE toolbar composing compact `File / Engine / View` menus, `RunControlsBar`, and `WorkingDirBar`.
class IdeToolbar {
public:
    void render(
        guikit::Context& ui,
        EngineSession& session,
        guikit::MainWindow* window,
        bool has_active_doc,
        bool can_save_doc,
        const IdeEngineToggles& engine_toggles,
        const IdeViewToggles& view_toggles,
        const IdeToolbarCallbacks& cb
    );

    [[nodiscard]] RunControlsBar& runControls() noexcept { return m_runControls; }
    [[nodiscard]] const RunControlsBar& runControls() const noexcept { return m_runControls; }
    [[nodiscard]] WorkingDirBar& workingDirBar() noexcept { return m_workingDirBar; }
    [[nodiscard]] const WorkingDirBar& workingDirBar() const noexcept { return m_workingDirBar; }

private:
    RunControlsBar m_runControls{};
    WorkingDirBar m_workingDirBar{};
};

} // namespace numkit::ide
