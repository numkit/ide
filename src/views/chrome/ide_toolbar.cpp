#include <numkit/ide/views/chrome/ide_toolbar.hpp>

#include <guikit/surfaces/header_bar.hpp>
#include <guikit/surfaces/menu_bar.hpp>

namespace numkit::ide {

void IdeToolbar::render(
    guikit::Context& ui,
    EngineSession& session,
    guikit::MainWindow* window,
    bool has_active_doc,
    bool can_save_doc,
    bool& stop_on_error,
    const IdeViewToggles& toggles,
    const IdeToolbarCallbacks& cb
) {
    if (auto tb = guikit::HeaderBar(ui, {
        .showWindowTitle = false,
        .showWindowControls = false,
        .bindToWindow = false,
        .allowDrag = false,
        .allowDoubleClickMaximize = false,
        .height = 36.0f,
        .background = guikit::StateColor{ui.GetTheme().palette.surface},
        .size = guikit::UiSize::Sm
    })) {
        if (auto mb = guikit::MenuBar(ui, {
            .style = guikit::MenuBarStyle::Compact,
            .size = guikit::UiSize::Sm
        })) {
            if (auto file = mb.Menu("File")) {
                if (file.Item("New Script", {.shortcut = "Ctrl+N", .icon = guikit::Icon::Plus()})) {
                    if (cb.on_new_script) {
                        cb.on_new_script();
                    }
                }
                if (window != nullptr) {
                    if (file.Item("Open Script...", {.shortcut = "Ctrl+O", .icon = guikit::Icon::Folder()})) {
                        const guikit::FileDialogFilter filters[2] = {
                            {.name = "NumKit / MATLAB Scripts", .pattern = "*.m;*.nk"},
                            {.name = "All Files", .pattern = "*.*"}
                        };
                        guikit::FileDialogOptions fopts;
                        fopts.kind = guikit::FileDialogKind::OpenFile;
                        fopts.title = "Open Script";
                        fopts.defaultPath = session.cwd();
                        fopts.filters = keel::ArrayRef<guikit::FileDialogFilter>(filters, 2u);
                        const guikit::FileDialogResult sel = window->ShowFileDialog(fopts);
                        if (sel.accepted && !sel.paths.empty() && cb.on_open_script) {
                            cb.on_open_script(sel.paths[0u].as_ref());
                        }
                    }
                }
                if (file.Item("Save Script", {.shortcut = "Ctrl+S", .disabled = !has_active_doc})) {
                    if (cb.on_save_script) {
                        cb.on_save_script();
                    }
                }
                if (window != nullptr) {
                    file.Separator();
                    if (file.Item("Select numkit Executable...", {.icon = guikit::Icon::Folder()})) {
                        guikit::FileDialogOptions fopts;
                        fopts.kind = guikit::FileDialogKind::OpenFile;
                        fopts.title = "Select numkit executable";
                        const guikit::FileDialogResult sel = window->ShowFileDialog(fopts);
                        if (sel.accepted && !sel.paths.empty() && cb.on_select_engine_exe) {
                            cb.on_select_engine_exe(sel.paths[0u].as_ref());
                        }
                    }
                }
                file.Separator();
                if (file.Item("Exit", {.shortcut = "Alt+F4", .variant = guikit::UiVariant::Danger})) {
                    if (cb.on_exit) {
                        cb.on_exit();
                    }
                }
            }

            if (auto eng = mb.Menu("Engine")) {
                const bool connected = session.isConnected();
                const bool paused = session.isDebugPaused();
                const bool busy = session.isBusy();

                if (eng.Item("Run Active Script", {
                    .shortcut = "F5",
                    .icon = guikit::Icon::Play(),
                    .disabled = !connected || busy || paused || !has_active_doc
                })) {
                    if (cb.on_run_script) {
                        cb.on_run_script(false);
                    }
                }
                if (eng.Item("Continue Debugging", {
                    .shortcut = "F8",
                    .icon = guikit::Icon::Play(),
                    .disabled = !paused
                })) {
                    if (cb.on_debug_action) {
                        cb.on_debug_action(WireDebugAction::Continue);
                    }
                }
                if (eng.Item("Step Over", {.shortcut = "F10", .disabled = !paused})) {
                    if (cb.on_debug_action) {
                        cb.on_debug_action(WireDebugAction::StepOver);
                    }
                }
                if (eng.Item("Step Into", {.shortcut = "F11", .disabled = !paused})) {
                    if (cb.on_debug_action) {
                        cb.on_debug_action(WireDebugAction::StepInto);
                    }
                }
                if (eng.Item("Step Out", {.shortcut = "Shift+F11", .disabled = !paused})) {
                    if (cb.on_debug_action) {
                        cb.on_debug_action(WireDebugAction::StepOut);
                    }
                }
                if (eng.Item("Interrupt / Stop", {
                    .shortcut = "Ctrl+C",
                    .icon = guikit::Icon::Stop(),
                    .disabled = !paused && !busy
                })) {
                    if (paused) {
                        if (cb.on_debug_action) {
                            cb.on_debug_action(WireDebugAction::Stop);
                        }
                    } else {
                        session.cancelEval();
                    }
                }
                eng.Separator();
                if (eng.Item("Refresh Workspace", {.icon = guikit::Icon::Refresh(), .disabled = !connected})) {
                    (void)session.refreshWorkspace();
                }
                if (eng.Item("Clear Workspace", {.icon = guikit::Icon::Trash(), .variant = guikit::UiVariant::Danger, .disabled = !connected || paused})) {
                    (void)session.resetWorkspace();
                }
                eng.Separator();
                if (eng.Item("Restart Engine Process", {.icon = guikit::Icon::Play()})) {
                    if (cb.on_restart_engine) {
                        cb.on_restart_engine();
                    }
                }
            }

            if (auto view = mb.Menu("View")) {
                if (toggles.show_files != nullptr) {
                    view.Checkbox("Current Folder", *toggles.show_files, {.keepOpen = true});
                }
                if (toggles.show_workspace != nullptr) {
                    view.Checkbox("Workspace", *toggles.show_workspace, {.keepOpen = true});
                }
                if (toggles.show_command != nullptr) {
                    view.Checkbox("Command Window", *toggles.show_command, {.keepOpen = true});
                }
                view.Separator();
                if (view.Item("Reset Layout")) {
                    if (cb.on_reset_layout) {
                        cb.on_reset_layout();
                    }
                }
                view.Separator();
                if (toggles.dark_theme != nullptr) {
                    if (view.Checkbox("Dark Theme", *toggles.dark_theme, {.keepOpen = true})) {
                        ui.SetThemeMode(*toggles.dark_theme ? guikit::ThemeMode::Dark : guikit::ThemeMode::Light);
                    }
                }
                if (window != nullptr && window->SupportsCustomTitleBar() && window->SupportsServerTitleBar()) {
                    bool csd = window->IsCustomTitleBar();
                    if (view.Checkbox("Custom Title Bar", csd, {.keepOpen = true})) {
                        (void)window->SetCustomTitleBar(csd);
                    }
                }
            }
        }

        tb.Separator();
        m_runControls.render(
            ui,
            session,
            has_active_doc,
            can_save_doc,
            stop_on_error,
            RunControlsCallbacks{
                .on_new_script = [&cb]() { if (cb.on_new_script) cb.on_new_script(); },
                .on_save = [&cb]() { if (cb.on_save_script) cb.on_save_script(); },
                .on_run = [&cb](bool step) { if (cb.on_run_script) cb.on_run_script(step); },
                .on_run_section = [&cb]() { if (cb.on_run_section) cb.on_run_section(); },
                .on_debug_action = [&cb](WireDebugAction a) { if (cb.on_debug_action) cb.on_debug_action(a); }
            }
        );

        tb.Separator();
        m_workingDirBar.render(
            ui,
            session,
            window,
            [&cb](keel::StringRef dir) {
                if (cb.on_open_virtual_folder_picker) {
                    cb.on_open_virtual_folder_picker(dir);
                }
            },
            [&cb](keel::StringRef new_dir) {
                if (cb.on_cwd_changed) {
                    cb.on_cwd_changed(new_dir);
                }
            }
        );
    }
}

} // namespace numkit::ide
