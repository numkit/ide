#pragma once

#include <guikit/context.hpp>
#include <guikit/app/main_window.hpp>
#include <guikit/fields/text_area.hpp>
#include <guikit/style/palette.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_host_capabilities.hpp>
#include <numkit/ide/views/widgets/run_controls_bar.hpp>
#include <numkit/ide/views/widgets/working_dir_bar.hpp>

namespace numkit::ide {

/// Display host window type for `Filesystem`, `Workspace`, and `Figures` surfaces inside `IdeApp`.
enum class IdeSurfaceMode : keel::u8 {
    ModalDialog = 0u,
    SeparateWindow = 1u,
};

/// Visibility, layout, and appearance toggles bound to the `View` and `Layout` menus inside `IdeToolbar`.
struct IdeViewToggles {
    bool* show_filesystem = nullptr;
    bool* show_workspace = nullptr;
    bool* show_figures = nullptr;
    bool* show_terminal = nullptr;
    bool* auto_open_figures = nullptr;
    IdeSurfaceMode* workspace_mode = nullptr;
    IdeSurfaceMode* figures_mode = nullptr;
    IdeSurfaceMode* filesystem_mode = nullptr;
    IdeSurfaceMode* terminal_mode = nullptr;
    guikit::ThemePreset theme_preset = guikit::ThemePreset::Dark;
    guikit::SyntaxPreset syntax_preset = guikit::SyntaxPreset::Auto;
    guikit::EditorScrollbarMode editor_scrollbar_mode = guikit::EditorScrollbarMode::Minimap;
    keel::f32 ui_scale = 1.0f;
    bool left_sidebar_open = true;
    bool bottom_panel_open = true;
    bool right_sidebar_open = true;
};

/// Engine and debugger behavior toggles bound to the `Engine` menu inside `IdeToolbar`.
struct IdeEngineToggles {
    bool* stop_on_error = nullptr;
    bool* auto_open_paused_file = nullptr;
    bool* change_folder_on_run = nullptr;
    bool* terminal_auto_execute_paste = nullptr;
};

/// Action callbacks dispatched by `IdeToolbar` menus and embedded control widgets.
struct IdeToolbarCallbacks {
    keel::Function<void()> on_new_script{};
    keel::Function<void()> on_open_examples_gallery{};
    keel::Function<void()> on_open_package_manager{};
    keel::Function<void(keel::StringRef path)> on_open_script{};
    keel::Function<void()> on_import_files{};
    keel::Function<void()> on_download_active_script{};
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
    keel::Function<void()> on_open_workspace{};
    keel::Function<void()> on_open_figures{};
    keel::Function<void()> on_open_filesystem{};
    keel::Function<void()> on_open_terminal{};
    keel::Function<void(bool enabled)> on_select_auto_open_figures{};
    keel::Function<void(IdeSurfaceMode mode)> on_select_workspace_mode{};
    keel::Function<void(IdeSurfaceMode mode)> on_select_figures_mode{};
    keel::Function<void(IdeSurfaceMode mode)> on_select_filesystem_mode{};
    keel::Function<void(IdeSurfaceMode mode)> on_select_terminal_mode{};
    keel::Function<void(guikit::ThemePreset preset)> on_select_theme{};
    keel::Function<void(guikit::SyntaxPreset preset)> on_select_syntax_theme{};
    keel::Function<void(guikit::EditorScrollbarMode mode)> on_select_editor_scrollbar_mode{};
    keel::Function<void(keel::f32 scale)> on_select_ui_scale{};
    keel::Function<void()> on_toggle_left_sidebar{};
    keel::Function<void()> on_toggle_bottom_panel{};
    keel::Function<void()> on_toggle_right_sidebar{};
};

/// Unified top IDE toolbar composing compact `File / Engine / View / Layout` menus, `RunControlsBar`, and `WorkingDirBar`.
class IdeToolbar {
public:
    IdeToolbar() = default;
    ~IdeToolbar() noexcept {
        if (m_alive) {
            *m_alive = false;
        }
    }

    void render(
        guikit::Context& ui,
        EngineSession& session,
        guikit::MainWindow* window,
        bool has_active_doc,
        bool can_save_doc,
        const IdeEngineToggles& engine_toggles,
        const IdeViewToggles& view_toggles,
        const IdeToolbarCallbacks& cb,
        const IdeHostCapabilities& host_caps = IdeHostCapabilities::defaults()
    );

    [[nodiscard]] RunControlsBar& runControls() noexcept { return m_runControls; }
    [[nodiscard]] const RunControlsBar& runControls() const noexcept { return m_runControls; }
    [[nodiscard]] WorkingDirBar& workingDirBar() noexcept { return m_workingDirBar; }
    [[nodiscard]] const WorkingDirBar& workingDirBar() const noexcept { return m_workingDirBar; }

    [[nodiscard]] guikit::Id workspaceButtonId() const noexcept { return m_workspaceBtnId; }
    [[nodiscard]] guikit::Id figuresButtonId() const noexcept { return m_figuresBtnId; }
    [[nodiscard]] guikit::Id filesystemButtonId() const noexcept { return m_filesystemBtnId; }
    [[nodiscard]] guikit::Id terminalButtonId() const noexcept { return m_terminalBtnId; }
    [[nodiscard]] guikit::Id leftSidebarButtonId() const noexcept { return m_leftSidebarBtnId; }
    [[nodiscard]] guikit::Id bottomPanelButtonId() const noexcept { return m_bottomPanelBtnId; }
    [[nodiscard]] guikit::Id rightSidebarButtonId() const noexcept { return m_rightSidebarBtnId; }

private:
    RunControlsBar m_runControls{};
    WorkingDirBar m_workingDirBar{};
    guikit::Id m_workspaceBtnId{};
    guikit::Id m_figuresBtnId{};
    guikit::Id m_filesystemBtnId{};
    guikit::Id m_terminalBtnId{};
    guikit::Id m_leftSidebarBtnId{};
    guikit::Id m_bottomPanelBtnId{};
    guikit::Id m_rightSidebarBtnId{};
    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    keel::String m_pendingOpenPath{};
    bool m_hasPendingOpenPath = false;
};

} // namespace numkit::ide
