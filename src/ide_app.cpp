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
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/hash.h>
#include <keel/math.h>
#include <keel/optional.h>
#include <keel/utf8.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::String formatNativeOsPath(keel::StringRef normalized_path) {
    keel::String out = keel::String::from(normalized_path);
    constexpr char sep = keel::fs_native_sep();
    if constexpr (sep != '/') {
        for (keel::usize i = 0u; i < out.size(); ++i) {
            if (out[i] == '/') {
                out[i] = sep;
            }
        }
    }
    return out;
}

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

void splitSlashSegments(keel::StringRef norm, keel::Array<keel::StringRef>& out) {
    out.clear();
    keel::usize pos = 0u;
    while (pos < norm.size()) {
        while (pos < norm.size() && norm[pos] == '/') {
            ++pos;
        }
        if (pos >= norm.size()) {
            break;
        }
        const keel::usize slash = norm.find('/', pos);
        const keel::usize end = (slash == keel::StringRef::npos) ? norm.size() : slash;
        out.push_back(norm.substr(pos, end - pos));
        if (slash == keel::StringRef::npos) {
            break;
        }
        pos = slash + 1u;
    }
}

[[nodiscard]] keel::String computeRelativeNativePath(keel::StringRef base_dir, keel::StringRef target_file) {
    const keel::String target_norm = keel::path_normalize(target_file);
    if (base_dir.empty()) {
        return formatNativeOsPath(target_norm.as_ref());
    }
    const keel::String base_norm = keel::path_normalize(base_dir);

    keel::Array<keel::StringRef> base_segs;
    keel::Array<keel::StringRef> target_segs;
    splitSlashSegments(base_norm.as_ref(), base_segs);
    splitSlashSegments(target_norm.as_ref(), target_segs);
    if (base_segs.empty() || target_segs.empty()) {
        return formatNativeOsPath(target_norm.as_ref());
    }
    // Different Windows drive roots (e.g. C: vs D:) cannot form a relative path
    if (base_segs[0u].find(':') != keel::StringRef::npos || target_segs[0u].find(':') != keel::StringRef::npos) {
        if (!keel::ascii_equals_ignore_case(base_segs[0u], target_segs[0u])) {
            return formatNativeOsPath(target_norm.as_ref());
        }
    }

    keel::usize common = 0u;
    const keel::usize min_n = keel::min(base_segs.size(), target_segs.size());
    while (common < min_n && keel::ascii_equals_ignore_case(base_segs[common], target_segs[common])) {
        ++common;
    }

    constexpr char sep = keel::fs_native_sep();
    keel::String rel;
    for (keel::usize i = common; i < base_segs.size(); ++i) {
        if (!rel.empty()) {
            rel.push_back(sep);
        }
        rel.append("..");
    }
    for (keel::usize i = common; i < target_segs.size(); ++i) {
        if (!rel.empty()) {
            rel.push_back(sep);
        }
        rel.append(target_segs[i]);
    }
    if (rel.empty()) {
        return keel::String::from(".");
    }
    return rel;
}

} // namespace

IdeApp::IdeApp() {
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
    m_companion.stop();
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
    if (m_layout.IsPanelExpanded("files") ||
        m_layout.IsPanelExpanded("workspace") ||
        m_layout.IsPanelExpanded("figures")) {
        keel::discard(m_layout.RestoreExpanded());
    }
}

bool IdeApp::isDockEdgeOpen(guikit::DockSide side) const noexcept {
    return m_layout.IsEdgeRegionOpen(side, "scripts", "command");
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
    const keel::f32 ratio = (side == guikit::DockSide::Right)
        ? 0.20f
        : ((side == guikit::DockSide::Bottom) ? 0.30f : 0.22f);
    keel::discard(m_layout.OpenEmptyEdgeSlot(side, ratio, "scripts"));
}

