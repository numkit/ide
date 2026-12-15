#include <numkit/ide/ide_app.hpp>

#include <guikit/layout/column.hpp>
#include <guikit/overlays/toast.hpp>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/hash.h>
#include <keel/math.h>
#include <keel/optional.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

IdeApp::IdeApp() {
    resetLayout();
}

IdeApp::~IdeApp() {
    if (!m_sessionFilePath.empty()) {
        keel::discard(saveSessionState(nullptr));
    }
    if (m_alive) {
        *m_alive = false;
    }
    m_session.stop();
}

void IdeApp::resetLayout() {
    m_layout.Clear();
    m_showFiles = true;
    m_showWorkspace = true;
    m_showFigures = true;
    m_showCommand = true;

    const auto docs = m_editor.documents();
    if (!docs.empty()) {
        const keel::StringRef primary_doc = docs[0u]->dock_id.as_ref();
        keel::discard(m_layout.DockPanelInGroup(primary_doc, "scripts", guikit::DockSide::Center, {}, 0.5f));
        keel::discard(m_layout.DockPanel("command", guikit::DockSide::Bottom, primary_doc, 0.30f));
        for (keel::usize i = 1u; i < docs.size(); ++i) {
            keel::discard(m_layout.DockPanelInGroup(docs[i]->dock_id.as_ref(), "scripts"));
        }
    } else {
        keel::discard(m_layout.DockPanel("command", guikit::DockSide::Center, {}, 0.5f));
    }

    // Dock Figures Preview on the right first, then Files + Workspace on the outer left.
    keel::discard(m_layout.DockPanelToRoot("figures", guikit::DockSide::Right, 0.20f));
    keel::discard(m_layout.DockPanelToRoot("files", guikit::DockSide::Left, 0.22f));
    keel::discard(m_layout.DockPanel("workspace", guikit::DockSide::Bottom, "files", 0.50f));
    configureBuiltinPanelDefaults();

    if (const ScriptDocument* active = m_editor.activeDocument()) {
        keel::discard(m_layout.SetActivePanel(active->dock_id.as_ref()));
    } else if (!docs.empty()) {
        keel::discard(m_layout.SetActivePanel(docs[0u]->dock_id.as_ref()));
    }

    keel::discard(m_editor.consumeActivationRequest());

    m_trackedDocIds.clear();
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        m_trackedDocIds.push_back(docs[i]->dock_id.clone());
    }
}

void IdeApp::configureBuiltinPanelDefaults() {
    const bool ws_on_left = m_layout.IsPanelInEdgeRegion("workspace", guikit::DockSide::Left, "scripts", "command");
    if (ws_on_left) {
        m_layout.SetPanelDefaultDock("files", guikit::DockSide::Top, "workspace", 0.50f);
    } else {
        m_layout.SetPanelDefaultDock("files", guikit::DockSide::Left, {}, 0.22f);
    }
    const bool files_on_left = m_layout.IsPanelInEdgeRegion("files", guikit::DockSide::Left, "scripts", "command");
    if (files_on_left) {
        m_layout.SetPanelDefaultDock("workspace", guikit::DockSide::Bottom, "files", 0.50f);
    } else {
        m_layout.SetPanelDefaultDock("workspace", guikit::DockSide::Left, {}, 0.22f);
    }
    m_layout.SetPanelDefaultDock("figures", guikit::DockSide::Right, {}, 0.20f);
    m_layout.SetPanelDefaultDock("command", guikit::DockSide::Bottom, {}, 0.30f, "scripts");
}

void IdeApp::reopenBuiltinPanel(keel::StringRef id) {
    configureBuiltinPanelDefaults();
    if (m_layout.IsPanelFloating(id)) {
        keel::discard(m_layout.RedockPanel(id));
    } else {
        keel::discard(m_layout.ReopenPanel(id));
    }
    keel::discard(m_layout.SetPanelCollapsed(id, false));
    configureBuiltinPanelDefaults();
}

void IdeApp::healCorruptedToolPaneTabs() {
    // Built-in panels use DockDragFlags::ToolPane (TabMerge forbidden); if a legacy/corrupted
    // saved layout merged one as a tab inside another pane (e.g. T(0;files,figures)), separate it
    // back to its default dock edge without disturbing valid user splits.
    static constexpr keel::StringRef kSingletonTools[] = {"figures", "workspace", "files", "command"};
    for (keel::StringRef pid : kSingletonTools) {
        const keel::u32 node_idx = m_layout.FindPanelNode(pid);
        if (node_idx == guikit::kDockInvalidNode) {
            continue;
        }
        const auto nodes = m_layout.Nodes();
        if (node_idx < nodes.size() &&
            nodes[node_idx].kind == guikit::DockNodeKind::Tabs &&
            nodes[node_idx].panelIds.size() > 1u) {
            keel::discard(m_layout.RemovePanel(pid));
            reopenBuiltinPanel(pid);
        }
    }
}

bool IdeApp::isDockEdgeOpen(guikit::DockSide side) const noexcept {
    return m_layout.IsEdgeRegionOpen(side, "scripts", "command");
}

