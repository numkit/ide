#include <numkit/ide/views/panels/current_folder_panel.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/views/tree_view.hpp>
#include <keel/algo.h>
#include <keel/arena.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/process.h>

namespace numkit::ide {

namespace {

[[nodiscard]] char toLowerAscii(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? keel::as<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] char toUpperAscii(char c) noexcept {
    return (c >= 'a' && c <= 'z') ? keel::as<char>(c - 'a' + 'A') : c;
}

[[nodiscard]] keel::i32 compareCaseInsensitive(keel::StringRef a, keel::StringRef b) noexcept {
    const keel::usize n = (a.size() < b.size()) ? a.size() : b.size();
    for (keel::usize i = 0u; i < n; ++i) {
        const keel::u8 ca = keel::as<keel::u8>(toLowerAscii(a[i]));
        const keel::u8 cb = keel::as<keel::u8>(toLowerAscii(b[i]));
        if (ca != cb) {
            return (ca < cb) ? -1 : 1;
        }
    }
    if (a.size() != b.size()) {
        return (a.size() < b.size()) ? -1 : 1;
    }
    if (a != b) {
        return (a < b) ? -1 : 1;
    }
    return 0;
}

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

[[nodiscard]] keel::StringRef formatFileSize(keel::u64 bytes, bool is_dir, keel::Arena& arena) {
    if (is_dir) {
        return {};
    }
    if (bytes < 1024ULL) {
        return keel::format_arena(arena, "{} B", bytes);
    }
    if (bytes < 1024ULL * 1024ULL) {
        return keel::format_arena(arena, "{:.1f} KB", keel::as<keel::f64>(bytes) / 1024.0);
    }
    if (bytes < 1024ULL * 1024ULL * 1024ULL) {
        return keel::format_arena(arena, "{:.1f} MB", keel::as<keel::f64>(bytes) / (1024.0 * 1024.0));
    }
    return keel::format_arena(arena, "{:.2f} GB", keel::as<keel::f64>(bytes) / (1024.0 * 1024.0 * 1024.0));
}

[[nodiscard]] keel::StringRef formatMtimeUtc(keel::i64 mtime_ns, keel::Arena& arena) {
    if (mtime_ns <= 0) {
        return "-";
    }
    const keel::i64 total_sec = mtime_ns / 1000000000LL;
    keel::i64 days = total_sec / 86400LL;
    keel::i64 rem_sec = total_sec % 86400LL;
    if (rem_sec < 0) {
        rem_sec += 86400LL;
        --days;
    }

    // Howard Hinnant civil_from_days (proleptic Gregorian)
    const keel::i64 z = days + 719468LL;
    const keel::i64 era = ((z >= 0) ? z : (z - 146096LL)) / 146097LL;
    const keel::u64 doe = keel::as<keel::u64>(z - era * 146097LL);
    const keel::u64 yoe = (doe - doe / 1460ULL + doe / 36524ULL - doe / 146096ULL) / 365ULL;
    keel::i64 y = keel::as<keel::i64>(yoe) + era * 400LL;
    const keel::u64 doy = doe - (365ULL * yoe + yoe / 4ULL - yoe / 100ULL);
    const keel::u64 mp = (5ULL * doy + 2ULL) / 153ULL;
    const keel::u32 d = keel::as<keel::u32>(doy - (153ULL * mp + 2ULL) / 5ULL + 1ULL);
    const keel::u32 m = keel::as<keel::u32>((mp < 10ULL) ? (mp + 3ULL) : (mp - 9ULL));
    if (m <= 2u) {
        ++y;
    }
    const keel::u32 hh = keel::as<keel::u32>(rem_sec / 3600LL);
    const keel::u32 mm = keel::as<keel::u32>((rem_sec % 3600LL) / 60LL);
    return keel::format_arena(arena, "{:04}-{:02}-{:02} {:02}:{:02}", y, m, d, hh, mm);
}

[[nodiscard]] keel::StringRef formatFileType(keel::StringRef name, bool is_dir, keel::Arena& arena) {
    if (is_dir) {
        return "Folder";
    }
    const keel::StringRef ext = keel::path_extension(name);
    if (ext.empty() || ext == ".") {
        return "File";
    }
    if (compareCaseInsensitive(ext, ".m") == 0) return "M Script";
    if (compareCaseInsensitive(ext, ".nk") == 0) return "NK Script";
    if (compareCaseInsensitive(ext, ".mat") == 0) return "MAT Data";
    if (compareCaseInsensitive(ext, ".csv") == 0) return "CSV";
    if (compareCaseInsensitive(ext, ".json") == 0) return "JSON";
    if (compareCaseInsensitive(ext, ".md") == 0) return "Markdown";
    if (compareCaseInsensitive(ext, ".txt") == 0) return "Text";

    const keel::StringRef raw = (ext[0] == '.') ? ext.substr(1u) : ext;
    char upper_buf[16]{};
    const keel::usize copy_n = (raw.size() < 15u) ? raw.size() : 15u;
    for (keel::usize i = 0u; i < copy_n; ++i) {
        upper_buf[i] = toUpperAscii(raw[i]);
    }
    upper_buf[copy_n] = '\0';
    return keel::format_arena(arena, "{}", keel::StringRef(upper_buf, copy_n));
}

[[nodiscard]] bool isHiddenEntry(keel::StringRef name) noexcept {
    return !name.empty() && name[0] == '.';
}

[[nodiscard]] bool compareNodes(
    const CachedDirNode& a,
    const CachedDirNode& b,
    FolderSortKey sort_key,
    bool sort_asc
) noexcept {
    // Folders always precede files regardless of sort column or direction
    if (a.is_dir != b.is_dir) {
        return a.is_dir;
    }

    keel::i32 cmp = 0;
    switch (sort_key) {
        case FolderSortKey::DateModified:
            if (a.mtime_ns != b.mtime_ns) {
                cmp = (a.mtime_ns < b.mtime_ns) ? -1 : 1;
            }
            break;
        case FolderSortKey::Type:
            if (!a.is_dir) {
                cmp = compareCaseInsensitive(
                    keel::path_extension(a.name.as_ref()),
                    keel::path_extension(b.name.as_ref())
                );
            }
            break;
        case FolderSortKey::Size:
            if (!a.is_dir && a.size_bytes != b.size_bytes) {
                cmp = (a.size_bytes < b.size_bytes) ? -1 : 1;
            }
            break;
        case FolderSortKey::Name:
        default:
            break;
    }

    if (cmp == 0) {
        cmp = compareCaseInsensitive(a.name.as_ref(), b.name.as_ref());
    }
    return sort_asc ? (cmp < 0) : (cmp > 0);
}

[[nodiscard]] keel::usize classifyGroupBucket(const CachedDirNode& n, FolderGroupMode mode) noexcept {
    if (mode == FolderGroupMode::Type) {
        if (n.is_dir) return 0u;
        const keel::StringRef ext = keel::path_extension(n.name.as_ref());
        if (compareCaseInsensitive(ext, ".m") == 0 || compareCaseInsensitive(ext, ".nk") == 0) {
            return 1u;
        }
        if (compareCaseInsensitive(ext, ".mat") == 0) {
            return 2u;
        }
        if (compareCaseInsensitive(ext, ".csv") == 0 ||
            compareCaseInsensitive(ext, ".json") == 0 ||
            compareCaseInsensitive(ext, ".txt") == 0 ||
            compareCaseInsensitive(ext, ".md") == 0) {
            return 3u;
        }
        return 4u;
    }
    if (mode == FolderGroupMode::Size) {
        if (n.is_dir) return 0u;
        if (n.size_bytes == 0ULL) return 1u;
        if (n.size_bytes < 100ULL * 1024ULL) return 2u;
        if (n.size_bytes < 10ULL * 1024ULL * 1024ULL) return 3u;
        return 4u;
    }
    return 0u;
}

[[nodiscard]] keel::StringRef groupBucketTitle(FolderGroupMode mode, keel::usize bucket) noexcept {
    if (mode == FolderGroupMode::Type) {
        switch (bucket) {
            case 0u: return "Folders";
            case 1u: return "Scripts";
            case 2u: return "MAT Data";
            case 3u: return "Data & Text";
            default: return "Other Files";
        }
    }
    switch (bucket) {
        case 0u: return "Folders";
        case 1u: return "Empty (0 B)";
        case 2u: return "Small (< 100 KB)";
        case 3u: return "Medium (100 KB - 10 MB)";
        default: return "Large (> 10 MB)";
    }
}

void openInSystemFileManager(keel::StringRef path, bool select_item) {
    if (path.empty()) {
        return;
    }
#if defined(_WIN32)
    keel::String win_path = keel::String::from(path);
    for (keel::usize i = 0u; i < win_path.size(); ++i) {
        if (win_path[i] == '/') {
            win_path[i] = '\\';
        }
    }
    if (select_item) {
        const keel::String sel_arg = keel::format("/select,{}", win_path);
        const keel::StringRef argv[2] = {"explorer.exe", sel_arg.as_ref()};
        (void)keel::ChildProcess::spawn(keel::ArrayRef<keel::StringRef>(argv, 2u));
    } else {
        const keel::StringRef argv[2] = {"explorer.exe", win_path.as_ref()};
        (void)keel::ChildProcess::spawn(keel::ArrayRef<keel::StringRef>(argv, 2u));
    }
#elif defined(__APPLE__)
    if (select_item) {
        const keel::StringRef argv[3] = {"open", "-R", path};
        (void)keel::ChildProcess::spawn(keel::ArrayRef<keel::StringRef>(argv, 3u));
    } else {
        const keel::StringRef argv[2] = {"open", path};
        (void)keel::ChildProcess::spawn(keel::ArrayRef<keel::StringRef>(argv, 2u));
    }
#else
    const keel::StringRef dir_target = select_item ? keel::path_dirname(path) : path;
    const keel::StringRef eff_target = dir_target.empty() ? path : dir_target;
    const keel::StringRef argv[2] = {"xdg-open", eff_target};
    (void)keel::ChildProcess::spawn(keel::ArrayRef<keel::StringRef>(argv, 2u));
#endif
}

void collectEntries(keel::StringRef dir_path, keel::Array<keel::Arc<CachedDirNode>>& out) {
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
        if (auto st = keel::fs_stat(node->full_path.as_ref()); st.is_ok()) {
            node->size_bytes = st.value().size;
            node->mtime_ns = st.value().mtime_ns;
        }
        out.push_back(keel::move(node));
        return true;
    });