void IdeApp::syncWorkspaceStatsScope() noexcept {
    const bool ws_visible = m_showWorkspace && !m_layout.IsPanelCollapsed("workspace");
    const VarStatsScope panel_scope = ws_visible ? m_workspace.requiredStatsScope() : VarStatsScope::None;
    const VarStatsScope insp_scope = m_inspector.requiredWorkspaceStatsScope();
    const VarStatsScope combined =
        (keel::to_underlying(insp_scope) > keel::to_underlying(panel_scope)) ? insp_scope : panel_scope;
    m_session.setWorkspaceStatsScope(combined);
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
    m_companion.broadcastTheme(preset);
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
        keel::to_underlying(m_filesMode),
        m_filesModal.folderPanel().showDateModified(),
        m_filesModal.folderPanel().showType(),
        m_filesModal.folderPanel().showSize(),
        m_filesModal.folderPanel().showHiddenFiles(),
        keel::to_underlying(m_filesModal.folderPanel().sortKey()),
        m_filesModal.folderPanel().sortAscending(),
        keel::to_underlying(m_filesModal.folderPanel().groupMode()),
        m_autoOpenFigures,
        m_autoOpenPausedFile,
        m_editor.stopOnError(),
        m_showFiles,
        m_showWorkspace,
        m_showFigures,
        m_showCommand,
        m_session.cwd(),
        m_session.configuredSearchPaths().size(),
        m_session.searchPathRevision(),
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
    st.files_mode = m_filesMode;
    st.files_browser.show_date_modified = m_filesModal.folderPanel().showDateModified();
    st.files_browser.show_type = m_filesModal.folderPanel().showType();
    st.files_browser.show_size = m_filesModal.folderPanel().showSize();
    st.files_browser.show_hidden_files = m_filesModal.folderPanel().showHiddenFiles();
    st.files_browser.sort_key = m_filesModal.folderPanel().sortKey();
    st.files_browser.sort_ascending = m_filesModal.folderPanel().sortAscending();
    st.files_browser.group_mode = m_filesModal.folderPanel().groupMode();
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

    st.dock_layout = m_layout.SaveLayout();
    return st;
}