bool IdeApp::reopenClosedDefaultsOnEdge(guikit::DockSide side) {
    switch (side) {
        case guikit::DockSide::Left: {
            const bool need_files = !m_showFiles || !m_layout.HasDockedPanel("files");
            const bool need_ws = !m_showWorkspace || !m_layout.HasDockedPanel("workspace");
            if (!need_files && !need_ws) {
                return false;
            }
            if (need_files && need_ws) {
                m_showFiles = true;
                m_showWorkspace = true;
                keel::discard(m_layout.DockPanelToRoot("files", guikit::DockSide::Left, 0.22f));
                keel::discard(m_layout.DockPanel("workspace", guikit::DockSide::Bottom, "files", 0.50f));
            } else if (need_files) {
                m_showFiles = true;
                keel::discard(m_layout.DockPanelToRoot("files", guikit::DockSide::Left, 0.22f));
            } else {
                m_showWorkspace = true;
                keel::discard(m_layout.DockPanelToRoot("workspace", guikit::DockSide::Left, 0.22f));
            }
            configureBuiltinPanelDefaults();
            return true;
        }
        case guikit::DockSide::Bottom: {
            const bool need_cmd = !m_showCommand || !m_layout.HasDockedPanel("command");
            if (!need_cmd) {
                return false;
            }
            m_showCommand = true;
            const keel::u32 scripts_subtree = m_layout.FindGroupSubtree("scripts");
            if (scripts_subtree != guikit::kDockInvalidNode) {
                keel::discard(m_layout.MovePanelToNode("command", scripts_subtree, guikit::DockSide::Bottom, 0.30f));
            } else {
                keel::discard(m_layout.DockPanelToRoot("command", guikit::DockSide::Bottom, 0.30f));
            }
            configureBuiltinPanelDefaults();
            return true;
        }
        case guikit::DockSide::Right: {
            const bool need_figs = !m_showFigures || !m_layout.HasDockedPanel("figures");
            if (!need_figs) {
                return false;
            }
            m_showFigures = true;
            keel::discard(m_layout.DockPanelToRoot("figures", guikit::DockSide::Right, 0.20f));
            configureBuiltinPanelDefaults();
            return true;
        }
        default:
            return false;
    }
}

void IdeApp::toggleDockEdge(guikit::DockSide side) {
    if (m_layout.HasExpandedPanel()) {
        keel::discard(m_layout.RestoreExpanded());
    }
    if (m_layout.HasEmptyEdgeSlot(side)) {
        keel::discard(m_layout.CloseEmptyEdgeSlot(side));
        return;
    }
    if (m_layout.HasEdgeRegion(side, "scripts", "command")) {
        keel::discard(m_layout.ToggleEdgeRegion(side, "scripts", "command"));
        return;
    }
    if (reopenClosedDefaultsOnEdge(side)) {
        return;
    }
    const keel::f32 ratio = (side == guikit::DockSide::Right)
        ? 0.20f
        : ((side == guikit::DockSide::Bottom) ? 0.30f : 0.22f);
    keel::discard(m_layout.OpenEmptyEdgeSlot(side, ratio, "scripts"));
}

void IdeApp::syncWorkspaceStatsScope() noexcept {
    const bool ws_visible = m_showWorkspace && !m_layout.IsPanelCollapsed("workspace");
    m_session.setWorkspaceStatsScope(ws_visible ? m_workspace.requiredStatsScope() : VarStatsScope::None);
}

void IdeApp::dockDocumentTabId(keel::StringRef id, bool activate) {
    if (!m_layout.HasPanel(id)) {
        if (m_layout.HasDockedPanel("command")) {
            keel::discard(m_layout.DockPanelInGroup(id, "scripts", guikit::DockSide::Top, "command", 0.70f));
        } else {
            keel::discard(m_layout.DockPanelInGroup(id, "scripts", guikit::DockSide::Center, {}, 0.70f));
        }
    }
    m_layout.SetPanelGroup(id, "scripts");
    if (activate) {
        keel::discard(m_layout.SetActivePanel(id));
    }
}

void IdeApp::setThemePreset(guikit::ThemePreset preset) noexcept {
    m_themePreset = preset;
    m_themeInitialized = true;
    m_pendingThemeApply = true;
}

void IdeApp::setSyntaxPreset(guikit::SyntaxPreset preset) noexcept {
    m_syntaxPreset = preset;
    m_syntaxInitialized = true;
    m_pendingSyntaxApply = true;
}

keel::u64 IdeApp::computeSessionDirtyHash() const noexcept {
    keel::u64 h = keel::hash_args(
        m_lastWindowWidth,
        m_lastWindowHeight,
        m_lastWindowMaximized,
        keel::to_underlying(m_themePreset),
        keel::to_underlying(m_syntaxPreset),
        keel::round_i32(m_editor.editorZoom() * 100.0f),
        keel::round_i32(m_command.consoleZoom() * 100.0f),
        keel::to_underlying(m_inspector.view().copySettings().format),
        keel::to_underlying(m_inspector.view().copySettings().precision_mode),
        m_inspector.view().copySettings().custom_precision,
        m_inspector.view().statsSettings().visible,
        m_inspector.view().statsSettings().mask,
        m_inspector.view().columnWidthSettings().numeric_chars,
        m_inspector.view().columnWidthSettings().cell_chars,
        keel::to_underlying(m_inspector.view().cellViewMode()),
        keel::to_underlying(m_inspector.view().structViewMode()),
        keel::to_underlying(m_inspector.view().tableViewMode()),
        m_workspace.columnsMask(),
        m_inspector.view().listColumnsMask(),
        keel::to_underlying(m_inspectMode),
        keel::to_underlying(m_figureMode),
        m_autoOpenFigures,
        m_autoOpenPausedFile,
        m_editor.stopOnError(),
        m_showFiles,
        m_showWorkspace,
        m_showFigures,
        m_showCommand,
        m_session.cwd(),
        m_toolbar.workingDirBar().historyRevision(),
        m_layout.PersistentRevision(),
        m_editor.activeIndex()
    );
    const auto docs = m_editor.documents();
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        const ScriptDocument& d = *docs[i];
        if (d.file_path.empty()) {
            continue;
        }
        keel::hash_append(
            h,
            d.file_path.as_ref(),
            d.dock_id.as_ref(),
            d.controller.CursorLine(),
            d.controller.CursorColumn(),
            keel::round_i32(keel::as<keel::f32>(d.controller.ScrollY())),
            d.breakpoints.size()
        );
        for (keel::usize b = 0u; b < d.breakpoints.size(); ++b) {
            keel::hash_append(h, d.breakpoints[b]);
        }
    }
    return h;
}

