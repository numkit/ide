#include <numkit/ide/ide_app.hpp>

#include <guikit/layout/column.hpp>
#include <keel/fs.h>
#include <keel/optional.h>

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
    m_showCommand = true;

    const auto docs = m_editor.documents();
    const auto vars = m_inspector.documents();

    if (!docs.empty()) {
        const keel::StringRef primary_doc = docs[0u]->dock_id.as_ref();
        (void)m_layout.DockPanel(primary_doc, guikit::DockSide::Center, {}, 0.5f);
        (void)m_layout.DockPanel("command", guikit::DockSide::Bottom, primary_doc, 0.30f);
        for (keel::usize i = 1u; i < docs.size(); ++i) {
            (void)m_layout.DockPanel(docs[i]->dock_id.as_ref(), guikit::DockSide::Center, primary_doc);
        }
        for (keel::usize i = 0u; i < vars.size(); ++i) {
            if (i == 0u) {
                (void)m_layout.DockPanel(vars[0u]->dock_id.as_ref(), guikit::DockSide::Right, primary_doc, 0.48f);
            } else {
                (void)m_layout.DockPanel(vars[i]->dock_id.as_ref(), guikit::DockSide::Center, vars[0u]->dock_id.as_ref());
            }
        }
        (void)m_layout.DockPanelToRoot("files", guikit::DockSide::Left, 0.22f);
        (void)m_layout.DockPanel("workspace", guikit::DockSide::Bottom, "files", 0.50f);
        if (const ScriptDocument* active = m_editor.activeDocument()) {
            (void)m_layout.SetActivePanel(active->dock_id.as_ref());
        }
    } else {
        (void)m_layout.DockPanel("command", guikit::DockSide::Center, {}, 0.5f);
        for (keel::usize i = 0u; i < vars.size(); ++i) {
            if (i == 0u) {
                (void)m_layout.DockPanel(vars[0u]->dock_id.as_ref(), guikit::DockSide::Top, "command", 0.70f);
            } else {
                (void)m_layout.DockPanel(vars[i]->dock_id.as_ref(), guikit::DockSide::Center, vars[0u]->dock_id.as_ref());
            }
        }
        (void)m_layout.DockPanelToRoot("files", guikit::DockSide::Left, 0.22f);
        (void)m_layout.DockPanel("workspace", guikit::DockSide::Bottom, "files", 0.50f);
    }

    (void)m_editor.consumeActivationRequest();
    (void)m_inspector.consumeActivationRequest();

    m_trackedDocIds.clear();
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        m_trackedDocIds.push_back(docs[i]->dock_id.clone());
    }
    m_trackedVarIds.clear();
    for (keel::usize i = 0u; i < vars.size(); ++i) {
        m_trackedVarIds.push_back(vars[i]->dock_id.clone());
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
    return res.is_ok();
}

