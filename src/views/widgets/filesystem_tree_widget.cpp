#include <numkit/ide/views/widgets/filesystem_tree_widget.hpp>

#include <guikit/backend/system_dialogs.hpp>
#include <keel/format.h>
#include <keel/fs.h>
#include <numkit/ide/value_formatter.hpp>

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
    return ext.empty() ||
           keel::ascii_equals_ignore_case(ext, ".m") ||
           keel::ascii_equals_ignore_case(ext, ".nk") ||
           keel::ascii_equals_ignore_case(ext, ".txt") ||
           keel::ascii_equals_ignore_case(ext, ".csv") ||
           keel::ascii_equals_ignore_case(ext, ".md") ||
           keel::ascii_equals_ignore_case(ext, ".json");
}

[[nodiscard]] keel::String sanitizeFsVarStem(keel::StringRef raw) {
    keel::String out;
    out.reserve(raw.size() + 4u);
    for (keel::usize i = 0u; i < raw.size(); ++i) {
        const char c = raw[i];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '_';
        if (ok) {
            out.push_back(c);
        } else if (!out.empty() && out.back() != '_') {
            out.push_back('_');
        }
    }
    while (!out.empty() && out.back() == '_') {
        out.pop_back();
    }
    if (out.empty()) {
        return keel::String::from("h5");
    }
    if (out[0u] >= '0' && out[0u] <= '9') {
        return keel::format("h5_{}", out);
    }
    return out;
}

[[nodiscard]] keel::StringRef extensionBadge(keel::StringRef ext) noexcept {
    if (keel::ascii_equals_ignore_case(ext, ".m")) return "M";
    if (keel::ascii_equals_ignore_case(ext, ".nk")) return "NK";
    if (keel::ascii_equals_ignore_case(ext, ".mat")) return "MAT";
    if (keel::ascii_equals_ignore_case(ext, ".nde")) return "NDE";
    if (keel::ascii_equals_ignore_case(ext, ".h5") || keel::ascii_equals_ignore_case(ext, ".hdf5")) return "H5";
    if (keel::ascii_equals_ignore_case(ext, ".csv")) return "CSV";
    return {};
}

[[nodiscard]] keel::StringRef numkitTypeLabel(keel::StringRef ext) noexcept {
    if (keel::ascii_equals_ignore_case(ext, ".m")) return "M Script";
    if (keel::ascii_equals_ignore_case(ext, ".nk")) return "NK Script";
    if (keel::ascii_equals_ignore_case(ext, ".mat")) return "MAT Data";
    if (keel::ascii_equals_ignore_case(ext, ".nde")) return "NDE Data";
    if (keel::ascii_equals_ignore_case(ext, ".h5") || keel::ascii_equals_ignore_case(ext, ".hdf5")) return "HDF5 Data";
    return {};
}

[[nodiscard]] keel::usize numkitTypeGroupBucket(keel::StringRef name, bool is_dir) noexcept {
    if (is_dir) return 0u;
    const keel::StringRef ext = keel::path_extension(name);
    if (keel::ascii_equals_ignore_case(ext, ".m") || keel::ascii_equals_ignore_case(ext, ".nk")) return 1u;
    if (keel::ascii_equals_ignore_case(ext, ".mat") || isHdf5FileExtension(ext)) return 2u;
    if (keel::ascii_equals_ignore_case(ext, ".csv") ||
        keel::ascii_equals_ignore_case(ext, ".json") ||
        keel::ascii_equals_ignore_case(ext, ".txt") ||
        keel::ascii_equals_ignore_case(ext, ".md")) {
        return 3u;
    }
    return 4u;
}

[[nodiscard]] keel::StringRef numkitTypeGroupTitle(keel::usize bucket) noexcept {
    switch (bucket) {
        case 0u: return "Folders";
        case 1u: return "Scripts";
        case 2u: return "MAT & HDF5 Data";
        case 3u: return "Data & Text";
        default: return "Other Files";
    }
}

