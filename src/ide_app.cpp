#include <numkit/ide/ide_app.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/text.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/overlays/toast.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/header_bar.hpp>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/hash.h>
#include <keel/math.h>
#include <keel/optional.h>
#include <keel/utf8.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

namespace {

[[nodiscard]] bool isPathInsideDirIgnoreCase(keel::StringRef dir_norm, keel::StringRef file_norm) noexcept {
    while (dir_norm.size() > 1u && dir_norm.back() == '/') {
        dir_norm = dir_norm.substr(0u, dir_norm.size() - 1u);
    }
    if (dir_norm.empty() || file_norm.size() <= dir_norm.size()) {
        return false;
    }
    if (!keel::ascii_equals_ignore_case(file_norm.substr(0u, dir_norm.size()), dir_norm)) {
        return false;
    }
    return (dir_norm.back() == '/') || (file_norm[dir_norm.size()] == '/');
}

} // namespace

IdeApp::IdeApp() {
    m_session.setTelemetryEnabled(true);
    auto on_clip_changed = [this](const guikit::FileClipboardData& clip) {
        m_companion.broadcastFsClipboard(clip);
    };
    auto on_path_relocated = [this](keel::StringRef old_p, keel::StringRef new_p, bool is_dir) {
        m_editor.notifyPathRelocated(old_p, new_p, is_dir);
    };
    auto on_path_deleted = [this](keel::StringRef del_p, bool is_dir) {
        m_editor.notifyPathDeleted(del_p, is_dir);
        syncDocumentTabsToLayout();
    };
    m_filesystem.tree().setSharedClipboard(&m_fsClipboard, on_clip_changed);
    m_filesystemModal.tree().setSharedClipboard(&m_fsClipboard, on_clip_changed);
    m_filesystem.tree().setPathRelocatedCallback(on_path_relocated);
    m_filesystemModal.tree().setPathRelocatedCallback(on_path_relocated);
    m_filesystem.tree().setPathDeletedCallback(on_path_deleted);
    m_filesystemModal.tree().setPathDeletedCallback(on_path_deleted);
    ensureCompanionServerStarted();
    resetLayout();
}

IdeApp::~IdeApp() {
    if (!m_sessionFilePath.empty()) {
        keel::discard(saveSessionState(nullptr));
    }
    if (m_alive) {
        *m_alive = false;
    }
    m_fsWatcher.stop();
    m_companion.stop();
    m_session.stop();
    {
        keel::LockGuard<keel::Mutex> lock(m_wakeMutex);
        m_savedWake = {};
    }
}

void IdeApp::resetLayout() {
    m_layout.Clear();
    m_showFilesystem = true;
    m_showWorkspace = true;
    m_showFigures = true;
    m_showTerminal = true;

    const auto docs = m_editor.documents();
    if (!docs.empty()) {
        const keel::StringRef primary_doc = docs[0u]->dock_id.as_ref();
        keel::discard(m_layout.DockPanelInGroup(primary_doc, "scripts", guikit::DockSide::Center, {}, 0.5f));
        keel::discard(m_layout.DockPanel("terminal", guikit::DockSide::Bottom, primary_doc, 0.30f));
        for (keel::usize i = 1u; i < docs.size(); ++i) {
            keel::discard(m_layout.DockPanelInGroup(docs[i]->dock_id.as_ref(), "scripts"));
        }
    } else {
        keel::discard(m_layout.DockPanel("terminal", guikit::DockSide::Center, {}, 0.5f));
    }

    // Dock Figures on the right first, then Filesystem + Workspace on the outer left.
    keel::discard(m_layout.DockPanelToRoot("figures", guikit::DockSide::Right, 0.22f));
    keel::discard(m_layout.DockPanelToRoot("filesystem", guikit::DockSide::Left, 0.22f));
    keel::discard(m_layout.DockPanel("workspace", guikit::DockSide::Bottom, "filesystem", 0.50f));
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
    const bool ws_on_left = m_layout.IsPanelInEdgeRegion("workspace", guikit::DockSide::Left, "scripts", "terminal");
    if (ws_on_left) {
        m_layout.SetPanelDefaultDock("filesystem", guikit::DockSide::Top, "workspace", 0.50f);
    } else {
        m_layout.SetPanelDefaultDock("filesystem", guikit::DockSide::Left, {}, 0.22f);
    }
    const bool fs_on_left = m_layout.IsPanelInEdgeRegion("filesystem", guikit::DockSide::Left, "scripts", "terminal");
    if (fs_on_left) {
        m_layout.SetPanelDefaultDock("workspace", guikit::DockSide::Bottom, "filesystem", 0.50f);
    } else {
        m_layout.SetPanelDefaultDock("workspace", guikit::DockSide::Left, {}, 0.22f);
    }
    m_layout.SetPanelDefaultDock("figures", guikit::DockSide::Right, {}, 0.22f);
    m_layout.SetPanelDefaultDock("terminal", guikit::DockSide::Bottom, {}, 0.30f, "scripts");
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
    // saved layout merged one as a tab inside another pane (e.g. T(0;filesystem,figures)), separate it
    // back to its default dock edge without disturbing valid user splits.
    static constexpr keel::StringRef kSingletonTools[] = {"figures", "workspace", "filesystem", "terminal"};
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
    if (m_layout.IsPanelExpanded("filesystem") ||
        m_layout.IsPanelExpanded("workspace") ||
        m_layout.IsPanelExpanded("figures") ||
        m_layout.IsPanelExpanded("terminal")) {
        keel::discard(m_layout.RestoreExpanded());
    }
}

bool IdeApp::isDockEdgeOpen(guikit::DockSide side) const noexcept {
    return m_layout.IsEdgeRegionOpen(side, "scripts", "terminal");
}

void IdeApp::toggleDockEdge(guikit::DockSide side) {
    if (m_layout.HasExpandedPanel()) {
        keel::discard(m_layout.RestoreExpanded());
    }
    if (m_layout.HasEmptyEdgeSlot(side)) {
        keel::discard(m_layout.CloseEmptyEdgeSlot(side));
        return;
    }
    if (m_layout.HasEdgeRegion(side, "scripts", "terminal")) {
        keel::discard(m_layout.ToggleEdgeRegion(side, "scripts", "terminal"));
        return;
    }
    const keel::f32 ratio = (side == guikit::DockSide::Right)
        ? 0.20f
        : ((side == guikit::DockSide::Bottom) ? 0.30f : 0.22f);
    keel::discard(m_layout.OpenEmptyEdgeSlot(side, ratio, "scripts"));
}

void IdeApp::syncWorkspaceStatsScope() noexcept {
    const bool ws_visible = m_showWorkspace && !m_layout.IsPanelCollapsed("workspace");
    const VarStatsScope panel_scope = ws_visible ? m_workspace.requiredStatsScope() : VarStatsScope::None;
    const VarStatsScope modal_scope = m_inspectorModal.requiredWorkspaceStatsScope();
    const VarStatsScope combined =
        (keel::to_underlying(modal_scope) > keel::to_underlying(panel_scope)) ? modal_scope : panel_scope;
    m_session.setWorkspaceStatsScope(combined);
}

void IdeApp::dockDocumentTabId(keel::StringRef id, bool activate) {
    if (!m_layout.HasPanel(id)) {
        if (m_layout.HasDockedPanel("terminal")) {
            keel::discard(m_layout.DockPanelInGroup(id, "scripts", guikit::DockSide::Top, "terminal", 0.70f));
        } else {
            keel::discard(m_layout.DockPanelInGroup(id, "scripts", guikit::DockSide::Center, {}, 0.70f));
        }
    }
    m_layout.SetPanelGroup(id, "scripts");
    if (activate) {
        keel::discard(m_layout.SetActivePanel(id));
    }
}

namespace {

[[nodiscard]] keel::f32 snapUiScalePreset(keel::f32 scale) noexcept {
    const auto& vals = guikit::MainWindow::kScaleValues;
    if (!keel::is_finite(keel::as<keel::f64>(scale))) {
        return 1.0f;
    }
    keel::usize best_idx = 0u;
    keel::f32 best_diff = 1e9f;
    for (keel::usize i = 0u; i < vals.size(); ++i) {
        const keel::f32 d = keel::abs(scale - vals[i]);
        if (d < best_diff) {
            best_diff = d;
            best_idx = i;
        }
    }
    return vals[best_idx];
}

} // namespace

void IdeApp::setThemePreset(guikit::ThemePreset preset) noexcept {
    m_themePreset = preset;
    m_themeInitialized = true;
    m_pendingThemeApply = true;
    m_companion.broadcastTheme(preset);
}

void IdeApp::setSyntaxPreset(guikit::SyntaxPreset preset) noexcept {
    m_syntaxPreset = preset;
    m_syntaxInitialized = true;
    m_pendingSyntaxApply = true;
    m_companion.broadcastSyntax(preset);
}

void IdeApp::setUiScale(keel::f32 scale) noexcept {
    const keel::f32 snapped = snapUiScalePreset(scale);
    m_uiScale = snapped;
    m_uiScaleInitialized = true;
    m_pendingUiScaleApply = true;
    m_companion.broadcastUiScale(snapped);
}