IdeSessionState IdeApp::captureSessionState(const guikit::MainWindow* window) const {
    IdeSessionState st{};
    if (window != nullptr) {
        const keel::i32 rw = window->GetRestoredLogicalWidth();
        const keel::i32 rh = window->GetRestoredLogicalHeight();
        st.window_width = (rw >= 320) ? rw : m_lastWindowWidth;
        st.window_height = (rh >= 240) ? rh : m_lastWindowHeight;
        st.window_maximized = window->IsMaximized();
    } else {
        st.window_width = m_lastWindowWidth;
        st.window_height = m_lastWindowHeight;
        st.window_maximized = m_lastWindowMaximized;
    }

    st.theme_preset = m_themePreset;
    st.syntax_preset = m_syntaxPreset;
    st.editor_zoom = m_editor.editorZoom();
    st.console_zoom = m_command.consoleZoom();
    st.inspector_copy = m_inspector.view().copySettings();
    st.inspector_stats = m_inspector.view().statsSettings();
    st.inspector_col_widths = m_inspector.view().columnWidthSettings();
    st.inspector_cell_view_mode = m_inspector.view().cellViewMode();
    st.inspector_struct_view_mode = m_inspector.view().structViewMode();
    st.inspector_table_view_mode = m_inspector.view().tableViewMode();
    st.workspace_columns_mask = m_workspace.columnsMask();
    st.inspector_list_columns_mask = m_inspector.view().listColumnsMask();
    st.inspect_mode = m_inspectMode;
    st.figure_mode = m_figureMode;
    st.auto_open_figures = m_autoOpenFigures;
    st.auto_open_paused_file = m_autoOpenPausedFile;
    st.stop_on_error = m_editor.stopOnError();
    st.console_auto_execute_paste = m_command.autoExecuteOnPaste();
    st.show_files = m_showFiles;
    st.show_workspace = m_showWorkspace;
    st.show_figures = m_showFigures;
    st.show_command = m_showCommand;

    if (!m_session.cwd().empty()) {
        st.working_directory = keel::path_normalize(m_session.cwd());
    } else if (!m_folder.displayedPath().empty()) {
        st.working_directory = keel::path_normalize(m_folder.displayedPath());
    } else if (auto cur = keel::fs_current_dir(); cur.is_ok()) {
        st.working_directory = keel::path_normalize(cur.value().as_ref());
    }

    const auto recent_dirs = m_toolbar.workingDirBar().recentDirectories();
    st.recent_working_dirs.reserve(recent_dirs.size());
    for (keel::usize i = 0u; i < recent_dirs.size(); ++i) {
        st.recent_working_dirs.push_back(recent_dirs[i].clone());
    }

    const auto docs = m_editor.documents();
    st.open_files.reserve(docs.size());
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        const ScriptDocument& doc = *docs[i];
        if (doc.file_path.empty()) {
            continue;
        }
        IdeSavedOpenFile f{};
        f.path = keel::path_normalize(doc.file_path.as_ref());
        f.dock_id = doc.dock_id.clone();
        f.cursor_line = keel::as<keel::u32>(keel::max<keel::usize>(1u, doc.controller.CursorLine()));
        f.cursor_col = keel::as<keel::u32>(keel::max<keel::usize>(1u, doc.controller.CursorColumn()));
        f.scroll_x = doc.controller.ScrollX();
        f.scroll_y = doc.controller.ScrollY();
        f.breakpoints.reserve(doc.breakpoints.size());
        for (keel::usize b = 0u; b < doc.breakpoints.size(); ++b) {
            f.breakpoints.push_back(keel::as<keel::u32>(doc.breakpoints[b]));
        }
        st.open_files.push_back(keel::move(f));
    }

    if (const ScriptDocument* active = m_editor.activeDocument()) {
        if (!active->file_path.empty()) {
            st.active_file = keel::path_normalize(active->file_path.as_ref());
        }
    }

    st.dock_layout = m_layout.SaveLayout();
    return st;
}