    keel::sort(out.begin(), out.end(), [](const keel::Arc<CachedDirNode>& a, const keel::Arc<CachedDirNode>& b) {
        return compareNodes(*a, *b, FolderSortKey::Name, true);
    });
}

void gatherExpandedDirs(
    const keel::Array<keel::Arc<CachedDirNode>>& nodes,
    keel::Array<keel::String>& out_paths
) {
    for (keel::usize i = 0u; i < nodes.size(); ++i) {
        const CachedDirNode& n = *nodes[i];
        if (n.is_dir && n.expanded) {
            out_paths.push_back(n.full_path.clone());
            gatherExpandedDirs(n.children, out_paths);
        }
    }
}

[[nodiscard]] bool containsPath(const keel::Array<keel::String>& paths, keel::StringRef target) noexcept {
    for (keel::usize i = 0u; i < paths.size(); ++i) {
        if (paths[i].as_ref() == target) {
            return true;
        }
    }
    return false;
}

void restoreExpandedDirs(
    keel::Array<keel::Arc<CachedDirNode>>& nodes,
    const keel::Array<keel::String>& expanded_paths
) {
    for (keel::usize i = 0u; i < nodes.size(); ++i) {
        CachedDirNode& n = *nodes[i];
        if (n.is_dir && containsPath(expanded_paths, n.full_path.as_ref())) {
            n.expanded = true;
            collectEntries(n.full_path.as_ref(), n.children);
            n.loaded = true;
            restoreExpandedDirs(n.children, expanded_paths);
        }
    }
}

} // namespace

