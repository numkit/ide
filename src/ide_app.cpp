#include <numkit/ide/ide_app.hpp>

#include <guikit/display/text.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/surfaces/menu_bar.hpp>
#include <guikit/surfaces/status_bar.hpp>
#include <keel/format.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

IdeApp::IdeApp() {
    resetLayout();
}

IdeApp::~IdeApp() {
    m_session.stop();
}

void IdeApp::resetLayout() {
    m_layout.Clear();
    m_showFiles = true;
    m_showWorkspace = true;
    m_showEditor = true;
    m_showInspector = true;
    m_showCommand = true;

    (void)m_layout.DockPanel("editor", guikit::DockSide::Center, {}, 0.5f);
    (void)m_layout.DockPanel("command", guikit::DockSide::Bottom, "editor", 0.30f);
    (void)m_layout.DockPanel("inspector", guikit::DockSide::Right, "editor", 0.48f);
    (void)m_layout.DockPanelToRoot("files", guikit::DockSide::Left, 0.22f);
    (void)m_layout.DockPanel("workspace", guikit::DockSide::Bottom, "files", 0.50f);
    (void)m_layout.SetActivePanel("editor");
}

bool IdeApp::startEngine(keel::StringRef explicit_exe, EngineSession::WakeFn ui_wake) {
    if (!explicit_exe.empty()) {
        m_exeHint = keel::String::from(explicit_exe);
    }
    if (ui_wake) {
        m_savedWake = keel::move(ui_wake);
    }
    EngineSession::WakeFn wake_copy;
    if (m_savedWake) {
        EngineSession::WakeFn* wake_ptr = &m_savedWake;
        wake_copy = [wake_ptr]() {
            if (*wake_ptr) (*wake_ptr)();
        };
    }
    auto res = m_session.start(m_exeHint.as_ref(), keel::move(wake_copy));
    return res.is_ok();
}