void IdeApp::applySessionState(const IdeSessionState& state) {
    m_lastWindowWidth = keel::clamp<keel::i32>(state.window_width, 320, 16384);
    m_lastWindowHeight = keel::clamp<keel::i32>(state.window_height, 240, 16384);
    m_lastWindowMaximized = state.window_maximized;

    setThemePreset(state.theme_preset);
    setSyntaxPreset(state.syntax_preset);
    m_editor.setEditorZoom(state.editor_zoom);
    m_session.consoleBuffer().SetZoom(state.console_zoom);
    m_command.setConsoleZoom(state.console_zoom);
    m_inspector.view().setCopySettings(state.inspector_copy);
    m_inspector.view().setStatsSettings(state.inspector_stats);
    m_inspector.view().setColumnWidthSettings(state.inspector_col_widths);
    m_inspector.view().setCellViewMode(state.inspector_cell_view_mode);
    m_inspector.view().setStructViewMode(state.inspector_struct_view_mode);
    m_inspector.view().setTableViewMode(state.inspector_table_view_mode);
    m_workspace.setColumnsMask(state.workspace_columns_mask);
    m_inspector.view().setListColumnsMask(state.inspector_list_columns_mask);

    m_inspectMode = state.inspect_mode;
    m_figureMode = state.figure_mode;
    m_autoOpenFigures = state.auto_open_figures;
    m_autoOpenPausedFile = state.auto_open_paused_file;
    m_editor.setStopOnError(state.stop_on_error);
    m_command.setAutoExecuteOnPaste(state.console_auto_execute_paste);

    if (!state.recent_working_dirs.empty()) {
        m_toolbar.workingDirBar().setRecentDirectories(state.recent_working_dirs.as_ref());
    }

    if (!state.working_directory.empty() && keel::fs_is_dir(state.working_directory.as_ref())) {
        m_session.setInitialCwd(state.working_directory.as_ref());
        if (m_session.isConnected()) {
            keel::discard(m_session.setCwd(state.working_directory.as_ref()));
        }
        m_folder.refresh();
    }

    keel::discard(m_editor.restoreSavedFiles(state.open_files.as_ref(), state.active_file.as_ref()));

    const auto docs = m_editor.documents();
    const bool loaded_layout = !state.dock_layout.empty() && m_layout.LoadLayout(state.dock_layout.as_ref());
    if (loaded_layout) {
        m_showFiles = state.show_files;
        m_showWorkspace = state.show_workspace;
        m_showFigures = state.show_figures;
        m_showCommand = state.show_command;

        // Collect all `doc_*` IDs present in the loaded layout and re-bind them to `"scripts"`
        // before docking newly opened docs and pruning orphaned `doc_*` IDs (preserves split ratios!).
        keel::Array<keel::String> layout_doc_ids;
        const auto nodes = m_layout.Nodes();
        for (keel::usize ni = 0u; ni < nodes.size(); ++ni) {
            if (nodes[ni].kind != guikit::DockNodeKind::Tabs) {
                continue;
            }
            for (keel::usize pi = 0u; pi < nodes[ni].panelIds.size(); ++pi) {
                const keel::StringRef pid = nodes[ni].panelIds[pi].as_ref();
                if (pid.starts_with("doc_")) {
                    layout_doc_ids.push_back(keel::String::from(pid));
                }
            }
        }
        const auto floats = m_layout.FloatingCards();
        for (keel::usize fi = 0u; fi < floats.size(); ++fi) {
            const keel::StringRef pid = floats[fi].panelId.as_ref();
            if (pid.starts_with("doc_")) {
                layout_doc_ids.push_back(keel::String::from(pid));
            }
        }
        for (keel::usize i = 0u; i < layout_doc_ids.size(); ++i) {
            m_layout.SetPanelGroup(layout_doc_ids[i].as_ref(), "scripts");
        }

        for (keel::usize i = 0u; i < docs.size(); ++i) {
            dockDocumentTabId(docs[i]->dock_id.as_ref(), false);
        }

        for (keel::usize i = 0u; i < layout_doc_ids.size(); ++i) {
            bool open_now = false;
            for (keel::usize j = 0u; j < docs.size(); ++j) {
                if (docs[j]->dock_id == layout_doc_ids[i]) {
                    open_now = true;
                    break;
                }
            }
            if (!open_now) {
                keel::discard(m_layout.RemovePanel(layout_doc_ids[i].as_ref()));
            }
        }

        if (!m_showFiles)     keel::discard(m_layout.ClosePanel("files"));
        if (!m_showWorkspace) keel::discard(m_layout.ClosePanel("workspace"));
        if (!m_showFigures)   keel::discard(m_layout.ClosePanel("figures"));
        if (!m_showCommand)   keel::discard(m_layout.ClosePanel("command"));

        configureBuiltinPanelDefaults();
        healCorruptedToolPaneTabs();

        if (const ScriptDocument* active = m_editor.activeDocument()) {
            keel::discard(m_layout.SetActivePanel(active->dock_id.as_ref()));
        } else if (!docs.empty()) {
            keel::discard(m_layout.SetActivePanel(docs[0u]->dock_id.as_ref()));
        }
        keel::discard(m_editor.consumeActivationRequest());

        m_trackedDocIds.clear();
        for (keel::usize i = 0u; i < docs.size(); ++i) {
            m_trackedDocIds.push_back(docs[i]->dock_id.clone());
        }
    } else {
        resetLayout();
        m_showFiles = state.show_files;
        m_showWorkspace = state.show_workspace;
        m_showFigures = state.show_figures;
        m_showCommand = state.show_command;
        if (!m_showFiles)     keel::discard(m_layout.ClosePanel("files"));
        if (!m_showWorkspace) keel::discard(m_layout.ClosePanel("workspace"));
        if (!m_showFigures)   keel::discard(m_layout.ClosePanel("figures"));
        if (!m_showCommand)   keel::discard(m_layout.ClosePanel("command"));
        configureBuiltinPanelDefaults();
    }

    m_lastSavedSessionHash = computeSessionDirtyHash();
    m_hasSessionHashBaseline = true;
    m_sessionSavePending = false;
    syncWorkspaceStatsScope();
}

void IdeApp::setSessionFilePath(keel::StringRef file_path) {
    m_sessionFilePath = keel::String::from(file_path);
    m_lastSavedSessionHash = computeSessionDirtyHash();
    m_hasSessionHashBaseline = true;
    m_sessionSavePending = false;
    syncWorkspaceStatsScope();
}

bool IdeApp::enableSessionPersistence(keel::StringRef custom_path) {
    m_sessionFilePath = custom_path.empty()
        ? defaultIdeSessionFilePath()
        : keel::String::from(custom_path);
    IdeSessionState loaded{};
    if (loadIdeSessionFromFile(m_sessionFilePath.as_ref(), loaded)) {
        applySessionState(loaded);
        return true;
    }
    m_lastSavedSessionHash = computeSessionDirtyHash();
    m_hasSessionHashBaseline = true;
    m_sessionSavePending = false;
    return false;
}

bool IdeApp::saveSessionState(const guikit::MainWindow* window) {
    if (m_sessionFilePath.empty()) {
        return false;
    }
    const IdeSessionState st = captureSessionState(window);
    if (!saveIdeSessionToFile(m_sessionFilePath.as_ref(), st)) {
        return false;
    }
    m_lastSavedSessionHash = computeSessionDirtyHash();
    m_hasSessionHashBaseline = true;
    m_sessionSavePending = false;
    return true;
}

void IdeApp::applyPendingTheme(guikit::Context& ui, guikit::MainWindow* window) {
    if (!m_themeInitialized && !m_pendingThemeApply) {
        m_themePreset = (window != nullptr)
            ? window->GetShellThemePreset()
            : ui.GetTheme().preset;
        m_themeInitialized = true;
    }
    if (!m_syntaxInitialized && !m_pendingSyntaxApply) {
        m_syntaxPreset = (window != nullptr)
            ? window->GetShellSyntaxPreset()
            : ui.GetTheme().syntaxPreset;
        m_syntaxInitialized = true;
    }

    if (m_pendingThemeApply) {
        m_pendingThemeApply = false;
        m_pendingSyntaxApply = false;
        if (window != nullptr) {
            window->SetShellThemePreset(m_themePreset);
            window->SetShellSyntaxPreset(m_syntaxPreset);
        } else {
            guikit::UiTheme th = guikit::UiTheme::FromPreset(m_themePreset);
            th.SetShellStyle(ui.GetTheme().shellStyle);
            th.SetSyntaxPreset(m_syntaxPreset);
            ui.SetTheme(th);
            ui.SetClearColor(th.palette.background);
            ui.InvalidateAll();
        }
    } else if (m_pendingSyntaxApply) {
        m_pendingSyntaxApply = false;
        if (window != nullptr) {
            window->SetShellSyntaxPreset(m_syntaxPreset);
        } else {
            guikit::UiTheme th = ui.GetTheme();
            th.SetSyntaxPreset(m_syntaxPreset);
            ui.SetTheme(th);
            ui.InvalidateAll();
        }
    }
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
    if (res.is_ok()) {
        m_folder.refresh();
    }
    return res.is_ok();
}

