#include <numkit/ide/views/chrome/ide_toolbar.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/surfaces/menu_bar.hpp>
#include <guikit/surfaces/toolbar.hpp>
#include <keel/fs.h>
#include <keel/utf8.h>

namespace numkit::ide {

void IdeToolbar::render(
    guikit::Context& ui,
    EngineSession& session,
    guikit::MainWindow* window,
    bool has_active_doc,
    bool can_save_doc,
    const IdeEngineToggles& engine_toggles,
    const IdeViewToggles& view_toggles,
    const IdeToolbarCallbacks& cb,
    const IdeHostCapabilities& host_caps
) {
    if (m_hasPendingOpenPath) {
        const keel::String path = keel::move(m_pendingOpenPath);
        m_pendingOpenPath.clear();
        m_hasPendingOpenPath = false;
        if (cb.on_open_script && !path.empty()) {
            cb.on_open_script(path.as_ref());
        }
    }
    if (auto tb = guikit::Toolbar(ui, {
        .style = guikit::ToolbarStyle::Header,
        .overflow = guikit::ToolbarOverflow::AutoCompact,
        .size = guikit::UiSize::Sm
    })) {
        if (auto mb = guikit::MenuBar(ui, {
            .style = guikit::MenuBarStyle::Compact,
            .size = guikit::UiSize::Sm
        })) {
            if (auto file = mb.Menu("File")) {
                const auto& host = ui.GetWindowHostService();

                if (file.Item("New Script", {.action = guikit::KeyAction::New, .icon = guikit::Icon::Plus()})) {
                    if (cb.on_new_script) {
                        cb.on_new_script();
                    }
                }
                if (file.Item("Examples Gallery...", {.icon = guikit::Icon::LineChart()})) {
                    if (cb.on_open_examples_gallery) {
                        cb.on_open_examples_gallery();
                    }
                }
                if (host_caps.native_file_dialogs) {
                    if (file.Item("Open...", {.action = guikit::KeyAction::Open, .icon = guikit::Icon::Edit()})) {
                        const keel::String all_data_pat = session.buildDataFormatsWildcardPattern();
                        const keel::String container_pat = session.buildDataFormatsWildcardPattern(
                            WireDataFormatCategory::Container
                        );
                        const keel::String signal_pat = session.buildDataFormatsWildcardPattern(
                            WireDataFormatCategory::Signal
                        );
                        const keel::String numkit_all_pat = all_data_pat.empty()
                            ? keel::String::from("*.m;*.nk")
                            : keel::format("*.m;*.nk;{}", all_data_pat);

                        keel::SmallArray<guikit::FileDialogFilter, 6> filters;
                        filters.push_back({.name = "NumKit Files", .pattern = numkit_all_pat.as_ref()});
                        filters.push_back({.name = "Scripts", .pattern = "*.m;*.nk"});
                        if (!container_pat.empty()) {
                            filters.push_back({.name = "Data Containers", .pattern = container_pat.as_ref()});
                        }
                        if (!signal_pat.empty()) {
                            filters.push_back({.name = "Audio & Signal Files", .pattern = signal_pat.as_ref()});
                        }
                        filters.push_back({.name = "Text & CSV", .pattern = "*.csv;*.json;*.txt;*.md"});
                        filters.push_back({.name = "All Files", .pattern = "*.*"});

                        guikit::FileDialogOptions fopts;
                        fopts.kind = guikit::FileDialogKind::OpenFile;
                        fopts.title = "Open File";
                        fopts.defaultPath = session.cwd();
                        fopts.filters = filters.as_ref();
                        if (host.showFileDialog) {
                            const guikit::FileDialogResult sel = guikit::ShowOpenFileDialog(ui, fopts);
                            if (sel.accepted && !sel.paths.empty() && cb.on_open_script) {
                                cb.on_open_script(sel.paths[0u].as_ref());
                            }
                        } else if (host.showFileDialogAsync) {
                            keel::Arc<bool> alive = m_alive;
                            IdeToolbar* self = this;
                            guikit::Context* ui_ptr = &ui;
                            guikit::ShowFileDialogAsync(ui, fopts, [alive, self, ui_ptr](guikit::FileDialogResult sel) {
                                if (!*alive || !sel.accepted || sel.paths.empty()) {
                                    return;
                                }
                                self->m_pendingOpenPath = sel.paths[0u].clone();
                                self->m_hasPendingOpenPath = true;
                                ui_ptr->RequestRepaint(2);
                            });
                        } else if (window != nullptr) {
                            const guikit::FileDialogResult sel = window->ShowFileDialog(fopts);
                            if (sel.accepted && !sel.paths.empty() && cb.on_open_script) {
                                cb.on_open_script(sel.paths[0u].as_ref());
                            }
                        }
                    }
                } else if (host_caps.virtual_file_transfer) {
                    if (file.Item("Import...", {.action = guikit::KeyAction::Open, .icon = guikit::Icon::Download()})) {
                        if (cb.on_import_files) {
                            cb.on_import_files();
                        }
                    }
                }
                if (host_caps.host_folder_navigation) {
                    if (file.Item("Open Folder...", {
                        .chord = guikit::KeyChord::Primary(guikit::Key::O, true),
                        .icon = guikit::Icon::Folder()
                    })) {
                        m_workingDirBar.promptAndSelectDirectory(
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
                            },
                            "Open Folder"
                        );
                    }
                    const keel::ArrayRef<keel::String> recent_dirs = m_workingDirBar.recentDirectories();
                    if (auto rec_menu = file.SubMenu("Open Recent Folder", {
                        .icon = guikit::Icon::Folder(),
                        .disabled = recent_dirs.empty()
                    })) {
                        const keel::String cur_cwd_norm = !session.cwd().empty()
                            ? keel::path_normalize(session.cwd())
                            : keel::String::from(m_workingDirBar.currentPath());
                        keel::String chosen_recent{};
                        for (keel::usize i = 0u; i < recent_dirs.size(); ++i) {
                            const keel::String disp = WorkingDirBar::formatDisplayPath(recent_dirs[i].as_ref());
                            const bool is_cur = !cur_cwd_norm.empty() &&
                                keel::ascii_equals_ignore_case(recent_dirs[i].as_ref(), cur_cwd_norm.as_ref());
                            ui.PushId(keel::as<keel::i32>(i));
                            if (rec_menu.Item(disp.as_ref(), {
                                .checked = is_cur,
                                .hasCheck = true
                            })) {
                                chosen_recent = recent_dirs[i].clone();
                            }
                            ui.PopId();
                        }
                        if (!chosen_recent.empty()) {
                            m_workingDirBar.selectDirectory(
                                ui,
                                session,
                                chosen_recent.as_ref(),
                                [&cb](keel::StringRef new_dir) {
                                    if (cb.on_cwd_changed) {
                                        cb.on_cwd_changed(new_dir);
                                    }
                                }
                            );
                        }
                        rec_menu.Separator();
                        if (rec_menu.Item("Clear Recent Folders", {
                            .icon = guikit::Icon::Trash(),
                            .disabled = (recent_dirs.size() <= 1u)
                        })) {
                            m_workingDirBar.clearRecentDirectories();
                        }
                    }
                }
                file.Separator();
                if (file.Item("Save Script", {
                    .action = guikit::KeyAction::Save,
                    .icon = guikit::Icon::Save(),
                    .disabled = !has_active_doc
                })) {
                    if (cb.on_save_script) {
                        cb.on_save_script();
                    }
                }
                if (file.Item("Save Script As...", {
                    .action = guikit::KeyAction::SaveAs,
                    .icon = guikit::Icon::SaveAs(),
                    .disabled = !has_active_doc
                })) {
                    if (cb.on_save_script_as) {
                        cb.on_save_script_as();
                    }
                }
                if (host_caps.virtual_file_transfer) {
                    if (file.Item("Download Script", {
                        .icon = guikit::Icon::Download(),
                        .disabled = !has_active_doc
                    })) {
                        if (cb.on_download_active_script) {
                            cb.on_download_active_script();
                        }
                    }
                }
                file.Separator();
                if (file.Item("Close Script", {
                    .shortcut = "Ctrl+W",
                    .icon = guikit::Icon::Close(),
                    .disabled = !has_active_doc
                })) {
                    if (cb.on_close_script) {
                        cb.on_close_script();
                    }
                }
                if (file.Item("Close All Scripts", {
                    .disabled = !has_active_doc
                })) {
                    if (cb.on_close_all_scripts) {
                        cb.on_close_all_scripts();
                    }
                }
                if (host_caps.native_file_dialogs) {
                    file.Separator();
                    if (file.Item("Select numkit Executable...", {.icon = guikit::Icon::Folder()})) {
                        guikit::FileDialogOptions fopts;
                        fopts.kind = guikit::FileDialogKind::OpenFile;
                        fopts.title = "Select numkit executable";
                        const guikit::FileDialogResult sel = host.showFileDialog
                            ? guikit::ShowOpenFileDialog(ui, fopts)
                            : (window != nullptr ? window->ShowFileDialog(fopts) : guikit::FileDialogResult{});
                        if (sel.accepted && !sel.paths.empty() && cb.on_select_engine_exe) {
                            cb.on_select_engine_exe(sel.paths[0u].as_ref());
                        }
                    }
                }
                if (host_caps.window_close) {
                    file.Separator();
                    if (file.Item("Exit", {.shortcut = "Alt+F4", .variant = guikit::UiVariant::Danger})) {
                        if (cb.on_exit) {
                            cb.on_exit();
                        }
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
                if (eng.Item("Run Section", {
                    .shortcut = "Ctrl+Enter",
                    .icon = guikit::Icon::RunSection(),
                    .disabled = !connected || busy || paused || !has_active_doc
                })) {
                    if (cb.on_run_section) {
                        cb.on_run_section();
                    }
                }
                if (eng.Item("Continue Debugging", {
                    .shortcut = "F8",
                    .icon = guikit::Icon::DebugContinue(),
                    .disabled = !paused
                })) {
                    if (cb.on_debug_action) {
                        cb.on_debug_action(WireDebugAction::Continue);
                    }
                }
                if (eng.Item("Step Over", {.shortcut = "F10", .icon = guikit::Icon::StepOver(), .disabled = !paused})) {
                    if (cb.on_debug_action) {
                        cb.on_debug_action(WireDebugAction::StepOver);
                    }
                }
                if (eng.Item("Step Into", {.shortcut = "F11", .icon = guikit::Icon::StepInto(), .disabled = !paused})) {
                    if (cb.on_debug_action) {
                        cb.on_debug_action(WireDebugAction::StepInto);
                    }
                }
                if (eng.Item("Step Out", {.shortcut = "Shift+F11", .icon = guikit::Icon::StepOut(), .disabled = !paused})) {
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
                if (engine_toggles.change_folder_on_run != nullptr ||
                    engine_toggles.stop_on_error != nullptr ||
                    engine_toggles.auto_open_paused_file != nullptr ||
                    engine_toggles.terminal_auto_execute_paste != nullptr) {
                    eng.Separator();
                    if (engine_toggles.change_folder_on_run != nullptr) {
                        eng.Checkbox("Change Folder on Script Run", *engine_toggles.change_folder_on_run, {.keepOpen = true});
                    }
                    if (engine_toggles.stop_on_error != nullptr) {
                        eng.Checkbox("Stop on Error", *engine_toggles.stop_on_error, {.keepOpen = true});
                    }
                    if (engine_toggles.auto_open_paused_file != nullptr) {
                        eng.Checkbox("Auto-Open Paused File", *engine_toggles.auto_open_paused_file, {.keepOpen = true});
                    }
                    if (engine_toggles.terminal_auto_execute_paste != nullptr) {
                        eng.Checkbox("Auto-Execute Terminal Paste", *engine_toggles.terminal_auto_execute_paste, {.keepOpen = true});
                    }
                }
                eng.Separator();
                if (eng.Item("Package Manager...", {.icon = guikit::Icon::Settings(), .disabled = !connected})) {
                    if (cb.on_open_package_manager) {
                        cb.on_open_package_manager();
                    }
                }
                eng.Separator();
                if (eng.Item("Refresh Workspace", {.icon = guikit::Icon::Refresh(), .disabled = !connected})) {
                    keel::discard(session.refreshWorkspace());
                }
                if (eng.Item("Clear Workspace", {.icon = guikit::Icon::Trash(), .variant = guikit::UiVariant::Danger, .disabled = !connected || paused})) {
                    keel::discard(session.resetWorkspace());
                }
                eng.Separator();
                if (eng.Item("Restart Engine Process", {.icon = guikit::Icon::Refresh()})) {
                    if (cb.on_restart_engine) {
                        cb.on_restart_engine();
                    }
                }
            }

            if (auto view = mb.Menu("View")) {
                if (auto tm = view.SubMenu("Theme")) {
                    guikit::ThemePreset cur_theme = view_toggles.theme_preset;
                    for (keel::usize i = 0u; i < guikit::kThemePresetCount; ++i) {
                        ui.PushId(keel::as<keel::i32>(i));
                        const guikit::ThemePreset preset = keel::from_underlying<guikit::ThemePreset>(i);
                        if (tm.Radio(guikit::ThemePresetName(preset), cur_theme, preset, {.keepOpen = true}).changed) {
                            if (cb.on_select_theme) {
                                cb.on_select_theme(cur_theme);
                            }
                        }
                        ui.PopId();
                    }
                }
                if (auto etm = view.SubMenu("Editor Theme")) {
                    guikit::SyntaxPreset cur_syntax = view_toggles.syntax_preset;
                    for (keel::usize i = 0u; i < guikit::kSyntaxPresetCount; ++i) {
                        ui.PushId(keel::as<keel::i32>(100u + i));
                        const guikit::SyntaxPreset sp = keel::from_underlying<guikit::SyntaxPreset>(i);
                        if (etm.Radio(guikit::SyntaxPresetName(sp), cur_syntax, sp, {.keepOpen = true}).changed) {
                            if (cb.on_select_syntax_theme) {
                                cb.on_select_syntax_theme(cur_syntax);
                            }
                        }
                        ui.PopId();
                    }
                    etm.Separator();
                    guikit::EditorScrollbarMode sb_mode = view_toggles.editor_scrollbar_mode;
                    bool sb_changed = false;
                    sb_changed = etm.Radio(
                        "Standard Scrollbar",
                        sb_mode,
                        guikit::EditorScrollbarMode::Standard,
                        {.keepOpen = true}
                    ).changed || sb_changed;
                    sb_changed = etm.Radio(
                        "Code Minimap",
                        sb_mode,
                        guikit::EditorScrollbarMode::Minimap,
                        {.keepOpen = true}
                    ).changed || sb_changed;
                    if (sb_changed && cb.on_select_editor_scrollbar_mode) {
                        cb.on_select_editor_scrollbar_mode(sb_mode);
                    }
                }
                view.Separator();
                if (auto sc = view.SubMenu("UI Scale")) {
                    const auto& scale_vals = guikit::MainWindow::kScaleValues;
                    const auto& scale_labels = guikit::MainWindow::kScaleLabels;
                    keel::usize cur_idx = 0u;
                    keel::f32 best_diff = 1e9f;
                    for (keel::usize i = 0u; i < scale_vals.size(); ++i) {
                        const keel::f32 d = keel::abs(view_toggles.ui_scale - scale_vals[i]);
                        if (d < best_diff) {
                            best_diff = d;
                            cur_idx = i;
                        }
                    }
                    const keel::f32 cur_scale = scale_vals[cur_idx];
                    if (sc.Item("Zoom In", {
                        .action = guikit::KeyAction::ZoomIn,
                        .disabled = (cur_idx + 1u >= scale_vals.size()),
                        .keepOpen = true
                    })) {
                        if (cb.on_select_ui_scale) {
                            cb.on_select_ui_scale(scale_vals[cur_idx + 1u]);
                        }
                    }
                    if (sc.Item("Zoom Out", {
                        .action = guikit::KeyAction::ZoomOut,
                        .disabled = (cur_idx == 0u),
                        .keepOpen = true
                    })) {
                        if (cb.on_select_ui_scale) {
                            cb.on_select_ui_scale(scale_vals[cur_idx - 1u]);
                        }
                    }
                    if (sc.Item("Reset Zoom", {
                        .action = guikit::KeyAction::ZoomReset,
                        .disabled = (keel::abs(cur_scale - 1.0f) < 0.001f),
                        .keepOpen = true
                    })) {
                        if (cb.on_select_ui_scale) {
                            cb.on_select_ui_scale(1.0f);
                        }
                    }
                    sc.Separator();
                    for (keel::usize i = 0u; i < scale_vals.size(); ++i) {
                        ui.PushId(keel::as<keel::i32>(200u + i));
                        keel::usize sel_idx = cur_idx;
                        if (sc.Radio(scale_labels[i], sel_idx, i, {.keepOpen = true}).changed) {
                            if (cb.on_select_ui_scale) {
                                cb.on_select_ui_scale(scale_vals[sel_idx]);
                            }
                        }
                        ui.PopId();
                    }
                }
            }

            if (auto layout = mb.Menu("Layout")) {
                if (view_toggles.show_filesystem != nullptr) {
                    layout.Checkbox("Filesystem", *view_toggles.show_filesystem, {.keepOpen = true});
                }
                if (view_toggles.show_workspace != nullptr) {
                    layout.Checkbox("Workspace", *view_toggles.show_workspace, {.keepOpen = true});
                }
                if (view_toggles.show_figures != nullptr) {
                    layout.Checkbox("Figures", *view_toggles.show_figures, {.keepOpen = true});
                }
                if (view_toggles.show_terminal != nullptr) {
                    layout.Checkbox("Terminal", *view_toggles.show_terminal, {.keepOpen = true});
                }
                if (cb.on_toggle_left_sidebar || cb.on_toggle_bottom_panel || cb.on_toggle_right_sidebar) {
                    layout.Separator();
                    if (cb.on_toggle_left_sidebar && layout.Item("Toggle Left Sidebar", {
                        .action = guikit::KeyAction::TogglePrimarySidebar,
                        .icon = guikit::Icon::PanelLeft()
                    })) {
                        cb.on_toggle_left_sidebar();
                    }
                    if (cb.on_toggle_bottom_panel && layout.Item("Toggle Bottom Panel", {
                        .action = guikit::KeyAction::ToggleBottomPanel,
                        .icon = guikit::Icon::PanelBottom()
                    })) {
                        cb.on_toggle_bottom_panel();
                    }
                    if (cb.on_toggle_right_sidebar && layout.Item("Toggle Right Sidebar", {
                        .action = guikit::KeyAction::ToggleSecondarySidebar,
                        .icon = guikit::Icon::PanelRight()
                    })) {
                        cb.on_toggle_right_sidebar();
                    }
                }
                layout.Separator();
                if (layout.Item("Open Figures", {
                    .icon = guikit::Icon::LineChart(),
                    .disabled = !session.isConnected()
                })) {
                    if (cb.on_open_figures) {
                        cb.on_open_figures();
                    }
                }
                if (layout.Item("Open Workspace", {
                    .icon = guikit::Icon::Table(),
                    .disabled = !session.isConnected()
                })) {
                    if (cb.on_open_workspace) {
                        cb.on_open_workspace();
                    }
                }
                if (layout.Item("Open Filesystem", {
                    .icon = guikit::Icon::Folder()
                })) {
                    if (cb.on_open_filesystem) {
                        cb.on_open_filesystem();
                    }
                }
                if (layout.Item("Open Terminal", {
                    .icon = guikit::Icon::ChevronRight()
                })) {
                    if (cb.on_open_terminal) {
                        cb.on_open_terminal();
                    }
                }
                const bool show_figures_mode = host_caps.companion_windows && (view_toggles.figures_mode != nullptr);
                const bool show_workspace_mode = host_caps.companion_windows && (view_toggles.workspace_mode != nullptr);
                const bool show_filesystem_mode = host_caps.companion_windows && (view_toggles.filesystem_mode != nullptr);
                const bool show_terminal_mode = host_caps.companion_windows && (view_toggles.terminal_mode != nullptr);
                if (show_figures_mode ||
                    view_toggles.auto_open_figures != nullptr ||
                    show_workspace_mode ||
                    show_filesystem_mode ||
                    show_terminal_mode) {
                    layout.Separator();
                }
                if (show_figures_mode || view_toggles.auto_open_figures != nullptr) {
                    if (auto fm = layout.SubMenu("Figures Mode")) {
                        if (view_toggles.auto_open_figures != nullptr) {
                            bool auto_open = *view_toggles.auto_open_figures;
                            bool open_changed = false;
                            const keel::StringRef no_auto_label = host_caps.companion_windows
                                ? keel::StringRef("Don't Open Window")
                                : keel::StringRef("Don't Auto-Open");
                            const keel::StringRef auto_label = host_caps.companion_windows
                                ? keel::StringRef("Open Window")
                                : keel::StringRef("Auto-Open");
                            open_changed = fm.Radio(no_auto_label, auto_open, false, {.keepOpen = true}).changed || open_changed;
                            open_changed = fm.Radio(auto_label, auto_open, true, {.keepOpen = true}).changed || open_changed;
                            if (open_changed) {
                                *view_toggles.auto_open_figures = auto_open;
                                if (cb.on_select_auto_open_figures) {
                                    cb.on_select_auto_open_figures(auto_open);
                                }
                            }
                        }
                        if (view_toggles.auto_open_figures != nullptr && show_figures_mode) {
                            fm.Separator();
                        }
                        if (show_figures_mode) {
                            IdeSurfaceMode cur = *view_toggles.figures_mode;
                            bool mode_changed = false;
                            mode_changed = fm.Radio("Modal Dialog", cur, IdeSurfaceMode::ModalDialog, {.keepOpen = true}).changed || mode_changed;
                            mode_changed = fm.Radio("Separate Window", cur, IdeSurfaceMode::SeparateWindow, {.keepOpen = true}).changed || mode_changed;
                            if (mode_changed) {
                                *view_toggles.figures_mode = cur;
                                if (cb.on_select_figures_mode) {
                                    cb.on_select_figures_mode(cur);
                                }
                            }
                        }
                    }
                }
                if (show_workspace_mode) {
                    if (auto wm = layout.SubMenu("Workspace Mode")) {
                        IdeSurfaceMode cur = *view_toggles.workspace_mode;
                        bool changed = false;
                        changed = wm.Radio("Modal Dialog", cur, IdeSurfaceMode::ModalDialog, {.keepOpen = true}).changed || changed;
                        changed = wm.Radio("Separate Window", cur, IdeSurfaceMode::SeparateWindow, {.keepOpen = true}).changed || changed;
                        if (changed) {
                            *view_toggles.workspace_mode = cur;
                            if (cb.on_select_workspace_mode) {
                                cb.on_select_workspace_mode(cur);
                            }
                        }
                    }
                }
                if (show_filesystem_mode) {
                    if (auto fsm = layout.SubMenu("Filesystem Mode")) {
                        IdeSurfaceMode cur = *view_toggles.filesystem_mode;
                        bool changed = false;
                        changed = fsm.Radio("Modal Dialog", cur, IdeSurfaceMode::ModalDialog, {.keepOpen = true}).changed || changed;
                        changed = fsm.Radio("Separate Window", cur, IdeSurfaceMode::SeparateWindow, {.keepOpen = true}).changed || changed;
                        if (changed) {
                            *view_toggles.filesystem_mode = cur;
                            if (cb.on_select_filesystem_mode) {
                                cb.on_select_filesystem_mode(cur);
                            }
                        }
                    }
                }
                if (show_terminal_mode) {
                    if (auto trm = layout.SubMenu("Terminal Mode")) {
                        IdeSurfaceMode cur = *view_toggles.terminal_mode;
                        bool changed = false;
                        changed = trm.Radio("Modal Dialog", cur, IdeSurfaceMode::ModalDialog, {.keepOpen = true}).changed || changed;
                        changed = trm.Radio("Separate Window", cur, IdeSurfaceMode::SeparateWindow, {.keepOpen = true}).changed || changed;
                        if (changed) {
                            *view_toggles.terminal_mode = cur;
                            if (cb.on_select_terminal_mode) {
                                cb.on_select_terminal_mode(cur);
                            }
                        }
                    }
                }
                layout.Separator();
                if (layout.Item("Reset Layout")) {
                    if (cb.on_reset_layout) {
                        cb.on_reset_layout();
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
            RunControlsCallbacks{
                .on_new_script = [&cb]() { if (cb.on_new_script) cb.on_new_script(); },
                .on_save = [&cb]() { if (cb.on_save_script) cb.on_save_script(); },
                .on_save_as = [&cb]() { if (cb.on_save_script_as) cb.on_save_script_as(); },
                .on_run = [&cb]() { if (cb.on_run_script) cb.on_run_script(false); },
                .on_run_section = [&cb]() { if (cb.on_run_section) cb.on_run_section(); },
                .on_stop = [&session, &cb]() {
                    if (session.isDebugPaused()) {
                        if (cb.on_debug_action) {
                            cb.on_debug_action(WireDebugAction::Stop);
                        }
                    } else {
                        session.cancelEval();
                    }
                },
                .on_restart = [&cb]() { if (cb.on_restart_engine) cb.on_restart_engine(); }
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

        tb.Separator();
        {
            ui.PushId("ide_window_launchers");
            const auto figs = session.figures();
            const keel::StringRef fig_tip = figs.empty()
                ? keel::StringRef("Open Figures")
                : ((figs.size() == 1u)
                    ? keel::StringRef("Open Figures (1 figure)")
                    : ui.Format("Open Figures ({} figures)", figs.size()));
            const guikit::Response fig_btn = guikit::Button(ui, {
                .icon = guikit::Icon::LineChart(),
                .square = true,
                .tooltip = fig_tip,
                .disabled = !session.isConnected(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            });
            m_figuresBtnId = fig_btn.id;
            if (fig_btn && cb.on_open_figures) {
                cb.on_open_figures();
            }

            const guikit::Response ws_btn = guikit::Button(ui, {
                .icon = guikit::Icon::Table(),
                .square = true,
                .tooltip = "Open Workspace",
                .disabled = !session.isConnected(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            });
            m_workspaceBtnId = ws_btn.id;
            if (ws_btn && cb.on_open_workspace) {
                cb.on_open_workspace();
            }

            const guikit::Response fs_btn = guikit::Button(ui, {
                .icon = guikit::Icon::Folder(),
                .square = true,
                .tooltip = "Open Filesystem",
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            });
            m_filesystemBtnId = fs_btn.id;
            if (fs_btn && cb.on_open_filesystem) {
                cb.on_open_filesystem();
            }

            const guikit::Response term_btn = guikit::Button(ui, {
                .icon = guikit::Icon::ChevronRight(),
                .square = true,
                .tooltip = "Open Terminal",
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            });
            m_terminalBtnId = term_btn.id;
            if (term_btn && cb.on_open_terminal) {
                cb.on_open_terminal();
            }
            ui.PopId();
        }

        if (cb.on_toggle_left_sidebar || cb.on_toggle_bottom_panel || cb.on_toggle_right_sidebar) {
            tb.Separator();
            auto renderLayoutToggle = [&](
                guikit::Icon icon,
                keel::StringRef tooltip,
                bool open,
                const keel::Function<void()>& on_click,
                guikit::Id& out_id
            ) {
                if (!on_click) {
                    out_id = guikit::Id::Null();
                    return;
                }
                const guikit::Response res = guikit::Button(ui, {
                    .icon = icon,
                    .square = true,
                    .tooltip = tooltip,
                    .size = guikit::UiSize::Sm,
                    .style = open ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
                    .variant = open ? guikit::UiVariant::Primary : guikit::UiVariant::Default
                });
                out_id = res.id;
                if (res) {
                    on_click();
                }
            };
            ui.PushId("ide_layout_toggles");
            renderLayoutToggle(
                guikit::Icon::PanelLeft(),
                ui.FormatTooltip(
                    view_toggles.left_sidebar_open ? "Collapse Left Sidebar" : "Expand Left Sidebar",
                    guikit::KeyAction::TogglePrimarySidebar
                ),
                view_toggles.left_sidebar_open,
                cb.on_toggle_left_sidebar,
                m_leftSidebarBtnId
            );
            renderLayoutToggle(
                guikit::Icon::PanelBottom(),
                ui.FormatTooltip(
                    view_toggles.bottom_panel_open ? "Collapse Bottom Panel" : "Expand Bottom Panel",
                    guikit::KeyAction::ToggleBottomPanel
                ),
                view_toggles.bottom_panel_open,
                cb.on_toggle_bottom_panel,
                m_bottomPanelBtnId
            );
            renderLayoutToggle(
                guikit::Icon::PanelRight(),
                ui.FormatTooltip(
                    view_toggles.right_sidebar_open ? "Collapse Right Sidebar" : "Expand Right Sidebar",
                    guikit::KeyAction::ToggleSecondarySidebar
                ),
                view_toggles.right_sidebar_open,
                cb.on_toggle_right_sidebar,
                m_rightSidebarBtnId
            );
            ui.PopId();
        }
    }
}

} // namespace numkit::ide