void IdeApp::syncDocumentTabsToLayout() {
    const auto docs = m_editor.documents();
    const auto vars = m_inspector.documents();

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
            (void)m_layout.RemovePanel(m_trackedDocIds[i].as_ref());
        }
    }

    // 2. Prune removed inspector variable documents from DockLayout
    for (keel::usize i = 0u; i < m_trackedVarIds.size(); ++i) {
        bool still_exists = false;
        for (keel::usize j = 0u; j < vars.size(); ++j) {
            if (vars[j]->dock_id == m_trackedVarIds[i]) {
                still_exists = true;
                break;
            }
        }
        if (!still_exists) {
            (void)m_layout.RemovePanel(m_trackedVarIds[i].as_ref());
        }
    }

    // 3. Dock newly created/opened script documents as flat native DockArea tabs
    keel::StringRef doc_anchor{};
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        if (m_layout.HasDockedPanel(docs[i]->dock_id.as_ref())) {
            doc_anchor = docs[i]->dock_id.as_ref();
            break;
        }
    }
    keel::StringRef var_anchor{};
    for (keel::usize i = 0u; i < vars.size(); ++i) {
        if (m_layout.HasDockedPanel(vars[i]->dock_id.as_ref())) {
            var_anchor = vars[i]->dock_id.as_ref();
            break;
        }
    }

    for (keel::usize i = 0u; i < docs.size(); ++i) {
        const keel::StringRef id = docs[i]->dock_id.as_ref();
        if (!m_layout.HasPanel(id)) {
            if (!doc_anchor.empty()) {
                (void)m_layout.DockPanel(id, guikit::DockSide::Center, doc_anchor);
            } else if (!var_anchor.empty()) {
                (void)m_layout.DockPanel(id, guikit::DockSide::Left, var_anchor, 0.52f);
            } else if (m_layout.HasDockedPanel("command")) {
                (void)m_layout.DockPanel(id, guikit::DockSide::Top, "command", 0.70f);
            } else {
                (void)m_layout.DockPanel(id, guikit::DockSide::Center);
            }
            doc_anchor = id;
        }
    }
    if (m_editor.consumeActivationRequest()) {
        if (const ScriptDocument* active = m_editor.activeDocument()) {
            (void)m_layout.SetActivePanel(active->dock_id.as_ref());
        }
    }

    // 4. Dock newly opened variable inspector tabs as flat native DockArea tabs
    for (keel::usize i = 0u; i < vars.size(); ++i) {
        const keel::StringRef id = vars[i]->dock_id.as_ref();
        if (!m_layout.HasPanel(id)) {
            if (!var_anchor.empty()) {
                (void)m_layout.DockPanel(id, guikit::DockSide::Center, var_anchor);
            } else if (!doc_anchor.empty()) {
                (void)m_layout.DockPanel(id, guikit::DockSide::Right, doc_anchor, 0.48f);
            } else if (m_layout.HasDockedPanel("command")) {
                (void)m_layout.DockPanel(id, guikit::DockSide::Top, "command", 0.70f);
            } else {
                (void)m_layout.DockPanel(id, guikit::DockSide::Center);
            }
            var_anchor = id;
        }
    }
    if (m_inspector.consumeActivationRequest()) {
        if (const InspectorDocument* active = m_inspector.activeDocument()) {
            (void)m_layout.SetActivePanel(active->dock_id.as_ref());
        }
    }

    // 5. Snapshot current document IDs
    m_trackedDocIds.clear();
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        m_trackedDocIds.push_back(docs[i]->dock_id.clone());
    }
    m_trackedVarIds.clear();
    for (keel::usize i = 0u; i < vars.size(); ++i) {
        m_trackedVarIds.push_back(vars[i]->dock_id.clone());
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

    if (keel::fs_is_file(paused_file.as_ref())) {
        (void)m_editor.openFile(paused_file.as_ref());
        return;
    }

    const auto docs = m_editor.documents();
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        const keel::StringRef doc_id = docs[i]->file_path.empty()
            ? docs[i]->title.as_ref()
            : docs[i]->file_path.as_ref();
        if (doc_id == paused_file.as_ref()) {
            m_editor.setActiveIndex(keel::as<keel::i32>(i));
            (void)m_layout.SetActivePanel(docs[i]->dock_id.as_ref());
            break;
        }
    }
}