void migrateSearchPathOnRelocate(
    EngineSession& session,
    keel::StringRef old_path,
    keel::StringRef new_path
) {
    if (!session.hasSubtreeOnSearchPath(old_path)) {
        return;
    }
    const bool was_exact_path = session.isDirOnSearchPath(old_path);
    const auto active_list = session.isConnected()
        ? session.searchPaths()
        : session.configuredSearchPaths();
    const keel::String old_norm = keel::path_normalize(old_path);
    keel::usize subtree_hits = 0u;
    for (keel::usize pi = 0u; pi < active_list.size(); ++pi) {
        const keel::String cand_norm = keel::path_normalize(active_list[pi].as_ref());
        const bool match = (cand_norm == old_norm) ||
            keel::fs_is_strict_subpath(old_norm.as_ref(), cand_norm.as_ref()) ||
            keel::fs_same_file(old_norm.as_ref(), cand_norm.as_ref());
        if (match) {
            ++subtree_hits;
        }
    }
    const bool had_subfolders_path = (!was_exact_path) || (subtree_hits > 1u);
    keel::discard(session.removeSearchPath(old_path, true));
    if (keel::fs_is_dir(new_path)) {
        keel::discard(session.addSearchPath(new_path, had_subfolders_path));
    }
}

} // namespace

FilesystemTreeWidget::FilesystemTreeWidget() {
    m_explorer.SetInternalWatcherEnabled(false);
    m_explorer.SetPathRelocatedCallback([this](keel::StringRef old_path, keel::StringRef new_path, bool is_dir) {
        if (is_dir && m_activeSession != nullptr) {
            migrateSearchPathOnRelocate(*m_activeSession, old_path, new_path);
        }
        if (m_onPathRelocated) {
            m_onPathRelocated(old_path, new_path, is_dir);
        }
    });
    m_explorer.SetPathDeletedCallback([this](keel::StringRef deleted_path, bool is_dir) {
        if (is_dir && m_activeSession != nullptr && m_activeSession->hasSubtreeOnSearchPath(deleted_path)) {
            keel::discard(m_activeSession->removeSearchPath(deleted_path, true));
        }
        if (m_onPathDeleted) {
            m_onPathDeleted(deleted_path, is_dir);
        }
    });
}

FilesystemTreeWidget::~FilesystemTreeWidget() noexcept {
    if (m_alive) {
        *m_alive = false;
    }
}

void FilesystemTreeWidget::setSharedClipboard(
    guikit::FileClipboardData* shared_clip,
    ClipboardChangedCallback on_changed
) {
    m_explorer.SetSharedClipboard(shared_clip, keel::move(on_changed));
}

void FilesystemTreeWidget::setPathRelocatedCallback(PathRelocatedCallback on_relocated) {
    m_onPathRelocated = keel::move(on_relocated);
}

void FilesystemTreeWidget::setPathDeletedCallback(PathDeletedCallback on_deleted) {
    m_onPathDeleted = keel::move(on_deleted);
}