void IdeApp::reapFinishedInspectors() noexcept {
    keel::usize i = 0u;
    while (i < m_inspectorChildren.size()) {
        auto wr = m_inspectorChildren[i].try_wait();
        if (wr.is_err() || wr.value().has_value()) {
            m_inspectorChildren.swap_remove(i);
        } else {
            ++i;
        }
    }

    keel::usize j = 0u;
    while (j < m_figureChildren.size()) {
        auto wr = m_figureChildren[j].try_wait();
        if (wr.is_err() || wr.value().has_value()) {
            m_figureChildren.swap_remove(j);
        } else {
            ++j;
        }
    }
}

void IdeApp::spawnInspectorWithEndpoint(
    keel::StringRef inspector_exe,
    keel::StringRef endpoint,
    keel::StringRef var_name,
    keel::ArrayRef<InspectStep> path
) {
    keel::Array<keel::String> owned_args;
    owned_args.push_back(keel::String::from(inspector_exe));
    owned_args.push_back(keel::String::from("--connect"));
    owned_args.push_back(keel::String::from(endpoint));
    if (!var_name.empty()) {
        owned_args.push_back(keel::String::from("--var"));
        owned_args.push_back(keel::String::from(var_name));
    }
    const keel::String encoded_path = encodeInspectPath(path);
    if (!encoded_path.empty()) {
        owned_args.push_back(keel::String::from("--path"));
        owned_args.push_back(encoded_path.clone());
    }
    owned_args.push_back(keel::String::from("--theme"));
    owned_args.push_back(keel::format("{}", keel::to_underlying(m_themePreset)));

    keel::Array<keel::StringRef> argv;
    argv.reserve(owned_args.size());
    for (keel::usize i = 0u; i < owned_args.size(); ++i) {
        argv.push_back(owned_args[i].as_ref());
    }

    auto child_res = keel::ChildProcess::spawn(argv.as_ref());
    if (child_res.is_ok()) {
        m_inspectorChildren.push_back(keel::move(child_res.value()));
    } else {
        m_inspector.openVariable(var_name, path);
    }
}

bool IdeApp::openInspectorWindow(keel::StringRef var_name, keel::ArrayRef<InspectStep> path) {
    if (var_name.empty() || !m_session.isConnected()) {
        return false;
    }

    const keel::String inspector_exe = EngineSession::discoverInspectorExecutable();
    if (inspector_exe.empty()) {
        m_inspector.openVariable(var_name, path);
        return false;
    }

    const keel::StringRef existing_ep = m_session.clientEndpoint();
    if (!existing_ep.empty()) {
        spawnInspectorWithEndpoint(inspector_exe.as_ref(), existing_ep, var_name, path);
        return true;
    }

    keel::Arc<bool> alive = m_alive;
    IdeApp* self = this;
    keel::String exe_copy = inspector_exe.clone();
    keel::String var_copy = keel::String::from(var_name);
    keel::Array<InspectStep> path_copy;
    path_copy.reserve(path.size());
    for (keel::usize i = 0u; i < path.size(); ++i) {
        path_copy.push_back(path[i].clone());
    }

    const keel::u32 rid = m_session.requestClientEndpoint(
        [alive, self, exe_copy = keel::move(exe_copy), var_copy = keel::move(var_copy),
         path_copy = keel::move(path_copy)](keel::u32, bool ok, keel::StringRef ep, keel::StringRef) {
            if (!*alive) return;
            if (ok && !ep.empty()) {
                self->spawnInspectorWithEndpoint(exe_copy.as_ref(), ep, var_copy.as_ref(), path_copy.as_ref());
            } else {
                self->m_inspector.openVariable(var_copy.as_ref(), path_copy.as_ref());
            }
        }
    );
    if (rid == 0u) {
        m_inspector.openVariable(var_name, path);
        return false;
    }
    return true;
}

void IdeApp::inspectVariable(keel::StringRef var_name, keel::ArrayRef<InspectStep> path) {
    switch (m_inspectMode) {
        case IdeSurfaceMode::SeparateWindow:
            keel::discard(openInspectorWindow(var_name, path));
            break;
        case IdeSurfaceMode::ModalDialog:
        default:
            m_inspector.openVariable(var_name, path);
            break;
    }
}

void IdeApp::spawnFigureWithEndpoint(
    keel::StringRef figure_exe,
    keel::StringRef endpoint,
    keel::i32 fig_id
) {
    keel::Array<keel::String> owned_args;
    owned_args.push_back(keel::String::from(figure_exe));
    owned_args.push_back(keel::String::from("--connect"));
    owned_args.push_back(keel::String::from(endpoint));
    if (fig_id >= 0) {
        owned_args.push_back(keel::String::from("--fig"));
        owned_args.push_back(keel::format("{}", fig_id));
    }
    owned_args.push_back(keel::String::from("--theme"));
    owned_args.push_back(keel::format("{}", keel::to_underlying(m_themePreset)));

    keel::Array<keel::StringRef> argv;
    argv.reserve(owned_args.size());
    for (keel::usize i = 0u; i < owned_args.size(); ++i) {
        argv.push_back(owned_args[i].as_ref());
    }

    auto child_res = keel::ChildProcess::spawn(argv.as_ref());
    if (child_res.is_ok()) {
        m_figureChildren.push_back(keel::move(child_res.value()));
    } else {
        m_figure.openFigure(fig_id);
    }
}