void IdeApp::applySessionState(const IdeSessionState& state) {
    m_lastWindowWidth = keel::clamp<keel::i32>(state.window_width, 320, 16384);
    m_lastWindowHeight = keel::clamp<keel::i32>(state.window_height, 240, 16384);
    m_lastWindowMaximized = state.window_maximized;

    setThemePreset(state.theme_preset);
    setSyntaxPreset(state.syntax_preset);
    m_editor.setScrollbarMode(state.editor_scrollbar_mode);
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
    m_filesMode = state.files_mode;
    m_filesModal.folderPanel().setShowDateModified(state.files_browser.show_date_modified);
    m_filesModal.folderPanel().setShowType(state.files_browser.show_type);
    m_filesModal.folderPanel().setShowSize(state.files_browser.show_size);
    m_filesModal.folderPanel().setShowHiddenFiles(state.files_browser.show_hidden_files);
    m_filesModal.folderPanel().setSortKey(state.files_browser.sort_key);
    m_filesModal.folderPanel().setSortAscending(state.files_browser.sort_ascending);
    m_filesModal.folderPanel().setGroupMode(state.files_browser.group_mode);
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

    m_session.setConfiguredSearchPaths(state.search_paths.as_ref());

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

void IdeApp::ensureCompanionServerStarted() {
    EngineSession::WakeFn* wake_ptr = &m_savedWake;
    auto wake_fn = [wake_ptr]() {
        if (*wake_ptr) {
            (*wake_ptr)();
        }
    };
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
    if (!m_session.cwd().empty()) {
        snap.cwd = keel::path_normalize(m_session.cwd());
    } else if (!m_folder.displayedPath().empty()) {
        snap.cwd = keel::path_normalize(m_folder.displayedPath());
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

void IdeApp::pollCompanionServer(guikit::Context& ui, guikit::MainWindow* window) {
    m_companion.poll(IdeCompanionHostCallbacks{
        .on_client_hello = [this](keel::u64 client_id, IdeCompanionRole role) {
            pushCompanionStateToClient(client_id);
            if (role == IdeCompanionRole::Files && m_hasPendingFilesNav) {
                const keel::String rev_path = keel::move(m_pendingFilesRevealPath);
                const keel::String rev_dir = keel::move(m_pendingFilesRevealDir);
                m_hasPendingFilesNav = false;
                m_pendingFilesRevealPath.clear();
                m_pendingFilesRevealDir.clear();
                allowWindowForegroundTransfer();
                keel::discard(m_companion.focusFilesWindow(rev_path.as_ref(), rev_dir.as_ref()));
            } else if (role == IdeCompanionRole::Figure && m_hasPendingFigureNav) {
                const keel::i32 fid = m_pendingFigId;
                const keel::i32 aid = m_pendingAxesId;
                const bool ov = m_pendingFigOverview;
                m_hasPendingFigureNav = false;
                allowWindowForegroundTransfer();
                keel::discard(m_companion.focusFigureWindow(fid, aid, ov));
            } else if (role == IdeCompanionRole::Inspector && m_hasPendingInspectorNav) {
                const keel::String vname = keel::move(m_pendingInspectorVar);
                const keel::String vpath = keel::move(m_pendingInspectorPath);
                m_hasPendingInspectorNav = false;
                m_pendingInspectorVar.clear();
                m_pendingInspectorPath.clear();
                allowWindowForegroundTransfer();
                keel::discard(m_companion.focusInspectorWindow(vname.as_ref(), vpath.as_ref()));
            }
        },
        .on_open_file = [this, &ui, window](keel::StringRef path, keel::u32 line, keel::u32 col) {
            if (openScriptLocation(path, line, col)) {
                if (window != nullptr) {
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
            m_folder.refresh();
            m_filesModal.refresh();
            ui.RequestRepaint(2);
        },
        .on_cwd_visited = [this, &ui](keel::StringRef dir) {
            if (!dir.empty() && keel::fs_is_dir(dir)) {
                m_toolbar.workingDirBar().recordRecentDirectory(dir);
                if (!m_session.isConnected()) {
                    m_session.setInitialCwd(dir);
                }
            }
            m_folder.refresh();
            m_filesModal.refresh();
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
}

bool IdeApp::startEngine(keel::StringRef explicit_exe, EngineSession::WakeFn ui_wake) {
    if (!explicit_exe.empty()) {
        m_exeHint = keel::String::from(explicit_exe);
    }
    if (ui_wake) {
        m_savedWake = keel::move(ui_wake);
    }
    ensureCompanionServerStarted();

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
        m_filesModal.refresh();
        if (m_companion.clientCount() > 0u) {
            pushCompanionStateToClient(0u);
        }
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

    keel::usize k = 0u;
    while (k < m_filesChildren.size()) {
        auto wr = m_filesChildren[k].try_wait();
        if (wr.is_err() || wr.value().has_value()) {
            m_filesChildren.swap_remove(k);
        } else {
            ++k;
        }
    }
}

void IdeApp::spawnInspectorWithEndpoint(
    keel::StringRef inspector_exe,
    keel::StringRef endpoint,
    keel::StringRef var_name,
    keel::ArrayRef<InspectStep> path
) {
    ensureCompanionServerStarted();
    keel::Array<keel::String> owned_args;
    owned_args.push_back(keel::String::from(inspector_exe));
    owned_args.push_back(keel::String::from("--connect"));
    owned_args.push_back(keel::String::from(endpoint));
    if (!m_companion.endpoint().empty()) {
        owned_args.push_back(keel::String::from("--ide-connect"));
        owned_args.push_back(keel::String::from(m_companion.endpoint()));
    }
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

    allowWindowForegroundTransfer();
    auto child_res = keel::ChildProcess::spawn(argv.as_ref());
    if (child_res.is_ok()) {
        m_companion.notifyExpectingClient();
        m_inspectorChildren.push_back(keel::move(child_res.value()));
    } else if (var_name.empty()) {
        m_inspector.openWorkspace();
    } else {
        m_inspector.openVariable(var_name, path);
    }
}

bool IdeApp::openInspectorWindow(
    keel::StringRef var_name,
    keel::ArrayRef<InspectStep> path,
    bool allow_reuse
) {
    if (!m_session.isConnected()) {
        return false;
    }

    ensureCompanionServerStarted();
    reapFinishedInspectors();

    if (allow_reuse) {
        const keel::String encoded_path = encodeInspectPath(path);
        allowWindowForegroundTransfer();
        if (m_companion.focusInspectorWindow(var_name, encoded_path.as_ref())) {
            return true;
        }
        if (!m_inspectorChildren.empty()) {
            m_hasPendingInspectorNav = true;
            m_pendingInspectorVar = keel::String::from(var_name);
            m_pendingInspectorPath = encoded_path.clone();
            return true;
        }
    }

    const keel::String inspector_exe = EngineSession::discoverInspectorExecutable();
    if (inspector_exe.empty()) {
        if (var_name.empty()) {
            m_inspector.openWorkspace();
        } else {
            m_inspector.openVariable(var_name, path);
        }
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
            } else if (var_copy.empty()) {
                self->m_inspector.openWorkspace();
            } else {
                self->m_inspector.openVariable(var_copy.as_ref(), path_copy.as_ref());
            }
        }
    );
    if (rid == 0u) {
        if (var_name.empty()) {
            m_inspector.openWorkspace();
        } else {
            m_inspector.openVariable(var_name, path);
        }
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
            if (var_name.empty()) {
                m_inspector.openWorkspace();
            } else {
                m_inspector.openVariable(var_name, path);
            }
            break;
    }
}

void IdeApp::spawnFigureWithEndpoint(
    keel::StringRef figure_exe,
    keel::StringRef endpoint,
    keel::i32 fig_id,
    keel::i32 axes_id,
    bool overview
) {
    ensureCompanionServerStarted();
    keel::Array<keel::String> owned_args;
    owned_args.push_back(keel::String::from(figure_exe));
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

    keel::Array<keel::StringRef> argv;
    argv.reserve(owned_args.size());
    for (keel::usize i = 0u; i < owned_args.size(); ++i) {
        argv.push_back(owned_args[i].as_ref());
    }

    allowWindowForegroundTransfer();
    auto child_res = keel::ChildProcess::spawn(argv.as_ref());
    if (child_res.is_ok()) {
        m_companion.notifyExpectingClient();
        m_figureChildren.push_back(keel::move(child_res.value()));
    } else if (overview) {
        m_figure.openOverview();
    } else {
        m_figure.openFigure(fig_id, axes_id);
    }
}

bool IdeApp::openFigureWindow(keel::i32 fig_id, keel::i32 axes_id, bool overview, bool allow_reuse) {
    if (!m_session.isConnected()) {
        return false;
    }

    const bool effective_overview = overview || (fig_id <= 0 && m_session.figures().empty());
    const keel::i32 resolved_id = effective_overview
        ? -1
        : ((fig_id >= 0) ? fig_id : m_session.currentFigureId());

    ensureCompanionServerStarted();
    reapFinishedInspectors();

    if (allow_reuse) {
        allowWindowForegroundTransfer();
        if (m_companion.focusFigureWindow(resolved_id, axes_id, effective_overview)) {
            return true;
        }
        if (!m_figureChildren.empty()) {
            m_hasPendingFigureNav = true;
            m_pendingFigId = resolved_id;
            m_pendingAxesId = axes_id;
            m_pendingFigOverview = effective_overview;
            return true;
        }
    }
    const keel::String figure_exe = EngineSession::discoverFigureExecutable();
    if (figure_exe.empty()) {
        if (effective_overview) {
            m_figure.openOverview();
        } else {
            m_figure.openFigure(resolved_id, axes_id);
        }
        return false;
    }

    const keel::StringRef existing_ep = m_session.clientEndpoint();
    if (!existing_ep.empty()) {
        spawnFigureWithEndpoint(figure_exe.as_ref(), existing_ep, resolved_id, axes_id, effective_overview);
        return true;
    }

    keel::Arc<bool> alive = m_alive;
    IdeApp* self = this;
    keel::String exe_copy = figure_exe.clone();

    const keel::u32 rid = m_session.requestClientEndpoint(
        [alive, self, exe_copy = keel::move(exe_copy), resolved_id, axes_id, effective_overview](
            keel::u32, bool ok, keel::StringRef ep, keel::StringRef
        ) {
            if (!*alive) return;
            if (ok && !ep.empty()) {
                self->spawnFigureWithEndpoint(exe_copy.as_ref(), ep, resolved_id, axes_id, effective_overview);
            } else if (effective_overview) {
                self->m_figure.openOverview();
            } else {
                self->m_figure.openFigure(resolved_id, axes_id);
            }
        }
    );
    if (rid == 0u) {
        if (effective_overview) {
            m_figure.openOverview();
        } else {
            m_figure.openFigure(resolved_id, axes_id);
        }
        return false;
    }
    return true;
}

void IdeApp::openFigure(keel::i32 fig_id, keel::i32 axes_id) {
    if (fig_id <= 0 && m_session.figures().empty()) {
        openFiguresOverview();
        return;
    }
    const keel::i32 resolved_id = (fig_id >= 0) ? fig_id : m_session.currentFigureId();
    switch (m_figureMode) {
        case IdeSurfaceMode::SeparateWindow:
            keel::discard(openFigureWindow(resolved_id, axes_id, false));
            break;
        case IdeSurfaceMode::ModalDialog:
        default:
            m_figure.openFigure(resolved_id, axes_id);
            break;
    }
}

void IdeApp::openFiguresOverview() {
    switch (m_figureMode) {
        case IdeSurfaceMode::SeparateWindow:
            keel::discard(openFigureWindow(-1, -1, true));
            break;
        case IdeSurfaceMode::ModalDialog:
        default:
            m_figure.openOverview();
            break;
    }
}

void IdeApp::spawnFilesWithEndpoint(
    keel::StringRef files_exe,
    keel::StringRef engine_endpoint,
    keel::StringRef initial_dir,
    keel::StringRef reveal_path
) {
    ensureCompanionServerStarted();
    keel::Array<keel::String> owned_args;
    owned_args.push_back(keel::String::from(files_exe));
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

    keel::Array<keel::StringRef> argv;
    argv.reserve(owned_args.size());
    for (keel::usize i = 0u; i < owned_args.size(); ++i) {
        argv.push_back(owned_args[i].as_ref());
    }

    allowWindowForegroundTransfer();
    auto child_res = keel::ChildProcess::spawn(argv.as_ref());
    if (child_res.is_ok()) {
        m_companion.notifyExpectingClient();
        m_filesChildren.push_back(keel::move(child_res.value()));
    } else if (!reveal_path.empty()) {
        m_filesModal.revealFile(reveal_path, initial_dir);
    } else {
        m_filesModal.open();
    }
}

bool IdeApp::openFilesWindow(
    keel::StringRef initial_dir,
    keel::StringRef reveal_path,
    bool allow_reuse
) {
    ensureCompanionServerStarted();
    reapFinishedInspectors();

    const keel::String target_dir = !initial_dir.empty()
        ? keel::path_normalize(initial_dir)
        : (!m_session.cwd().empty()
               ? keel::path_normalize(m_session.cwd())
               : (!m_folder.displayedPath().empty()
                      ? keel::path_normalize(m_folder.displayedPath())
                      : keel::String{}));

    if (allow_reuse) {
        // 1. Reuse an already-connected `numkit_files` window instead of spawning duplicates!
        allowWindowForegroundTransfer();
        if (m_companion.focusFilesWindow(reveal_path, target_dir.as_ref())) {
            return true;
        }

        // 2. If a `numkit_files` process was just spawned and hasn't sent `Hello` yet, queue reveal for its `Hello`.
        if (!m_filesChildren.empty()) {
            m_hasPendingFilesNav = true;
            m_pendingFilesRevealPath = keel::String::from(reveal_path);
            m_pendingFilesRevealDir = target_dir.clone();
            return true;
        }
    }

    const keel::String files_exe = EngineSession::discoverFilesExecutable();
    if (files_exe.empty()) {
        if (!reveal_path.empty()) {
            m_filesModal.revealFile(reveal_path, target_dir.as_ref());
        } else {
            m_filesModal.open();
        }
        return false;
    }

    const keel::StringRef existing_ep = m_session.isConnected()
        ? m_session.clientEndpoint()
        : keel::StringRef{};
    spawnFilesWithEndpoint(files_exe.as_ref(), existing_ep, target_dir.as_ref(), reveal_path);

    // If engine is connected without a cached `clientEndpoint()` yet, resolve it now; `pushCompanionStateToClient`
    // will deliver it to `numkit_files` on `Hello`!
    if (m_session.isConnected() && existing_ep.empty()) {
        keel::discard(m_session.requestClientEndpoint(
            [](keel::u32, bool, keel::StringRef, keel::StringRef) {}
        ));
    }
    return true;
}

void IdeApp::openFiles(keel::StringRef reveal_path, keel::StringRef await_root_dir) {
    switch (m_filesMode) {
        case IdeSurfaceMode::SeparateWindow:
            keel::discard(openFilesWindow(await_root_dir, reveal_path));
            break;
        case IdeSurfaceMode::ModalDialog:
        default:
            if (!reveal_path.empty()) {
                m_filesModal.revealFile(reveal_path, await_root_dir);
            } else {
                m_filesModal.open();
            }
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
        return;
    }

    if (!m_autoOpenFigures) {
        return;
    }

    switch (m_figureMode) {
        case IdeSurfaceMode::SeparateWindow:
            if (figs.size() > prev_count ||
                (m_figureChildren.empty() && !m_companion.hasConnectedRole(IdeCompanionRole::Figure))) {
                keel::discard(openFigureWindow(m_session.currentFigureId(), -1, false, /*allow_reuse=*/true));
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

void IdeApp::revealFileInCurrentFolder(keel::StringRef file_path) {
    if (file_path.empty()) {
        return;
    }
    const bool files_dock_open =
        m_showFiles &&
        m_layout.HasDockedPanel("files") &&
        !m_layout.IsPanelCollapsed("files");
    if (files_dock_open) {
        keel::discard(m_layout.SetActivePanel("files"));
        m_folder.revealFile(file_path);
    } else {
        openFiles(file_path);
    }
}

void IdeApp::closeDocumentsByIds(keel::ArrayRef<keel::String> close_ids, keel::StringRef anchor_id) {
    if (close_ids.empty()) {
        return;
    }
    const keel::String prev_active_id = (m_editor.activeDocument() != nullptr)
        ? m_editor.activeDocument()->dock_id.clone()
        : keel::String{};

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
        const keel::usize fallback_idx = keel::as<keel::usize>(
            keel::clamp(m_editor.activeIndex(), 0, keel::as<keel::i32>(rem.size()) - 1)
        );
        m_editor.setActiveIndex(keel::as<keel::i32>(fallback_idx));
        keel::discard(m_layout.SetActivePanel(rem[fallback_idx]->dock_id.as_ref()));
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
            .gap = 12.0f,
            .padding = guikit::Padding::All(16.0f),
            .width = 420.0f,
            .surface = guikit::SurfaceRole::Raised
        })) {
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

    if (trigger_save) {
        bool all_saved = true;
        for (keel::usize k = 0u; k < dirty_indices.size(); ++k) {
            const bool ok = m_editor.saveDocument(dirty_indices[k], window, [this]() {
                m_folder.refresh();
                m_filesModal.refresh();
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
        case PendingTabAction::RevealInCurrentFolder:
            revealFileInCurrentFolder(target_file_path.as_ref());
            break;
        case PendingTabAction::SetFolderAsCwd: {
            const keel::StringRef dir = keel::path_dirname(target_file_path.as_ref());
            if (!dir.empty()) {
                if (m_session.isConnected()) {
                    keel::discard(m_session.setCwd(dir));
                } else {
                    m_session.setInitialCwd(dir);
                }
                m_folder.refresh();
                m_filesModal.refresh();
                m_folder.revealFile(target_file_path.as_ref(), dir);
                m_filesModal.folderView().revealFile(target_file_path.as_ref(), dir);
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
    m_activeWindow = window;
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
    if (const keel::String info_toast = m_editor.consumePendingInfoToast(); !info_toast.empty()) {
        keel::discard(guikit::ShowToast(ui, {
            .message = ui.AllocString(info_toast.as_ref()),
            .variant = guikit::UiVariant::Info,
            .duration = 2.4f,
            .showProgress = false,
            .closable = false
        }));
    }
    pollCompanionServer(ui, window);
    reapFinishedInspectors();
    autoOpenPausedDebugFile();
    autoOpenNewFigures();
    applyPendingTabAction();
    if (!m_closeConfirmOpen &&
        !m_inspector.isOpen() &&
        !m_figure.isOpen() &&
        !m_filesModal.isOpen() &&
        !m_folderPicker.isOpen() &&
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
                .files_mode = &m_filesMode,
                .theme_preset = m_themePreset,
                .syntax_preset = m_syntaxPreset,
                .editor_scrollbar_mode = m_editor.scrollbarMode(),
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
                        m_filesModal.refresh();
                        m_companion.broadcastFsMutated(m_session.cwd());
                    }));
                },
                .on_save_script_as = [this, window]() {
                    keel::discard(m_editor.saveActiveDocumentAs(window, [this]() {
                        m_folder.refresh();
                        m_filesModal.refresh();
                        m_companion.broadcastFsMutated(m_session.cwd());
                    }));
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
                    m_folderPicker.open(cur_dir);
                },
                .on_cwd_changed = [this](keel::StringRef new_dir) {
                    m_folder.refresh();
                    m_filesModal.refresh();
                    if (!m_session.isConnected()) {
                        m_companion.broadcastCwdChanged(new_dir);
                    }
                },
                .on_open_inspector = [this]() {
                    inspectVariable();
                },
                .on_open_figures = [this]() {
                    openFigure(m_session.currentFigureId());
                },
                .on_open_files = [this]() {
                    openFiles();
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
                .on_select_files_mode = [this](IdeSurfaceMode mode) {
                    setFilesMode(mode);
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
            {
                auto p_files = dock.Panel("files", m_showFiles, {
                    .title = "Current Folder",
                    .icon = guikit::Icon::Folder(),
                    .dragFlags = guikit::DockDragFlags::ToolPane,
                    .defaultSide = ws_on_left ? guikit::DockSide::Top : guikit::DockSide::Left,
                    .defaultTarget = ws_on_left ? keel::StringRef("workspace") : keel::StringRef{},
                    .defaultRatio = ws_on_left ? 0.50f : 0.22f,
                    .closable = false,
                    .deferExpand = true,
                    .expandTooltip = "Open Files viewer (double-click tab)"
                });
                if (p_files.ExpandRequested()) {
                    openFiles();
                }
                if (p_files) {
                    auto open_files_modal_fn = [this]() {
                        openFiles();
                    };
                    auto docked_fs_mutated_fn = [this]() {
                        m_filesModal.refresh();
                        m_companion.broadcastFsMutated(m_session.cwd());
                    };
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
                        },
                        /*modal_layout=*/false,
                        keel::FunctionRef<void()>(open_files_modal_fn),
                        keel::FunctionRef<void()>(docked_fs_mutated_fn)
                    );
                }
            }

            const bool files_on_left = m_layout.IsPanelInEdgeRegion("files", guikit::DockSide::Left, "scripts", "command");
            {
                auto p_ws = dock.Panel("workspace", m_showWorkspace, {
                    .title = "Workspace",
                    .icon = guikit::Icon::Table(),
                    .dragFlags = guikit::DockDragFlags::ToolPane,
                    .defaultSide = files_on_left ? guikit::DockSide::Bottom : guikit::DockSide::Left,
                    .defaultTarget = files_on_left ? keel::StringRef("files") : keel::StringRef{},
                    .defaultRatio = files_on_left ? 0.50f : 0.22f,
                    .closable = false,
                    .deferExpand = true,
                    .expandTooltip = "Open Workspace Inspector (double-click tab)"
                });
                if (p_ws.ExpandRequested()) {
                    inspectVariable();
                }
                if (p_ws) {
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
                            keel::discard(openInspectorWindow(var_name, {}, /*allow_reuse=*/false));
                        }
                    );
                }
            }

            {
                auto p_figs = dock.Panel("figures", m_showFigures, {
                    .title = "Figures Preview",
                    .icon = guikit::Icon::LineChart(),
                    .dragFlags = guikit::DockDragFlags::ToolPane,
                    .defaultSide = guikit::DockSide::Right,
                    .defaultRatio = 0.20f,
                    .closable = false,
                    .deferExpand = true,
                    .expandTooltip = "Open Figures viewer (double-click tab)"
                });
                if (p_figs.ExpandRequested()) {
                    openFiguresOverview();
                }
                if (p_figs) {
                    m_figuresPanel.render(ui, m_session, FiguresPanelCallbacks{
                        .on_open_figure = [this](keel::i32 fid) {
                            openFigure(fid);
                        },
                        .on_open_subplot = [this](keel::i32 fid, keel::i32 aid) {
                            openFigure(fid, aid);
                        },
                        .on_open_window = [this](keel::i32 fid) {
                            keel::discard(openFigureWindow(fid, -1, false, /*allow_reuse=*/false));
                        }
                    });
                }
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
                    .deferClose = doc.isDirty(),
                    .collapsible = false
                });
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
                        : (!m_folder.displayedPath().empty()
                            ? keel::path_normalize(m_folder.displayedPath())
                            : keel::String{});
                    const bool inside_cwd = on_disk &&
                        !norm_cwd.empty() &&
                        isPathInsideDirIgnoreCase(norm_cwd.as_ref(), norm_file.as_ref());
                    const keel::StringRef file_dir = on_disk
                        ? keel::path_dirname(norm_file.as_ref())
                        : keel::StringRef{};
                    const bool same_as_cwd = on_disk &&
                        !file_dir.empty() &&
                        !norm_cwd.empty() &&
                        (keel::ascii_equals_ignore_case(file_dir, norm_cwd.as_ref()) ||
                         keel::fs_same_file(file_dir, norm_cwd.as_ref()));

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
                        const keel::String native_p = formatNativeOsPath(norm_file.as_ref());
                        ui.SetClipboardText(native_p.as_ref());
                    }
                    if (tab_menu.Item("Copy Relative Path", {.disabled = !on_disk})) {
                        const keel::String rel_p = computeRelativeNativePath(norm_cwd.as_ref(), norm_file.as_ref());
                        ui.SetClipboardText(rel_p.as_ref());
                    }

                    tab_menu.Separator();

                    if (tab_menu.Item("Reveal in File Explorer", {
                        .icon = guikit::Icon::ExternalLink(),
                        .disabled = !on_disk || !guikit::SupportsFileManagerReveal(ui)
                    })) {
                        keel::discard(guikit::RevealInFileManager(ui, norm_file.as_ref(), true));
                    }
                    if (tab_menu.Item("Reveal in Current Folder", {
                        .icon = guikit::Icon::Folder(),
                        .disabled = !inside_cwd
                    })) {
                        m_pendingTabAction = PendingTabAction::RevealInCurrentFolder;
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
                            m_editor.renderDocument(ui, doc, m_session, window, [this]() {
                                m_folder.refresh();
                                m_filesModal.refresh();
                            });
                        }
                    } else {
                        pending_close_doc = i;
                    }
                } else if (p_doc) {
                    m_editor.renderDocument(ui, doc, m_session, window, [this]() {
                        m_folder.refresh();
                        m_filesModal.refresh();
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
                .closable = false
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
        auto restart_engine_fn = [this]() {
            keel::discard(startEngine());
        };
        auto open_ws_insp_fn = [this]() {
            inspectVariable();
        };
        auto open_files_fn = [this]() {
            openFiles();
        };
        m_statusBar.render(
            ui,
            m_session,
            window,
            backend_summary,
            keel::FunctionRef<void()>(restart_engine_fn),
            keel::FunctionRef<void()>(open_ws_insp_fn),
            keel::FunctionRef<void()>(open_files_fn)
        );

        // ── 5. Modals (Variable Inspector, Figure Window, Files Browser & Folder Picker) ───
        m_inspector.render(
            ui,
            m_session,
            [this](keel::StringRef root_name, keel::ArrayRef<InspectStep> path) {
                keel::discard(openInspectorWindow(root_name, path, /*allow_reuse=*/false));
            },
            [this]() {
                keel::discard(startEngine());
            }
        );

        m_figure.render(
            ui,
            m_session,
            [this](keel::i32 fig_id, keel::i32 axes_id, bool overview) {
                keel::discard(openFigureWindow(fig_id, axes_id, overview, /*allow_reuse=*/false));
            },
            [this]() {
                keel::discard(startEngine());
            }
        );

        auto modal_fs_mutated_fn = [this]() {
            m_folder.refresh();
            m_companion.broadcastFsMutated(m_session.cwd());
        };
        auto files_restart_fn = [this]() {
            keel::discard(startEngine());
        };
        m_filesModal.render(
            ui,
            m_session,
            m_toolbar.workingDirBar(),
            window,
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
            },
            [this](keel::StringRef cur_dir) {
                m_folderPicker.open(cur_dir);
            },
            [this](keel::StringRef new_dir) {
                m_folder.refresh();
                if (!m_session.isConnected()) {
                    m_companion.broadcastCwdChanged(new_dir);
                }
            },
            keel::FunctionRef<void()>(modal_fs_mutated_fn),
            m_folderPicker.isOpen(),
            [this](keel::StringRef cur_dir, keel::StringRef sel_path) {
                keel::discard(openFilesWindow(cur_dir, sel_path));
            },
            keel::FunctionRef<void()>(files_restart_fn)
        );

        m_folderPicker.render(ui, [this](keel::StringRef selected_dir) {
            if (m_session.isConnected()) {
                keel::discard(m_session.setCwd(selected_dir));
            } else if (keel::fs_is_dir(selected_dir)) {
                m_session.setInitialCwd(selected_dir);
                m_companion.broadcastCwdChanged(selected_dir);
            }
            m_folder.refresh();
            m_filesModal.refresh();
        });

        renderCloseConfirmModal(ui, window);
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