keel::u64 IdeApp::computeSessionDirtyHash() const noexcept {
    keel::u64 h = keel::hash_args(
        m_lastWindowWidth,
        m_lastWindowHeight,
        m_lastWindowMaximized,
        keel::to_underlying(m_themePreset),
        keel::to_underlying(m_syntaxPreset),
        keel::to_underlying(m_editor.scrollbarMode()),
        keel::round_i32(m_uiScale * 100.0f),
        keel::round_i32(m_editor.editorZoom() * 100.0f),
        keel::round_i32(m_terminal.terminalZoom() * 100.0f),
        keel::to_underlying(m_inspectorModal.view().copySettings().format),
        keel::to_underlying(m_inspectorModal.view().copySettings().precision_mode),
        m_inspectorModal.view().copySettings().custom_precision,
        m_inspectorModal.view().statsSettings().visible,
        m_inspectorModal.view().statsSettings().mask,
        m_inspectorModal.view().columnWidthSettings().numeric_chars,
        m_inspectorModal.view().columnWidthSettings().cell_chars,
        keel::to_underlying(m_inspectorModal.view().cellViewMode()),
        keel::to_underlying(m_inspectorModal.view().structViewMode()),
        keel::to_underlying(m_inspectorModal.view().tableViewMode()),
        keel::to_underlying(m_inspectorModal.view().signalSettings().display_mode),
        m_inspectorModal.view().signalSettings().fft_size,
        keel::to_underlying(m_inspectorModal.view().signalSettings().fft_window),
        keel::to_underlying(m_inspectorModal.view().signalSettings().freq_scale),
        keel::to_underlying(m_inspectorModal.view().signalSettings().amp_scale),
        keel::to_underlying(m_inspectorModal.view().signalSettings().colormap),
        keel::round_i32(m_inspectorModal.view().signalSettings().split_ratio * 1000.0f),
        m_workspace.columnsMask(),
        m_inspectorModal.view().listColumnsMask(),
        keel::to_underlying(m_workspaceMode),
        keel::to_underlying(m_figuresMode),
        keel::to_underlying(m_filesystemMode),
        keel::to_underlying(m_terminalMode),
        m_filesystemModal.tree().showDateModified(),
        m_filesystemModal.tree().showType(),
        m_filesystemModal.tree().showSize(),
        m_filesystemModal.tree().showHiddenFiles(),
        keel::to_underlying(m_filesystemModal.tree().sortKey()),
        m_filesystemModal.tree().sortAscending(),
        keel::to_underlying(m_filesystemModal.tree().groupMode()),
        m_autoOpenFigures,
        m_autoOpenPausedFile,
        m_editor.stopOnError(),
        m_editor.changeFolderOnRun(),
        m_terminal.autoExecuteOnPaste(),
        m_showFilesystem,
        m_showWorkspace,
        m_showFigures,
        m_showTerminal,
        m_session.cwd(),
        m_session.configuredSearchPaths().size(),
        m_session.configuredSearchPathRevision(),
        m_toolbar.workingDirBar().historyRevision(),
        m_layout.PersistentRevision(),
        m_editor.activeIndex()
    );
    const auto cfg_paths = m_session.configuredSearchPaths();
    for (keel::usize i = 0u; i < cfg_paths.size(); ++i) {
        keel::hash_append(h, cfg_paths[i].as_ref());
    }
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
    const auto saved_bps = m_editor.exportSavedBreakpoints();
    keel::hash_append(h, saved_bps.size());
    for (keel::usize i = 0u; i < saved_bps.size(); ++i) {
        keel::hash_append(h, saved_bps[i].path.as_ref(), saved_bps[i].lines.size());
        for (keel::usize b = 0u; b < saved_bps[i].lines.size(); ++b) {
            keel::hash_append(h, saved_bps[i].lines[b]);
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
    st.editor_scrollbar_mode = m_editor.scrollbarMode();
    st.ui_scale = (window != nullptr && !m_pendingUiScaleApply)
        ? snapUiScalePreset(window->GetShellScale())
        : m_uiScale;
    st.editor_zoom = m_editor.editorZoom();
    st.terminal_zoom = m_terminal.terminalZoom();
    st.inspector_copy = m_inspectorModal.view().copySettings();
    st.inspector_stats = m_inspectorModal.view().statsSettings();
    st.inspector_col_widths = m_inspectorModal.view().columnWidthSettings();
    st.inspector_cell_view_mode = m_inspectorModal.view().cellViewMode();
    st.inspector_struct_view_mode = m_inspectorModal.view().structViewMode();
    st.inspector_table_view_mode = m_inspectorModal.view().tableViewMode();
    st.inspector_signal = m_inspectorModal.view().signalSettings();
    st.workspace_columns_mask = m_workspace.columnsMask();
    st.inspector_list_columns_mask = m_inspectorModal.view().listColumnsMask();
    st.workspace_mode = m_workspaceMode;
    st.figures_mode = m_figuresMode;
    st.filesystem_mode = m_filesystemMode;
    st.terminal_mode = m_terminalMode;
    st.filesystem_settings.show_date_modified = m_filesystemModal.tree().showDateModified();
    st.filesystem_settings.show_type = m_filesystemModal.tree().showType();
    st.filesystem_settings.show_size = m_filesystemModal.tree().showSize();
    st.filesystem_settings.show_hidden_files = m_filesystemModal.tree().showHiddenFiles();
    st.filesystem_settings.sort_key = m_filesystemModal.tree().sortKey();
    st.filesystem_settings.sort_ascending = m_filesystemModal.tree().sortAscending();
    st.filesystem_settings.group_mode = m_filesystemModal.tree().groupMode();
    st.auto_open_figures = m_autoOpenFigures;
    st.auto_open_paused_file = m_autoOpenPausedFile;
    st.stop_on_error = m_editor.stopOnError();
    st.change_folder_on_run = m_editor.changeFolderOnRun();
    st.terminal_auto_execute_paste = m_terminal.autoExecuteOnPaste();
    st.show_filesystem = m_showFilesystem;
    st.show_workspace = m_showWorkspace;
    st.show_figures = m_showFigures;
    st.show_terminal = m_showTerminal;

    if (!m_session.cwd().empty()) {
        st.working_directory = keel::path_normalize(m_session.cwd());
    } else if (!m_filesystem.displayedPath().empty()) {
        st.working_directory = keel::path_normalize(m_filesystem.displayedPath());
    } else if (auto cur = keel::fs_current_dir(); cur.is_ok()) {
        st.working_directory = keel::path_normalize(cur.value().as_ref());
    }

    const auto cfg_paths = m_session.configuredSearchPaths();
    st.search_paths.reserve(cfg_paths.size());
    for (keel::usize i = 0u; i < cfg_paths.size(); ++i) {
        st.search_paths.push_back(cfg_paths[i].clone());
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

    st.breakpoints = m_editor.exportSavedBreakpoints();
    st.dock_layout = m_layout.SaveLayout();
    return st;
}

void IdeApp::applySessionState(const IdeSessionState& state) {
    m_lastWindowWidth = keel::clamp<keel::i32>(state.window_width, 320, 16384);
    m_lastWindowHeight = keel::clamp<keel::i32>(state.window_height, 240, 16384);
    m_lastWindowMaximized = state.window_maximized;

    setThemePreset(state.theme_preset);
    setSyntaxPreset(state.syntax_preset);
    setUiScale(state.ui_scale);
    m_editor.setScrollbarMode(state.editor_scrollbar_mode);
    m_editor.setEditorZoom(state.editor_zoom);
    m_session.consoleBuffer().SetZoom(state.terminal_zoom);
    m_terminal.setTerminalZoom(state.terminal_zoom);
    m_inspectorModal.view().setCopySettings(state.inspector_copy);
    m_inspectorModal.view().setStatsSettings(state.inspector_stats);
    m_inspectorModal.view().setColumnWidthSettings(state.inspector_col_widths);
    m_inspectorModal.view().setCellViewMode(state.inspector_cell_view_mode);
    m_inspectorModal.view().setStructViewMode(state.inspector_struct_view_mode);
    m_inspectorModal.view().setTableViewMode(state.inspector_table_view_mode);
    m_inspectorModal.view().setSignalSettings(state.inspector_signal);
    m_workspace.setColumnsMask(state.workspace_columns_mask);
    m_inspectorModal.view().setListColumnsMask(state.inspector_list_columns_mask);

    m_workspaceMode = state.workspace_mode;
    m_figuresMode = state.figures_mode;
    m_filesystemMode = state.filesystem_mode;
    m_terminalMode = state.terminal_mode;
    m_filesystemModal.tree().setShowDateModified(state.filesystem_settings.show_date_modified);
    m_filesystemModal.tree().setShowType(state.filesystem_settings.show_type);
    m_filesystemModal.tree().setShowSize(state.filesystem_settings.show_size);
    m_filesystemModal.tree().setShowHiddenFiles(state.filesystem_settings.show_hidden_files);
    m_filesystem.setShowHiddenFiles(state.filesystem_settings.show_hidden_files);
    m_lastSyncedShowHiddenFiles = state.filesystem_settings.show_hidden_files;
    m_filesystemModal.tree().setSortKey(state.filesystem_settings.sort_key);
    m_filesystemModal.tree().setSortAscending(state.filesystem_settings.sort_ascending);
    m_filesystemModal.tree().setGroupMode(state.filesystem_settings.group_mode);
    m_autoOpenFigures = state.auto_open_figures;
    m_autoOpenPausedFile = state.auto_open_paused_file;
    m_editor.setStopOnError(state.stop_on_error);
    m_editor.setChangeFolderOnRun(state.change_folder_on_run);
    m_terminal.setAutoExecuteOnPaste(state.terminal_auto_execute_paste);
    m_terminalModal.view().console().setAutoExecuteOnPaste(state.terminal_auto_execute_paste);

    keel::String legacy_home_base = m_hasExplicitVfsRootBoundary
        ? m_explicitVfsRootBoundary.clone()
        : (keel::fs_home_dir().is_ok() ? keel::path_normalize(keel::fs_home_dir().value().as_ref()) : keel::String{});
    keel::String legacy_proj_dir = !legacy_home_base.empty()
        ? keel::path_normalize(keel::path_join(legacy_home_base.as_ref(), "projects").as_ref())
        : keel::String{};
    auto migrateLegacyWorkspacePath = [&legacy_proj_dir](keel::StringRef raw) -> keel::String {
        if (raw.empty()) {
            return {};
        }
        if (!legacy_proj_dir.empty() && !keel::fs_exists(raw) &&
            (raw == "/workspace" || raw.starts_with("/workspace/"))) {
            if (raw == "/workspace") {
                return legacy_proj_dir.clone();
            }
            return keel::path_normalize(keel::path_join(legacy_proj_dir.as_ref(), raw.substr(11u)).as_ref());
        }
        return keel::String::from(raw);
    };

    if (!state.recent_working_dirs.empty()) {
        keel::Array<keel::String> migrated_recent;
        migrated_recent.reserve(state.recent_working_dirs.size());
        for (keel::usize i = 0u; i < state.recent_working_dirs.size(); ++i) {
            migrated_recent.push_back(migrateLegacyWorkspacePath(state.recent_working_dirs[i].as_ref()));
        }
        m_toolbar.workingDirBar().setRecentDirectories(migrated_recent.as_ref());
    }

    keel::String restored_cwd = migrateLegacyWorkspacePath(state.working_directory.as_ref());
    if (!restored_cwd.empty() && !keel::fs_is_dir(restored_cwd.as_ref()) &&
        !legacy_proj_dir.empty() &&
        (state.working_directory.as_ref() == "/workspace" ||
         state.working_directory.as_ref().starts_with("/workspace/")) &&
        keel::fs_is_dir(legacy_proj_dir.as_ref())) {
        restored_cwd = legacy_proj_dir.clone();
    }

    if (!restored_cwd.empty() && keel::fs_is_dir(restored_cwd.as_ref())) {
        m_session.setInitialCwd(restored_cwd.as_ref());
        if (m_session.isConnected()) {
            keel::discard(m_session.setCwd(restored_cwd.as_ref()));
        }
        m_filesystem.refresh();
    }

    keel::Array<keel::String> migrated_search_paths;
    migrated_search_paths.reserve(state.search_paths.size());
    for (keel::usize i = 0u; i < state.search_paths.size(); ++i) {
        migrated_search_paths.push_back(migrateLegacyWorkspacePath(state.search_paths[i].as_ref()));
    }
    m_session.setConfiguredSearchPaths(migrated_search_paths.as_ref());

    keel::Array<IdeSavedBreakpointFile> migrated_bps;
    migrated_bps.reserve(state.breakpoints.size());
    for (keel::usize i = 0u; i < state.breakpoints.size(); ++i) {
        IdeSavedBreakpointFile bp = state.breakpoints[i].clone();
        bp.path = migrateLegacyWorkspacePath(bp.path.as_ref());
        migrated_bps.push_back(keel::move(bp));
    }
    m_editor.importSavedBreakpoints(migrated_bps.as_ref());

    keel::Array<IdeSavedOpenFile> migrated_open;
    migrated_open.reserve(state.open_files.size());
    for (keel::usize i = 0u; i < state.open_files.size(); ++i) {
        IdeSavedOpenFile of = state.open_files[i].clone();
        of.path = migrateLegacyWorkspacePath(of.path.as_ref());
        migrated_open.push_back(keel::move(of));
    }
    const keel::String migrated_active = migrateLegacyWorkspacePath(state.active_file.as_ref());
    keel::discard(m_editor.restoreSavedFiles(migrated_open.as_ref(), migrated_active.as_ref()));

    const auto docs = m_editor.documents();
    const keel::String migrated_layout = migrateIdeDockLayoutTokens(state.dock_layout.as_ref());
    const bool loaded_layout = !migrated_layout.empty() && m_layout.LoadLayout(migrated_layout.as_ref());
    if (loaded_layout) {
        m_showFilesystem = state.show_filesystem;
        m_showWorkspace = state.show_workspace;
        m_showFigures = state.show_figures;
        m_showTerminal = state.show_terminal;

        auto isKnownBuiltinPanel = [](keel::StringRef pid) noexcept -> bool {
            return pid == "filesystem" || pid == "workspace" || pid == "figures" ||
                   pid == "terminal" || pid == "nk_app";
        };

        // Collect all `doc_*` IDs present in the loaded layout and re-bind them to `"scripts"`
        // before docking newly opened docs and pruning orphaned `doc_*` IDs (preserves split ratios!).
        // Also collect any unrecognized non-doc panel IDs so stale/unknown panes cannot linger in `DockLayout`.
        keel::Array<keel::String> layout_doc_ids;
        keel::Array<keel::String> unknown_panel_ids;
        const auto nodes = m_layout.Nodes();
        for (keel::usize ni = 0u; ni < nodes.size(); ++ni) {
            if (nodes[ni].kind != guikit::DockNodeKind::Tabs) {
                continue;
            }
            for (keel::usize pi = 0u; pi < nodes[ni].panelIds.size(); ++pi) {
                const keel::StringRef pid = nodes[ni].panelIds[pi].as_ref();
                if (pid.starts_with("doc_")) {
                    layout_doc_ids.push_back(keel::String::from(pid));
                } else if (!isKnownBuiltinPanel(pid)) {
                    unknown_panel_ids.push_back(keel::String::from(pid));
                }
            }
        }
        const auto floats = m_layout.FloatingCards();
        for (keel::usize fi = 0u; fi < floats.size(); ++fi) {
            const keel::StringRef pid = floats[fi].panelId.as_ref();
            if (pid.starts_with("doc_")) {
                layout_doc_ids.push_back(keel::String::from(pid));
            } else if (!isKnownBuiltinPanel(pid)) {
                unknown_panel_ids.push_back(keel::String::from(pid));
            }
        }
        for (keel::usize i = 0u; i < unknown_panel_ids.size(); ++i) {
            keel::discard(m_layout.RemovePanel(unknown_panel_ids[i].as_ref()));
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

        if (!m_showFilesystem) keel::discard(m_layout.ClosePanel("filesystem"));
        if (!m_showWorkspace)  keel::discard(m_layout.ClosePanel("workspace"));
        if (!m_showFigures)    keel::discard(m_layout.ClosePanel("figures"));
        if (!m_showTerminal)   keel::discard(m_layout.ClosePanel("terminal"));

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
        m_showFilesystem = state.show_filesystem;
        m_showWorkspace = state.show_workspace;
        m_showFigures = state.show_figures;
        m_showTerminal = state.show_terminal;
        if (!m_showFilesystem) keel::discard(m_layout.ClosePanel("filesystem"));
        if (!m_showWorkspace)  keel::discard(m_layout.ClosePanel("workspace"));
        if (!m_showFigures)    keel::discard(m_layout.ClosePanel("figures"));
        if (!m_showTerminal)   keel::discard(m_layout.ClosePanel("terminal"));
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
    if (m_embeddedInHostShell) {
        m_themePreset = ui.GetTheme().preset;
        m_syntaxPreset = ui.GetTheme().syntaxPreset;
        m_themeInitialized = true;
        m_syntaxInitialized = true;
        m_pendingThemeApply = false;
        m_pendingSyntaxApply = false;
        m_pendingUiScaleApply = false;
        return;
    }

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

    if (m_pendingUiScaleApply) {
        m_pendingUiScaleApply = false;
        if (window != nullptr) {
            window->SetShellScale(m_uiScale);
        }
    } else if (window != nullptr) {
        const keel::f32 win_scale = snapUiScalePreset(window->GetShellScale());
        if (!m_uiScaleInitialized) {
            m_uiScale = win_scale;
            m_uiScaleInitialized = true;
        } else if (keel::abs(win_scale - m_uiScale) > 0.001f) {
            m_uiScale = win_scale;
            m_companion.broadcastUiScale(m_uiScale);
        }
    }
}

void IdeApp::triggerUiWake() noexcept {
    keel::LockGuard<keel::Mutex> lock(m_wakeMutex);
    if (m_savedWake) {
        m_savedWake();
    }
}

void IdeApp::setEmbeddedInHostShell(bool embedded) noexcept {
    m_embeddedInHostShell = embedded;
    if (embedded) {
        m_caps.companion_windows = false;
        m_caps.window_close = false;
        m_caps.native_file_dialogs = false;
        m_caps.file_manager_reveal = false;
        if (m_companion.isRunning()) {
            m_companion.stop();
        }
    }
}

void IdeApp::ensureCompanionServerStarted() {
    auto wake_fn = [this]() {
        triggerUiWake();
    };
    m_fsWatcher.set_wake_callback(wake_fn);
    if (!m_caps.companion_windows || m_embeddedInHostShell) {
        if (m_companion.isRunning()) {
            m_companion.stop();
        }
        return;
    }
    if (!m_companion.isRunning()) {
        keel::discard(m_companion.start(keel::move(wake_fn)));
    } else {
        m_companion.setWakeCallback(keel::move(wake_fn));
    }
}

void IdeApp::allowWindowForegroundTransfer() noexcept {
    if (m_activeWindow != nullptr) {
        m_activeWindow->AllowForegroundTransfer();
    }
}

IdeCompanionSyncSnapshot IdeApp::buildCompanionSnapshot(keel::StringRef engine_ep) const {
    IdeCompanionSyncSnapshot snap;
    snap.engine_endpoint = keel::String::from(engine_ep);
    snap.theme_preset = m_themePreset;
    snap.syntax_preset = m_syntaxPreset;
    snap.terminal_auto_execute_paste = m_terminal.autoExecuteOnPaste();
    snap.ui_scale = m_uiScale;
    if (!m_session.cwd().empty()) {
        snap.cwd = keel::path_normalize(m_session.cwd());
    } else if (!m_filesystem.displayedPath().empty()) {
        snap.cwd = keel::path_normalize(m_filesystem.displayedPath());
    }
    const auto rec = m_toolbar.workingDirBar().recentDirectories();
    snap.recent_dirs.reserve(rec.size());
    for (keel::usize i = 0u; i < rec.size(); ++i) {
        snap.recent_dirs.push_back(rec[i].clone());
    }
    const auto cfg_paths = m_session.configuredSearchPaths();
    snap.user_search_paths.reserve(cfg_paths.size());
    for (keel::usize i = 0u; i < cfg_paths.size(); ++i) {
        snap.user_search_paths.push_back(cfg_paths[i].clone());
    }
    snap.fs_clipboard = m_fsClipboard.Clone();
    return snap;
}

void IdeApp::pushCompanionStateToClient(keel::u64 client_id) {
    const keel::StringRef existing_ep = m_session.isConnected()
        ? m_session.clientEndpoint()
        : keel::StringRef{};
    m_companion.sendSyncState(client_id, buildCompanionSnapshot(existing_ep));

    if (m_session.isConnected() && existing_ep.empty()) {
        keel::Arc<bool> alive = m_alive;
        IdeApp* self = this;
        keel::discard(m_session.requestClientEndpoint(
            [alive, self, client_id](keel::u32, bool ok, keel::StringRef ep, keel::StringRef) {
                if (!*alive || !ok || ep.empty()) {
                    return;
                }
                self->m_companion.sendSyncState(client_id, self->buildCompanionSnapshot(ep));
            }
        ));
    }
}

void IdeApp::syncObservedCwdChanges() {
    const keel::u64 cur_cwd_rev = m_session.cwdRevision();
    if (cur_cwd_rev == m_lastObservedCwdRev) {
        return;
    }
    m_lastObservedCwdRev = cur_cwd_rev;
    m_filesystem.refresh();
    m_filesystemModal.refresh();
    if (!m_session.cwd().empty()) {
        m_companion.broadcastCwdChanged(m_session.cwd());
    }
}

void IdeApp::pollCompanionServer(guikit::Context& ui, guikit::MainWindow* window) {
    m_companion.poll(IdeCompanionHostCallbacks{
        .on_client_hello = [this](keel::u64 client_id, IdeCompanionRole role) {
            pushCompanionStateToClient(client_id);
            if (role == IdeCompanionRole::Filesystem && m_hasPendingFilesystemNav) {
                const keel::String rev_path = keel::move(m_pendingFilesystemRevealPath);
                const keel::String rev_dir = keel::move(m_pendingFilesystemRevealDir);
                m_hasPendingFilesystemNav = false;
                m_pendingFilesystemRevealPath.clear();
                m_pendingFilesystemRevealDir.clear();
                allowWindowForegroundTransfer();
                keel::discard(m_companion.focusFilesystemWindow(rev_path.as_ref(), rev_dir.as_ref()));
            } else if (role == IdeCompanionRole::Figures && m_hasPendingFiguresNav) {
                const keel::i32 fid = m_pendingFigId;
                const keel::i32 aid = m_pendingAxesId;
                const bool ov = m_pendingFigOverview;
                m_hasPendingFiguresNav = false;
                allowWindowForegroundTransfer();
                keel::discard(m_companion.focusFiguresWindow(fid, aid, ov));
            } else if (role == IdeCompanionRole::Workspace && m_hasPendingWorkspaceNav) {
                const InspectRoot proot = keel::move(m_pendingWorkspaceRoot);
                const keel::String vpath = keel::move(m_pendingWorkspacePath);
                m_hasPendingWorkspaceNav = false;
                m_pendingWorkspaceRoot = InspectRoot{};
                m_pendingWorkspacePath.clear();
                allowWindowForegroundTransfer();
                keel::discard(m_companion.focusWorkspaceWindow(proot, vpath.as_ref()));
            } else if (role == IdeCompanionRole::Terminal) {
                pushTerminalFullSnapshotToClient(client_id);
            }
        },
        .on_open_file = [this, &ui, window](keel::StringRef path, keel::u32 line, keel::u32 col) {
            const bool is_data = m_session.isInspectableDataFile(path) ||
                                 InspectorView::isBinaryLocalInspectableFile(path);
            if (openFile(path, line, col)) {
                if (window != nullptr && (!is_data || effectiveWorkspaceMode() == IdeSurfaceMode::ModalDialog)) {
                    window->Focus();
                }
                ui.RequestRepaint(2);
            }
        },
        .on_run_script = [this, &ui](keel::StringRef path) {
            if (m_editor.openFile(path)) {
                syncDocumentTabsToLayout();
                m_editor.runActiveScript(m_session, false);
                ui.RequestRepaint(2);
            }
        },
        .on_fs_mutated = [this, &ui](keel::StringRef) {
            m_session.notifyDataFilesChanged();
            m_filesystem.refresh();
            m_filesystemModal.refresh();
            ui.RequestRepaint(2);
        },
        .on_cwd_visited = [this, &ui](keel::StringRef dir) {
            if (!dir.empty() && keel::fs_is_dir(dir)) {
                m_toolbar.workingDirBar().recordRecentDirectory(dir);
                if (!m_session.isConnected()) {
                    m_session.setInitialCwd(dir);
                }
            }
            m_filesystem.refresh();
            m_filesystemModal.refresh();
            ui.RequestRepaint(2);
        },
        .on_request_restart_engine = [this, &ui]() {
            keel::discard(startEngine());
            ui.RequestRepaint(2);
        },
        .on_mutate_search_path = [this, &ui](keel::StringRef dir, bool is_add, bool include_subfolders) {
            if (is_add) {
                keel::discard(m_session.addSearchPath(dir, include_subfolders));
            } else {
                keel::discard(m_session.removeSearchPath(dir, include_subfolders));
            }
            ui.RequestRepaint(2);
        },
        .on_terminal_eval = [this, &ui](keel::StringRef code) {
            if (!m_session.isConnected()) {
                pushTerminalFullSnapshotToClient(0u);
                ui.RequestRepaint(2);
                return;
            }
            bool is_blank = true;
            for (keel::usize ci = 0u; ci < code.size(); ++ci) {
                const char ch = code[ci];
                if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
                    is_blank = false;
                    break;
                }
            }
            if (is_blank) {
                const bool paused = m_session.isDebugPaused();
                m_session.consoleBuffer().AppendCommand(
                    paused ? "K>> " : ">> ",
                    code,
                    paused ? guikit::UiVariant::Warning : guikit::UiVariant::Primary
                );
            } else {
                m_session.consoleBuffer().PushHistory(code);
                keel::discard(m_session.eval(code, false, {}, {}, /*echo_command=*/true));
            }
            syncCompanionTerminals();
            ui.RequestRepaint(2);
        },
        .on_terminal_interrupt = [this, &ui]() {
            if (m_session.isDebugPaused()) {
                keel::discard(m_session.debugStep({.action = WireDebugAction::Stop}));
            } else {
                m_session.cancelEval();
            }
            syncCompanionTerminals();
            ui.RequestRepaint(2);
        },
        .on_terminal_clear = [this, &ui]() {
            m_session.clearTranscript();
            syncCompanionTerminals();
            ui.RequestRepaint(2);
        },
        .on_terminal_set_auto_paste = [this, &ui](bool enabled) {
            setTerminalAutoExecuteOnPaste(enabled);
            ui.RequestRepaint(2);
        },
        .on_terminal_set_zoom = [this, &ui](keel::f32 zoom) {
            const keel::f32 clamped = keel::clamp(zoom, 0.5f, 3.0f);
            if (keel::abs(m_session.consoleBuffer().Zoom() - clamped) > 0.001f) {
                m_session.consoleBuffer().SetZoom(clamped);
                m_terminal.setTerminalZoom(clamped);
                m_terminalModal.view().console().setTerminalZoom(clamped);
                m_termSyncedZoom = clamped;
                m_companion.broadcastTerminalZoom(clamped);
                ui.RequestRepaint(2);
            }
        },
        .on_terminal_request_resync = [this](keel::u64 client_id, keel::u32 resync_seq) {
            pushTerminalFullSnapshotToClient(client_id, resync_seq);
        },
        .on_fs_clipboard_changed = [this, &ui](keel::u64 client_id, const guikit::FileClipboardData& clip) {
            m_fsClipboard = clip.Clone();
            if (m_fsClipboard.HasFiles()) {
                ui.SetClipboardFiles(m_fsClipboard.op, m_fsClipboard.paths.as_ref());
            } else {
                ui.ClearClipboardFiles();
            }
            m_companion.broadcastFsClipboard(m_fsClipboard, client_id);
            ui.RequestRepaint(2);
        },
        .on_fs_path_relocated = [this, &ui](keel::StringRef old_p, keel::StringRef new_p, bool is_dir) {
            m_editor.notifyPathRelocated(old_p, new_p, is_dir);
            syncDocumentTabsToLayout();
            ui.RequestRepaint(2);
        },
        .on_fs_path_deleted = [this, &ui](keel::StringRef del_p, bool is_dir) {
            m_editor.notifyPathDeleted(del_p, is_dir);
            syncDocumentTabsToLayout();
            ui.RequestRepaint(2);
        }
    });

    const keel::u64 cur_recent_rev = m_toolbar.workingDirBar().historyRevision();
    if (cur_recent_rev != m_lastBroadcastRecentDirsRev) {
        m_lastBroadcastRecentDirsRev = cur_recent_rev;
        m_companion.broadcastRecentDirs(m_toolbar.workingDirBar().recentDirectories());
    }
    const keel::u64 cur_sp_rev = m_session.configuredSearchPathRevision();
    if (cur_sp_rev != m_lastBroadcastSearchPathsRev) {
        m_lastBroadcastSearchPathsRev = cur_sp_rev;
        m_companion.broadcastUserSearchPaths(m_session.configuredSearchPaths());
    }
    syncObservedCwdChanges();
}

bool IdeApp::startEngine(keel::StringRef explicit_exe, EngineSession::WakeFn ui_wake) {
    if (!explicit_exe.empty()) {
        m_exeHint = keel::String::from(explicit_exe);
    }
    bool has_wake = false;
    {
        keel::LockGuard<keel::Mutex> lock(m_wakeMutex);
        if (ui_wake) {
            m_savedWake = keel::move(ui_wake);
        }
        has_wake = static_cast<bool>(m_savedWake);
    }
    ensureCompanionServerStarted();

    EngineSession::WakeFn wake_copy;
    if (has_wake) {
        wake_copy = [this]() {
            triggerUiWake();
        };
    }
    bool started_ok = false;
    if (m_inProcessStarter) {
        started_ok = m_inProcessStarter(m_session, keel::move(wake_copy));
    } else {
        started_ok = m_session.start(m_exeHint.as_ref(), keel::move(wake_copy)).is_ok();
    }
    if (started_ok) {
        m_lastHandledRaiseSerial = 0u;
        m_lastKnownFigureCount = 0u;
        m_figuresModal.view().clear();
        m_filesystem.refresh();
        m_filesystemModal.refresh();
        if (m_companion.clientCount() > 0u) {
            pushCompanionStateToClient(0u);
        }
    }
    return started_ok;
}

void IdeApp::reapFinishedCompanions() noexcept {
    keel::usize i = 0u;
    while (i < m_workspaceChildren.size()) {
        auto wr = m_workspaceChildren[i].try_wait();
        if (wr.is_err() || wr.value().has_value()) {
            m_workspaceChildren.swap_remove(i);
        } else {
            ++i;
        }
    }

    keel::usize j = 0u;
    while (j < m_figuresChildren.size()) {
        auto wr = m_figuresChildren[j].try_wait();
        if (wr.is_err() || wr.value().has_value()) {
            m_figuresChildren.swap_remove(j);
        } else {
            ++j;
        }
    }

    keel::usize k = 0u;
    while (k < m_filesystemChildren.size()) {
        auto wr = m_filesystemChildren[k].try_wait();
        if (wr.is_err() || wr.value().has_value()) {
            m_filesystemChildren.swap_remove(k);
        } else {
            ++k;
        }
    }

    keel::usize t = 0u;
    while (t < m_terminalChildren.size()) {
        auto wr = m_terminalChildren[t].try_wait();
        if (wr.is_err() || wr.value().has_value()) {
            m_terminalChildren.swap_remove(t);
        } else {
            ++t;
        }
    }
}

void IdeApp::spawnWorkspaceWithEndpoint(
    keel::StringRef workspace_exe,
    keel::StringRef endpoint,
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path
) {
    ensureCompanionServerStarted();
    keel::Array<keel::String> owned_args;
    owned_args.push_back(keel::String::from(workspace_exe));
    owned_args.push_back(keel::String::from("--connect"));
    owned_args.push_back(keel::String::from(endpoint));
    if (!m_companion.endpoint().empty()) {
        owned_args.push_back(keel::String::from("--ide-connect"));
        owned_args.push_back(keel::String::from(m_companion.endpoint()));
    }
    if (!root.empty()) {
        owned_args.push_back(keel::String::from("--root-kind"));
        owned_args.push_back(keel::String::from(root.isDataFile() ? "file" : "workspace"));
        owned_args.push_back(keel::String::from("--target"));
        owned_args.push_back(root.target.clone());
    }
    const keel::String encoded_path = encodeInspectPath(path);
    if (!encoded_path.empty()) {
        owned_args.push_back(keel::String::from("--path"));
        owned_args.push_back(encoded_path.clone());
    }
    owned_args.push_back(keel::String::from("--theme"));
    owned_args.push_back(keel::format("{}", keel::to_underlying(m_themePreset)));
    owned_args.push_back(keel::String::from("--scale"));
    owned_args.push_back(keel::format("{}", m_uiScale));

    keel::Array<keel::StringRef> argv;
    argv.reserve(owned_args.size());
    for (keel::usize i = 0u; i < owned_args.size(); ++i) {
        argv.push_back(owned_args[i].as_ref());
    }

    allowWindowForegroundTransfer();
    keel::ProcessOptions spawn_opts{};
    spawn_opts.no_window = true;
    auto child_res = keel::ChildProcess::spawn(argv.as_ref(), spawn_opts);
    if (child_res.is_ok()) {
        m_companion.notifyExpectingClient();
        m_workspaceChildren.push_back(keel::move(child_res.value()));
    } else if (root.empty()) {
        m_inspectorModal.openWorkspace();
    } else {
        m_inspectorModal.openTarget(root, path);
    }
}

bool IdeApp::openInspectorWindow(
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    bool allow_reuse
) {
    if (!m_caps.companion_windows) {
        if (root.empty()) {
            m_inspectorModal.openWorkspace();
        } else {
            m_inspectorModal.openTarget(root, path);
        }
        return false;
    }
    if (!m_session.isConnected()) {
        return false;
    }

    ensureCompanionServerStarted();
    reapFinishedCompanions();

    if (allow_reuse) {
        const keel::String encoded_path = encodeInspectPath(path);
        allowWindowForegroundTransfer();
        if (m_companion.focusWorkspaceWindow(root, encoded_path.as_ref())) {
            return true;
        }
        if (!m_workspaceChildren.empty()) {
            m_hasPendingWorkspaceNav = true;
            m_pendingWorkspaceRoot = root.clone();
            m_pendingWorkspacePath = encoded_path.clone();
            return true;
        }
    }

    const keel::String workspace_exe = EngineSession::discoverWorkspaceExecutable();
    if (workspace_exe.empty()) {
        if (root.empty()) {
            m_inspectorModal.openWorkspace();
        } else {
            m_inspectorModal.openTarget(root, path);
        }
        return false;
    }

    const keel::StringRef existing_ep = m_session.clientEndpoint();
    if (!existing_ep.empty()) {
        spawnWorkspaceWithEndpoint(workspace_exe.as_ref(), existing_ep, root, path);
        return true;
    }

    keel::Arc<bool> alive = m_alive;
    IdeApp* self = this;
    keel::String exe_copy = workspace_exe.clone();
    InspectRoot root_copy = root.clone();
    keel::Array<InspectStep> path_copy;
    path_copy.reserve(path.size());
    for (keel::usize i = 0u; i < path.size(); ++i) {
        path_copy.push_back(path[i].clone());
    }

    const keel::u32 rid = m_session.requestClientEndpoint(
        [alive, self, exe_copy = keel::move(exe_copy), root_copy = keel::move(root_copy),
         path_copy = keel::move(path_copy)](keel::u32, bool ok, keel::StringRef ep, keel::StringRef) {
            if (!*alive) return;
            if (ok && !ep.empty()) {
                self->spawnWorkspaceWithEndpoint(exe_copy.as_ref(), ep, root_copy, path_copy.as_ref());
            } else if (root_copy.empty()) {
                self->m_inspectorModal.openWorkspace();
            } else {
                self->m_inspectorModal.openTarget(root_copy, path_copy.as_ref());
            }
        }
    );
    if (rid == 0u) {
        if (root.empty()) {
            m_inspectorModal.openWorkspace();
        } else {
            m_inspectorModal.openTarget(root, path);
        }
        return false;
    }
    return true;
}

void IdeApp::openInspector(const InspectRoot& root, keel::ArrayRef<InspectStep> path) {
    switch (effectiveWorkspaceMode()) {
        case IdeSurfaceMode::SeparateWindow:
            if (!m_session.isConnected() && !root.empty()) {
                m_pendingOfflineInspectRoot = root.clone();
                m_pendingOfflineInspectPath.clear();
                m_pendingOfflineInspectPath.reserve(path.size());
                for (keel::usize i = 0u; i < path.size(); ++i) {
                    m_pendingOfflineInspectPath.push_back(path[i].clone());
                }
                return;
            }
            keel::discard(openInspectorWindow(root, path));
            break;
        case IdeSurfaceMode::ModalDialog:
        default:
            if (root.empty()) {
                m_inspectorModal.openWorkspace();
            } else {
                m_inspectorModal.openTarget(root, path);
            }
            break;
    }
}

bool IdeApp::openWorkspaceWindow(
    keel::StringRef var_name,
    keel::ArrayRef<InspectStep> path,
    bool allow_reuse
) {
    const InspectRoot root = var_name.empty() ? InspectRoot{} : InspectRoot::workspaceVar(var_name);
    return openInspectorWindow(root, path, allow_reuse);
}

void IdeApp::openWorkspace(keel::StringRef var_name, keel::ArrayRef<InspectStep> path) {
    const InspectRoot root = var_name.empty() ? InspectRoot{} : InspectRoot::workspaceVar(var_name);
    openInspector(root, path);
}

void IdeApp::spawnFiguresWithEndpoint(
    keel::StringRef figures_exe,
    keel::StringRef endpoint,
    keel::i32 fig_id,
    keel::i32 axes_id,
    bool overview
) {
    ensureCompanionServerStarted();
    keel::Array<keel::String> owned_args;
    owned_args.push_back(keel::String::from(figures_exe));
    owned_args.push_back(keel::String::from("--connect"));
    owned_args.push_back(keel::String::from(endpoint));
    if (!m_companion.endpoint().empty()) {
        owned_args.push_back(keel::String::from("--ide-connect"));
        owned_args.push_back(keel::String::from(m_companion.endpoint()));
    }
    if (overview) {
        owned_args.push_back(keel::String::from("--overview"));
    } else {
        if (fig_id >= 0) {
            owned_args.push_back(keel::String::from("--fig"));
            owned_args.push_back(keel::format("{}", fig_id));
        }
        if (axes_id >= 0) {
            owned_args.push_back(keel::String::from("--axes"));
            owned_args.push_back(keel::format("{}", axes_id));
        }
    }
    owned_args.push_back(keel::String::from("--theme"));
    owned_args.push_back(keel::format("{}", keel::to_underlying(m_themePreset)));
    owned_args.push_back(keel::String::from("--scale"));
    owned_args.push_back(keel::format("{}", m_uiScale));

    keel::Array<keel::StringRef> argv;
    argv.reserve(owned_args.size());
    for (keel::usize i = 0u; i < owned_args.size(); ++i) {
        argv.push_back(owned_args[i].as_ref());
    }

    allowWindowForegroundTransfer();
    keel::ProcessOptions spawn_opts{};
    spawn_opts.no_window = true;
    auto child_res = keel::ChildProcess::spawn(argv.as_ref(), spawn_opts);
    if (child_res.is_ok()) {
        m_companion.notifyExpectingClient();
        m_figuresChildren.push_back(keel::move(child_res.value()));
    } else if (overview) {
        m_figuresModal.openOverview();
    } else {
        m_figuresModal.openFigure(fig_id, axes_id);
    }
}

bool IdeApp::openFiguresWindow(keel::i32 fig_id, keel::i32 axes_id, bool overview, bool allow_reuse) {
    if (!m_caps.companion_windows) {
        const bool effective_overview = overview || (fig_id <= 0 && m_session.figures().empty());
        const keel::i32 resolved_id = effective_overview
            ? -1
            : ((fig_id > 0) ? fig_id : m_session.currentFigureId());
        if (effective_overview) {
            m_figuresModal.openOverview();
        } else {
            m_figuresModal.openFigure(resolved_id, axes_id);
        }
        return false;
    }
    if (!m_session.isConnected()) {
        return false;
    }

    const bool effective_overview = overview || (fig_id <= 0 && m_session.figures().empty());
    const keel::i32 resolved_id = effective_overview
        ? -1
        : ((fig_id > 0) ? fig_id : m_session.currentFigureId());

    ensureCompanionServerStarted();
    reapFinishedCompanions();

    if (allow_reuse) {
        allowWindowForegroundTransfer();
        if (m_companion.focusFiguresWindow(resolved_id, axes_id, effective_overview)) {
            return true;
        }
        if (!m_figuresChildren.empty() || m_figuresSpawnPending) {
            m_hasPendingFiguresNav = true;
            m_pendingFigId = resolved_id;
            m_pendingAxesId = axes_id;
            m_pendingFigOverview = effective_overview;
            return true;
        }
    }
    const keel::String figures_exe = EngineSession::discoverFiguresExecutable();
    if (figures_exe.empty()) {
        if (effective_overview) {
            m_figuresModal.openOverview();
        } else {
            m_figuresModal.openFigure(resolved_id, axes_id);
        }
        return false;
    }

    const keel::StringRef existing_ep = m_session.clientEndpoint();
    if (!existing_ep.empty()) {
        spawnFiguresWithEndpoint(figures_exe.as_ref(), existing_ep, resolved_id, axes_id, effective_overview);
        return true;
    }

    keel::Arc<bool> alive = m_alive;
    IdeApp* self = this;
    keel::String exe_copy = figures_exe.clone();

    if (allow_reuse) {
        m_figuresSpawnPending = true;
    }
    const keel::u32 rid = m_session.requestClientEndpoint(
        [alive, self, exe_copy = keel::move(exe_copy), resolved_id, axes_id, effective_overview, allow_reuse](
            keel::u32, bool ok, keel::StringRef ep, keel::StringRef
        ) {
            if (!*alive) return;
            keel::i32 target_fig = resolved_id;
            keel::i32 target_axes = axes_id;
            bool target_ov = effective_overview;
            if (allow_reuse) {
                self->m_figuresSpawnPending = false;
                if (self->m_hasPendingFiguresNav && self->m_figuresChildren.empty()) {
                    target_fig = self->m_pendingFigId;
                    target_axes = self->m_pendingAxesId;
                    target_ov = self->m_pendingFigOverview;
                    self->m_hasPendingFiguresNav = false;
                }
            }
            if (ok && !ep.empty()) {
                self->spawnFiguresWithEndpoint(exe_copy.as_ref(), ep, target_fig, target_axes, target_ov);
            } else if (target_ov) {
                self->m_figuresModal.openOverview();
            } else {
                self->m_figuresModal.openFigure(target_fig, target_axes);
            }
        }
    );
    if (rid == 0u) {
        if (allow_reuse) {
            m_figuresSpawnPending = false;
        }
        if (effective_overview) {
            m_figuresModal.openOverview();
        } else {
            m_figuresModal.openFigure(resolved_id, axes_id);
        }
        return false;
    }
    return true;
}

void IdeApp::openFigures(keel::i32 fig_id, keel::i32 axes_id) {
    if (fig_id <= 0 && m_session.figures().empty()) {
        openFiguresOverview();
        return;
    }
    const keel::i32 resolved_id = (fig_id > 0) ? fig_id : m_session.currentFigureId();
    switch (effectiveFiguresMode()) {
        case IdeSurfaceMode::SeparateWindow:
            keel::discard(openFiguresWindow(resolved_id, axes_id, false));
            break;
        case IdeSurfaceMode::ModalDialog:
        default:
            m_figuresModal.openFigure(resolved_id, axes_id);
            break;
    }
}

void IdeApp::openFiguresOverview() {
    switch (effectiveFiguresMode()) {
        case IdeSurfaceMode::SeparateWindow:
            keel::discard(openFiguresWindow(-1, -1, true));
            break;
        case IdeSurfaceMode::ModalDialog:
        default:
            m_figuresModal.openOverview();
            break;
    }
}

void IdeApp::spawnFilesystemWithEndpoint(
    keel::StringRef filesystem_exe,
    keel::StringRef engine_endpoint,
    keel::StringRef initial_dir,
    keel::StringRef reveal_path
) {
    ensureCompanionServerStarted();
    keel::Array<keel::String> owned_args;
    owned_args.push_back(keel::String::from(filesystem_exe));
    if (!engine_endpoint.empty()) {
        owned_args.push_back(keel::String::from("--connect"));
        owned_args.push_back(keel::String::from(engine_endpoint));
    }
    if (!m_companion.endpoint().empty()) {
        owned_args.push_back(keel::String::from("--ide-connect"));
        owned_args.push_back(keel::String::from(m_companion.endpoint()));
    }
    if (!initial_dir.empty()) {
        owned_args.push_back(keel::String::from("--dir"));
        owned_args.push_back(keel::String::from(initial_dir));
    }
    if (!reveal_path.empty()) {
        owned_args.push_back(keel::String::from("--reveal"));
        owned_args.push_back(keel::String::from(reveal_path));
    }
    owned_args.push_back(keel::String::from("--theme"));
    owned_args.push_back(keel::format("{}", keel::to_underlying(m_themePreset)));
    owned_args.push_back(keel::String::from("--scale"));
    owned_args.push_back(keel::format("{}", m_uiScale));

    keel::Array<keel::StringRef> argv;
    argv.reserve(owned_args.size());
    for (keel::usize i = 0u; i < owned_args.size(); ++i) {
        argv.push_back(owned_args[i].as_ref());
    }

    allowWindowForegroundTransfer();
    keel::ProcessOptions spawn_opts{};
    spawn_opts.no_window = true;
    auto child_res = keel::ChildProcess::spawn(argv.as_ref(), spawn_opts);
    if (child_res.is_ok()) {
        m_companion.notifyExpectingClient();
        m_filesystemChildren.push_back(keel::move(child_res.value()));
    } else if (!reveal_path.empty()) {
        m_filesystemModal.revealFile(reveal_path, initial_dir);
    } else {
        m_filesystemModal.open();
    }
}

bool IdeApp::openFilesystemWindow(
    keel::StringRef initial_dir,
    keel::StringRef reveal_path,
    bool allow_reuse
) {
    if (!m_caps.companion_windows) {
        if (!reveal_path.empty()) {
            m_filesystemModal.revealFile(reveal_path, initial_dir);
        } else {
            m_filesystemModal.open();
        }
        return false;
    }
    ensureCompanionServerStarted();
    reapFinishedCompanions();

    const keel::String target_dir = !initial_dir.empty()
        ? keel::path_normalize(initial_dir)
        : (!m_session.cwd().empty()
               ? keel::path_normalize(m_session.cwd())
               : (!m_filesystem.displayedPath().empty()
                      ? keel::path_normalize(m_filesystem.displayedPath())
                      : keel::String{}));

    if (allow_reuse) {
        // 1. Reuse an already-connected `numkit_filesystem` window instead of spawning duplicates!
        allowWindowForegroundTransfer();
        if (m_companion.focusFilesystemWindow(reveal_path, target_dir.as_ref())) {
            return true;
        }

        // 2. If a `numkit_filesystem` process was just spawned and hasn't sent `Hello` yet, queue reveal for its `Hello`.
        if (!m_filesystemChildren.empty()) {
            m_hasPendingFilesystemNav = true;
            m_pendingFilesystemRevealPath = keel::String::from(reveal_path);
            m_pendingFilesystemRevealDir = target_dir.clone();
            return true;
        }
    }

    const keel::String filesystem_exe = EngineSession::discoverFilesystemExecutable();
    if (filesystem_exe.empty()) {
        if (!reveal_path.empty()) {
            m_filesystemModal.revealFile(reveal_path, target_dir.as_ref());
        } else {
            m_filesystemModal.open();
        }
        return false;
    }

    const keel::StringRef existing_ep = m_session.isConnected()
        ? m_session.clientEndpoint()
        : keel::StringRef{};
    spawnFilesystemWithEndpoint(filesystem_exe.as_ref(), existing_ep, target_dir.as_ref(), reveal_path);

    // If engine is connected without a cached `clientEndpoint()` yet, resolve it now; `pushCompanionStateToClient`
    // will deliver it to `numkit_filesystem` on `Hello`!
    if (m_session.isConnected() && existing_ep.empty()) {
        keel::discard(m_session.requestClientEndpoint(
            [](keel::u32, bool, keel::StringRef, keel::StringRef) {}
        ));
    }
    return true;
}

void IdeApp::openFilesystem(keel::StringRef reveal_path, keel::StringRef await_root_dir) {
    switch (effectiveFilesystemMode()) {
        case IdeSurfaceMode::SeparateWindow:
            keel::discard(openFilesystemWindow(await_root_dir, reveal_path));
            break;
        case IdeSurfaceMode::ModalDialog:
        default:
            if (!reveal_path.empty()) {
                m_filesystemModal.revealFile(reveal_path, await_root_dir);
            } else {
                m_filesystemModal.open();
            }
            break;
    }
}

void IdeApp::setTerminalAutoExecuteOnPaste(bool enabled, keel::u64 exclude_client_id) {
    m_terminal.setAutoExecuteOnPaste(enabled);
    m_terminalModal.view().console().setAutoExecuteOnPaste(enabled);
    m_companion.broadcastTerminalAutoPaste(enabled, exclude_client_id);
}

void IdeApp::pushTerminalFullSnapshotToClient(keel::u64 client_id, keel::u32 acked_resync_seq) {
    if (client_id != 0u && m_termSyncInitialized) {
        syncCompanionTerminals();
    }
    const guikit::ConsoleBuffer& buf = m_session.consoleBuffer();
    const bool busy = m_session.isBusy();
    const bool paused = m_session.isDebugPaused();
    IdeCompanionTerminalSync sync = buildTerminalSyncSnapshot(
        buf,
        0u,
        /*full_reset=*/true,
        /*include_history=*/true,
        busy,
        paused
    );
    sync.acked_resync_seq = acked_resync_seq;
    m_companion.sendTerminalSync(client_id, sync);
    const keel::usize cnt = buf.LineCount();
    m_termSyncInitialized = true;
    m_termSyncedRevision = buf.Revision();
    m_termSyncedClearEpoch = buf.ClearEpoch();
    m_termSyncedEndOrdinal = buf.BaseOrdinal() + cnt;
    m_termSyncedHistorySize = buf.History().size();
    m_termLastTailOpenStream = (cnt > 0u) && buf.Line(cnt - 1u).openStream;
    m_termSyncedBusy = busy;
    m_termSyncedDebugPaused = paused;
    m_termSyncedZoom = buf.Zoom();
}

void IdeApp::syncCompanionTerminals() {
    if (!m_companion.hasConnectedRole(IdeCompanionRole::Terminal)) {
        m_termSyncInitialized = false;
        return;
    }

    const guikit::ConsoleBuffer& buf = m_session.consoleBuffer();
    const keel::u64 rev = buf.Revision();
    const keel::u64 clear_ep = buf.ClearEpoch();
    const keel::u64 base_ord = buf.BaseOrdinal();
    const keel::usize cnt = buf.LineCount();
    const keel::u64 end_ord = base_ord + cnt;
    const keel::usize hist_cnt = buf.History().size();
    const bool tail_open = (cnt > 0u) && buf.Line(cnt - 1u).openStream;
    const bool busy = m_session.isBusy();
    const bool paused = m_session.isDebugPaused();
    const keel::f32 zm = buf.Zoom();

    const bool need_full_reset =
        !m_termSyncInitialized ||
        clear_ep != m_termSyncedClearEpoch ||
        m_termSyncedEndOrdinal < base_ord ||
        end_ord < m_termSyncedEndOrdinal ||
        (m_termLastTailOpenStream && rev != m_termSyncedRevision);

    const bool zoom_changed = m_termSyncInitialized && (keel::abs(zm - m_termSyncedZoom) > 0.001f);
    if (zoom_changed && !need_full_reset) {
        m_companion.broadcastTerminalZoom(zm);
        m_termSyncedZoom = zm;
    }

    const bool need_hist = (hist_cnt != m_termSyncedHistorySize) || need_full_reset;
    const bool has_new_lines = (end_ord > m_termSyncedEndOrdinal);
    const bool exec_changed = (busy != m_termSyncedBusy) || (paused != m_termSyncedDebugPaused);

    if (!need_full_reset && !has_new_lines && !need_hist && !exec_changed) {
        return;
    }

    const keel::usize start_idx = need_full_reset
        ? 0u
        : keel::as<keel::usize>(m_termSyncedEndOrdinal - base_ord);
    const IdeCompanionTerminalSync sync = buildTerminalSyncSnapshot(
        buf,
        start_idx,
        need_full_reset,
        need_hist,
        busy,
        paused
    );
    m_companion.sendTerminalSync(0u, sync);

    m_termSyncInitialized = true;
    m_termSyncedRevision = rev;
    m_termSyncedClearEpoch = clear_ep;
    m_termSyncedEndOrdinal = end_ord;
    m_termSyncedHistorySize = hist_cnt;
    m_termLastTailOpenStream = tail_open;
    m_termSyncedBusy = busy;
    m_termSyncedDebugPaused = paused;
    m_termSyncedZoom = zm;
}

void IdeApp::spawnTerminalWithEndpoint(
    keel::StringRef terminal_exe,
    keel::StringRef engine_endpoint,
    keel::StringRef initial_dir
) {
    ensureCompanionServerStarted();
    keel::Array<keel::String> owned_args;
    owned_args.push_back(keel::String::from(terminal_exe));
    if (!engine_endpoint.empty()) {
        owned_args.push_back(keel::String::from("--connect"));
        owned_args.push_back(keel::String::from(engine_endpoint));
    }
    if (!m_companion.endpoint().empty()) {
        owned_args.push_back(keel::String::from("--ide-connect"));
        owned_args.push_back(keel::String::from(m_companion.endpoint()));
    }
    if (!initial_dir.empty()) {
        owned_args.push_back(keel::String::from("--dir"));
        owned_args.push_back(keel::String::from(initial_dir));
    }
    owned_args.push_back(keel::String::from("--theme"));
    owned_args.push_back(keel::format("{}", keel::to_underlying(m_themePreset)));
    owned_args.push_back(keel::String::from("--scale"));
    owned_args.push_back(keel::format("{}", m_uiScale));
    owned_args.push_back(keel::String::from("--syntax"));
    owned_args.push_back(keel::format("{}", keel::to_underlying(m_syntaxPreset)));

    keel::Array<keel::StringRef> argv;
    argv.reserve(owned_args.size());
    for (keel::usize i = 0u; i < owned_args.size(); ++i) {
        argv.push_back(owned_args[i].as_ref());
    }

    allowWindowForegroundTransfer();
    keel::ProcessOptions spawn_opts{};
    spawn_opts.no_window = true;
    auto child_res = keel::ChildProcess::spawn(argv.as_ref(), spawn_opts);
    if (child_res.is_ok()) {
        m_companion.notifyExpectingClient();
        m_terminalChildren.push_back(keel::move(child_res.value()));
    } else {
        m_terminalModal.open();
    }
}

bool IdeApp::openTerminalWindow(bool allow_reuse) {
    if (!m_caps.companion_windows) {
        m_terminalModal.open();
        return false;
    }
    ensureCompanionServerStarted();
    reapFinishedCompanions();

    if (allow_reuse) {
        allowWindowForegroundTransfer();
        if (m_companion.focusTerminalWindow()) {
            return true;
        }
        if (!m_terminalChildren.empty()) {
            return true;
        }
    }

    const keel::String terminal_exe = EngineSession::discoverTerminalExecutable();
    if (terminal_exe.empty()) {
        m_terminalModal.open();
        return false;
    }

    const keel::String target_dir = !m_session.cwd().empty()
        ? keel::path_normalize(m_session.cwd())
        : (!m_filesystem.displayedPath().empty()
               ? keel::path_normalize(m_filesystem.displayedPath())
               : keel::String{});
    const keel::StringRef existing_ep = m_session.isConnected()
        ? m_session.clientEndpoint()
        : keel::StringRef{};
    spawnTerminalWithEndpoint(terminal_exe.as_ref(), existing_ep, target_dir.as_ref());

    if (m_session.isConnected() && existing_ep.empty()) {
        keel::discard(m_session.requestClientEndpoint(
            [](keel::u32, bool, keel::StringRef, keel::StringRef) {}
        ));
    }
    return true;
}

void IdeApp::openTerminal() {
    switch (effectiveTerminalMode()) {
        case IdeSurfaceMode::SeparateWindow:
            keel::discard(openTerminalWindow());
            break;
        case IdeSurfaceMode::ModalDialog:
        default:
            m_terminalModal.open();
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
    m_lastKnownFigureCount = figs.size();

    const keel::u64 raise_serial = m_session.figureRaiseSerial();
    if (raise_serial < m_lastHandledRaiseSerial) {
        // Engine restarted or restored an earlier checkpoint.
        m_lastHandledRaiseSerial = 0u;
    }
    if (figs.empty()) {
        m_lastHandledRaiseSerial = raise_serial;
        return;
    }
    if (raise_serial == m_lastHandledRaiseSerial) {
        return;
    }
    m_lastHandledRaiseSerial = raise_serial;

    const bool force_show = m_session.raisedFigureForceShow();

    keel::i32 target_fig_id = m_session.raisedFigureId();
    bool target_visible = false;
    for (keel::usize i = 0u; i < figs.size(); ++i) {
        if (figs[i].node_id == target_fig_id && figs[i].visible) {
            target_visible = true;
            break;
        }
    }
    if (!target_visible) {
        target_fig_id = m_session.currentFigureId();
        for (keel::usize i = 0u; i < figs.size(); ++i) {
            if (figs[i].node_id == target_fig_id && figs[i].visible) {
                target_visible = true;
                break;
            }
        }
    }
    if (!target_visible || target_fig_id <= 0) {
        return;
    }

    switch (effectiveFiguresMode()) {
        case IdeSurfaceMode::SeparateWindow: {
            const bool window_open = m_companion.hasConnectedRole(IdeCompanionRole::Figures) ||
                                     !m_figuresChildren.empty() ||
                                     m_figuresSpawnPending;
            if (m_autoOpenFigures || force_show || window_open) {
                keel::discard(openFiguresWindow(target_fig_id, -1, false, /*allow_reuse=*/true));
            }
            break;
        }
        case IdeSurfaceMode::ModalDialog:
        default:
            if (m_autoOpenFigures || force_show || m_figuresModal.isOpen()) {
                if (!m_figuresModal.isOpen() ||
                    m_figuresModal.view().isOverview() ||
                    m_figuresModal.view().activeFigureId() != target_fig_id) {
                    m_figuresModal.openFigure(target_fig_id);
                }
            }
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
            if (m_layout.HasExpandedPanel() && !m_layout.IsPanelExpanded(active->dock_id.as_ref())) {
                keel::discard(m_layout.RestoreExpanded());
            }
            keel::discard(m_layout.SetActivePanel(active->dock_id.as_ref()));
        }
    }

    // 3. Snapshot current script document IDs
    m_trackedDocIds.clear();
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        m_trackedDocIds.push_back(docs[i]->dock_id.clone());
    }
}

void IdeApp::syncActiveScriptWithFocusAndLayout(guikit::Context& ui) {
    const auto docs = m_editor.documents();
    if (docs.empty()) {
        return;
    }
    const keel::StringRef active_script_dock_id = m_layout.ActivePanelInGroup("scripts");
    if (!active_script_dock_id.empty()) {
        for (keel::usize i = 0u; i < docs.size(); ++i) {
            if (docs[i]->dock_id.as_ref() == active_script_dock_id) {
                if (m_editor.activeIndex() != keel::as<keel::i32>(i)) {
                    m_editor.setActiveIndex(keel::as<keel::i32>(i));
                    ui.RequestRepaint(2);
                }
                break;
            }
        }
    }
}

void IdeApp::openDataFile(keel::StringRef file_path, keel::ArrayRef<InspectStep> path) {
    if (file_path.empty()) {
        return;
    }
    openInspector(InspectRoot::dataFile(keel::path_normalize(file_path).as_ref()), path);
}

bool IdeApp::openFile(keel::StringRef file_path, keel::u32 line, keel::u32 col) {
    if (m_session.isInspectableDataFile(file_path) ||
        InspectorView::isBinaryLocalInspectableFile(file_path)) {
        openDataFile(file_path);
        return true;
    }
    return openScriptLocation(file_path, line, col);
}

bool IdeApp::openScriptLocation(keel::StringRef file, keel::u32 line, keel::u32 col) {
    if (!m_editor.openLocation(file, line, col, &m_session, /*request_focus=*/true)) {
        return false;
    }
    if (m_terminalModal.isOpen()) {
        m_terminalModal.close();
    }
    if (const ScriptDocument* active = m_editor.activeDocument()) {
        if (m_layout.HasExpandedPanel() && !m_layout.IsPanelExpanded(active->dock_id.as_ref())) {
            keel::discard(m_layout.RestoreExpanded());
        }
    }
    syncDocumentTabsToLayout();
    return true;
}

void IdeApp::revealFileInFilesystem(keel::StringRef file_path) {
    if (file_path.empty()) {
        return;
    }
    const bool fs_dock_open =
        m_showFilesystem &&
        m_layout.HasDockedPanel("filesystem") &&
        !m_layout.IsPanelCollapsed("filesystem");
    if (fs_dock_open) {
        keel::discard(m_layout.SetActivePanel("filesystem"));
        m_filesystem.revealFile(file_path);
    } else {
        openFilesystem(file_path);
    }
}

void IdeApp::closeDocumentsByIds(keel::ArrayRef<keel::String> close_ids, keel::StringRef anchor_id) {
    if (close_ids.empty()) {
        return;
    }
    const keel::String prev_active_id = (m_editor.activeDocument() != nullptr)
        ? m_editor.activeDocument()->dock_id.clone()
        : keel::String{};
    bool prev_active_closed = false;
    if (!prev_active_id.empty()) {
        for (keel::usize k = 0u; k < close_ids.size(); ++k) {
            if (prev_active_id == close_ids[k]) {
                prev_active_closed = true;
                break;
            }
        }
    }

    for (keel::usize idx = m_editor.documentCount(); idx > 0u; --idx) {
        const ScriptDocument& cand = *m_editor.documents()[idx - 1u];
        bool should_close = false;
        for (keel::usize k = 0u; k < close_ids.size(); ++k) {
            if (cand.dock_id == close_ids[k]) {
                should_close = true;
                break;
            }
        }
        if (should_close) {
            keel::discard(m_layout.RemovePanel(cand.dock_id.as_ref()));
            m_editor.closeDocument(idx - 1u);
        }
    }

    const auto rem = m_editor.documents();
    bool restored_active = false;
    if (!prev_active_id.empty()) {
        for (keel::usize k = 0u; k < rem.size(); ++k) {
            if (rem[k]->dock_id == prev_active_id) {
                m_editor.setActiveIndex(keel::as<keel::i32>(k));
                keel::discard(m_layout.SetActivePanel(prev_active_id.as_ref()));
                restored_active = true;
                break;
            }
        }
    }
    if (!restored_active && !anchor_id.empty()) {
        for (keel::usize k = 0u; k < rem.size(); ++k) {
            if (rem[k]->dock_id.as_ref() == anchor_id) {
                m_editor.setActiveIndex(keel::as<keel::i32>(k));
                keel::discard(m_layout.SetActivePanel(anchor_id));
                restored_active = true;
                break;
            }
        }
    }
    if (!restored_active && !rem.empty()) {
        const keel::StringRef layout_active = m_layout.ActivePanelInGroup("scripts");
        if (!layout_active.empty()) {
            for (keel::usize k = 0u; k < rem.size(); ++k) {
                if (rem[k]->dock_id.as_ref() == layout_active) {
                    m_editor.setActiveIndex(keel::as<keel::i32>(k));
                    keel::discard(m_layout.SetActivePanel(layout_active));
                    restored_active = true;
                    break;
                }
            }
        }
    }
    if (!restored_active && !rem.empty()) {
        const keel::usize fallback_idx = keel::as<keel::usize>(
            keel::clamp(m_editor.activeIndex(), 0, keel::as<keel::i32>(rem.size()) - 1)
        );
        m_editor.setActiveIndex(keel::as<keel::i32>(fallback_idx));
        keel::discard(m_layout.SetActivePanel(rem[fallback_idx]->dock_id.as_ref()));
    }
    if (ScriptDocument* new_act = m_editor.activeDocument()) {
        if (prev_active_closed || new_act->dock_id != prev_active_id) {
            m_editor.requestDocumentFocus(*new_act);
        }
    }
}

void IdeApp::requestCloseDocuments(keel::Array<keel::String>&& candidate_ids, keel::StringRef anchor_id) {
    if (candidate_ids.empty()) {
        return;
    }
    const auto docs = m_editor.documents();
    keel::i32 first_dirty_idx = -1;
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        if (!docs[i]->isDirty()) {
            continue;
        }
        for (keel::usize k = 0u; k < candidate_ids.size(); ++k) {
            if (docs[i]->dock_id == candidate_ids[k]) {
                first_dirty_idx = keel::as<keel::i32>(i);
                break;
            }
        }
        if (first_dirty_idx >= 0) {
            break;
        }
    }

    if (first_dirty_idx < 0) {
        closeDocumentsByIds(candidate_ids.as_ref(), anchor_id);
        return;
    }

    // Focus the first dirty tab behind the confirmation dialog so the user sees what is unsaved
    m_editor.setActiveIndex(first_dirty_idx);
    keel::discard(m_layout.SetActivePanel(docs[keel::as<keel::usize>(first_dirty_idx)]->dock_id.as_ref()));
    m_closeConfirmCandidateIds = keel::move(candidate_ids);
    m_closeConfirmAnchorId = keel::String::from(anchor_id);
    m_closeConfirmOpen = true;
}

void IdeApp::renderCloseConfirmModal(guikit::Context& ui, guikit::MainWindow* window) {
    if (!m_closeConfirmOpen) {
        return;
    }

    const auto docs = m_editor.documents();
    keel::Array<keel::usize> dirty_indices;
    bool can_save_all = true;
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        if (!docs[i]->isDirty()) {
            continue;
        }
        for (keel::usize k = 0u; k < m_closeConfirmCandidateIds.size(); ++k) {
            if (docs[i]->dock_id == m_closeConfirmCandidateIds[k]) {
                dirty_indices.push_back(i);
                if (docs[i]->file_path.empty() && window == nullptr) {
                    can_save_all = false;
                }
                break;
            }
        }
    }

    if (dirty_indices.empty()) {
        m_closeConfirmOpen = false;
        m_pendingConfirmedClose = true;
        ui.RequestRepaint(2);
        return;
    }

    bool trigger_save = false;
    bool trigger_discard = false;
    bool trigger_cancel = false;

    if (auto modal = guikit::Modal(ui, m_closeConfirmOpen)) {
        if (can_save_all &&
            !ui.WantsTextInput() &&
            (ui.IsKeyPressed(guikit::Key::Enter) || ui.IsKeyPressed(guikit::Key::NumpadEnter))) {
            trigger_save = true;
        }

        if (auto card = guikit::Card(ui, {
            .gap = 0.0f,
            .padding = guikit::Padding::All(0.0f),
            .width = 420.0f,
            .surface = guikit::SurfaceRole::Window,
            .clipChildren = true
        })) {
            if (auto hb = guikit::HeaderBar(ui, {
                .title = "Unsaved Changes",
                .showWindowTitle = false,
                .showWindowControls = false,
                .bindToWindow = false,
                .allowDrag = false,
                .allowDoubleClickMaximize = false,
                .size = guikit::UiSize::Sm
            })) {
                hb.Spacer();
                if (hb.CaptionButton({.kind = guikit::WindowControlKind::Close, .tooltip = "Close (Esc)"})) {
                    trigger_cancel = true;
                }
            }
            if (auto body = guikit::Column(ui, {.gap = 12.0f, .padding = guikit::Padding::All(16.0f), .width = guikit::SizeMode::Stretch})) {
            const keel::usize dirty_count = dirty_indices.size();
            const keel::StringRef heading_lbl = (dirty_count == 1u)
                ? ui.Format("Save changes to '{}'?", docs[dirty_indices[0u]]->title)
                : ui.Format("Save changes to {} modified scripts?", dirty_count);
            guikit::Heading(ui, {.label = heading_lbl});

            guikit::Text(ui, "Your changes will be lost if you don't save them.", {
                .role = guikit::TextRole::BodySmall,
                .variant = guikit::UiVariant::Secondary
            });

            if (dirty_count > 1u) {
                keel::String names_list;
                const keel::usize show_n = keel::min<keel::usize>(dirty_count, 5u);
                for (keel::usize k = 0u; k < show_n; ++k) {
                    if (k > 0u) names_list.append(", ");
                    names_list.append(docs[dirty_indices[k]]->title.as_ref());
                }
                if (dirty_count > show_n) {
                    keel::format_into(names_list, " (+{} more)", dirty_count - show_n);
                }
                guikit::Text(ui, names_list.as_ref(), {
                    .role = guikit::TextRole::BodySmall,
                    .variant = guikit::UiVariant::Muted
                });
            }

            if (auto row = guikit::Row(ui, {
                .gap = 8.0f,
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch
            })) {
                if (guikit::Button(ui, "Don't Save", {
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline,
                    .variant = guikit::UiVariant::Danger
                })) {
                    trigger_discard = true;
                }
                guikit::Spacer(ui);
                if (guikit::Button(ui, "Cancel", {
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    trigger_cancel = true;
                }
                if (guikit::Button(ui, (dirty_count > 1u) ? "Save All" : "Save", {
                    .disabled = !can_save_all,
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Primary
                })) {
                    trigger_save = true;
                }
            }
            }
        }
    }

    if (trigger_save) {
        bool all_saved = true;
        for (keel::usize k = 0u; k < dirty_indices.size(); ++k) {
            const bool ok = m_editor.saveDocument(dirty_indices[k], window, [this]() {
                m_filesystem.refresh();
                m_filesystemModal.refresh();
            });
            if (!ok) {
                all_saved = false;
                break;
            }
        }
        m_closeConfirmOpen = false;
        if (all_saved) {
            m_pendingConfirmedClose = true;
        } else {
            m_closeConfirmCandidateIds.clear();
            m_closeConfirmAnchorId.clear();
            if (!m_editor.lastError().empty()) {
                keel::discard(guikit::ShowToast(ui, {
                    .title = "Save Failed",
                    .message = m_editor.lastError(),
                    .variant = guikit::UiVariant::Danger,
                    .duration = 4.0f
                }));
            }
        }
        ui.RequestRepaint(2);
    } else if (trigger_discard) {
        m_closeConfirmOpen = false;
        m_pendingConfirmedClose = true;
        ui.RequestRepaint(2);
    } else if (trigger_cancel || !m_closeConfirmOpen) {
        m_closeConfirmOpen = false;
        m_closeConfirmCandidateIds.clear();
        m_closeConfirmAnchorId.clear();
        ui.RequestRepaint(2);
    }
}

void IdeApp::setVirtualFsRootBoundary(keel::StringRef root_boundary) {
    if (root_boundary.empty()) {
        m_explicitVfsRootBoundary.clear();
        m_hasExplicitVfsRootBoundary = false;
    } else {
        m_explicitVfsRootBoundary = guikit::NormalizePathOrExpandTilde(root_boundary);
        m_hasExplicitVfsRootBoundary = !m_explicitVfsRootBoundary.empty();
    }
}

keel::String IdeApp::effectiveVirtualFsRootBoundary() const {
    if (m_hasExplicitVfsRootBoundary) {
        return m_explicitVfsRootBoundary.clone();
    }
    if (m_caps.host_folder_navigation) {
        return {};
    }
    if (auto hd = keel::fs_home_dir(); hd.is_ok() && !hd.value().empty()) {
        keel::String norm = keel::path_normalize(hd.value().as_ref());
        if (!norm.empty() && norm.as_ref() != "/") {
            return norm;
        }
    }
    return {};
}

void IdeApp::importFilesIntoDirectory(guikit::Context& ui, keel::StringRef target_dir) {
    const keel::String boundary = effectiveVirtualFsRootBoundary();
    auto resolveDefaultProjectsDir = [&]() -> keel::String {
        const keel::String base = !boundary.empty()
            ? boundary.clone()
            : (keel::fs_home_dir().is_ok() ? keel::path_normalize(keel::fs_home_dir().value().as_ref()) : keel::String{});
        if (!base.empty()) {
            keel::String proj = keel::path_normalize(keel::path_join(base.as_ref(), "projects").as_ref());
            if (keel::fs_is_dir(proj.as_ref())) {
                return proj;
            }
            if (keel::fs_is_dir(base.as_ref())) {
                return base.clone();
            }
        }
        if (keel::fs_is_dir("/examples") && guikit::IsPathWithinBoundary("/examples", boundary.as_ref())) {
            return keel::String::from("/examples");
        }
        return !boundary.empty() ? boundary.clone() : keel::String::from("/");
    };

    keel::String dest;
    if (!target_dir.empty()) {
        dest = guikit::ClampPathToBoundary(target_dir, boundary.as_ref());
    } else if (!m_session.cwd().empty()) {
        dest = guikit::ClampPathToBoundary(m_session.cwd(), boundary.as_ref());
    } else {
        dest = resolveDefaultProjectsDir();
    }

    const keel::String all_data_pat = m_session.buildDataFormatsWildcardPattern();
    const keel::String data_and_csv_pat = all_data_pat.empty()
        ? keel::String::from("*.csv")
        : keel::format("{};*.csv", all_data_pat);
    const keel::String numkit_all_pat = keel::format(
        "*.m;*.nk;*.nkpkg;{};*.txt;*.json",
        data_and_csv_pat
    );

    const guikit::FileDialogFilter filters[6] = {
        {.name = "NumKit Files", .pattern = numkit_all_pat.as_ref()},
        {.name = "Scripts", .pattern = "*.m;*.nk"},
        {.name = "Packages (.nkpkg)", .pattern = "*.nkpkg"},
        {.name = "Data & Audio Files", .pattern = data_and_csv_pat.as_ref()},
        {.name = "Text Files", .pattern = "*.txt;*.md;*.json"},
        {.name = "All Files", .pattern = "*.*"}
    };

    keel::Arc<bool> alive = m_alive;
    IdeApp* self = this;
    guikit::Context* ui_ptr = &ui;

    guikit::ImportVirtualFilesAsync(
        ui,
        dest.as_ref(),
        keel::ArrayRef<guikit::FileDialogFilter>(filters, 6u),
        true,
        [alive, self, ui_ptr](guikit::FileDialogResult res) {
            if (!*alive || !res.accepted || res.paths.empty()) {
                return;
            }
            bool any_nkpkg = false;
            for (keel::usize i = 0u; i < res.paths.size(); ++i) {
                if (keel::ascii_equals_ignore_case(keel::path_extension(res.paths[i].as_ref()), ".nkpkg")) {
                    any_nkpkg = true;
                }
            }
            self->m_session.notifyLocalVfsMutated(any_nkpkg);
            guikit::SyncVirtualFilesystem(*ui_ptr);
            self->m_filesystem.refresh();
            self->m_filesystemModal.refresh();
            if (keel::ascii_equals_ignore_case(keel::path_extension(res.paths[0u].as_ref()), ".nkpkg")) {
                self->m_packageManagerModal.open(self->m_session);
                self->m_packageManagerModal.installArchiveFromPath(
                    *ui_ptr, self->m_session, res.paths[0u].as_ref(), /*sync_packages_vfs=*/true
                );
            } else {
                self->m_filesystem.revealFile(res.paths[0u].as_ref());
                keel::discard(self->openFile(res.paths[0u].as_ref()));
                self->syncDocumentTabsToLayout();
            }
            ui_ptr->RequestRepaint(2);
        }
    );
}

void IdeApp::handleDroppedHostFiles(guikit::Context& ui) {
    if (!ui.HasDroppedFiles()) {
        return;
    }
    const keel::ArrayRef<keel::String> dropped_view = ui.GetDroppedFiles();
    keel::Array<keel::String> dropped;
    dropped.reserve(dropped_view.size());
    for (keel::usize i = 0u; i < dropped_view.size(); ++i) {
        dropped.push_back(dropped_view[i].clone());
    }
    ui.ConsumeDroppedFiles();
    if (dropped.empty()) {
        return;
    }

    if (m_caps.virtual_file_transfer) {
        const keel::String boundary = effectiveVirtualFsRootBoundary();
        const keel::String home_base = !boundary.empty()
            ? boundary.clone()
            : (keel::fs_home_dir().is_ok()
                ? keel::path_normalize(keel::fs_home_dir().value().as_ref())
                : keel::String::from("/home/user"));
        const keel::String proj_fallback = keel::path_normalize(keel::path_join(home_base.as_ref(), "projects").as_ref());
        const keel::String dest_dir = !m_session.cwd().empty()
            ? guikit::ClampPathToBoundary(m_session.cwd(), boundary.as_ref())
            : (keel::fs_is_dir(proj_fallback.as_ref())
                ? proj_fallback.clone()
                : (keel::fs_is_dir(home_base.as_ref()) ? home_base.clone() : keel::String::from("/")));
        const keel::String staging_dir = keel::path_normalize(
            keel::path_join(home_base.as_ref(), ".numkit", ".staging").as_ref()
        );
        keel::discard(keel::fs_create_dirs(dest_dir.as_ref()));
        keel::String first_imported{};
        keel::String first_nkpkg{};
        for (keel::usize i = 0u; i < dropped.size(); ++i) {
            const keel::StringRef src = dropped[i].as_ref();
            const keel::StringRef base = keel::path_basename(src);
            if (base.empty() || base == "." || base == "..") {
                continue;
            }
            const bool is_nkpkg = keel::ascii_equals_ignore_case(keel::path_extension(base), ".nkpkg");
            const keel::String target_folder = is_nkpkg ? staging_dir.clone() : dest_dir.clone();
            keel::discard(keel::fs_create_dirs(target_folder.as_ref()));
            const keel::String dst = keel::path_normalize(keel::path_join(target_folder.as_ref(), base).as_ref());
            if (keel::fs_copy_file(src, dst.as_ref()).is_ok()) {
                if (is_nkpkg && first_nkpkg.empty()) {
                    first_nkpkg = dst.clone();
                } else if (!is_nkpkg && first_imported.empty()) {
                    first_imported = dst.clone();
                }
            }
            if (src.starts_with("/tmp/.guikit_drop/")) {
                keel::discard(keel::fs_remove(src));
            }
        }
        if (!first_nkpkg.empty()) {
            m_session.notifyLocalVfsMutated(/*include_packages=*/true);
            guikit::SyncVirtualFilesystem(ui);
            m_packageManagerModal.open(m_session);
            m_packageManagerModal.installArchiveFromPath(ui, m_session, first_nkpkg.as_ref(), /*sync_packages_vfs=*/true);
            ui.RequestRepaint(2);
        }
        if (!first_imported.empty()) {
            m_session.notifyLocalVfsMutated();
            guikit::SyncVirtualFilesystem(ui);
            m_filesystem.refresh();
            m_filesystemModal.refresh();
            m_filesystem.revealFile(first_imported.as_ref());
            keel::discard(openFile(first_imported.as_ref()));
            syncDocumentTabsToLayout();
            ui.RequestRepaint(2);
        }
        return;
    }

    if (dropped.size() == 1u && keel::fs_is_dir(dropped[0u].as_ref())) {
        if (m_session.isConnected()) {
            keel::discard(m_session.setCwd(dropped[0u].as_ref()));
        } else {
            m_session.setInitialCwd(dropped[0u].as_ref());
        }
        syncObservedCwdChanges();
        ui.RequestRepaint(2);
        return;
    }

    for (keel::usize i = 0u; i < dropped.size(); ++i) {
        if (keel::fs_is_file(dropped[i].as_ref())) {
            if (keel::ascii_equals_ignore_case(keel::path_extension(dropped[i].as_ref()), ".nkpkg")) {
                m_packageManagerModal.open(m_session);
                m_packageManagerModal.installArchiveFromPath(ui, m_session, dropped[i].as_ref(), false);
            } else {
                keel::discard(openFile(dropped[i].as_ref()));
            }
        }
    }
    syncDocumentTabsToLayout();
    ui.RequestRepaint(2);
}

void IdeApp::applyPendingTabAction() {
    if (m_pendingConfirmedClose) {
        m_pendingConfirmedClose = false;
        closeDocumentsByIds(m_closeConfirmCandidateIds.as_ref(), m_closeConfirmAnchorId.as_ref());
        m_closeConfirmCandidateIds.clear();
        m_closeConfirmAnchorId.clear();
    }

    if (m_pendingTabAction == PendingTabAction::None) {
        return;
    }
    const PendingTabAction action = m_pendingTabAction;
    const keel::String target_dock_id = keel::move(m_pendingTabActionDockId);
    const keel::String target_file_path = keel::move(m_pendingTabActionFilePath);
    m_pendingTabAction = PendingTabAction::None;
    m_pendingTabActionDockId.clear();
    m_pendingTabActionFilePath.clear();

    auto collectIdsWhere = [&](auto&& predicate) {
        keel::Array<keel::String> ids;
        const auto docs = m_editor.documents();
        for (keel::usize i = 0u; i < docs.size(); ++i) {
            if (predicate(*docs[i])) {
                ids.push_back(docs[i]->dock_id.clone());
            }
        }
        return ids;
    };

    switch (action) {
        case PendingTabAction::CloseSingle: {
            auto ids = collectIdsWhere([&](const ScriptDocument& d) {
                return d.dock_id == target_dock_id;
            });
            requestCloseDocuments(keel::move(ids), target_dock_id.as_ref());
            break;
        }
        case PendingTabAction::CloseOthers: {
            auto ids = collectIdsWhere([&](const ScriptDocument& d) {
                return d.dock_id != target_dock_id;
            });
            requestCloseDocuments(keel::move(ids), target_dock_id.as_ref());
            break;
        }
        case PendingTabAction::CloseToRight: {
            keel::Array<keel::String> to_right_ids;
            const keel::u32 node_idx = m_layout.FindPanelNode(target_dock_id.as_ref());
            if (node_idx != guikit::kDockInvalidNode && node_idx < m_layout.Nodes().size()) {
                const auto& pids = m_layout.Nodes()[node_idx].panelIds;
                bool passed_target = false;
                for (keel::usize k = 0u; k < pids.size(); ++k) {
                    if (passed_target) {
                        to_right_ids.push_back(keel::String::from(pids[k].as_ref()));
                    } else if (pids[k].as_ref() == target_dock_id.as_ref()) {
                        passed_target = true;
                    }
                }
            }
            auto ids = collectIdsWhere([&](const ScriptDocument& d) {
                for (keel::usize k = 0u; k < to_right_ids.size(); ++k) {
                    if (d.dock_id == to_right_ids[k]) {
                        return true;
                    }
                }
                return false;
            });
            requestCloseDocuments(keel::move(ids), target_dock_id.as_ref());
            break;
        }
        case PendingTabAction::CloseSaved: {
            const auto ids = collectIdsWhere([](const ScriptDocument& d) {
                return !d.isDirty();
            });
            closeDocumentsByIds(ids.as_ref(), target_dock_id.as_ref());
            break;
        }
        case PendingTabAction::CloseAll: {
            auto ids = collectIdsWhere([](const ScriptDocument&) {
                return true;
            });
            requestCloseDocuments(keel::move(ids), target_dock_id.as_ref());
            break;
        }
        case PendingTabAction::RevealInFilesystem:
            revealFileInFilesystem(target_file_path.as_ref());
            break;
        case PendingTabAction::SetFolderAsCwd: {
            const keel::String dir = EngineSession::resolveScriptRunDirectory(target_file_path.as_ref());
            if (!dir.empty()) {
                if (m_session.isConnected()) {
                    keel::discard(m_session.setCwd(dir.as_ref()));
                } else {
                    m_session.setInitialCwd(dir.as_ref());
                }
                syncObservedCwdChanges();
                m_filesystem.refresh();
                m_filesystemModal.refresh();
                m_filesystem.revealFile(target_file_path.as_ref(), dir.as_ref());
                m_filesystemModal.tree().revealFile(target_file_path.as_ref(), dir.as_ref());
            }
            break;
        }
        case PendingTabAction::None:
        default:
            break;
    }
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
    keel::discard(backend_summary);
    m_activeWindow = window;
    m_caps = IdeHostCapabilities::detect(ui, window);
    if (m_embeddedInHostShell) {
        m_caps.companion_windows = false;
        m_caps.window_close = false;
        m_caps.native_file_dialogs = false;
        m_caps.file_manager_reveal = false;
    }
    if (!m_caps.companion_windows && m_companion.isRunning()) {
        m_companion.stop();
    }
    if (m_filesystem.showHiddenFiles() != m_lastSyncedShowHiddenFiles) {
        m_lastSyncedShowHiddenFiles = m_filesystem.showHiddenFiles();
        m_filesystemModal.tree().setShowHiddenFiles(m_lastSyncedShowHiddenFiles);
    } else if (m_filesystemModal.tree().showHiddenFiles() != m_lastSyncedShowHiddenFiles) {
        m_lastSyncedShowHiddenFiles = m_filesystemModal.tree().showHiddenFiles();
        m_filesystem.setShowHiddenFiles(m_lastSyncedShowHiddenFiles);
    }
    const keel::String vfs_root_boundary = effectiveVirtualFsRootBoundary();
    m_toolbar.workingDirBar().setRootBoundary(vfs_root_boundary.as_ref());
    m_toolbar.workingDirBar().setShowHiddenFiles(m_lastSyncedShowHiddenFiles);
    m_filesystem.tree().setRootBoundary(vfs_root_boundary.as_ref());
    m_filesystemModal.tree().setRootBoundary(vfs_root_boundary.as_ref());
    ui.SetVirtualFsRootBoundary(vfs_root_boundary.as_ref());
    ui.SetVirtualFsShowHiddenFiles(m_lastSyncedShowHiddenFiles);
    if (window != nullptr) {
        window->SetVirtualFsRootBoundary(vfs_root_boundary.as_ref());
    }
    if (!vfs_root_boundary.empty() && !m_session.cwd().empty()) {
        if (guikit::IsPathWithinBoundary(m_session.cwd(), vfs_root_boundary.as_ref())) {
            m_hasCompletedInitialVfsClamp = true;
            m_lastClampedBoundary.clear();
        } else {
            const keel::String proj_dir = keel::path_normalize(
                keel::path_join(vfs_root_boundary.as_ref(), "projects").as_ref()
            );
            const keel::String clamped_cwd = (!m_hasCompletedInitialVfsClamp && keel::fs_is_dir(proj_dir.as_ref()))
                ? proj_dir.clone()
                : vfs_root_boundary.clone();
            m_hasCompletedInitialVfsClamp = true;
            if (m_session.isConnected()) {
                const keel::u64 cur_rev = m_session.cwdRevision();
                if (m_lastClampedCwdRev != cur_rev || m_lastClampedBoundary != vfs_root_boundary) {
                    m_lastClampedCwdRev = cur_rev;
                    m_lastClampedBoundary = vfs_root_boundary.clone();
                    keel::discard(m_session.setCwd(clamped_cwd.as_ref()));
                }
            } else if (keel::fs_is_dir(clamped_cwd.as_ref())) {
                m_session.setInitialCwd(clamped_cwd.as_ref());
            }
        }
    } else {
        m_lastClampedBoundary.clear();
    }
    const bool supports_separate_windows = m_caps.companion_windows;
    applyPendingTheme(ui, window);
    if (window != nullptr) {
        {
            keel::LockGuard<keel::Mutex> lock(m_wakeMutex);
            if (!m_savedWake) {
                m_savedWake = [window]() {
                    window->WakeUp();
                };
            }
        }
        const keel::i32 rw = window->GetRestoredLogicalWidth();
        const keel::i32 rh = window->GetRestoredLogicalHeight();
        if (rw >= 320) m_lastWindowWidth = rw;
        if (rh >= 240) m_lastWindowHeight = rh;
        m_lastWindowMaximized = window->IsMaximized();
    }
    syncWorkspaceStatsScope();
    m_session.poll();
    m_session.servicePendingHostFileDialogs(ui);
    {
        keel::String editor_req_path;
        bool opened_any = false;
        while (m_session.consumePendingEditorOpenFile(editor_req_path)) {
            if (openFile(editor_req_path.as_ref())) {
                opened_any = true;
            }
        }
        if (opened_any) {
            syncDocumentTabsToLayout();
            ui.RequestRepaint(2);
        }
    }
    if (m_session.pushedFigureViewRevision() != m_lastObservedFigPushRev ||
        m_session.figureSceneGeneration() != m_lastObservedFigSceneGen) {
        m_lastObservedFigPushRev = m_session.pushedFigureViewRevision();
        m_lastObservedFigSceneGen = m_session.figureSceneGeneration();
        ui.RequestRepaint(1);
    }
    if (m_session.nkUiTreeRevision() != m_lastNkUiRev) {
        m_lastNkUiRev = m_session.nkUiTreeRevision();
        if (m_session.isNkUiActive()) {
            if (!m_showNkUiPreview) {
                m_showNkUiPreview = true;
                if (!m_layout.HasPanel("nk_app")) {
                    keel::discard(m_layout.DockPanelToRoot("nk_app", guikit::DockSide::Right, 0.36f));
                }
            }
            keel::discard(m_layout.SetActivePanel("nk_app"));
        } else {
            m_showNkUiPreview = false;
        }
        ui.RequestRepaint(2);
    }
    m_editor.syncBreakpointsIfNeeded(m_session);
    if (m_session.telemetryRevision() != m_lastObservedTelemetryRev) {
        m_lastObservedTelemetryRev = m_session.telemetryRevision();
        ui.RequestRepaint(1);
    }
    if (m_session.vfsRevision() != m_lastObservedVfsRev) {
        m_lastObservedVfsRev = m_session.vfsRevision();
        m_filesystem.refresh();
        m_filesystemModal.refresh();
        guikit::SyncVirtualFilesystem(ui);
        ui.RequestRepaint(2);
    }
    handleDroppedHostFiles(ui);
    syncObservedCwdChanges();
    if (m_session.isConnected() && m_pendingOfflineInspectRoot.has_value()) {
        const InspectRoot pending_root = m_pendingOfflineInspectRoot->clone();
        keel::Array<InspectStep> pending_path = keel::move(m_pendingOfflineInspectPath);
        m_pendingOfflineInspectRoot.reset();
        m_pendingOfflineInspectPath.clear();
        openInspector(pending_root, pending_path.as_ref());
        ui.RequestRepaint(2);
    }
    {
        const keel::StringRef watch_dir = !m_session.cwd().empty()
            ? m_session.cwd()
            : m_filesystem.displayedPath();
        m_fsWatcher.set_watched_dir(watch_dir);
        if (m_fsWatcher.consume_dirty()) {
            m_session.notifyDataFilesChanged();
            m_filesystem.refresh();
            m_filesystemModal.refresh();
            ui.RequestRepaint(2);
        }
    }
    if (const keel::String info_toast = m_editor.consumePendingInfoToast(); !info_toast.empty()) {
        keel::discard(guikit::ShowToast(ui, {
            .message = ui.AllocString(info_toast.as_ref()),
            .variant = guikit::UiVariant::Info,
            .duration = 2.4f,
            .showProgress = false,
            .closable = false
        }));
    }
    if (m_caps.companion_windows) {
        pollCompanionServer(ui, window);
        syncCompanionTerminals();
        reapFinishedCompanions();
    }
    autoOpenPausedDebugFile();
    autoOpenNewFigures();
    applyPendingTabAction();
    syncDocumentTabsToLayout();
    syncActiveScriptWithFocusAndLayout(ui);
    if (!m_closeConfirmOpen &&
        !m_inspectorModal.isOpen() &&
        !m_figuresModal.isOpen() &&
        !m_filesystemModal.isOpen() &&
        !m_terminalModal.isOpen() &&
        !m_examplesGalleryModal.isOpen() &&
        !m_packageManagerModal.isOpen() &&
        !m_folderPicker.IsOpen() &&
        (!m_layout.HasExpandedPanel() || m_editor.isAnyDocumentExpanded(m_layout)) &&
        !ui.GetOpenPopupId().IsValid()) {
        const bool ed_focused = m_editor.hasEditorFocus(ui);
        const bool ed_hovered = m_editor.isEditorHovered(ui);
        if (ui.ConsumeShortcut(guikit::KeyChord::Primary(guikit::Key::W)) ||
            ui.ConsumeShortcut(guikit::KeyChord(guikit::Key::F4, true))) {
            if (const ScriptDocument* act_d = m_editor.activeDocument()) {
                if (m_layout.IsPanelExpanded(act_d->dock_id.as_ref())) {
                    keel::discard(m_layout.RestoreExpanded());
                }
                m_pendingTabAction = PendingTabAction::CloseSingle;
                m_pendingTabActionDockId = act_d->dock_id.clone();
                applyPendingTabAction();
            }
        } else if (m_editor.canNavigateBack() &&
                   ((ed_focused && ui.ConsumeAction(guikit::KeyAction::NavigateBack)) ||
                    (ed_hovered && ui.IsMouseClicked(guikit::MouseButton::Back)))) {
            if (ed_hovered && ui.IsMouseClicked(guikit::MouseButton::Back)) {
                ui.ConsumeMouseClick();
            }
            keel::discard(m_editor.navigateBack(&m_session));
        } else if (m_editor.canNavigateForward() &&
                   ((ed_focused && ui.ConsumeAction(guikit::KeyAction::NavigateForward)) ||
                    (ed_hovered && ui.IsMouseClicked(guikit::MouseButton::Forward)))) {
            if (ed_hovered && ui.IsMouseClicked(guikit::MouseButton::Forward)) {
                ui.ConsumeMouseClick();
            }
            keel::discard(m_editor.navigateForward(&m_session));
        }
    }
    syncDocumentTabsToLayout();

    if (auto root = guikit::Column(ui, {
        .gap = 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        const ScriptDocument* active_doc = m_editor.activeDocument();

        // ── 1. Window Title Bar (CSD) ───────────────────────────────────────
        if (!m_embeddedInHostShell) {
            m_titleBar.render(ui, window, TitleBarParams{
                .window_title = "NumKit IDE",
                .active_document_title = (active_doc != nullptr) ? active_doc->title.as_ref() : keel::StringRef{},
                .active_document_dirty = (active_doc != nullptr) && active_doc->isDirty()
            });
        }

        // ── 2. Unified Top IDE Toolbar ──────────────────────────────────────
        const bool has_active_doc = (active_doc != nullptr);
        const bool can_save_doc = has_active_doc && (active_doc->isDirty() || active_doc->file_path.empty());
        const bool prev_auto_paste = m_terminal.autoExecuteOnPaste();
        m_toolbar.render(
            ui,
            m_session,
            window,
            has_active_doc,
            can_save_doc,
            IdeEngineToggles{
                .stop_on_error = &m_editor.stopOnErrorRef(),
                .auto_open_paused_file = &m_autoOpenPausedFile,
                .change_folder_on_run = &m_editor.changeFolderOnRunRef(),
                .terminal_auto_execute_paste = &m_terminal.autoExecuteOnPasteRef()
            },
            IdeViewToggles{
                .show_filesystem = &m_showFilesystem,
                .show_workspace = &m_showWorkspace,
                .show_figures = &m_showFigures,
                .show_terminal = &m_showTerminal,
                .auto_open_figures = &m_autoOpenFigures,
                .workspace_mode = &m_workspaceMode,
                .figures_mode = &m_figuresMode,
                .filesystem_mode = &m_filesystemMode,
                .terminal_mode = &m_terminalMode,
                .theme_preset = m_themePreset,
                .syntax_preset = m_syntaxPreset,
                .editor_scrollbar_mode = m_editor.scrollbarMode(),
                .ui_scale = m_uiScale,
                .left_sidebar_open = isLeftSidebarOpen(),
                .bottom_panel_open = isBottomPanelOpen(),
                .right_sidebar_open = isRightSidebarOpen()
            },
            IdeToolbarCallbacks{
                .on_new_script = [this]() {
                    m_editor.newUntitled();
                    syncDocumentTabsToLayout();
                },
                .on_open_examples_gallery = [this]() {
                    m_examplesGalleryModal.open(m_session);
                },
                .on_open_package_manager = [this]() {
                    m_packageManagerModal.open(m_session);
                },
                .on_open_script = [this, &ui](keel::StringRef path) {
                    if (openFile(path)) {
                        ui.RequestRepaint(2);
                    } else {
                        const keel::String err_msg = !m_editor.lastError().empty()
                            ? keel::String::from(m_editor.lastError())
                            : keel::format("Failed to open '{}'", path);
                        keel::discard(guikit::ShowToast(ui, {
                            .title = "Cannot Open File",
                            .message = ui.AllocString(err_msg.as_ref()),
                            .variant = guikit::UiVariant::Danger,
                            .duration = 4.0f
                        }));
                        ui.RequestRepaint(2);
                    }
                },
                .on_import_files = [this, &ui]() {
                    importFilesIntoDirectory(ui);
                },
                .on_download_active_script = [this, &ui]() {
                    const ScriptDocument* doc = m_editor.activeDocument();
                    if (doc == nullptr) {
                        return;
                    }
                    if (!doc->file_path.empty() && !doc->isDirty()) {
                        keel::discard(guikit::DownloadVirtualFileToHost(ui, doc->file_path.as_ref()));
                        return;
                    }
                    const keel::String base = doc->title.empty() ? keel::String::from("script.m") : doc->title.clone();
                    const keel::String tmp_path = keel::path_normalize(keel::path_join("/tmp", base.as_ref()).as_ref());
                    const keel::String content = doc->text_doc.ToString();
                    if (keel::fs_write_text(tmp_path.as_ref(), content.as_ref()).is_ok()) {
                        keel::discard(guikit::DownloadVirtualFileToHost(ui, tmp_path.as_ref(), base.as_ref()));
                    }
                },
                .on_save_script = [this, &ui]() {
                    m_editor.saveActiveDocumentAsync(ui, m_session.cwd(), [this, &ui]() {
                        const ScriptDocument* saved_doc = m_editor.activeDocument();
                        m_session.notifyLocalVfsMutated(
                            false,
                            saved_doc != nullptr ? saved_doc->file_path.as_ref() : keel::StringRef{}
                        );
                        guikit::SyncVirtualFilesystem(ui);
                        m_filesystem.refresh();
                        m_filesystemModal.refresh();
                        m_companion.broadcastFsMutated(m_session.cwd());
                    });
                },
                .on_save_script_as = [this, &ui]() {
                    m_editor.saveActiveDocumentAsAsync(ui, m_session.cwd(), [this, &ui]() {
                        const ScriptDocument* saved_doc = m_editor.activeDocument();
                        m_session.notifyLocalVfsMutated(
                            false,
                            saved_doc != nullptr ? saved_doc->file_path.as_ref() : keel::StringRef{}
                        );
                        guikit::SyncVirtualFilesystem(ui);
                        m_filesystem.refresh();
                        m_filesystemModal.refresh();
                        m_companion.broadcastFsMutated(m_session.cwd());
                    });
                },
                .on_close_script = [this, &ui]() {
                    if (const ScriptDocument* act_d = m_editor.activeDocument()) {
                        m_pendingTabAction = PendingTabAction::CloseSingle;
                        m_pendingTabActionDockId = act_d->dock_id.clone();
                        ui.RequestRepaint(2);
                    }
                },
                .on_close_all_scripts = [this, &ui]() {
                    m_pendingTabAction = PendingTabAction::CloseAll;
                    m_pendingTabActionDockId.clear();
                    ui.RequestRepaint(2);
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
                    const keel::String bound = effectiveVirtualFsRootBoundary();
                    m_folderPicker.Open(cur_dir, {
                        .title = "Choose Working Directory",
                        .rootBoundary = bound.as_ref(),
                        .showHiddenFiles = m_filesystem.showHiddenFiles()
                    });
                },
                .on_cwd_changed = [this](keel::StringRef) {
                    syncObservedCwdChanges();
                    m_filesystem.refresh();
                    m_filesystemModal.refresh();
                },
                .on_open_workspace = [this]() {
                    openWorkspace();
                },
                .on_open_figures = [this]() {
                    openFigures(m_session.currentFigureId());
                },
                .on_open_filesystem = [this]() {
                    openFilesystem();
                },
                .on_open_terminal = [this]() {
                    openTerminal();
                },
                .on_select_auto_open_figures = [this](bool enabled) {
                    setAutoOpenFigures(enabled);
                },
                .on_select_workspace_mode = [this](IdeSurfaceMode mode) {
                    setWorkspaceMode(mode);
                },
                .on_select_figures_mode = [this](IdeSurfaceMode mode) {
                    setFiguresMode(mode);
                },
                .on_select_filesystem_mode = [this](IdeSurfaceMode mode) {
                    setFilesystemMode(mode);
                },
                .on_select_terminal_mode = [this](IdeSurfaceMode mode) {
                    setTerminalMode(mode);
                },
                .on_select_theme = [this, &ui, window](guikit::ThemePreset preset) {
                    setThemePreset(preset);
                    applyPendingTheme(ui, window);
                },
                .on_select_syntax_theme = [this, &ui, window](guikit::SyntaxPreset preset) {
                    setSyntaxPreset(preset);
                    applyPendingTheme(ui, window);
                },
                .on_select_editor_scrollbar_mode = [this](guikit::EditorScrollbarMode mode) {
                    setEditorScrollbarMode(mode);
                },
                .on_select_ui_scale = [this, &ui, window](keel::f32 scale) {
                    setUiScale(scale);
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
            },
            m_caps
        );
        if (m_terminal.autoExecuteOnPaste() != prev_auto_paste) {
            setTerminalAutoExecuteOnPaste(m_terminal.autoExecuteOnPaste());
        }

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
            const keel::StringRef closed_dock_id = dock.ClosedPanelId();

            const bool ws_on_left = m_layout.IsPanelInEdgeRegion("workspace", guikit::DockSide::Left, "scripts", "terminal");
            {
                auto p_fs = dock.Panel("filesystem", m_showFilesystem, {
                    .title = "Filesystem",
                    .icon = guikit::Icon::Folder(),
                    .dragFlags = guikit::DockDragFlags::ToolPane,
                    .defaultSide = ws_on_left ? guikit::DockSide::Top : guikit::DockSide::Left,
                    .defaultTarget = ws_on_left ? keel::StringRef("workspace") : keel::StringRef{},
                    .defaultRatio = ws_on_left ? 0.50f : 0.22f,
                    .closable = false,
                    .deferExpand = true,
                    .expandTooltip = "Open Filesystem (double-click tab)"
                });
                if (p_fs.ExpandRequested()) {
                    openFilesystem();
                }
                if (p_fs) {
                    auto open_filesystem_fn = [this]() {
                        openFilesystem();
                    };
                    auto docked_fs_mutated_fn = [this, &ui]() {
                        m_fsWatcher.clear_dirty();
                        m_session.notifyLocalVfsMutated();
                        guikit::SyncVirtualFilesystem(ui);
                        m_filesystemModal.refresh();
                        m_companion.broadcastFsMutated(m_session.cwd());
                    };
                    const bool prev_dock_hidden = m_filesystem.showHiddenFiles();
                    m_filesystem.render(
                        ui,
                        m_session,
                        [this](keel::StringRef file_path) {
                            keel::discard(openFile(file_path));
                        },
                        [this](keel::StringRef script_path) {
                            if (m_editor.openFile(script_path)) {
                                syncDocumentTabsToLayout();
                                m_editor.runActiveScript(m_session, false);
                            }
                        },
                        keel::FunctionRef<void()>(open_filesystem_fn),
                        keel::FunctionRef<void()>(docked_fs_mutated_fn),
                        {},
                        m_caps.virtual_file_transfer
                    );
                    if (m_filesystem.showHiddenFiles() != prev_dock_hidden) {
                        m_lastSyncedShowHiddenFiles = m_filesystem.showHiddenFiles();
                        m_filesystemModal.tree().setShowHiddenFiles(m_lastSyncedShowHiddenFiles);
                        m_toolbar.workingDirBar().setShowHiddenFiles(m_lastSyncedShowHiddenFiles);
                        ui.SetVirtualFsShowHiddenFiles(m_lastSyncedShowHiddenFiles);
                    }
                }
            }

            const bool fs_on_left = m_layout.IsPanelInEdgeRegion("filesystem", guikit::DockSide::Left, "scripts", "terminal");
            {
                auto p_ws = dock.Panel("workspace", m_showWorkspace, {
                    .title = "Workspace",
                    .icon = guikit::Icon::Table(),
                    .dragFlags = guikit::DockDragFlags::ToolPane,
                    .defaultSide = fs_on_left ? guikit::DockSide::Bottom : guikit::DockSide::Left,
                    .defaultTarget = fs_on_left ? keel::StringRef("filesystem") : keel::StringRef{},
                    .defaultRatio = fs_on_left ? 0.50f : 0.22f,
                    .closable = false,
                    .deferExpand = true,
                    .expandTooltip = "Open Workspace (double-click tab)"
                });
                if (p_ws.ExpandRequested()) {
                    openWorkspace();
                }
                if (p_ws) {
                    m_workspace.render(
                        ui,
                        m_session,
                        [this](keel::StringRef var_name) {
                            openWorkspace(var_name);
                        },
                        [this](keel::StringRef deleted_name) {
                            m_inspectorModal.closeVariable(deleted_name);
                        },
                        supports_separate_windows
                            ? WorkspacePanel::InspectCallback([this](keel::StringRef var_name) {
                                keel::discard(openWorkspaceWindow(var_name, {}, /*allow_reuse=*/false));
                            })
                            : WorkspacePanel::InspectCallback{}
                    );
                }
            }

            {
                auto p_figs = dock.Panel("figures", m_showFigures, {
                    .title = "Figures",
                    .icon = guikit::Icon::LineChart(),
                    .dragFlags = guikit::DockDragFlags::ToolPane,
                    .defaultSide = guikit::DockSide::Right,
                    .defaultRatio = 0.22f,
                    .closable = false,
                    .deferExpand = true,
                    .expandTooltip = "Open Figures (double-click tab)"
                });
                if (p_figs.ExpandRequested()) {
                    openFiguresOverview();
                }
                if (p_figs) {
                    FiguresPanelCallbacks fig_cb{
                        .on_open_figure = [this](keel::i32 fid) {
                            openFigures(fid);
                        },
                        .on_open_subplot = [this](keel::i32 fid, keel::i32 aid) {
                            openFigures(fid, aid);
                        },
                        .on_figure_reset = [this](keel::i32 fid) {
                            m_figuresModal.view().notifyFigureReset(fid);
                        }
                    };
                    if (supports_separate_windows) {
                        fig_cb.on_open_window = [this](keel::i32 fid) {
                            keel::discard(openFiguresWindow(fid, -1, false, /*allow_reuse=*/false));
                        };
                    }
                    m_figures.setAutoRefreshSuspended(m_figuresModal.isOpen());
                    m_figures.render(ui, m_session, fig_cb);
                }
            }

            // Sync layout -> editor once after side panes (Filesystem/Workspace/Figures) may have switched tabs
            if (!m_editor.hasPendingActivation()) {
                syncActiveScriptWithFocusAndLayout(ui);
            }

            // First-class script document tabs directly in DockArea (strictly isolated to `"scripts"` group)
            const auto docs = m_editor.documents();
            for (keel::usize i = 0u; i < docs.size(); ++i) {
                ScriptDocument& doc = *docs[i];
                const keel::StringRef doc_id = doc.dock_id.as_ref();
                const keel::StringRef tab_title = doc.isDirty()
                    ? ui.Format("{} *", doc.title)
                    : doc.title.as_ref();

                auto p_doc = dock.Panel(doc_id, {
                    .title = tab_title,
                    .group = "scripts",
                    .dragFlags = guikit::DockDragFlags::Document,
                    .closable = true,
                    .deferClose = doc.isDirty(),
                    .collapsible = false
                });
                if (p_doc.TabResponse().clicked) {
                    m_editor.setActiveIndex(keel::as<keel::i32>(i));
                    m_editor.requestDocumentFocus(doc);
                    ui.RequestRepaint(2);
                }
                if (auto tab_menu = guikit::ContextMenuOnRightClick(ui, p_doc.TabResponse(), {.size = guikit::UiSize::Sm})) {
                    const bool has_others = (docs.size() > 1u);
                    bool has_to_right = false;
                    const keel::u32 tab_node_idx = m_layout.FindPanelNode(doc_id);
                    if (tab_node_idx != guikit::kDockInvalidNode && tab_node_idx < m_layout.Nodes().size()) {
                        const auto& pids = m_layout.Nodes()[tab_node_idx].panelIds;
                        for (keel::usize k = 0u; k < pids.size(); ++k) {
                            if (pids[k].as_ref() == doc_id) {
                                has_to_right = (k + 1u < pids.size());
                                break;
                            }
                        }
                    }
                    bool has_any_saved = false;
                    for (keel::usize k = 0u; k < docs.size(); ++k) {
                        if (!docs[k]->isDirty()) {
                            has_any_saved = true;
                            break;
                        }
                    }

                    const bool on_disk = !doc.file_path.empty();
                    const keel::String norm_file = on_disk
                        ? keel::path_normalize(doc.file_path.as_ref())
                        : keel::String{};
                    const keel::String norm_cwd = !m_session.cwd().empty()
                        ? keel::path_normalize(m_session.cwd())
                        : (!m_filesystem.displayedPath().empty()
                            ? keel::path_normalize(m_filesystem.displayedPath())
                            : keel::String{});
                    const bool inside_cwd = on_disk &&
                        !norm_cwd.empty() &&
                        isPathInsideDirIgnoreCase(norm_cwd.as_ref(), norm_file.as_ref());
                    const keel::String file_dir = on_disk
                        ? EngineSession::resolveScriptRunDirectory(norm_file.as_ref())
                        : keel::String{};
                    const bool same_as_cwd = on_disk &&
                        !file_dir.empty() &&
                        !norm_cwd.empty() &&
                        (keel::ascii_equals_ignore_case(file_dir.as_ref(), norm_cwd.as_ref()) ||
                         keel::fs_same_file(file_dir.as_ref(), norm_cwd.as_ref()));

                    if (tab_menu.Item("Close", {
                        .chord = guikit::KeyChord::Primary(guikit::Key::W)
                    })) {
                        m_pendingTabAction = PendingTabAction::CloseSingle;
                        m_pendingTabActionDockId = doc.dock_id.clone();
                        ui.RequestRepaint(2);
                    }
                    if (tab_menu.Item("Close Others", {.disabled = !has_others})) {
                        m_pendingTabAction = PendingTabAction::CloseOthers;
                        m_pendingTabActionDockId = doc.dock_id.clone();
                        ui.RequestRepaint(2);
                    }
                    if (tab_menu.Item("Close to the Right", {.disabled = !has_to_right})) {
                        m_pendingTabAction = PendingTabAction::CloseToRight;
                        m_pendingTabActionDockId = doc.dock_id.clone();
                        ui.RequestRepaint(2);
                    }
                    if (tab_menu.Item("Close Saved", {.disabled = !has_any_saved})) {
                        m_pendingTabAction = PendingTabAction::CloseSaved;
                        m_pendingTabActionDockId = doc.dock_id.clone();
                        ui.RequestRepaint(2);
                    }
                    if (tab_menu.Item("Close All")) {
                        m_pendingTabAction = PendingTabAction::CloseAll;
                        m_pendingTabActionDockId = doc.dock_id.clone();
                        ui.RequestRepaint(2);
                    }

                    tab_menu.Separator();

                    if (tab_menu.Item("Copy Path", {
                        .icon = guikit::Icon::Copy(),
                        .disabled = !on_disk
                    })) {
                        const keel::String native_p = guikit::FormatNativePath(norm_file.as_ref());
                        ui.SetClipboardText(native_p.as_ref());
                    }
                    if (tab_menu.Item("Copy Relative Path", {.disabled = !on_disk})) {
                        const keel::String rel_p = guikit::ComputeRelativeNativePath(norm_cwd.as_ref(), norm_file.as_ref());
                        ui.SetClipboardText(rel_p.as_ref());
                    }
                    const keel::StringRef file_name = on_disk
                        ? keel::path_basename(norm_file.as_ref())
                        : doc.title.as_ref();
                    if (tab_menu.Item("Copy Name", {.disabled = file_name.empty()})) {
                        ui.SetClipboardText(file_name);
                    }

                    tab_menu.Separator();

                    if (tab_menu.Item(ui.Format("Reveal in {}", guikit::FileManagerDisplayName()), {
                        .icon = guikit::Icon::ExternalLink(),
                        .disabled = !on_disk || !m_caps.file_manager_reveal
                    })) {
                        keel::discard(guikit::RevealInFileManager(ui, norm_file.as_ref(), true));
                    }
                    if (tab_menu.Item("Reveal in Filesystem", {
                        .icon = guikit::Icon::Folder(),
                        .disabled = !inside_cwd
                    })) {
                        m_pendingTabAction = PendingTabAction::RevealInFilesystem;
                        m_pendingTabActionFilePath = norm_file.clone();
                        ui.RequestRepaint(2);
                    }
                    if (tab_menu.Item("Set Folder as Working Directory", {
                        .disabled = !on_disk || file_dir.empty() || same_as_cwd
                    })) {
                        m_pendingTabAction = PendingTabAction::SetFolderAsCwd;
                        m_pendingTabActionFilePath = norm_file.clone();
                        ui.RequestRepaint(2);
                    }
                }

                if (p_doc.Closed() || closed_dock_id == doc_id) {
                    if (doc.isDirty()) {
                        m_pendingTabAction = PendingTabAction::CloseSingle;
                        m_pendingTabActionDockId = doc.dock_id.clone();
                        ui.RequestRepaint(2);
                        if (p_doc) {
                            ScriptDocument* doc_ptr = &doc;
                            m_editor.renderDocument(ui, doc, m_session, window, [this, &ui, doc_ptr]() {
                                m_session.notifyLocalVfsMutated(false, doc_ptr->file_path.as_ref());
                                guikit::SyncVirtualFilesystem(ui);
                                m_filesystem.refresh();
                                m_filesystemModal.refresh();
                            });
                        }
                    } else {
                        pending_close_doc = i;
                    }
                } else if (p_doc) {
                    ScriptDocument* doc_ptr = &doc;
                    m_editor.renderDocument(ui, doc, m_session, window, [this, &ui, doc_ptr]() {
                        m_session.notifyLocalVfsMutated(false, doc_ptr->file_path.as_ref());
                        guikit::SyncVirtualFilesystem(ui);
                        m_filesystem.refresh();
                        m_filesystemModal.refresh();
                    });
                }
            }
            if (m_editor.consumeActivationRequest()) {
                if (const ScriptDocument* active = m_editor.activeDocument()) {
                    keel::discard(m_layout.SetActivePanel(active->dock_id.as_ref()));
                    ui.RequestRepaint(2);
                }
            }

            if (m_showNkUiPreview) {
                const keel::StringRef nk_title = !m_session.nkUiTree().title.empty()
                    ? m_session.nkUiTree().title.as_ref()
                    : keel::StringRef("App Preview");
                auto p_nk = dock.Panel("nk_app", m_showNkUiPreview, {
                    .title = nk_title,
                    .icon = guikit::Icon::Flash(),
                    .dragFlags = guikit::DockDragFlags::ToolPane,
                    .defaultSide = guikit::DockSide::Right,
                    .defaultRatio = 0.36f,
                    .closable = true,
                    .collapsible = true
                });
                if (p_nk.Closed() || closed_dock_id == "nk_app") {
                    m_showNkUiPreview = false;
                    if (m_session.isNkUiActive()) {
                        WireNkUiEvent stop_ev;
                        stop_ev.kind = NkUiEventKind::StopApp;
                        m_session.sendNkUiEvent(stop_ev);
                    }
                } else if (p_nk) {
                    m_nkUiPreview.render(ui, m_session);
                }
            }

            {
                auto p_term = dock.Panel("terminal", m_showTerminal, {
                    .title = "Terminal",
                    .icon = guikit::Icon::ChevronRight(),
                    .dragFlags = guikit::DockDragFlags::ToolPane,
                    .defaultSide = guikit::DockSide::Bottom,
                    .defaultTargetGroup = "scripts",
                    .defaultRatio = 0.30f,
                    .closable = false,
                    .deferExpand = true,
                    .expandTooltip = "Open Terminal (double-click tab)"
                });
                if (p_term.ExpandRequested()) {
                    openTerminal();
                }
                if (p_term) {
                    auto auto_paste_fn = [this](bool enabled) {
                        setTerminalAutoExecuteOnPaste(enabled);
                    };
                    m_terminal.render(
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
                        },
                        keel::FunctionRef<void(bool)>(auto_paste_fn)
                    );
                }
            }
        }

        if (pending_close_doc.has_value()) {
            const auto docs = m_editor.documents();
            if (*pending_close_doc < docs.size()) {
                const ScriptDocument& closing_doc = *docs[*pending_close_doc];
                const bool closing_had_focus =
                    (closing_doc.editor_id.IsValid() && ui.IsFocusWithin(closing_doc.editor_id)) ||
                    (!ui.GetFocusedId().IsValid() && m_editor.activeIndex() == keel::as<keel::i32>(*pending_close_doc));
                keel::discard(m_layout.RemovePanel(closing_doc.dock_id.as_ref()));
                m_editor.closeDocument(*pending_close_doc);
                syncActiveScriptWithFocusAndLayout(ui);
                if (closing_had_focus) {
                    if (ScriptDocument* new_act = m_editor.activeDocument()) {
                        m_editor.requestDocumentFocus(*new_act);
                    }
                }
                ui.RequestRepaint(2);
            }
        }

        if (m_layout.PruneOccupiedEmptyEdgeSlots("scripts", "terminal")) {
            ui.InvalidateAll();
        }

        // IDE-wide fallback shortcuts (runs after DockArea so focused CodeEditor / FileExplorer consume first)
        const bool allow_global_shortcuts =
            !m_closeConfirmOpen &&
            !m_inspectorModal.isOpen() &&
            !m_figuresModal.isOpen() &&
            !m_filesystemModal.isOpen() &&
            !m_terminalModal.isOpen() &&
            !m_examplesGalleryModal.isOpen() &&
            !m_packageManagerModal.isOpen() &&
            !m_folderPicker.IsOpen() &&
            (!m_layout.HasExpandedPanel() || m_editor.isAnyDocumentExpanded(m_layout)) &&
            !ui.GetOpenPopupId().IsValid();
        if (allow_global_shortcuts) {
            auto on_saved_cb = [this, &ui]() {
                const ScriptDocument* saved_doc = m_editor.activeDocument();
                m_session.notifyLocalVfsMutated(
                    false,
                    saved_doc != nullptr ? saved_doc->file_path.as_ref() : keel::StringRef{}
                );
                guikit::SyncVirtualFilesystem(ui);
                m_filesystem.refresh();
                m_filesystemModal.refresh();
                m_companion.broadcastFsMutated(m_session.cwd());
            };
            if (ui.ConsumeAction(guikit::KeyAction::New)) {
                m_editor.newUntitled();
                syncDocumentTabsToLayout();
                ui.RequestRepaint(2);
            } else if (m_editor.activeDocument() != nullptr && ui.ConsumeAction(guikit::KeyAction::SaveAs)) {
                m_editor.saveActiveDocumentAsAsync(ui, m_session.cwd(), on_saved_cb);
                ui.RequestRepaint(2);
            } else if (m_editor.activeDocument() != nullptr && ui.ConsumeAction(guikit::KeyAction::Save)) {
                m_editor.saveActiveDocumentAsync(ui, m_session.cwd(), on_saved_cb);
                ui.RequestRepaint(2);
            } else if (ui.ConsumeAction(guikit::KeyAction::DebugContinue) ||
                       (m_session.isDebugPaused() && ui.ConsumeShortcut(guikit::KeyChord(guikit::Key::F8)))) {
                if (m_session.isDebugPaused()) {
                    m_editor.dispatchDebugAction(m_session, WireDebugAction::Continue);
                } else if (m_editor.activeDocument() != nullptr && m_session.isConnected() && !m_session.isBusy()) {
                    m_editor.runActiveScript(m_session, false);
                }
                ui.RequestRepaint(2);
            } else if (m_session.isDebugPaused() && ui.ConsumeAction(guikit::KeyAction::DebugStepOver)) {
                m_editor.dispatchDebugAction(m_session, WireDebugAction::StepOver);
                ui.RequestRepaint(2);
            } else if (m_session.isDebugPaused() && ui.ConsumeAction(guikit::KeyAction::DebugStepInto)) {
                m_editor.dispatchDebugAction(m_session, WireDebugAction::StepInto);
                ui.RequestRepaint(2);
            } else if (m_session.isDebugPaused() && ui.ConsumeAction(guikit::KeyAction::DebugStepOut)) {
                m_editor.dispatchDebugAction(m_session, WireDebugAction::StepOut);
                ui.RequestRepaint(2);
            } else if ((m_session.isDebugPaused() || m_session.isBusy()) && ui.ConsumeAction(guikit::KeyAction::DebugStop)) {
                if (m_session.isDebugPaused()) {
                    m_editor.dispatchDebugAction(m_session, WireDebugAction::Stop);
                } else {
                    m_session.cancelEval();
                }
                ui.RequestRepaint(2);
            } else if (!ui.WantsTextInput() &&
                       m_editor.activeDocument() != nullptr &&
                       m_session.isConnected() &&
                       !m_session.isBusy() &&
                       !m_session.isDebugPaused() &&
                       ui.ConsumeShortcut(guikit::KeyChord::Primary(guikit::Key::Enter))) {
                m_editor.runActiveSection(m_session);
                ui.RequestRepaint(2);
            }
        }

        // ── 4. Bottom Status Bar ────────────────────────────────────────────
        auto restart_engine_fn = [this]() {
            keel::discard(startEngine());
        };
        m_statusBar.render(
            ui,
            m_session,
            window,
            keel::FunctionRef<void()>(restart_engine_fn)
        );

        // ── 5. Modals (Inspector, Examples, Packages, Figures, Filesystem & Folder Picker) ─
        m_inspectorModal.render(
            ui,
            m_session,
            supports_separate_windows
                ? InspectorModal::PopOutCallback([this](const InspectRoot& root, keel::ArrayRef<InspectStep> path) {
                    keel::discard(openInspectorWindow(root, path, /*allow_reuse=*/false));
                })
                : InspectorModal::PopOutCallback{},
            [this]() {
                keel::discard(startEngine());
            }
        );

        m_examplesGalleryModal.render(
            ui,
            m_session,
            [this, &ui](keel::StringRef opened_path) {
                guikit::SyncVirtualFilesystem(ui);
                m_filesystem.refresh();
                m_filesystemModal.refresh();
                if (openFile(opened_path)) {
                    m_filesystem.revealFile(opened_path);
                    syncDocumentTabsToLayout();
                }
                ui.RequestRepaint(2);
            }
        );

        m_packageManagerModal.render(
            ui,
            m_session,
            window,
            m_caps,
            [this, &ui]() {
                guikit::SyncVirtualFilesystem(ui);
                m_filesystem.refresh();
                m_filesystemModal.refresh();
                ui.RequestRepaint(2);
            },
            [this, &ui](keel::StringRef pkg_dir) {
                if (m_layout.HasExpandedPanel() && !m_layout.IsPanelExpanded("filesystem")) {
                    keel::discard(m_layout.RestoreExpanded());
                }
                if (!m_showFilesystem) {
                    m_showFilesystem = true;
                    reopenBuiltinPanel("filesystem");
                } else {
                    keel::discard(m_layout.SetPanelCollapsed("filesystem", false));
                    keel::discard(m_layout.SetActivePanel("filesystem"));
                }
                m_toolbar.workingDirBar().selectDirectory(
                    ui,
                    m_session,
                    pkg_dir,
                    [this](keel::StringRef) {
                        syncObservedCwdChanges();
                        m_filesystem.refresh();
                        m_filesystemModal.refresh();
                    }
                );
                ui.RequestRepaint(2);
            },
            [this, &ui](keel::StringRef safe_dir) {
                m_fsWatcher.set_watched_dir(safe_dir);
                m_fsWatcher.clear_dirty();
                m_toolbar.workingDirBar().selectDirectory(
                    ui,
                    m_session,
                    safe_dir,
                    [this](keel::StringRef) {
                        syncObservedCwdChanges();
                        m_filesystem.refresh();
                        m_filesystemModal.refresh();
                    }
                );
            }
        );

        m_figuresModal.render(
            ui,
            m_session,
            supports_separate_windows
                ? FiguresModal::PopOutCallback([this](keel::i32 fig_id, keel::i32 axes_id, bool overview) {
                    keel::discard(openFiguresWindow(fig_id, axes_id, overview, /*allow_reuse=*/false));
                })
                : FiguresModal::PopOutCallback{},
            [this]() {
                keel::discard(startEngine());
            }
        );

        auto modal_fs_mutated_fn = [this, &ui]() {
            m_fsWatcher.clear_dirty();
            m_session.notifyLocalVfsMutated();
            guikit::SyncVirtualFilesystem(ui);
            m_filesystem.refresh();
            m_companion.broadcastFsMutated(m_session.cwd());
        };
        auto fs_restart_fn = [this]() {
            keel::discard(startEngine());
        };
        const bool prev_modal_hidden = m_filesystemModal.tree().showHiddenFiles();
        m_filesystemModal.render(
            ui,
            m_session,
            m_toolbar.workingDirBar(),
            window,
            [this, &ui](keel::StringRef file_path) {
                if (openFile(file_path)) {
                    ui.RequestRepaint(2);
                }
            },
            [this, &ui](keel::StringRef script_path) {
                if (m_editor.openFile(script_path)) {
                    syncDocumentTabsToLayout();
                    m_editor.runActiveScript(m_session, false);
                    ui.RequestRepaint(2);
                }
            },
            [this](keel::StringRef cur_dir) {
                const keel::String bound = effectiveVirtualFsRootBoundary();
                m_folderPicker.Open(cur_dir, {
                    .title = "Choose Working Directory",
                    .rootBoundary = bound.as_ref(),
                    .showHiddenFiles = m_filesystemModal.tree().showHiddenFiles()
                });
            },
            [this](keel::StringRef) {
                syncObservedCwdChanges();
                m_filesystem.refresh();
            },
            keel::FunctionRef<void()>(modal_fs_mutated_fn),
            m_folderPicker.IsOpen(),
            supports_separate_windows
                ? FilesystemModal::PopOutCallback([this](keel::StringRef cur_dir, keel::StringRef sel_path) {
                    keel::discard(openFilesystemWindow(cur_dir, sel_path));
                })
                : FilesystemModal::PopOutCallback{},
            keel::FunctionRef<void()>(fs_restart_fn),
            m_caps.host_folder_navigation,
            m_caps.virtual_file_transfer
        );
        if (m_filesystemModal.tree().showHiddenFiles() != prev_modal_hidden) {
            m_lastSyncedShowHiddenFiles = m_filesystemModal.tree().showHiddenFiles();
            m_filesystem.setShowHiddenFiles(m_lastSyncedShowHiddenFiles);
            m_toolbar.workingDirBar().setShowHiddenFiles(m_lastSyncedShowHiddenFiles);
            ui.SetVirtualFsShowHiddenFiles(m_lastSyncedShowHiddenFiles);
        }

        auto term_restart_fn = [this]() {
            keel::discard(startEngine());
        };
        auto term_auto_paste_fn = [this](bool enabled) {
            setTerminalAutoExecuteOnPaste(enabled);
        };
        m_terminalModal.render(
            ui,
            m_session,
            m_toolbar.workingDirBar(),
            window,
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
            [this](keel::StringRef cur_dir) {
                const keel::String bound = effectiveVirtualFsRootBoundary();
                m_folderPicker.Open(cur_dir, {
                    .title = "Choose Working Directory",
                    .rootBoundary = bound.as_ref(),
                    .showHiddenFiles = m_filesystemModal.tree().showHiddenFiles()
                });
            },
            [this](keel::StringRef) {
                syncObservedCwdChanges();
                m_filesystem.refresh();
                m_filesystemModal.refresh();
            },
            m_folderPicker.IsOpen(),
            supports_separate_windows
                ? TerminalModal::PopOutCallback([this]() {
                    keel::discard(openTerminalWindow(/*allow_reuse=*/false));
                })
                : TerminalModal::PopOutCallback{},
            keel::FunctionRef<void()>(term_restart_fn),
            keel::FunctionRef<void(bool)>(term_auto_paste_fn),
            m_caps.host_folder_navigation
        );

        m_folderPicker.Render(ui, [this, &ui](keel::StringRef selected_dir) {
            if (m_session.isConnected()) {
                m_session.notifyLocalVfsMutated();
                keel::discard(m_session.setCwd(selected_dir));
            } else if (keel::fs_is_dir(selected_dir)) {
                m_session.setInitialCwd(selected_dir);
            }
            guikit::SyncVirtualFilesystem(ui);
            syncObservedCwdChanges();
            m_filesystem.refresh();
            m_filesystemModal.refresh();
        });

        renderCloseConfirmModal(ui, window);
    }

    if (m_caps.companion_windows) {
        syncCompanionTerminals();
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
                if (saveSessionState(window)) {
                    guikit::SyncVirtualFilesystem(ui);
                }
            } else if (m_sessionSavePending) {
                ui.RequestRepaint(1);
            }
        } else {
            m_sessionSavePending = false;
        }
    }
}

} // namespace numkit::ide
