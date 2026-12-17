#pragma once

#include <guikit/context.hpp>
#include <guikit/app/main_window.hpp>
#include <guikit/fields/text_area.hpp>
#include <guikit/style/palette.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/widgets/run_controls_bar.hpp>
#include <numkit/ide/views/widgets/working_dir_bar.hpp>

namespace numkit::ide {

/// Display host window type for Variable Inspector and Figure windows inside `IdeApp`.
enum class IdeSurfaceMode : keel::u8 {
    ModalDialog = 0u,
    SeparateWindow = 1u,
};

/// Visibility and appearance toggles bound to the `View` menu inside `IdeToolbar`.
struct IdeViewToggles {
    bool* show_files = nullptr;
    bool* show_workspace = nullptr;
    bool* show_figures = nullptr;
    bool* show_command = nullptr;
    bool* auto_open_figures = nullptr;
    IdeSurfaceMode* inspect_mode = nullptr;
    IdeSurfaceMode* figure_mode = nullptr;
    IdeSurfaceMode* files_mode = nullptr;
    guikit::ThemePreset theme_preset = guikit::ThemePreset::Dark;
    guikit::SyntaxPreset syntax_preset = guikit::SyntaxPreset::Auto;
    guikit::EditorScrollbarMode editor_scrollbar_mode = guikit::EditorScrollbarMode::Standard;
    bool left_sidebar_open = true;
    bool bottom_panel_open = true;
    bool right_sidebar_open = true;
};

/// Engine and debugger behavior toggles bound to the `Engine` menu inside `IdeToolbar`.
struct IdeEngineToggles {
    bool* stop_on_error = nullptr;
    bool* auto_open_paused_file = nullptr;
    bool* console_auto_execute_paste = nullptr;
};

/// Action callbacks dispatched by `IdeToolbar` menus and embedded control widgets.
struct IdeToolbarCallbacks {
    keel::Function<void()> on_new_script{};
    keel::Function<void(keel::StringRef path)> on_open_script{};
    keel::Function<void()> on_save_script{};
    keel::Function<void()> on_save_script_as{};
    keel::Function<void()> on_close_script{};
    keel::Function<void()> on_close_all_scripts{};
    keel::Function<void(keel::StringRef exe_path)> on_select_engine_exe{};
    keel::Function<void()> on_restart_engine{};
    keel::Function<void()> on_exit{};
    keel::Function<void()> on_reset_layout{};
    keel::Function<void(bool force_debug_step)> on_run_script{};
    keel::Function<void()> on_run_section{};
    keel::Function<void(WireDebugAction action)> on_debug_action{};
    keel::Function<void(keel::StringRef current_dir)> on_open_virtual_folder_picker{};
    keel::Function<void(keel::StringRef new_dir)> on_cwd_changed{};
    keel::Function<void()> on_open_inspector{};
    keel::Function<void()> on_open_figures{};
    keel::Function<void()> on_open_files{};
    keel::Function<void(bool enabled)> on_select_auto_open_figures{};
    keel::Function<void(IdeSurfaceMode mode)> on_select_inspect_mode{};
    keel::Function<void(IdeSurfaceMode mode)> on_select_figure_mode{};
    keel::Function<void(IdeSurfaceMode mode)> on_select_files_mode{};
    keel::Function<void(guikit::ThemePreset preset)> on_select_theme{};
    keel::Function<void(guikit::SyntaxPreset preset)> on_select_syntax_theme{};
    keel::Function<void(guikit::EditorScrollbarMode mode)> on_select_editor_scrollbar_mode{};
    keel::Function<void()> on_toggle_left_sidebar{};
    keel::Function<void()> on_toggle_bottom_panel{};
    keel::Function<void()> on_toggle_right_sidebar{};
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

    [[nodiscard]] guikit::Id inspectorButtonId() const noexcept { return m_inspectorBtnId; }
    [[nodiscard]] guikit::Id figureButtonId() const noexcept { return m_figureBtnId; }
    [[nodiscard]] guikit::Id filesButtonId() const noexcept { return m_filesBtnId; }
    [[nodiscard]] guikit::Id leftSidebarButtonId() const noexcept { return m_leftSidebarBtnId; }
    [[nodiscard]] guikit::Id bottomPanelButtonId() const noexcept { return m_bottomPanelBtnId; }
    [[nodiscard]] guikit::Id rightSidebarButtonId() const noexcept { return m_rightSidebarBtnId; }

private:
    RunControlsBar m_runControls{};
    WorkingDirBar m_workingDirBar{};
    guikit::Id m_inspectorBtnId{};
    guikit::Id m_figureBtnId{};
    guikit::Id m_filesBtnId{};
    guikit::Id m_leftSidebarBtnId{};
    guikit::Id m_bottomPanelBtnId{};
    guikit::Id m_rightSidebarBtnId{};
};

} // namespace numkit::ide