bool IdeApp::openFigureWindow(keel::i32 fig_id) {
    if (!m_session.isConnected()) {
        return false;
    }

    const keel::i32 resolved_id = (fig_id >= 0) ? fig_id : m_session.currentFigureId();
    const keel::String figure_exe = EngineSession::discoverFigureExecutable();
    if (figure_exe.empty()) {
        m_figure.openFigure(resolved_id);
        return false;
    }

    const keel::StringRef existing_ep = m_session.clientEndpoint();
    if (!existing_ep.empty()) {
        spawnFigureWithEndpoint(figure_exe.as_ref(), existing_ep, resolved_id);
        return true;
    }

    keel::Arc<bool> alive = m_alive;
    IdeApp* self = this;
    keel::String exe_copy = figure_exe.clone();

    const keel::u32 rid = m_session.requestClientEndpoint(
        [alive, self, exe_copy = keel::move(exe_copy), resolved_id](
            keel::u32, bool ok, keel::StringRef ep, keel::StringRef
        ) {
            if (!*alive) return;
            if (ok && !ep.empty()) {
                self->spawnFigureWithEndpoint(exe_copy.as_ref(), ep, resolved_id);
            } else {
                self->m_figure.openFigure(resolved_id);
            }
        }
    );
    if (rid == 0u) {
        m_figure.openFigure(resolved_id);
        return false;
    }
    return true;
}

void IdeApp::openFigure(keel::i32 fig_id) {
    const keel::i32 resolved_id = (fig_id >= 0) ? fig_id : m_session.currentFigureId();
    switch (m_figureMode) {
        case IdeSurfaceMode::SeparateWindow:
            keel::discard(openFigureWindow(resolved_id));
            break;
        case IdeSurfaceMode::ModalDialog:
        default:
            m_figure.openFigure(resolved_id);
            break;
    }
}

void IdeApp::autoOpenNewFigures() {
    const keel::u64 rev = m_session.figureListRevision();
    if (rev == m_lastFigureListRev) {
        return;
    }
    m_lastFigureListRev = rev;

    const auto figs = m_session.figures();
    const keel::usize prev_count = m_lastKnownFigureCount;
    m_lastKnownFigureCount = figs.size();

    if (figs.empty()) {
        m_figure.close();
        return;
    }

    if (!m_autoOpenFigures) {
        return;
    }

    switch (m_figureMode) {
        case IdeSurfaceMode::SeparateWindow:
            if (figs.size() > prev_count || m_figureChildren.empty()) {
                keel::discard(openFigureWindow(m_session.currentFigureId()));
            }
            break;
        case IdeSurfaceMode::ModalDialog:
        default:
            m_figure.openFigure(m_session.currentFigureId());
            break;
    }
}

void IdeApp::syncDocumentTabsToLayout() {
    const auto docs = m_editor.documents();

    // 1. Prune removed script documents from DockLayout
    for (keel::usize i = 0u; i < m_trackedDocIds.size(); ++i) {
        bool still_exists = false;
        for (keel::usize j = 0u; j < docs.size(); ++j) {
            if (docs[j]->dock_id == m_trackedDocIds[i]) {
                still_exists = true;
                break;
            }
        }
        if (!still_exists) {
            keel::discard(m_layout.RemovePanel(m_trackedDocIds[i].as_ref()));
        }
    }

    // 2. Dock newly created/opened script documents into the active `"scripts"` group
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        dockDocumentTabId(docs[i]->dock_id.as_ref(), false);
    }
    if (m_editor.consumeActivationRequest()) {
        if (const ScriptDocument* active = m_editor.activeDocument()) {
            keel::discard(m_layout.SetActivePanel(active->dock_id.as_ref()));
        }
    }

    // 3. Snapshot current script document IDs
    m_trackedDocIds.clear();
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        m_trackedDocIds.push_back(docs[i]->dock_id.clone());
    }
}

bool IdeApp::openScriptLocation(keel::StringRef file, keel::u32 line, keel::u32 col) {
    if (!m_editor.openLocation(file, line, col, &m_session, /*request_focus=*/true)) {
        return false;
    }
    if (const ScriptDocument* active = m_editor.activeDocument()) {
        if (m_layout.HasExpandedPanel() && !m_layout.IsPanelExpanded(active->dock_id.as_ref())) {
            keel::discard(m_layout.RestoreExpanded());
        }
    }
    syncDocumentTabsToLayout();
    return true;
}

void IdeApp::autoOpenPausedDebugFile() {
    const keel::u64 rev = m_session.debugRevision();
    if (rev == m_lastAutoOpenedDebugRev) {
        return;
    }
    m_lastAutoOpenedDebugRev = rev;

    if (!m_autoOpenPausedFile || !m_session.isDebugPaused()) {
        return;
    }

    const keel::String paused_file = ScriptEditorPanel::resolvePausedFilePath(m_session);
    if (paused_file.empty()) {
        return;
    }

    const keel::usize paused_line = ScriptEditorPanel::resolvePausedLine(m_session);
    if (m_editor.openLocation(paused_file.as_ref(), paused_line, 1u, &m_session, /*request_focus=*/false)) {
        if (const ScriptDocument* active = m_editor.activeDocument()) {
            if (m_layout.HasExpandedPanel() && !m_layout.IsPanelExpanded(active->dock_id.as_ref())) {
                keel::discard(m_layout.RestoreExpanded());
            }
        }
    }
}