void CurrentFolderPanel::populateDirectory(CachedDirNode& dir_node) const {
    collectEntries(dir_node.full_path.as_ref(), dir_node.children);
    dir_node.loaded = true;
}

void CurrentFolderPanel::reloadRootPreservingExpansion(keel::StringRef extra_expand_path) {
    keel::Array<keel::String> expanded_paths;
    gatherExpandedDirs(m_rootChildren, expanded_paths);
    if (!extra_expand_path.empty() && !containsPath(expanded_paths, extra_expand_path)) {
        expanded_paths.push_back(keel::path_normalize(extra_expand_path));
    }
    collectEntries(m_rootPath.as_ref(), m_rootChildren);
    if (!expanded_paths.empty()) {
        restoreExpandedDirs(m_rootChildren, expanded_paths);
    }
    m_needsReload = false;
}

void CurrentFolderPanel::syncToCwd(keel::StringRef cwd) {
    keel::String norm = cwd.empty() ? keel::String{} : keel::path_normalize(cwd);
    if (norm.empty()) {
        if (auto cur = keel::fs_current_dir(); cur.is_ok()) {
            norm = keel::path_normalize(cur.value().as_ref());
        }
    }
    if (norm != m_rootPath) {
        m_rootPath = norm.clone();
        collectEntries(m_rootPath.as_ref(), m_rootChildren);
        m_needsReload = false;
    } else if (m_needsReload) {
        reloadRootPreservingExpansion();
    }
}

void CurrentFolderPanel::syncToCwdIfNeeded(const EngineSession& session) {
    if (m_syncedCwdRev != session.cwdRevision() || m_needsReload || m_rootPath.empty()) {
        m_syncedCwdRev = session.cwdRevision();
        syncToCwd(session.cwd());
    }
}

