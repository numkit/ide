#include <numkit/ide/views/current_folder_panel.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/views/tree_view.hpp>
#include <keel/algo.h>
#include <keel/format.h>
#include <keel/fs.h>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::String escapeMatlabSingleQuotes(keel::StringRef s) {
    keel::String out;
    out.reserve(s.size() + 4u);
    for (keel::usize i = 0u; i < s.size(); ++i) {
        if (s[i] == '\'') {
            out.append("''");
        } else {
            const char ch[2] = {s[i], '\0'};
            out.append(ch);
        }
    }
    return out;
}

[[nodiscard]] bool isEditableTextExtension(keel::StringRef ext) noexcept {
    return ext == ".m" || ext == ".nk" || ext == ".txt" || ext == ".csv" ||
           ext == ".md" || ext == ".json";
}

[[nodiscard]] keel::StringRef extensionBadge(keel::StringRef ext) noexcept {
    if (ext == ".m" || ext == ".nk") return "M";
    if (ext == ".mat") return "MAT";
    if (ext == ".csv") return "CSV";
    return {};
}

void collectAndSortEntries(keel::StringRef dir_path, keel::Array<keel::Arc<CachedDirNode>>& out) {
    out.clear();
    if (dir_path.empty() || !keel::fs_is_dir(dir_path)) {
        return;
    }

    (void)keel::fs_read_dir(dir_path, [&](const keel::DirEntry& ent) -> bool {
        if (ent.name == "." || ent.name == "..") return true;
        auto node = keel::make_arc<CachedDirNode>();
        node->name = keel::String::from(ent.name);
        node->full_path = keel::path_normalize(ent.full_path);
        node->is_dir = ent.is_dir;
        node->expanded = false;
        node->loaded = !ent.is_dir;
        out.push_back(keel::move(node));
        return true;
    });

    keel::sort(out.begin(), out.end(), [](const keel::Arc<CachedDirNode>& a, const keel::Arc<CachedDirNode>& b) {
        if (a->is_dir != b->is_dir) {
            return a->is_dir;
        }
        return a->name < b->name;
    });
}

} // namespace

void CurrentFolderPanel::populateDirectory(CachedDirNode& dir_node) const {
    collectAndSortEntries(dir_node.full_path.as_ref(), dir_node.children);
    dir_node.loaded = true;
}

void CurrentFolderPanel::syncToCwd(keel::StringRef cwd) {
    keel::String norm = cwd.empty() ? keel::String{} : keel::path_normalize(cwd);
    if (norm.empty()) {
        if (auto cur = keel::fs_current_dir(); cur.is_ok()) {
            norm = keel::path_normalize(cur.value().as_ref());
        }
    }
    if (norm != m_rootPath || m_needsReload) {
        m_rootPath = norm.clone();
        m_pathInput = norm.clone();
        collectAndSortEntries(m_rootPath.as_ref(), m_rootChildren);
        m_needsReload = false;
    }
}