void FilesystemTreeWidget::render(
    guikit::Context& ui,
    EngineSession& session,
    OpenFileCallback on_open_file,
    RunScriptCallback on_run_script,
    bool modal_layout,
    keel::FunctionRef<void()> on_open_filesystem,
    keel::FunctionRef<void()> on_fs_mutated,
    keel::FunctionRef<void(keel::StringRef)> on_cwd_changed,
    keel::StringRef window_metrics_text,
    bool allow_virtual_file_transfer
) {
    m_activeSession = &session;
    if (m_pendingFsMutated) {
        m_pendingFsMutated = false;
        session.notifyLocalVfsMutated();
        m_explorer.Refresh();
        if (!m_pendingImportedReveal.empty()) {
            m_explorer.RevealFile(m_pendingImportedReveal.as_ref());
            m_pendingImportedReveal.clear();
        }
        if (on_fs_mutated) {
            on_fs_mutated();
        }
    }

    struct DeferredSearchPathAction {
        enum class Kind : keel::u8 {
            None = 0u,
            AddDir,
            AddSubfolders,
            RemoveDir,
            RemoveSubfolders,
            RunScript,
            OpenFile,
            DownloadFile,
            ImportToDir
        };
        Kind kind = Kind::None;
        keel::String path{};
    } pending;

    auto resolveVisual = [&session](
        keel::StringRef full_path,
        keel::StringRef name,
        bool is_dir,
        bool show_type_col,
        keel::Arena&
    ) -> guikit::FileExplorerItemVisual {
        guikit::FileExplorerItemVisual v{};
        v.typeGroupBucket = numkitTypeGroupBucket(name, is_dir);
        if (is_dir) {
            v.icon = guikit::Icon::Folder();
            if (session.isDirOnSearchPath(full_path)) {
                v.badge = "PATH";
            }
            return v;
        }
        const keel::StringRef ext = keel::path_extension(name);
        if (keel::ascii_equals_ignore_case(ext, ".m") || keel::ascii_equals_ignore_case(ext, ".nk")) {
            v.icon = guikit::Icon::Edit();
        } else if (keel::ascii_equals_ignore_case(ext, ".mat") || isHdf5FileExtension(ext)) {
            v.icon = guikit::Icon::Table();
        }
        if (!show_type_col) {
            v.badge = extensionBadge(ext);
        }
        v.typeLabel = numkitTypeLabel(ext);
        return v;
    };

    auto typeGroupTitleFn = [](keel::usize bucket) -> keel::StringRef {
        return numkitTypeGroupTitle(bucket);
    };

    auto initContentFn = [](keel::StringRef, keel::StringRef ext) -> keel::StringRef {
        return (keel::ascii_equals_ignore_case(ext, ".m") || keel::ascii_equals_ignore_case(ext, ".nk"))
            ? keel::StringRef("% New NumKit script\n")
            : keel::StringRef{};
    };

    auto isEditableFn = [](keel::StringRef, keel::StringRef ext) -> bool {
        return isEditableTextExtension(ext);
    };

    auto onActivateFn = [&session, &pending](keel::StringRef full_path, keel::StringRef ext) -> bool {
        if (isHdf5FileExtension(ext)) {
            pending.kind = DeferredSearchPathAction::Kind::OpenFile;
            pending.path = keel::String::from(full_path);
            return true;
        }
        if (keel::ascii_equals_ignore_case(ext, ".mat")) {
            if (session.isConnected()) {
                const keel::String esc = escapeMatlabSingleQuotes(full_path);
                keel::discard(session.eval(keel::format("load('{}');", esc).as_ref(), false));
            }
            return true;
        }
        return false;
    };

    auto onOpenFileFn = [&on_open_file](keel::StringRef full_path) {
        if (on_open_file) {
            on_open_file(full_path);
        }
    };

    auto onDirChangedFn = [&session, &on_cwd_changed](keel::StringRef new_dir) {
        const keel::String norm_target = keel::path_normalize(new_dir);
        if (session.isConnected()) {
            keel::discard(session.setCwd(norm_target.as_ref()));
        } else if (keel::fs_is_dir(norm_target.as_ref())) {
            session.setInitialCwd(norm_target.as_ref());
        }
        if (on_cwd_changed) {
            on_cwd_changed(norm_target.as_ref());
        }
    };

    const bool supports_vfs_transfer = allow_virtual_file_transfer;

    auto onExtendItemFn = [&session, &on_run_script, &pending, supports_vfs_transfer](
        guikit::MenuScope& menu,
        keel::StringRef full_path,
        keel::StringRef name,
        bool is_dir
    ) {
        if (is_dir) {
            if (supports_vfs_transfer) {
                if (menu.Item("Import Files Here...", {.icon = guikit::Icon::Plus()})) {
                    pending.kind = DeferredSearchPathAction::Kind::ImportToDir;
                    pending.path = keel::String::from(full_path);
                }
                menu.Separator();
            }
            const bool exact_on_path = session.isDirOnSearchPath(full_path);
            const bool any_on_path = session.hasSubtreeOnSearchPath(full_path);
            if (auto add_sub = menu.SubMenu("Add to Path", {.icon = guikit::Icon::Plus()})) {
                if (add_sub.Item("Selected Folder", {.checked = exact_on_path, .hasCheck = true})) {
                    pending.kind = DeferredSearchPathAction::Kind::AddDir;
                    pending.path = keel::String::from(full_path);
                }
                if (add_sub.Item("Selected Folder and Subfolders")) {
                    pending.kind = DeferredSearchPathAction::Kind::AddSubfolders;
                    pending.path = keel::String::from(full_path);
                }
            }
            if (auto rm_sub = menu.SubMenu("Remove from Path", {.disabled = !any_on_path})) {
                if (rm_sub.Item("Selected Folder", {.disabled = !exact_on_path})) {
                    pending.kind = DeferredSearchPathAction::Kind::RemoveDir;
                    pending.path = keel::String::from(full_path);
                }
                if (rm_sub.Item("Selected Folder and Subfolders", {.disabled = !any_on_path})) {
                    pending.kind = DeferredSearchPathAction::Kind::RemoveSubfolders;
                    pending.path = keel::String::from(full_path);
                }
            }
        } else {
            const keel::StringRef ext = keel::path_extension(name);
            if ((keel::ascii_equals_ignore_case(ext, ".m") || keel::ascii_equals_ignore_case(ext, ".nk")) &&
                on_run_script) {
                if (menu.Item("Run Script", {
                    .icon = guikit::Icon::Play(),
                    .disabled = !session.isConnected()
                })) {
                    pending.kind = DeferredSearchPathAction::Kind::RunScript;
                    pending.path = keel::String::from(full_path);
                }
            }
            if (isHdf5FileExtension(ext)) {
                if (menu.Item("Open in Inspector", {
                    .shortcut = "Enter",
                    .icon = guikit::Icon::Table()
                })) {
                    pending.kind = DeferredSearchPathAction::Kind::OpenFile;
                    pending.path = keel::String::from(full_path);
                }
                if (menu.Item("Load Metadata into Workspace (h5info)", {
                    .icon = guikit::Icon::Download(),
                    .disabled = !session.isConnected()
                })) {
                    const keel::String esc = escapeMatlabSingleQuotes(full_path);
                    const keel::String stem_var = sanitizeFsVarStem(keel::path_stem(full_path));
                    keel::discard(session.eval(keel::format("{}_info = h5info('{}');", stem_var, esc).as_ref(), false));
                }
            }
            if (keel::ascii_equals_ignore_case(ext, ".mat")) {
                if (menu.Item("Load into Workspace", {
                    .icon = guikit::Icon::Download(),
                    .disabled = !session.isConnected()
                })) {
                    const keel::String esc = escapeMatlabSingleQuotes(full_path);
                    keel::discard(session.eval(keel::format("load('{}');", esc).as_ref(), false));
                }
            }
            if (supports_vfs_transfer) {
                if (menu.Item("Download", {.icon = guikit::Icon::Download()})) {
                    pending.kind = DeferredSearchPathAction::Kind::DownloadFile;
                    pending.path = keel::String::from(full_path);
                }
            }
        }
    };

    auto onExtendBgFn = [&session, &pending, supports_vfs_transfer](guikit::MenuScope& menu, keel::StringRef root_dir) {
        if (supports_vfs_transfer) {
            if (menu.Item("Import Files...", {
                .icon = guikit::Icon::Plus(),
                .disabled = root_dir.empty()
            })) {
                pending.kind = DeferredSearchPathAction::Kind::ImportToDir;
                pending.path = keel::String::from(root_dir);
            }
            menu.Separator();
        }
        const bool root_exact_on_path = !root_dir.empty() && session.isDirOnSearchPath(root_dir);
        const bool root_any_on_path = !root_dir.empty() && session.hasSubtreeOnSearchPath(root_dir);
        if (auto add_root_sub = menu.SubMenu("Add Working Directory to Path", {
            .icon = guikit::Icon::Plus(),
            .disabled = root_dir.empty()
        })) {
            if (add_root_sub.Item("Working Directory", {.checked = root_exact_on_path, .hasCheck = true})) {
                pending.kind = DeferredSearchPathAction::Kind::AddDir;
                pending.path = keel::String::from(root_dir);
            }
            if (add_root_sub.Item("Working Directory and Subfolders")) {
                pending.kind = DeferredSearchPathAction::Kind::AddSubfolders;
                pending.path = keel::String::from(root_dir);
            }
        }
        if (auto rm_root_sub = menu.SubMenu("Remove Working Directory from Path", {
            .disabled = root_dir.empty() || !root_any_on_path
        })) {
            if (rm_root_sub.Item("Working Directory", {.disabled = !root_exact_on_path})) {
                pending.kind = DeferredSearchPathAction::Kind::RemoveDir;
                pending.path = keel::String::from(root_dir);
            }
            if (rm_root_sub.Item("Working Directory and Subfolders", {.disabled = !root_any_on_path})) {
                pending.kind = DeferredSearchPathAction::Kind::RemoveSubfolders;
                pending.path = keel::String::from(root_dir);
            }
        }
        menu.Separator();
    };

    guikit::FileExplorerOptions opts{};
    opts.windowLayout = modal_layout;
    opts.windowMetricsText = window_metrics_text;
    opts.defaultNewFileStem = "script";
    opts.defaultNewFileExt = ".m";
    opts.alwaysNumberNewFile = true;
    opts.newFilePlaceholder = "script1.m";
    opts.openFolderLabel = "Open Folder as CWD";
    opts.openFileLabel = "Open in Editor";
    opts.openRootInExplorerLabel = "Open Working Directory in Explorer";
    opts.openRootSurfaceLabel = (!modal_layout && on_open_filesystem) ? keel::StringRef("Open Filesystem") : keel::StringRef{};
    opts.resolveItemVisual = resolveVisual;
    opts.resolveTypeGroupTitle = typeGroupTitleFn;
    opts.initialNewFileContent = initContentFn;
    opts.isEditableFile = isEditableFn;
    opts.onActivateFile = onActivateFn;
    opts.onOpenFile = onOpenFileFn;
    opts.onDirectoryChanged = onDirChangedFn;
    if (on_open_filesystem) {
        opts.onOpenRootSurface = on_open_filesystem;
    }
    if (on_fs_mutated) {
        opts.onFilesystemMutated = on_fs_mutated;
    }
    opts.onExtendItemOpenMenu = onExtendItemFn;
    opts.onExtendBackgroundTopMenu = onExtendBgFn;

    m_explorer.Render(ui, session.cwd(), opts);

    switch (pending.kind) {
        case DeferredSearchPathAction::Kind::AddDir:
            keel::discard(session.addSearchPath(pending.path.as_ref(), false));
            break;
        case DeferredSearchPathAction::Kind::AddSubfolders:
            keel::discard(session.addSearchPath(pending.path.as_ref(), true));
            break;
        case DeferredSearchPathAction::Kind::RemoveDir:
            keel::discard(session.removeSearchPath(pending.path.as_ref(), false));
            break;
        case DeferredSearchPathAction::Kind::RemoveSubfolders:
            keel::discard(session.removeSearchPath(pending.path.as_ref(), true));
            break;
        case DeferredSearchPathAction::Kind::RunScript:
            if (on_run_script) {
                on_run_script(pending.path.as_ref());
            }
            break;
        case DeferredSearchPathAction::Kind::OpenFile:
            if (on_open_file) {
                on_open_file(pending.path.as_ref());
            }
            break;
        case DeferredSearchPathAction::Kind::DownloadFile:
            keel::discard(guikit::DownloadVirtualFileToHost(ui, pending.path.as_ref()));
            break;
        case DeferredSearchPathAction::Kind::ImportToDir: {
            keel::Arc<bool> alive = m_alive;
            FilesystemTreeWidget* self = this;
            guikit::Context* ui_ptr = &ui;
            guikit::ImportVirtualFilesAsync(
                ui,
                pending.path.as_ref(),
                {},
                true,
                [alive, self, ui_ptr](guikit::FileDialogResult res) {
                    if (!*alive || !res.accepted || res.paths.empty()) {
                        return;
                    }
                    guikit::SyncVirtualFilesystem(*ui_ptr);
                    self->m_pendingImportedReveal = res.paths[0u].clone();
                    self->m_pendingFsMutated = true;
                    ui_ptr->RequestRepaint(2);
                }
            );
            break;
        }
        case DeferredSearchPathAction::Kind::None:
        default:
            break;
    }

    m_activeSession = nullptr;
}

} // namespace numkit::ide