void CurrentFolderPanel::render(
    guikit::Context& ui,
    EngineSession& session,
    OpenFileCallback on_open_file,
    RunScriptCallback on_run_script
) {
    syncToCwdIfNeeded(session);

    struct PendingAction {
        enum class Kind : keel::u8 {
            None = 0,
            SetCwd,
            OpenFile,
            RunFile,
            LoadMat,
            StartNewFile,
            StartNewFolder,
            StartRename,
            DeletePath,
            OpenExplorerDir,
            RevealExplorerItem,
            CopyPath
        };
        Kind kind = Kind::None;
        keel::String path{};
        keel::String name{};
        bool is_dir = false;
    } action;

    auto emitViewSubmenus = [&](guikit::MenuScope& menu, keel::StringRef sort_label) {
        if (auto show_sub = menu.SubMenu("Show")) {
            (void)show_sub.Checkbox("Date Modified", m_showDateModified, {.keepOpen = true});
            (void)show_sub.Checkbox("Type", m_showType, {.keepOpen = true});
            (void)show_sub.Checkbox("Size", m_showSize, {.keepOpen = true});
            show_sub.Separator();
            (void)show_sub.Checkbox("Hidden Files", m_showHiddenFiles, {.keepOpen = true});
        }
        if (auto sort_sub = menu.SubMenu(sort_label)) {
            (void)sort_sub.Radio("Name", m_sortKey, FolderSortKey::Name);
            (void)sort_sub.Radio("Date Modified", m_sortKey, FolderSortKey::DateModified);
            (void)sort_sub.Radio("Type", m_sortKey, FolderSortKey::Type);
            (void)sort_sub.Radio("Size", m_sortKey, FolderSortKey::Size);
            sort_sub.Separator();
            (void)sort_sub.Radio("Ascending", m_sortAsc, true);
            (void)sort_sub.Radio("Descending", m_sortAsc, false);
        }
        if (auto grp_sub = menu.SubMenu("Group By")) {
            if (grp_sub.Item("Stop Grouping", {.disabled = (m_groupMode == FolderGroupMode::None)})) {
                m_groupMode = FolderGroupMode::None;
            }
            grp_sub.Separator();
            (void)grp_sub.Radio("Type", m_groupMode, FolderGroupMode::Type);
            (void)grp_sub.Radio("Size", m_groupMode, FolderGroupMode::Size);
        }
    };

    if (auto root = guikit::Column(ui, {
        .gap = 6.0f,
        .padding = guikit::Padding::All(6.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        // ── 1. Unified Compact Filter + File/Folder/Refresh/View Actions ────
        if (auto top_row = guikit::Row(ui, {
            .gap = 3.0f,
            .align = guikit::Alignment::Center,
            .width = guikit::SizeMode::Stretch
        })) {
            guikit::InputFieldOptions filter_opts;
            filter_opts.placeholder = "Filter files...";
            filter_opts.prefix.icon = guikit::Icon::Search();
            filter_opts.clearable = true;
            filter_opts.size = guikit::UiSize::Sm;
            filter_opts.width = guikit::SizeMode::Stretch;
            (void)guikit::InputField(ui, m_filter, filter_opts);

            const guikit::Response nf_btn = guikit::Button(ui, {
                .icon = guikit::Icon::Plus(),
                .square = true,
                .tooltip = "New File...",
                .disabled = m_rootPath.empty(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            });
            m_newFileBtnId = nf_btn.id;
            if (nf_btn) {
                action.kind = PendingAction::Kind::StartNewFile;
                action.path = m_rootPath.clone();
            }

            const guikit::Response nd_btn = guikit::Button(ui, {
                .icon = guikit::Icon::Folder(),
                .square = true,
                .tooltip = "New Folder...",
                .disabled = m_rootPath.empty(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            });
            m_newFolderBtnId = nd_btn.id;
            if (nd_btn) {
                action.kind = PendingAction::Kind::StartNewFolder;
                action.path = m_rootPath.clone();
            }

            const guikit::Response ref_btn = guikit::Button(ui, {
                .icon = guikit::Icon::Refresh(),
                .square = true,
                .tooltip = "Refresh folder",
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            });
            m_refreshBtnId = ref_btn.id;
            if (ref_btn) {
                m_needsReload = true;
            }
        }

        if (!m_errorMsg.empty()) {
            guikit::Tag(ui, m_errorMsg.as_ref(), {
                .size = guikit::UiSize::Sm,
                .variant = guikit::UiVariant::Danger
            });
        }

        // ── 2. Persistent Column Header (`Name` always visible + optional `Show` columns) ──
        const bool has_extra_cols = m_showDateModified || m_showType || m_showSize;
        guikit::TableColumn cols[4]{};
        FolderSortKey col_keys[4]{};
        keel::usize col_count = 0u;
        cols[col_count] = {
            .title = "Name",
            .width = 0.0f,
            .flex = 1.6f,
            .minWidth = 100.0f,
            .sortable = true,
            .resizable = has_extra_cols
        };
        col_keys[col_count++] = FolderSortKey::Name;

        if (m_showDateModified) {
            cols[col_count] = {
                .title = "Date Modified",
                .width = 114.0f,
                .minWidth = 84.0f,
                .sortable = true
            };
            col_keys[col_count++] = FolderSortKey::DateModified;
        }
        if (m_showType) {
            cols[col_count] = {
                .title = "Type",
                .width = 84.0f,
                .minWidth = 56.0f,
                .sortable = true
            };
            col_keys[col_count++] = FolderSortKey::Type;
        }
        if (m_showSize) {
            cols[col_count] = {
                .title = "Size",
                .width = 68.0f,
                .minWidth = 50.0f,
                .align = guikit::Alignment::End,
                .sortable = true
            };
            col_keys[col_count++] = FolderSortKey::Size;
        }

        keel::i32 bound_sort_col = -1;
        for (keel::usize ci = 0u; ci < col_count; ++ci) {
            if (col_keys[ci] == m_sortKey) {
                bound_sort_col = keel::as<keel::i32>(ci);
                break;
            }
        }
        guikit::TableSortDirection bound_sort_dir = m_sortAsc
            ? guikit::TableSortDirection::Ascending
            : guikit::TableSortDirection::Descending;

        // ── 3. Virtualized Directory Tree ───────────────────────────────────
        guikit::TreeViewOptions tv_opts;
        tv_opts.columns = keel::ArrayRef<guikit::TableColumn>(cols, col_count);
        tv_opts.stickyHeader = true;
        tv_opts.resizableColumns = has_extra_cols;
        tv_opts.sortColumn = bound_sort_col;
        tv_opts.sortDirection = bound_sort_dir;
        tv_opts.guides = guikit::TreeGuides::Connected;
        tv_opts.searchable = false;
        tv_opts.filterText = m_filter;
        tv_opts.size = guikit::UiSize::Sm;
        tv_opts.width = guikit::SizeMode::Stretch;
        tv_opts.height = guikit::SizeMode::Stretch;

        const keel::StringRef parent_dir = keel::path_dirname(m_rootPath.as_ref());
        const bool has_parent_dir = !m_rootPath.empty() &&
                                    !parent_dir.empty() &&
                                    parent_dir != m_rootPath.as_ref();

        keel::Arena& arena = ui.GetArena();
        bool item_right_clicked = false;
        guikit::Response tree_raw_res{};
        guikit::Id tree_id{};

        auto emitTrailingMetaCells = [&](const CachedDirNode* node_ptr) {
            if (!has_extra_cols) {
                return;
            }
            if (m_showDateModified) {
                const keel::StringRef s = (node_ptr != nullptr)
                    ? formatMtimeUtc(node_ptr->mtime_ns, arena)
                    : keel::StringRef{};
                (void)guikit::Text(ui, s, {.variant = guikit::UiVariant::Secondary});
            }
            if (m_showType) {
                const keel::StringRef s = (node_ptr != nullptr)
                    ? formatFileType(node_ptr->name.as_ref(), node_ptr->is_dir, arena)
                    : keel::StringRef{};
                (void)guikit::Text(ui, s, {.variant = guikit::UiVariant::Secondary});
            }
            if (m_showSize) {
                const keel::StringRef s = (node_ptr != nullptr)
                    ? formatFileSize(node_ptr->size_bytes, node_ptr->is_dir, arena)
                    : keel::StringRef{};
                (void)guikit::Text(ui, s, {.variant = guikit::UiVariant::Secondary});
            }
        };

        if (auto tree = guikit::TreeView(ui, tv_opts)) {
            tree_id = tree.GetId();

            if (tree.SortChanged() &&
                bound_sort_col >= 0 && keel::as<keel::usize>(bound_sort_col) < col_count) {
                m_sortKey = col_keys[keel::as<keel::usize>(bound_sort_col)];
                m_sortAsc = (bound_sort_dir != guikit::TableSortDirection::Descending);
            }

            // Pinned `..` parent directory navigation row at the very top
            if (has_parent_dir && m_filter.empty()) {
                auto up_scope = ui.IdScope("..parent_entry");
                guikit::TreeItemScope up_row = tree.Leaf("..", {
                    .icon = guikit::Icon::ArrowUp(),
                    .tooltip = "Go to parent folder"
                });
                if (up_row) {
                    emitTrailingMetaCells(nullptr);
                }
                if (up_row->doubleClicked) {
                    action.kind = PendingAction::Kind::SetCwd;
                    action.path = keel::String::from(parent_dir);
                }
                if (up_row->rightClicked) {
                    item_right_clicked = true;
                }
                if (auto up_menu = guikit::ContextMenuOnRightClick(ui, up_row.GetResponse(), {.size = guikit::UiSize::Sm})) {
                    if (up_menu.Item("Open Parent Folder", {.icon = guikit::Icon::ArrowUp()})) {
                        action.kind = PendingAction::Kind::SetCwd;
                        action.path = keel::String::from(parent_dir);
                    }
                    if (up_menu.Item("Open Parent in Explorer", {.icon = guikit::Icon::ExternalLink()})) {
                        action.kind = PendingAction::Kind::OpenExplorerDir;
                        action.path = keel::String::from(parent_dir);
                    }
                }
            }

            auto collectSortedVisible = [&](
                keel::Array<keel::Arc<CachedDirNode>>& src,
                keel::Array<keel::usize>& out_idx
            ) {
                out_idx.clear();
                out_idx.reserve(src.size());
                for (keel::usize i = 0u; i < src.size(); ++i) {
                    if (!m_showHiddenFiles && isHiddenEntry(src[i]->name.as_ref())) {
                        continue;
                    }
                    out_idx.push_back(i);
                }
                keel::sort(out_idx.begin(), out_idx.end(), [&](keel::usize ia, keel::usize ib) {
                    return compareNodes(*src[ia], *src[ib], m_sortKey, m_sortAsc);
                });
            };

            auto emitNodeEntry = [&](auto& self_fn, CachedDirNode& node) -> void {
                auto scope_id = ui.IdScope(node.full_path.as_ref());

                if (node.is_dir) {
                    guikit::TreeItemScope item = tree.Item(node.expanded, node.name.as_ref(), {
                        .icon = guikit::Icon::Folder(),
                        .forceBranch = true
                    });
                    if (has_extra_cols) {
                        item.RowCells([&]() {
                            emitTrailingMetaCells(&node);
                        });
                    }
                    if (item->doubleClicked) {
                        action.kind = PendingAction::Kind::SetCwd;
                        action.path = node.full_path.clone();
                    }
                    if (item->rightClicked) {
                        item_right_clicked = true;
                    }
                    if (auto menu = guikit::ContextMenuOnRightClick(ui, item.GetResponse(), {.size = guikit::UiSize::Sm})) {
                        if (menu.Item("Open Folder as CWD", {.icon = guikit::Icon::Folder()})) {
                            action.kind = PendingAction::Kind::SetCwd;
                            action.path = node.full_path.clone();
                        }
                        if (menu.Item("Open in Explorer", {.icon = guikit::Icon::ExternalLink()})) {
                            action.kind = PendingAction::Kind::OpenExplorerDir;
                            action.path = node.full_path.clone();
                        }
                        if (menu.Item("Copy Path", {.icon = guikit::Icon::Copy()})) {
                            action.kind = PendingAction::Kind::CopyPath;
                            action.path = node.full_path.clone();
                        }
                        menu.Separator();
                        if (menu.Item("New File...", {.icon = guikit::Icon::Plus()})) {
                            action.kind = PendingAction::Kind::StartNewFile;
                            action.path = node.full_path.clone();
                        }
                        if (menu.Item("New Folder...", {.icon = guikit::Icon::Folder()})) {
                            action.kind = PendingAction::Kind::StartNewFolder;
                            action.path = node.full_path.clone();
                        }
                        if (menu.Item("Rename...", {.icon = guikit::Icon::Edit()})) {
                            action.kind = PendingAction::Kind::StartRename;
                            action.path = node.full_path.clone();
                            action.name = node.name.clone();
                            action.is_dir = true;
                        }
                        menu.Separator();
                        if (menu.Item("Delete Folder", {.icon = guikit::Icon::Trash(), .variant = guikit::UiVariant::Danger})) {
                            action.kind = PendingAction::Kind::DeletePath;
                            action.path = node.full_path.clone();
                            action.is_dir = true;
                        }
                    }
                    if (item) {
                        if (!node.loaded) {
                            populateDirectory(node);
                        }
                        keel::Array<keel::usize> child_order;
                        collectSortedVisible(node.children, child_order);
                        for (keel::usize ci = 0u; ci < child_order.size(); ++ci) {
                            self_fn(self_fn, *node.children[child_order[ci]]);
                        }
                    }
                } else {
                    const keel::StringRef ext = keel::path_extension(node.name.as_ref());
                    guikit::TreeItemScope leaf = tree.Leaf(node.name.as_ref(), {
                        .badge = m_showType ? keel::StringRef{} : extensionBadge(ext),
                        .icon = (ext == ".m" || ext == ".nk") ? guikit::Icon::Edit() : guikit::Icon{}
                    });
                    if (leaf) {
                        emitTrailingMetaCells(&node);
                    }
                    if (leaf->doubleClicked) {
                        if (ext == ".mat") {
                            action.kind = PendingAction::Kind::LoadMat;
                            action.path = node.full_path.clone();
                        } else if (isEditableTextExtension(ext) || ext.empty()) {
                            action.kind = PendingAction::Kind::OpenFile;
                            action.path = node.full_path.clone();
                        }
                    }
                    if (leaf->rightClicked) {
                        item_right_clicked = true;
                    }
                    if (auto menu = guikit::ContextMenuOnRightClick(ui, leaf.GetResponse(), {.size = guikit::UiSize::Sm})) {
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
                        if (ext == ".mat") {
                            if (menu.Item("Load into Workspace", {.icon = guikit::Icon::Download()})) {
                                action.kind = PendingAction::Kind::LoadMat;
                                action.path = node.full_path.clone();
                            }
                        }
                        if (menu.Item("Reveal in Explorer", {.icon = guikit::Icon::ExternalLink()})) {
                            action.kind = PendingAction::Kind::RevealExplorerItem;
                            action.path = node.full_path.clone();
                        }
                        if (menu.Item("Copy Path", {.icon = guikit::Icon::Copy()})) {
                            action.kind = PendingAction::Kind::CopyPath;
                            action.path = node.full_path.clone();
                        }
                        menu.Separator();
                        const keel::StringRef file_dir = keel::path_dirname(node.full_path.as_ref());
                        const keel::StringRef target_dir = file_dir.empty() ? m_rootPath.as_ref() : file_dir;
                        if (menu.Item("New File...", {.icon = guikit::Icon::Plus()})) {
                            action.kind = PendingAction::Kind::StartNewFile;
                            action.path = keel::String::from(target_dir);
                        }
                        if (menu.Item("New Folder...", {.icon = guikit::Icon::Folder()})) {
                            action.kind = PendingAction::Kind::StartNewFolder;
                            action.path = keel::String::from(target_dir);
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
                            action.is_dir = false;
                        }
                    }
                }
            };

            keel::Array<keel::usize> root_order;
            collectSortedVisible(m_rootChildren, root_order);

            if (m_groupMode == FolderGroupMode::None) {
                for (keel::usize ri = 0u; ri < root_order.size(); ++ri) {
                    emitNodeEntry(emitNodeEntry, *m_rootChildren[root_order[ri]]);
                }
            } else {
                constexpr keel::usize kMaxBuckets = 5u;
                for (keel::usize b = 0u; b < kMaxBuckets; ++b) {
                    keel::usize bucket_count = 0u;
                    for (keel::usize ri = 0u; ri < root_order.size(); ++ri) {
                        if (classifyGroupBucket(*m_rootChildren[root_order[ri]], m_groupMode) == b) {
                            ++bucket_count;
                        }
                    }
                    if (bucket_count == 0u) {
                        continue;
                    }
                    const keel::StringRef grp_title = groupBucketTitle(m_groupMode, b);
                    auto grp_scope = ui.IdScope(grp_title);
                    guikit::TreeItemScope grp_item = tree.Item(grp_title, {
                        .detail = keel::format_arena(arena, "{}", bucket_count),
                        .defaultOpen = true,
                        .forceBranch = true
                    });
                    if (has_extra_cols) {
                        grp_item.RowCells([&]() {
                            emitTrailingMetaCells(nullptr);
                        });
                    }
                    if (grp_item->rightClicked) {
                        item_right_clicked = true;
                    }
                    if (grp_item) {
                        for (keel::usize ri = 0u; ri < root_order.size(); ++ri) {
                            CachedDirNode& child = *m_rootChildren[root_order[ri]];
                            if (classifyGroupBucket(child, m_groupMode) == b) {
                                emitNodeEntry(emitNodeEntry, child);
                            }
                        }
                    }
                }
            }

            // Backspace in focused TreeView navigates to parent directory
            if (action.kind == PendingAction::Kind::None &&
                has_parent_dir &&
                ui.IsFocused(tree_id) &&
                !ui.WantsTextInput() &&
                ui.ConsumeKey(guikit::Key::Backspace)) {
                action.kind = PendingAction::Kind::SetCwd;
                action.path = keel::String::from(parent_dir);
            }

            tree_raw_res = tree.GetResponse();
            m_lastTreeBounds = tree_raw_res.rect;
        }

        // Split sticky header vs empty body space right-click menus (matching WorkspacePanel)
        constexpr keel::f32 kTreeHeaderHeightSm = 26.0f;
        const guikit::Rect tree_rect = tree_raw_res.rect;
        const keel::f32 hdr_h = (kTreeHeaderHeightSm < tree_rect.h) ? kTreeHeaderHeightSm : tree_rect.h;
        const guikit::Rect hdr_rect{tree_rect.x, tree_rect.y, tree_rect.w, hdr_h};
        const guikit::Rect body_rect{
            tree_rect.x,
            tree_rect.y + hdr_h,
            tree_rect.w,
            (tree_rect.h > hdr_h) ? (tree_rect.h - hdr_h) : 0.0f
        };
        const guikit::Vec2 mouse_pos = ui.GetMousePos();

        guikit::Response hdr_res{};
        hdr_res.rect = hdr_rect;
        hdr_res.rightClicked = tree_raw_res.rightClicked &&
                               !item_right_clicked &&
                               hdr_rect.w > 1.0f &&
                               hdr_rect.h > 1.0f &&
                               hdr_rect.Contains(mouse_pos);

        ui.PushId("cf_hdr_menu");
        if (auto hdr_menu = guikit::ContextMenuOnRightClick(ui, hdr_res, {.size = guikit::UiSize::Sm})) {
            emitViewSubmenus(hdr_menu, "Sort");
        }
        ui.PopId();

        guikit::Response body_res{};
        body_res.rect = body_rect;
        body_res.rightClicked = tree_raw_res.rightClicked &&
                                !item_right_clicked &&
                                !hdr_res.rightClicked &&
                                body_rect.w > 1.0f &&
                                body_rect.h > 1.0f &&
                                body_rect.Contains(mouse_pos);

        ui.PushId("cf_bg_menu");
        if (auto bg_menu = guikit::ContextMenuOnRightClick(ui, body_res, {.size = guikit::UiSize::Sm})) {
            if (bg_menu.Item("Open Current Folder in Explorer", {
                .icon = guikit::Icon::ExternalLink(),
                .disabled = m_rootPath.empty()
            })) {
                action.kind = PendingAction::Kind::OpenExplorerDir;
                action.path = m_rootPath.clone();
            }
            if (bg_menu.Item("Copy Folder Path", {
                .icon = guikit::Icon::Copy(),
                .disabled = m_rootPath.empty()
            })) {
                action.kind = PendingAction::Kind::CopyPath;
                action.path = m_rootPath.clone();
            }
            bg_menu.Separator();
            if (bg_menu.Item("New File...", {
                .icon = guikit::Icon::Plus(),
                .disabled = m_rootPath.empty()
            })) {
                action.kind = PendingAction::Kind::StartNewFile;
                action.path = m_rootPath.clone();
            }
            if (bg_menu.Item("New Folder...", {
                .icon = guikit::Icon::Folder(),
                .disabled = m_rootPath.empty()
            })) {
                action.kind = PendingAction::Kind::StartNewFolder;
                action.path = m_rootPath.clone();
            }
            if (bg_menu.Item("Refresh", {.icon = guikit::Icon::Refresh()})) {
                m_needsReload = true;
            }
            bg_menu.Separator();
            emitViewSubmenus(bg_menu, "Sort By");
        }
        ui.PopId();

        // ── 4. Modals (New File / New Folder / Rename) ──────────────────────
        if (m_newFileOpen) {
            if (auto modal = guikit::Modal(ui, m_newFileOpen)) {
                if (auto card = guikit::Card(ui, {
                    .gap = 10.0f,
                    .padding = guikit::Padding::All(16.0f),
                    .width = 340.0f,
                    .surface = guikit::SurfaceRole::Raised
                })) {
                    guikit::Heading(ui, {.label = "Create New File"});
                    const guikit::Response r = guikit::InputField(ui, m_newFileName, {
                        .placeholder = "script1.m",
                        .selectAllOnFocus = true,
                        .size = guikit::UiSize::Sm
                    });
                    if (m_focusModalInput) {
                        ui.RequestFocus(r.id, guikit::FocusReason::Keyboard);
                        m_focusModalInput = false;
                    }
                    bool create = r.submitted;
                    if (auto row = guikit::Row(ui, {.gap = 8.0f, .justify = guikit::Justify::End})) {
                        if (guikit::Button(ui, "Cancel", {.size = guikit::UiSize::Sm, .style = guikit::ButtonStyle::Ghost})) {
                            m_newFileOpen = false;
                        }
                        if (guikit::Button(ui, "Create", {
                            .disabled = m_newFileName.empty(),
                            .size = guikit::UiSize::Sm,
                            .variant = guikit::UiVariant::Primary
                        })) {
                            create = true;
                        }
                    }
                    const keel::StringRef base_dir = m_createTargetDir.empty()
                        ? m_rootPath.as_ref()
                        : m_createTargetDir.as_ref();
                    if (create && !m_newFileName.empty() && !base_dir.empty()) {
                        const keel::String full = keel::path_normalize(
                            keel::path_join(base_dir, m_newFileName.as_ref()).as_ref()
                        );
                        if (!keel::fs_exists(full.as_ref())) {
                            const keel::StringRef ext = keel::path_extension(full.as_ref());
                            const keel::StringRef initial_text =
                                (ext == ".m" || ext == ".nk") ? "% New NumKit script\n" : "";
                            const keel::Error err = keel::fs_write_text(full.as_ref(), initial_text);
                            if (!err.is_ok()) {
                                m_errorMsg = keel::String::from("Failed to create file");
                            } else {
                                m_errorMsg.clear();
                            }
                        }
                        reloadRootPreservingExpansion(base_dir);
                        m_newFileOpen = false;
                        const keel::StringRef ext = keel::path_extension(full.as_ref());
                        if (on_open_file && keel::fs_exists(full.as_ref()) &&
                            (isEditableTextExtension(ext) || ext.empty())) {
                            on_open_file(full.as_ref());
                        }
                    }
                }
            }
        }

        if (m_newFolderOpen) {
            if (auto modal = guikit::Modal(ui, m_newFolderOpen)) {
                if (auto card = guikit::Card(ui, {
                    .gap = 10.0f,
                    .padding = guikit::Padding::All(16.0f),
                    .width = 340.0f,
                    .surface = guikit::SurfaceRole::Raised
                })) {
                    guikit::Heading(ui, {.label = "Create New Folder"});
                    const guikit::Response r = guikit::InputField(ui, m_newFolderName, {
                        .placeholder = "new_folder",
                        .selectAllOnFocus = true,
                        .size = guikit::UiSize::Sm
                    });
                    if (m_focusModalInput) {
                        ui.RequestFocus(r.id, guikit::FocusReason::Keyboard);
                        m_focusModalInput = false;
                    }
                    bool create = r.submitted;
                    if (auto row = guikit::Row(ui, {.gap = 8.0f, .justify = guikit::Justify::End})) {
                        if (guikit::Button(ui, "Cancel", {.size = guikit::UiSize::Sm, .style = guikit::ButtonStyle::Ghost})) {
                            m_newFolderOpen = false;
                        }
                        if (guikit::Button(ui, "Create", {
                            .disabled = m_newFolderName.empty(),
                            .size = guikit::UiSize::Sm,
                            .variant = guikit::UiVariant::Primary
                        })) {
                            create = true;
                        }
                    }
                    const keel::StringRef base_dir = m_createTargetDir.empty()
                        ? m_rootPath.as_ref()
                        : m_createTargetDir.as_ref();
                    if (create && !m_newFolderName.empty() && !base_dir.empty()) {
                        const keel::String full = keel::path_normalize(
                            keel::path_join(base_dir, m_newFolderName.as_ref()).as_ref()
                        );
                        const keel::Error err = keel::fs_create_dir(full.as_ref());
                        if (!err.is_ok()) {
                            m_errorMsg = keel::String::from("Failed to create folder");
                        } else {
                            m_errorMsg.clear();
                            reloadRootPreservingExpansion(base_dir);
                            m_newFolderOpen = false;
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
                        .selectAllOnFocus = true,
                        .size = guikit::UiSize::Sm
                    });
                    if (m_focusModalInput) {
                        ui.RequestFocus(r.id, guikit::FocusReason::Keyboard);
                        m_focusModalInput = false;
                    }
                    bool commit = r.submitted;
                    if (auto row = guikit::Row(ui, {.gap = 8.0f, .justify = guikit::Justify::End})) {
                        if (guikit::Button(ui, "Cancel", {.size = guikit::UiSize::Sm, .style = guikit::ButtonStyle::Ghost})) {
                            m_renameOpen = false;
                        }
                        if (guikit::Button(ui, "Rename", {
                            .disabled = m_renameNewName.empty(),
                            .size = guikit::UiSize::Sm,
                            .variant = guikit::UiVariant::Primary
                        })) {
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
        case PendingAction::Kind::StartNewFile:
            m_createTargetDir = keel::move(action.path);
            m_newFileName = keel::String::from("script1.m");
            m_errorMsg.clear();
            m_newFileOpen = true;
            m_focusModalInput = true;
            break;
        case PendingAction::Kind::StartNewFolder:
            m_createTargetDir = keel::move(action.path);
            m_newFolderName = keel::String::from("new_folder");
            m_errorMsg.clear();
            m_newFolderOpen = true;
            m_focusModalInput = true;
            break;
        case PendingAction::Kind::StartRename:
            m_renameOldPath = keel::move(action.path);
            m_renameOldName = keel::move(action.name);
            m_renameNewName = m_renameOldName.clone();
            m_errorMsg.clear();
            m_renameOpen = true;
            m_focusModalInput = true;
            break;
        case PendingAction::Kind::DeletePath: {
            const keel::Error err = action.is_dir
                ? keel::fs_remove_all(action.path.as_ref())
                : keel::fs_remove(action.path.as_ref());
            if (!err.is_ok()) {
                m_errorMsg = keel::String::from("Delete failed");
            } else {
                m_errorMsg.clear();
                m_needsReload = true;
            }
            break;
        }
        case PendingAction::Kind::OpenExplorerDir:
            openInSystemFileManager(action.path.as_ref(), false);
            break;
        case PendingAction::Kind::RevealExplorerItem:
            openInSystemFileManager(action.path.as_ref(), true);
            break;
        case PendingAction::Kind::CopyPath:
            ui.SetClipboardText(action.path.as_ref());
            break;
        case PendingAction::Kind::None:
        default:
            break;
    }
}

} // namespace numkit::ide