void IdeApp::render(
    guikit::Context& ui,
    guikit::MainWindow* window,
    keel::StringRef backend_summary
) {
    applyPendingTheme(ui, window);
    if (window != nullptr) {
        const keel::i32 rw = window->GetRestoredLogicalWidth();
        const keel::i32 rh = window->GetRestoredLogicalHeight();
        if (rw >= 320) m_lastWindowWidth = rw;
        if (rh >= 240) m_lastWindowHeight = rh;
        m_lastWindowMaximized = window->IsMaximized();
    }
    syncWorkspaceStatsScope();
    m_session.poll();
    reapFinishedInspectors();
    autoOpenPausedDebugFile();
    autoOpenNewFigures();
    syncDocumentTabsToLayout();

    if (auto root = guikit::Column(ui, {
        .gap = 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        const ScriptDocument* active_doc = m_editor.activeDocument();

        // ── 1. Window Title Bar (CSD) ───────────────────────────────────────
        m_titleBar.render(ui, window, TitleBarParams{
            .window_title = "NumKit IDE",
            .active_document_title = (active_doc != nullptr) ? active_doc->title.as_ref() : keel::StringRef{},
            .active_document_dirty = (active_doc != nullptr) && active_doc->isDirty()
        });

        // ── 2. Unified Top IDE Toolbar ──────────────────────────────────────
        const bool has_active_doc = (active_doc != nullptr);
        const bool can_save_doc = has_active_doc && (active_doc->isDirty() || active_doc->file_path.empty());
        m_toolbar.render(
            ui,
            m_session,
            window,
            has_active_doc,
            can_save_doc,
            IdeEngineToggles{
                .stop_on_error = &m_editor.stopOnErrorRef(),
                .auto_open_paused_file = &m_autoOpenPausedFile,
                .console_auto_execute_paste = &m_command.autoExecuteOnPasteRef()
            },
            IdeViewToggles{
                .show_files = &m_showFiles,
                .show_workspace = &m_showWorkspace,
                .show_figures = &m_showFigures,
                .show_command = &m_showCommand,
                .auto_open_figures = &m_autoOpenFigures,
                .inspect_mode = &m_inspectMode,
                .figure_mode = &m_figureMode,
                .theme_preset = m_themePreset,
                .syntax_preset = m_syntaxPreset,
                .left_sidebar_open = isLeftSidebarOpen(),
                .bottom_panel_open = isBottomPanelOpen(),
                .right_sidebar_open = isRightSidebarOpen()
            },
            IdeToolbarCallbacks{
                .on_new_script = [this]() {
                    m_editor.newUntitled();
                    syncDocumentTabsToLayout();
                },
                .on_open_script = [this](keel::StringRef path) {
                    if (m_editor.openFile(path)) {
                        syncDocumentTabsToLayout();
                    }
                },
                .on_save_script = [this, window]() {
                    keel::discard(m_editor.saveActiveDocument(window, [this]() {
                        m_folder.refresh();
                    }));
                },
                .on_save_script_as = [this, window]() {
                    keel::discard(m_editor.saveActiveDocumentAs(window, [this]() {
                        m_folder.refresh();
                    }));
                },
                .on_select_engine_exe = [this](keel::StringRef exe_path) {
                    keel::discard(startEngine(exe_path));
                },
                .on_restart_engine = [this]() {
                    keel::discard(startEngine());
                },
                .on_exit = [this, window]() {
                    if (!m_sessionFilePath.empty()) {
                        keel::discard(saveSessionState(window));
                    }
                    m_session.stop();
                    if (window != nullptr) {
                        window->Close();
                    }
                },
                .on_reset_layout = [this]() {
                    resetLayout();
                },
                .on_run_script = [this](bool force_debug_step) {
                    m_editor.runActiveScript(m_session, force_debug_step);
                },
                .on_run_section = [this]() {
                    m_editor.runActiveSection(m_session);
                },
                .on_debug_action = [this](WireDebugAction action) {
                    m_editor.dispatchDebugAction(m_session, action);
                },
                .on_open_virtual_folder_picker = [this](keel::StringRef cur_dir) {
                    m_folderPicker.open(cur_dir);
                },
                .on_cwd_changed = [this](keel::StringRef) {
                    m_folder.refresh();
                },
                .on_open_figures = [this]() {
                    openFigure(m_session.currentFigureId());
                },
                .on_select_auto_open_figures = [this](bool enabled) {
                    setAutoOpenFigures(enabled);
                },
                .on_select_inspect_mode = [this](IdeSurfaceMode mode) {
                    setInspectMode(mode);
                },
                .on_select_figure_mode = [this](IdeSurfaceMode mode) {
                    setFigureMode(mode);
                },
                .on_select_theme = [this, &ui, window](guikit::ThemePreset preset) {
                    setThemePreset(preset);
                    applyPendingTheme(ui, window);
                },
                .on_select_syntax_theme = [this, &ui, window](guikit::SyntaxPreset preset) {
                    setSyntaxPreset(preset);
                    applyPendingTheme(ui, window);
                },
                .on_toggle_left_sidebar = [this]() {
                    toggleLeftSidebar();
                },
                .on_toggle_bottom_panel = [this]() {
                    toggleBottomPanel();
                },
                .on_toggle_right_sidebar = [this]() {
                    toggleRightSidebar();
                }
            }
        );

        // ── 3. Central Docking Workspace (flat native tabs, zero nested TabBars) ─
        keel::Optional<keel::usize> pending_close_doc;

        if (auto dock = guikit::DockArea(ui, m_layout, {
            .sashSize = 5.0f,
            .minPaneSize = 140.0f,
            .tearable = false,
            .collapsible = true,
            .expandable = true,
            .tabStyle = guikit::TabBarStyle::Underline,
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Stretch
        })) {
            const keel::StringRef active_dock_id = dock.ActivePanelId();
            const keel::StringRef closed_dock_id = dock.ClosedPanelId();

            const bool ws_on_left = m_layout.IsPanelInEdgeRegion("workspace", guikit::DockSide::Left, "scripts", "command");
            if (auto p_files = dock.Panel("files", m_showFiles, {
                .title = "Current Folder",
                .icon = guikit::Icon::Folder(),
                .dragFlags = guikit::DockDragFlags::ToolPane,
                .defaultSide = ws_on_left ? guikit::DockSide::Top : guikit::DockSide::Left,
                .defaultTarget = ws_on_left ? keel::StringRef("workspace") : keel::StringRef{},
                .defaultRatio = ws_on_left ? 0.50f : 0.22f,
                .closable = true
            })) {
                m_folder.render(
                    ui,
                    m_session,
                    [this](keel::StringRef file_path) {
                        if (m_editor.openFile(file_path)) {
                            syncDocumentTabsToLayout();
                        }
                    },
                    [this](keel::StringRef script_path) {
                        if (m_editor.openFile(script_path)) {
                            syncDocumentTabsToLayout();
                            m_editor.runActiveScript(m_session, false);
                        }
                    }
                );
            }

            const bool files_on_left = m_layout.IsPanelInEdgeRegion("files", guikit::DockSide::Left, "scripts", "command");
            if (auto p_ws = dock.Panel("workspace", m_showWorkspace, {
                .title = "Workspace",
                .icon = guikit::Icon::Table(),
                .dragFlags = guikit::DockDragFlags::ToolPane,
                .defaultSide = files_on_left ? guikit::DockSide::Bottom : guikit::DockSide::Left,
                .defaultTarget = files_on_left ? keel::StringRef("files") : keel::StringRef{},
                .defaultRatio = files_on_left ? 0.50f : 0.22f,
                .closable = true
            })) {
                m_workspace.render(
                    ui,
                    m_session,
                    [this](keel::StringRef var_name) {
                        inspectVariable(var_name);
                    },
                    [this](keel::StringRef deleted_name) {
                        m_inspector.closeVariable(deleted_name);
                    },
                    [this](keel::StringRef var_name) {
                        keel::discard(openInspectorWindow(var_name));
                    }
                );
            }

            if (auto p_figs = dock.Panel("figures", m_showFigures, {
                .title = "Figures Preview",
                .icon = guikit::Icon::LineChart(),
                .dragFlags = guikit::DockDragFlags::ToolPane,
                .defaultSide = guikit::DockSide::Right,
                .defaultRatio = 0.20f,
                .closable = true
            })) {
                m_figuresPanel.render(ui, m_session, FiguresPanelCallbacks{
                    .on_open_figure = [this](keel::i32 fid) {
                        openFigure(fid);
                    },
                    .on_open_window = [this](keel::i32 fid) {
                        keel::discard(openFigureWindow(fid));
                    }
                });
            }

            // First-class script document tabs directly in DockArea (strictly isolated to `"scripts"` group)
            const auto docs = m_editor.documents();
            for (keel::usize i = 0u; i < docs.size(); ++i) {
                ScriptDocument& doc = *docs[i];
                const keel::StringRef doc_id = doc.dock_id.as_ref();
                const keel::StringRef tab_title = doc.isDirty()
                    ? ui.Format("{} *", doc.title)
                    : doc.title.as_ref();

                if (active_dock_id == doc_id) {
                    m_editor.setActiveIndex(keel::as<keel::i32>(i));
                }

                auto p_doc = dock.Panel(doc_id, {
                    .title = tab_title,
                    .group = "scripts",
                    .dragFlags = guikit::DockDragFlags::Document,
                    .closable = true,
                    .collapsible = false
                });
                if (p_doc.Closed() || closed_dock_id == doc_id) {
                    pending_close_doc = i;
                } else if (p_doc) {
                    m_editor.renderDocument(ui, doc, m_session, window, [this]() {
                        m_folder.refresh();
                    });
                }
            }

            if (auto p_cmd = dock.Panel("command", m_showCommand, {
                .title = "Command Window",
                .icon = guikit::Icon::ChevronRight(),
                .dragFlags = guikit::DockDragFlags::ToolPane,
                .defaultSide = guikit::DockSide::Bottom,
                .defaultTargetGroup = "scripts",
                .defaultRatio = 0.30f,
                .closable = true
            })) {
                m_command.render(
                    ui,
                    m_session,
                    [this, &ui](keel::StringRef file, keel::u32 line, keel::u32 col) {
                        if (openScriptLocation(file, line, col)) {
                            ui.RequestRepaint(2);
                        } else {
                            const keel::String err_msg = !m_editor.lastError().empty()
                                ? keel::String::from(m_editor.lastError())
                                : keel::format("Failed to open '{}'", file);
                            keel::discard(guikit::ShowToast(ui, {
                                .title = "Cannot Open Script",
                                .message = err_msg.as_ref(),
                                .variant = guikit::UiVariant::Danger,
                                .duration = 4.0f
                            }));
                            ui.RequestRepaint(2);
                        }
                    },
                    [this]() {
                        keel::discard(startEngine());
                    }
                );
            }
        }

        if (pending_close_doc.has_value()) {
            const auto docs = m_editor.documents();
            if (*pending_close_doc < docs.size()) {
                keel::discard(m_layout.RemovePanel(docs[*pending_close_doc]->dock_id.as_ref()));
                m_editor.closeDocument(*pending_close_doc);
            }
        }

        if (m_layout.PruneOccupiedEmptyEdgeSlots("scripts", "command")) {
            ui.InvalidateAll();
        }

        // ── 4. Bottom Status Bar ────────────────────────────────────────────
        m_statusBar.render(ui, m_session, window, backend_summary, [this]() {
            keel::discard(startEngine());
        });

        // ── 5. Modals (Variable Inspector, Figure Window & Folder Picker) ───
        m_inspector.render(
            ui,
            m_session,
            [this](keel::StringRef root_name, keel::ArrayRef<InspectStep> path) {
                keel::discard(openInspectorWindow(root_name, path));
            },
            [this]() {
                keel::discard(startEngine());
            }
        );

        m_figure.render(
            ui,
            m_session,
            [this](keel::i32 fig_id) {
                keel::discard(openFigureWindow(fig_id));
            }
        );

        m_folderPicker.render(ui, [this](keel::StringRef selected_dir) {
            keel::discard(m_session.setCwd(selected_dir));
            m_folder.refresh();
        });
    }

    if (!m_sessionFilePath.empty()) {
        const keel::u64 cur_hash = computeSessionDirtyHash();
        if (!m_hasSessionHashBaseline) {
            m_lastSavedSessionHash = cur_hash;
            m_hasSessionHashBaseline = true;
        } else if (cur_hash != m_lastSavedSessionHash) {
            if (!m_sessionSavePending || cur_hash != m_pendingSessionHash) {
                m_pendingSessionHash = cur_hash;
                m_sessionSavePending = true;
                m_lastSessionDirtySec = ui.GetCurrentTimeSec();
            }
            if (m_sessionSavePending && (ui.GetCurrentTimeSec() - m_lastSessionDirtySec) >= 0.40) {
                keel::discard(saveSessionState(window));
            }
        } else {
            m_sessionSavePending = false;
        }
    }
}

} // namespace numkit::ide