void IdeApp::render(
    guikit::Context& ui,
    guikit::MainWindow* window,
    keel::StringRef backend_summary
) {
    m_session.poll();

    if (auto root = guikit::Column(ui, {
        .gap = 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        // ── 1. Menu Bar ─────────────────────────────────────────────────────
        if (auto mb = guikit::MenuBar(ui, {.style = guikit::MenuBarStyle::Header})) {
            if (auto file = mb.Menu("File")) {
                if (file.Item("New Script", {.shortcut = "Ctrl+N", .icon = guikit::Icon::Plus()})) {
                    m_editor.newUntitled();
                    m_showEditor = true;
                    (void)m_layout.ReopenPanel("editor");
                    (void)m_layout.SetActivePanel("editor");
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
                        fopts.defaultPath = m_session.cwd();
                        fopts.filters = keel::ArrayRef<guikit::FileDialogFilter>(filters, 2u);
                        const guikit::FileDialogResult sel = window->ShowFileDialog(fopts);
                        if (sel.accepted && !sel.paths.empty()) {
                            if (m_editor.openFile(sel.paths[0u].as_ref())) {
                                m_showEditor = true;
                                (void)m_layout.ReopenPanel("editor");
                                (void)m_layout.SetActivePanel("editor");
                            }
                        }
                    }
                }
                if (file.Item("Save Script", {.shortcut = "Ctrl+S", .disabled = m_editor.activeDocument() == nullptr})) {
                    (void)m_editor.saveActiveDocument(window, [this]() {
                        m_folder.refresh();
                    });
                }
                if (window != nullptr) {
                    file.Separator();
                    if (file.Item("Select numkit Executable...", {.icon = guikit::Icon::Folder()})) {
                        guikit::FileDialogOptions fopts;
                        fopts.kind = guikit::FileDialogKind::OpenFile;
                        fopts.title = "Select numkit executable";
                        const guikit::FileDialogResult sel = window->ShowFileDialog(fopts);
                        if (sel.accepted && !sel.paths.empty()) {
                            (void)startEngine(sel.paths[0u].as_ref());
                        }
                    }
                }
                file.Separator();
                if (file.Item("Exit", {.shortcut = "Alt+F4", .variant = guikit::UiVariant::Danger})) {
                    m_session.stop();
                    if (window != nullptr) {
                        window->Close();
                    }
                }
            }

            if (auto eng = mb.Menu("Engine")) {
                const bool connected = m_session.isConnected();
                const bool paused = m_session.isDebugPaused();
                const bool busy = m_session.isBusy();

                if (eng.Item("Run Active Script", {
                    .shortcut = "F5",
                    .icon = guikit::Icon::Play(),
                    .disabled = !connected || busy || paused || m_editor.activeDocument() == nullptr
                })) {
                    m_editor.runActiveScript(m_session, false);
                }
                if (eng.Item("Continue Debugging", {
                    .shortcut = "F8",
                    .icon = guikit::Icon::Play(),
                    .disabled = !paused
                })) {
                    m_session.debugStep({.action = WireDebugAction::Continue});
                }
                if (eng.Item("Step Over", {.shortcut = "F10", .disabled = !paused})) {
                    m_session.debugStep({.action = WireDebugAction::StepOver});
                }
                if (eng.Item("Step Into", {.shortcut = "F11", .disabled = !paused})) {
                    m_session.debugStep({.action = WireDebugAction::StepInto});
                }
                if (eng.Item("Step Out", {.shortcut = "Shift+F11", .disabled = !paused})) {
                    m_session.debugStep({.action = WireDebugAction::StepOut});
                }
                if (eng.Item("Interrupt / Stop", {
                    .shortcut = "Ctrl+C",
                    .icon = guikit::Icon::Stop(),
                    .disabled = !paused && !busy
                })) {
                    if (paused) {
                        m_session.debugStep({.action = WireDebugAction::Stop});
                    } else {
                        m_session.cancelEval();
                    }
                }
                eng.Separator();
                if (eng.Item("Refresh Workspace", {.icon = guikit::Icon::Refresh(), .disabled = !connected})) {
                    (void)m_session.refreshWorkspace();
                }
                if (eng.Item("Clear Workspace", {.icon = guikit::Icon::Trash(), .variant = guikit::UiVariant::Danger, .disabled = !connected || paused})) {
                    (void)m_session.resetWorkspace();
                }
                eng.Separator();
                if (eng.Item("Restart Engine Process", {.icon = guikit::Icon::Play()})) {
                    (void)startEngine();
                }
            }

            if (auto view = mb.Menu("View")) {
                view.Checkbox("Current Folder", m_showFiles, {.keepOpen = true});
                view.Checkbox("Workspace", m_showWorkspace, {.keepOpen = true});
                view.Checkbox("Script Editor", m_showEditor, {.keepOpen = true});
                view.Checkbox("Variable Inspector", m_showInspector, {.keepOpen = true});
                view.Checkbox("Command Window", m_showCommand, {.keepOpen = true});
                view.Separator();
                if (view.Item("Reset Layout")) {
                    resetLayout();
                }
                view.Separator();
                if (view.Checkbox("Dark Theme", m_darkTheme, {.keepOpen = true})) {
                    ui.SetThemeMode(m_darkTheme ? guikit::ThemeMode::Dark : guikit::ThemeMode::Light);
                }
            }
        }

        // ── 2. Central Docking Workspace ────────────────────────────────────
        if (auto dock = guikit::DockArea(ui, m_layout, {
            .sashSize = 5.0f,
            .minPaneSize = 140.0f,
            .tabStyle = guikit::TabBarStyle::Underline,
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Stretch
        })) {
            if (auto p_files = dock.Panel("files", m_showFiles, {
                .title = "Current Folder",
                .closable = true
            })) {
                m_folder.render(
                    ui,
                    m_session,
                    window,
                    [this](keel::StringRef file_path) {
                        if (m_editor.openFile(file_path)) {
                            m_showEditor = true;
                            (void)m_layout.ReopenPanel("editor");
                            (void)m_layout.SetActivePanel("editor");
                        }
                    },
                    [this](keel::StringRef script_path) {
                        if (m_editor.openFile(script_path)) {
                            m_showEditor = true;
                            (void)m_layout.ReopenPanel("editor");
                            (void)m_layout.SetActivePanel("editor");
                            m_editor.runActiveScript(m_session, false);
                        }
                    }
                );
            }

            if (auto p_ws = dock.Panel("workspace", m_showWorkspace, {
                .title = "Workspace",
                .closable = true
            })) {
                m_workspace.render(
                    ui,
                    m_session,
                    [this](keel::StringRef var_name) {
                        m_showInspector = true;
                        m_inspector.openVariable(var_name);
                        (void)m_layout.ReopenPanel("inspector");
                        (void)m_layout.SetActivePanel("inspector");
                    },
                    [this](keel::StringRef deleted_name) {
                        m_inspector.closeVariable(deleted_name);
                    }
                );
            }

            if (auto p_ed = dock.Panel("editor", m_showEditor, {
                .title = "Editor",
                .closable = true
            })) {
                m_editor.render(ui, m_session, window, [this]() {
                    m_folder.refresh();
                });
            }

            if (auto p_insp = dock.Panel("inspector", m_showInspector, {
                .title = "Variable Inspector",
                .closable = true
            })) {
                m_inspector.render(ui, m_session);
            }

            if (auto p_cmd = dock.Panel("command", m_showCommand, {
                .title = "Command Window",
                .closable = true
            })) {
                m_command.render(ui, m_session, [this]() {
                    (void)startEngine();
                });
            }
        }

        // ── 3. Bottom Status Bar ────────────────────────────────────────────
        if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
            const bool paused = m_session.isDebugPaused();
            const guikit::Color led = !m_session.isConnected()
                ? ui.GetTheme().GetVariant(guikit::UiVariant::Danger).text
                : ((paused || m_session.isBusy())
                    ? ui.GetTheme().GetVariant(guikit::UiVariant::Warning).text
                    : ui.GetTheme().GetVariant(guikit::UiVariant::Success).text);

            const keel::StringRef conn_text = !m_session.isConnected()
                ? (!m_session.lastError().empty() ? m_session.lastError() : keel::StringRef("Disconnected"))
                : (paused
                    ? keel::StringRef("Paused (Debug)")
                    : (m_session.isBusy() ? keel::StringRef("Engine Busy") : keel::StringRef("Engine Connected (IPC)")));
            sb.Segment({.text = conn_text, .dotColor = led});
            sb.Separator();

            keel::u64 total_bytes = 0u;
            const auto ws = m_session.workspace();
            for (keel::usize i = 0u; i < ws.size(); ++i) {
                total_bytes += ws[i].bytes;
            }
            sb.Segment({
                .text = ui.Format("{} vars ({})", ws.size(), formatBytes(total_bytes, ui.GetArena()))
            });

            if (!m_session.cwd().empty()) {
                sb.Separator();
                sb.Segment({.text = m_session.cwd(), .priority = -1});
            }

            sb.Spacer();

            if (window != nullptr) {
                sb.Segment({.text = window->GetMetrics().GetStatusString(), .priority = -1});
                sb.Separator();
            }
            sb.Segment({.text = backend_summary, .priority = -2});
        }
    }
}

} // namespace numkit::ide