void CurrentFolderPanel::render(
    guikit::Context& ui,
    EngineSession& session,
    guikit::MainWindow* window,
    OpenFileCallback on_open_file,
    RunScriptCallback on_run_script
) {
    if (m_syncedCwdRev != session.cwdRevision() || m_needsReload || m_rootPath.empty()) {
        m_syncedCwdRev = session.cwdRevision();
        syncToCwd(session.cwd());
    }

    struct PendingAction {
        enum class Kind : keel::u8 { None = 0, SetCwd, OpenFile, RunFile, LoadMat, StartRename, DeletePath };
        Kind kind = Kind::None;
        keel::String path{};
        keel::String name{};
        bool is_dir = false;
    } action;

    if (auto root = guikit::Column(ui, {
        .gap = 6.0f,
        .padding = guikit::Padding::All(6.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        // ── 1. Folder Path Bar ──────────────────────────────────────────────
        if (auto nav_row = guikit::Row(ui, {.gap = 4.0f, .align = guikit::Alignment::Center})) {
            if (guikit::Button(ui, {
                .icon = guikit::Icon::ArrowUp(),
                .square = true,
                .tooltip = "Parent folder",
                .disabled = m_rootPath.empty(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Outline
            })) {
                const keel::StringRef parent = keel::path_dirname(m_rootPath.as_ref());
                if (!parent.empty() && parent != m_rootPath.as_ref()) {
                    action.kind = PendingAction::Kind::SetCwd;
                    action.path = keel::String::from(parent);
                }
            }

            const guikit::Response p_res = guikit::InputField(ui, m_pathInput, {
                .placeholder = "Working directory...",
                .size = guikit::UiSize::Sm,
                .width = guikit::SizeMode::Stretch
            });
            if (p_res.submitted && !m_pathInput.empty()) {
                action.kind = PendingAction::Kind::SetCwd;
                action.path = m_pathInput.clone();
            }

            if (window != nullptr) {
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::Folder(),
                    .square = true,
                    .tooltip = "Browse folder...",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline
                })) {
                    guikit::FileDialogOptions fopts;
                    fopts.kind = guikit::FileDialogKind::SelectFolder;
                    fopts.title = "Choose Current Folder";
                    fopts.defaultPath = m_rootPath.as_ref();
                    const guikit::FileDialogResult res = window->ShowFileDialog(fopts);
                    if (res.accepted && !res.paths.empty()) {
                        action.kind = PendingAction::Kind::SetCwd;
                        action.path = res.paths[0u].clone();
                    }
                }
            }
        }

        if (auto act_row = guikit::Row(ui, {.gap = 4.0f, .align = guikit::Alignment::Center})) {
            if (guikit::Button(ui, {
                .text = "New Script",
                .icon = guikit::Icon::Plus(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Soft,
                .variant = guikit::UiVariant::Primary
            })) {
                m_newFileName = keel::String::from("script1.m");
                m_errorMsg.clear();
                m_newFileOpen = true;
            }
            guikit::Spacer(ui);
            if (guikit::Button(ui, {
                .icon = guikit::Icon::Refresh(),
                .square = true,
                .tooltip = "Refresh folder",
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                m_needsReload = true;
            }
        }

        if (!m_errorMsg.empty()) {
            guikit::Tag(ui, m_errorMsg.as_ref(), {
                .size = guikit::UiSize::Sm,
                .variant = guikit::UiVariant::Danger
            });
        }

        // ── 2. Virtualized Directory Tree ───────────────────────────────────
        guikit::TreeViewOptions tv_opts;
        tv_opts.guides = guikit::TreeGuides::Connected;
        tv_opts.searchable = true;
        tv_opts.filterText = m_filter;
        tv_opts.searchPlaceholder = "Filter files...";
        tv_opts.size = guikit::UiSize::Sm;
        tv_opts.width = guikit::SizeMode::Stretch;
        tv_opts.height = guikit::SizeMode::Stretch;

        if (auto tree = guikit::TreeView(ui, tv_opts)) {
            auto emitNodes = [&](auto& self_fn, keel::Array<keel::Arc<CachedDirNode>>& nodes) -> void {
                for (keel::usize i = 0u; i < nodes.size(); ++i) {
                    CachedDirNode& node = *nodes[i];
                    auto scope_id = ui.IdScope(node.full_path.as_ref());

                    if (node.is_dir) {
                        guikit::TreeItemScope item = tree.Item(node.expanded, node.name.as_ref(), {
                            .icon = guikit::Icon::Folder(),
                            .forceBranch = true
                        });
                        if (item->doubleClicked) {
                            action.kind = PendingAction::Kind::SetCwd;
                            action.path = node.full_path.clone();
                        }
                        if (auto menu = guikit::ContextMenuOnRightClick(ui, item.GetResponse())) {
                            if (menu.Item("Open Folder as CWD", {.icon = guikit::Icon::Folder()})) {
                                action.kind = PendingAction::Kind::SetCwd;
                                action.path = node.full_path.clone();
                            }
                            if (menu.Item("Rename...", {.icon = guikit::Icon::Edit()})) {
                                action.kind = PendingAction::Kind::StartRename;
                                action.path = node.full_path.clone();
                                action.name = node.name.clone();
                                action.is_dir = true;
                            }
                        }
                        if (item) {
                            if (!node.loaded) {
                                populateDirectory(node);
                            }
                            self_fn(self_fn, node.children);
                        }
                    } else {
                        const keel::StringRef ext = keel::path_extension(node.name.as_ref());
                        guikit::TreeItemScope leaf = tree.Leaf(node.name.as_ref(), {
                            .badge = extensionBadge(ext),
                            .icon = (ext == ".m" || ext == ".nk") ? guikit::Icon::Edit() : guikit::Icon{}
                        });
                        if (leaf->doubleClicked) {
                            if (ext == ".mat") {
                                action.kind = PendingAction::Kind::LoadMat;
                                action.path = node.full_path.clone();
                            } else if (isEditableTextExtension(ext) || ext.empty()) {
                                action.kind = PendingAction::Kind::OpenFile;
                                action.path = node.full_path.clone();
                            }
                        }
                        if (auto menu = guikit::ContextMenuOnRightClick(ui, leaf.GetResponse())) {
                            if (menu.Item("Open in Editor", {.icon = guikit::Icon::Edit()})) {
                                action.kind = PendingAction::Kind::OpenFile;
                                action.path = node.full_path.clone();
                            }
                            if ((ext == ".m" || ext == ".nk") && on_run_script) {
                                if (menu.Item("Run Script", {.icon = guikit::Icon::Play()})) {
                                    action.kind = PendingAction::Kind::RunFile;
                                    action.path = node.full_path.clone();
                                }
                            }
                            if (menu.Item("Rename...", {.icon = guikit::Icon::Edit()})) {
                                action.kind = PendingAction::Kind::StartRename;
                                action.path = node.full_path.clone();
                                action.name = node.name.clone();
                                action.is_dir = false;
                            }
                            menu.Separator();
                            if (menu.Item("Delete File", {.icon = guikit::Icon::Trash(), .variant = guikit::UiVariant::Danger})) {
                                action.kind = PendingAction::Kind::DeletePath;
                                action.path = node.full_path.clone();
                            }
                        }
                    }
                }
            };

            emitNodes(emitNodes, m_rootChildren);
        }

        // ── 3. Modals (New Script / Rename) ─────────────────────────────────
        if (m_newFileOpen) {
            if (auto modal = guikit::Modal(ui, m_newFileOpen)) {
                if (auto card = guikit::Card(ui, {
                    .gap = 10.0f,
                    .padding = guikit::Padding::All(16.0f),
                    .width = 340.0f,
                    .surface = guikit::SurfaceRole::Raised
                })) {
                    guikit::Heading(ui, {.label = "Create New Script"});
                    const guikit::Response r = guikit::InputField(ui, m_newFileName, {
                        .placeholder = "filename.m",
                        .selectAllOnFocus = true
                    });
                    bool create = r.submitted;
                    if (auto row = guikit::Row(ui, {.gap = 8.0f, .justify = guikit::Justify::End})) {
                        if (guikit::Button(ui, "Cancel", {.style = guikit::ButtonStyle::Ghost})) {
                            m_newFileOpen = false;
                        }
                        if (guikit::Button(ui, "Create", {.disabled = m_newFileName.empty(), .variant = guikit::UiVariant::Primary})) {
                            create = true;
                        }
                    }
                    if (create && !m_newFileName.empty() && !m_rootPath.empty()) {
                        keel::String full = keel::path_join(m_rootPath.as_ref(), m_newFileName.as_ref());
                        if (!keel::fs_exists(full)) {
                            const keel::Error err = keel::fs_write_text(full.as_ref(), "% New NumKit script\n");
                            if (!err.is_ok()) {
                                m_errorMsg = keel::String::from("Failed to create file");
                            }
                        }
                        m_needsReload = true;
                        m_newFileOpen = false;
                        if (on_open_file && keel::fs_exists(full)) {
                            on_open_file(full.as_ref());
                        }
                    }
                }
            }
        }

        if (m_renameOpen) {
            if (auto modal = guikit::Modal(ui, m_renameOpen)) {
                if (auto card = guikit::Card(ui, {
                    .gap = 10.0f,
                    .padding = guikit::Padding::All(16.0f),
                    .width = 340.0f,
                    .surface = guikit::SurfaceRole::Raised
                })) {
                    guikit::Heading(ui, {.label = ui.Format("Rename '{}'", m_renameOldName)});
                    const guikit::Response r = guikit::InputField(ui, m_renameNewName, {
                        .placeholder = "New name...",
                        .selectAllOnFocus = true
                    });
                    bool commit = r.submitted;
                    if (auto row = guikit::Row(ui, {.gap = 8.0f, .justify = guikit::Justify::End})) {
                        if (guikit::Button(ui, "Cancel", {.style = guikit::ButtonStyle::Ghost})) {
                            m_renameOpen = false;
                        }
                        if (guikit::Button(ui, "Rename", {.disabled = m_renameNewName.empty(), .variant = guikit::UiVariant::Primary})) {
                            commit = true;
                        }
                    }
                    if (commit && !m_renameNewName.empty()) {
                        const keel::StringRef dir = keel::path_dirname(m_renameOldPath.as_ref());
                        const keel::String dst = keel::path_join(dir, m_renameNewName.as_ref());
                        const keel::Error err = keel::fs_rename(m_renameOldPath.as_ref(), dst.as_ref());
                        if (!err.is_ok()) {
                            m_errorMsg = keel::String::from("Rename failed");
                        } else {
                            m_errorMsg.clear();
                            m_needsReload = true;
                        }
                        m_renameOpen = false;
                    }
                }
            }
        }
    }

    // Apply deferred action safely outside tree iteration
    switch (action.kind) {
        case PendingAction::Kind::SetCwd:
            (void)session.setCwd(action.path.as_ref());
            m_needsReload = true;
            break;
        case PendingAction::Kind::OpenFile:
            if (on_open_file) {
                on_open_file(action.path.as_ref());
            }
            break;
        case PendingAction::Kind::RunFile:
            if (on_run_script) {
                on_run_script(action.path.as_ref());
            }
            break;
        case PendingAction::Kind::LoadMat: {
            const keel::String esc = escapeMatlabSingleQuotes(action.path.as_ref());
            (void)session.eval(keel::format("load('{}');", esc).as_ref(), false);
            break;
        }
        case PendingAction::Kind::StartRename:
            m_renameOldPath = keel::move(action.path);
            m_renameOldName = keel::move(action.name);
            m_renameNewName = m_renameOldName.clone();
            m_renameOpen = true;
            break;
        case PendingAction::Kind::DeletePath: {
            const keel::Error err = keel::fs_remove(action.path.as_ref());
            if (!err.is_ok()) {
                m_errorMsg = keel::String::from("Delete failed");
            } else {
                m_errorMsg.clear();
                m_needsReload = true;
            }
            break;
        }
        case PendingAction::Kind::None:
        default:
            break;
    }
}

} // namespace numkit::ide