void IdeApp::render(
    guikit::Context& ui,
    guikit::MainWindow* window,
    keel::StringRef backend_summary
) {
    m_session.poll();
    autoOpenPausedDebugFile();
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
                .auto_open_paused_file = &m_autoOpenPausedFile
            },
            IdeViewToggles{
                .show_files = &m_showFiles,
                .show_workspace = &m_showWorkspace,
                .show_command = &m_showCommand,
                .dark_theme = &m_darkTheme
            },
            IdeToolbarCallbacks{
                .on_new_script = [this]() {
                    m_editor.newUntitled();
                },
                .on_open_script = [this](keel::StringRef path) {
                    (void)m_editor.openFile(path);
                },
                .on_save_script = [this, window]() {
                    (void)m_editor.saveActiveDocument(window, [this]() {
                        m_folder.refresh();
                    });
                },
                .on_save_script_as = [this, window]() {
                    (void)m_editor.saveActiveDocumentAs(window, [this]() {
                        m_folder.refresh();
                    });
                },
                .on_select_engine_exe = [this](keel::StringRef exe_path) {
                    (void)startEngine(exe_path);
                },
                .on_restart_engine = [this]() {
                    (void)startEngine();
                },
                .on_exit = [this, window]() {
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
                }
            }
        );

        // ── 3. Central Docking Workspace (flat native tabs, zero nested TabBars) ─
        keel::Optional<keel::usize> pending_close_doc;
        keel::Optional<keel::usize> pending_close_var;

        if (auto dock = guikit::DockArea(ui, m_layout, {
            .sashSize = 5.0f,
            .minPaneSize = 140.0f,
            .tabStyle = guikit::TabBarStyle::Underline,
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Stretch
        })) {
            const keel::StringRef active_dock_id = dock.ActivePanelId();
            const keel::StringRef closed_dock_id = dock.ClosedPanelId();

            if (auto p_files = dock.Panel("files", m_showFiles, {
                .title = "Current Folder",
                .closable = true
            })) {
                m_folder.render(
                    ui,
                    m_session,
                    [this](keel::StringRef file_path) {
                        (void)m_editor.openFile(file_path);
                    },
                    [this](keel::StringRef script_path) {
                        if (m_editor.openFile(script_path)) {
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
                        m_inspector.openVariable(var_name);
                    },
                    [this](keel::StringRef deleted_name) {
                        m_inspector.closeVariable(deleted_name);
                    }
                );
            }

            // First-class script document tabs directly in DockArea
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
                    .closable = true
                });
                if (p_doc.Closed() || closed_dock_id == doc_id) {
                    pending_close_doc = i;
                } else if (p_doc) {
                    m_editor.renderDocument(ui, doc, m_session, window, [this]() {
                        m_folder.refresh();
                    });
                }
            }

            // First-class variable inspector tabs directly in DockArea
            const auto vars = m_inspector.documents();
            for (keel::usize i = 0u; i < vars.size(); ++i) {
                InspectorDocument& var_doc = *vars[i];
                const keel::StringRef var_id = var_doc.dock_id.as_ref();

                if (active_dock_id == var_id) {
                    m_inspector.setActiveIndex(keel::as<keel::i32>(i));
                }

                auto p_var = dock.Panel(var_id, {
                    .title = var_doc.root_name.as_ref(),
                    .closable = true
                });
                if (p_var.Closed() || closed_dock_id == var_id) {
                    pending_close_var = i;
                } else if (p_var) {
                    m_inspector.renderDocument(ui, var_doc, m_session);
                }
            }

            if (auto p_cmd = dock.Panel("command", m_showCommand, {
                .title = "Command Window",
                .closable = true
            })) {
                m_command.render(ui, m_session);
            }
        }

        if (pending_close_doc.has_value()) {
            const auto docs = m_editor.documents();
            if (*pending_close_doc < docs.size()) {
                (void)m_layout.RemovePanel(docs[*pending_close_doc]->dock_id.as_ref());
                m_editor.closeDocument(*pending_close_doc);
            }
        }
        if (pending_close_var.has_value()) {
            const auto vars = m_inspector.documents();
            if (*pending_close_var < vars.size()) {
                (void)m_layout.RemovePanel(vars[*pending_close_var]->dock_id.as_ref());
                m_inspector.closeDocument(*pending_close_var);
            }
        }

        // ── 4. Bottom Status Bar ────────────────────────────────────────────
        m_statusBar.render(ui, m_session, window, backend_summary);

        // ── 5. Virtual-FS Folder Picker Modal (Web / desktop fallback) ──────
        m_folderPicker.render(ui, [this](keel::StringRef selected_dir) {
            (void)m_session.setCwd(selected_dir);
            m_folder.refresh();
        });
    }
}

} // namespace numkit::ide
