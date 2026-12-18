#include <numkit/ide/views/widgets/filesystem_tree_widget.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/actions/menu_button.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/status_bar.hpp>
#include <guikit/surfaces/toolbar.hpp>
#include <guikit/views/tree_view.hpp>
#include <keel/algo.h>
#include <keel/arena.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/utf8.h>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::i32 compareDeterministicCaseInsensitive(keel::StringRef a, keel::StringRef b) noexcept {
    const keel::i32 ci = keel::ascii_compare_ignore_case(a, b);
    if (ci != 0) {
        return ci;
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
    return keel::ascii_equals_ignore_case(ext, ".m") ||
           keel::ascii_equals_ignore_case(ext, ".nk") ||
           keel::ascii_equals_ignore_case(ext, ".txt") ||
           keel::ascii_equals_ignore_case(ext, ".csv") ||
           keel::ascii_equals_ignore_case(ext, ".md") ||
           keel::ascii_equals_ignore_case(ext, ".json");
}

[[nodiscard]] keel::StringRef extensionBadge(keel::StringRef ext) noexcept {
    if (keel::ascii_equals_ignore_case(ext, ".m") || keel::ascii_equals_ignore_case(ext, ".nk")) return "M";
    if (keel::ascii_equals_ignore_case(ext, ".mat")) return "MAT";
    if (keel::ascii_equals_ignore_case(ext, ".csv")) return "CSV";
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
    if (keel::ascii_equals_ignore_case(ext, ".m")) return "M Script";
    if (keel::ascii_equals_ignore_case(ext, ".nk")) return "NK Script";
    if (keel::ascii_equals_ignore_case(ext, ".mat")) return "MAT Data";
    if (keel::ascii_equals_ignore_case(ext, ".csv")) return "CSV";
    if (keel::ascii_equals_ignore_case(ext, ".json")) return "JSON";
    if (keel::ascii_equals_ignore_case(ext, ".md")) return "Markdown";
    if (keel::ascii_equals_ignore_case(ext, ".txt")) return "Text";

    const keel::StringRef raw = (ext[0] == '.') ? ext.substr(1u) : ext;
    char upper_buf[16]{};
    const keel::usize copy_n = keel::utf8_clamp_boundary(raw, 15u);
    for (keel::usize i = 0u; i < copy_n; ++i) {
        upper_buf[i] = keel::to_ascii_upper(raw[i]);
    }
    upper_buf[copy_n] = '\0';
    return keel::format_arena(arena, "{}", keel::StringRef(upper_buf, copy_n));
}

[[nodiscard]] bool isHiddenEntry(keel::StringRef name) noexcept {
    return !name.empty() && name[0] == '.';
}

[[nodiscard]] keel::StringRef filesystemSortKeyLabel(FilesystemSortKey key) noexcept {
    switch (key) {
        case FilesystemSortKey::DateModified: return "Date Modified";
        case FilesystemSortKey::Type:         return "Type";
        case FilesystemSortKey::Size:         return "Size";
        case FilesystemSortKey::Name:
        default:                              return "Name";
    }
}

[[nodiscard]] keel::StringRef filesystemGroupModeLabel(FilesystemGroupMode mode) noexcept {
    switch (mode) {
        case FilesystemGroupMode::Type: return "Type";
        case FilesystemGroupMode::Size: return "Size";
        case FilesystemGroupMode::None:
        default:                        return "None";
    }
}

[[nodiscard]] bool compareNodes(
    const CachedDirNode& a,
    const CachedDirNode& b,
    FilesystemSortKey sort_key,
    bool sort_asc
) noexcept {
    // Folders always precede files regardless of sort column or direction
    if (a.is_dir != b.is_dir) {
        return a.is_dir;
    }

    keel::i32 cmp = 0;
    switch (sort_key) {
        case FilesystemSortKey::DateModified:
            if (a.mtime_ns != b.mtime_ns) {
                cmp = (a.mtime_ns < b.mtime_ns) ? -1 : 1;
            }
            break;
        case FilesystemSortKey::Type:
            if (!a.is_dir) {
                cmp = keel::ascii_compare_ignore_case(
                    keel::path_extension(a.name.as_ref()),
                    keel::path_extension(b.name.as_ref())
                );
            }
            break;
        case FilesystemSortKey::Size:
            if (!a.is_dir && a.size_bytes != b.size_bytes) {
                cmp = (a.size_bytes < b.size_bytes) ? -1 : 1;
            }
            break;
        case FilesystemSortKey::Name:
        default:
            break;
    }

    if (cmp == 0) {
        cmp = compareDeterministicCaseInsensitive(a.name.as_ref(), b.name.as_ref());
    }
    return sort_asc ? (cmp < 0) : (cmp > 0);
}

[[nodiscard]] keel::usize classifyGroupBucket(const CachedDirNode& n, FilesystemGroupMode mode) noexcept {
    if (mode == FilesystemGroupMode::Type) {
        if (n.is_dir) return 0u;
        const keel::StringRef ext = keel::path_extension(n.name.as_ref());
        if (keel::ascii_equals_ignore_case(ext, ".m") || keel::ascii_equals_ignore_case(ext, ".nk")) {
            return 1u;
        }
        if (keel::ascii_equals_ignore_case(ext, ".mat")) {
            return 2u;
        }
        if (keel::ascii_equals_ignore_case(ext, ".csv") ||
            keel::ascii_equals_ignore_case(ext, ".json") ||
            keel::ascii_equals_ignore_case(ext, ".txt") ||
            keel::ascii_equals_ignore_case(ext, ".md")) {
            return 3u;
        }
        return 4u;
    }
    if (mode == FilesystemGroupMode::Size) {
        if (n.is_dir) return 0u;
        if (n.size_bytes == 0ULL) return 1u;
        if (n.size_bytes < 100ULL * 1024ULL) return 2u;
        if (n.size_bytes < 10ULL * 1024ULL * 1024ULL) return 3u;
        return 4u;
    }
    return 0u;
}

[[nodiscard]] keel::StringRef groupBucketTitle(FilesystemGroupMode mode, keel::usize bucket) noexcept {
    if (mode == FilesystemGroupMode::Type) {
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

void collectEntries(keel::StringRef dir_path, keel::Array<keel::Arc<CachedDirNode>>& out) {
    out.clear();
    if (dir_path.empty() || !keel::fs_is_dir(dir_path)) {
        return;
    }

    keel::discard(keel::fs_read_dir(dir_path, [&](const keel::DirEntry& ent) -> bool {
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
    }));

    keel::sort(out.begin(), out.end(), [](const keel::Arc<CachedDirNode>& a, const keel::Arc<CachedDirNode>& b) {
        return compareNodes(*a, *b, FilesystemSortKey::Name, true);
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

[[nodiscard]] bool isStrictSubpathIgnoreCase(keel::StringRef dir_norm, keel::StringRef target_norm) noexcept {
    while (dir_norm.size() > 1u && dir_norm.back() == '/') {
        dir_norm = dir_norm.substr(0u, dir_norm.size() - 1u);
    }
    if (dir_norm.empty() || target_norm.size() <= dir_norm.size()) {
        return false;
    }
    if (!keel::ascii_equals_ignore_case(target_norm.substr(0u, dir_norm.size()), dir_norm)) {
        return false;
    }
    return (dir_norm.back() == '/') || (target_norm[dir_norm.size()] == '/');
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

void FilesystemTreeWidget::populateDirectory(CachedDirNode& dir_node) const {
    collectEntries(dir_node.full_path.as_ref(), dir_node.children);
    dir_node.loaded = true;
}

void FilesystemTreeWidget::expandAncestorsForReveal(
    keel::Array<keel::Arc<CachedDirNode>>& nodes,
    keel::StringRef target_norm
) const {
    for (keel::usize i = 0u; i < nodes.size(); ++i) {
        CachedDirNode& n = *nodes[i];
        if (n.is_dir && isStrictSubpathIgnoreCase(n.full_path.as_ref(), target_norm)) {
            n.expanded = true;
            if (!n.loaded) {
                populateDirectory(n);
            }
            expandAncestorsForReveal(n.children, target_norm);
        }
    }
}

void FilesystemTreeWidget::revealFile(keel::StringRef full_path, keel::StringRef await_root_dir) {
    if (full_path.empty()) {
        return;
    }
    m_pendingRevealPath = keel::path_normalize(full_path);
    m_pendingRevealRoot = await_root_dir.empty() ? keel::String{} : keel::path_normalize(await_root_dir);
    m_filter.clear();
}

void FilesystemTreeWidget::reloadRootPreservingExpansion(keel::StringRef extra_expand_path) {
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

void FilesystemTreeWidget::syncToCwd(keel::StringRef cwd) {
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
        if (!m_pendingRevealRoot.empty() &&
            !keel::ascii_equals_ignore_case(m_rootPath.as_ref(), m_pendingRevealRoot.as_ref()) &&
            !keel::fs_same_file(m_rootPath.as_ref(), m_pendingRevealRoot.as_ref())) {
            m_pendingRevealPath.clear();
            m_pendingRevealRoot.clear();
        }
    } else if (m_needsReload) {
        reloadRootPreservingExpansion();
    }
}

void FilesystemTreeWidget::syncToCwdIfNeeded(const EngineSession& session) {
    if (m_syncedCwdRev != session.cwdRevision() || m_needsReload || m_rootPath.empty()) {
        m_syncedCwdRev = session.cwdRevision();
        syncToCwd(session.cwd());
    }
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
    keel::StringRef window_metrics_text
) {
    syncToCwdIfNeeded(session);

    struct PendingAction {
        enum class Kind : keel::u8 {
            None = 0,
            SetCwd,
            OpenFilesystem,
            OpenFile,
            RunFile,
            LoadMat,
            StartNewFile,
            StartNewFolder,
            StartRename,
            DeletePath,
            OpenExplorerDir,
            RevealExplorerItem,
            CopyPath,
            AddPathDir,
            AddPathSubfolders,
            RemovePathDir,
            RemovePathSubfolders
        };
        Kind kind = Kind::None;
        keel::String path{};
        keel::String name{};
        bool is_dir = false;
    } action;

    auto emitViewSubmenus = [&](guikit::MenuScope& menu, keel::StringRef sort_label) {
        if (auto show_sub = menu.SubMenu("Show")) {
            keel::discard(show_sub.Checkbox("Date Modified", m_showDateModified, {.keepOpen = true}));
            keel::discard(show_sub.Checkbox("Type", m_showType, {.keepOpen = true}));
            keel::discard(show_sub.Checkbox("Size", m_showSize, {.keepOpen = true}));
            show_sub.Separator();
            keel::discard(show_sub.Checkbox("Hidden Files", m_showHiddenFiles, {.keepOpen = true}));
        }
        if (auto sort_sub = menu.SubMenu(sort_label)) {
            keel::discard(sort_sub.Radio("Name", m_sortKey, FilesystemSortKey::Name));
            keel::discard(sort_sub.Radio("Date Modified", m_sortKey, FilesystemSortKey::DateModified));
            keel::discard(sort_sub.Radio("Type", m_sortKey, FilesystemSortKey::Type));
            keel::discard(sort_sub.Radio("Size", m_sortKey, FilesystemSortKey::Size));
            sort_sub.Separator();
            keel::discard(sort_sub.Radio("Ascending", m_sortAsc, true));
            keel::discard(sort_sub.Radio("Descending", m_sortAsc, false));
        }
        if (auto grp_sub = menu.SubMenu("Group By")) {
            if (grp_sub.Item("Stop Grouping", {.disabled = (m_groupMode == FilesystemGroupMode::None)})) {
                m_groupMode = FilesystemGroupMode::None;
            }
            grp_sub.Separator();
            keel::discard(grp_sub.Radio("Type", m_groupMode, FilesystemGroupMode::Type));
            keel::discard(grp_sub.Radio("Size", m_groupMode, FilesystemGroupMode::Size));
        }
    };

    auto renderFilterAndActionButtons = [&](guikit::AxisSize filter_w) {
        guikit::InputFieldOptions filter_opts;
        filter_opts.placeholder = "Filter files...";
        filter_opts.prefix.icon = guikit::Icon::Search();
        filter_opts.clearable = true;
        filter_opts.size = guikit::UiSize::Sm;
        filter_opts.width = filter_w;
        keel::discard(guikit::InputField(ui, m_filter, filter_opts));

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
    };

    if (auto root = guikit::Column(ui, {
        .gap = modal_layout ? 0.0f : 6.0f,
        .padding = modal_layout ? guikit::Padding::All(0.0f) : guikit::Padding::All(6.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        // ── 1. Unified Filter + File/Folder/Refresh/View Actions ────────────
        if (modal_layout) {
            if (auto tb = guikit::Toolbar(ui, {
                .style = guikit::ToolbarStyle::Header,
                .overflow = guikit::ToolbarOverflow::Clip,
                .gap = 8.0f,
                .padding = guikit::Padding::Symmetric(10.0f, 0.0f),
                .border = guikit::Border{.width = 1.0f, .radius = 0.0f},
                .size = guikit::UiSize::Sm
            })) {
                renderFilterAndActionButtons(guikit::AxisSize::Fixed(220.0f));
                tb.Separator();

                if (auto col_menu = guikit::MenuButton(ui, {
                    .text = "Columns",
                    .trailingIcon = guikit::Icon::ChevronDown(),
                    .tooltip = "Show or hide file metadata columns",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    keel::discard(col_menu.Checkbox("Date Modified", m_showDateModified, {.keepOpen = true}));
                    keel::discard(col_menu.Checkbox("Type", m_showType, {.keepOpen = true}));
                    keel::discard(col_menu.Checkbox("Size", m_showSize, {.keepOpen = true}));
                    col_menu.Separator();
                    keel::discard(col_menu.Checkbox("Hidden Files", m_showHiddenFiles, {.keepOpen = true}));
                }

                if (auto sort_menu = guikit::MenuButton(ui, {
                    .text = ui.Format("Sort: {}", filesystemSortKeyLabel(m_sortKey)),
                    .trailingIcon = guikit::Icon::ChevronDown(),
                    .tooltip = "Sort files and folders",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    keel::discard(sort_menu.Radio("Name", m_sortKey, FilesystemSortKey::Name));
                    keel::discard(sort_menu.Radio("Date Modified", m_sortKey, FilesystemSortKey::DateModified));
                    keel::discard(sort_menu.Radio("Type", m_sortKey, FilesystemSortKey::Type));
                    keel::discard(sort_menu.Radio("Size", m_sortKey, FilesystemSortKey::Size));
                    sort_menu.Separator();
                    keel::discard(sort_menu.Radio("Ascending", m_sortAsc, true));
                    keel::discard(sort_menu.Radio("Descending", m_sortAsc, false));
                }

                if (auto grp_menu = guikit::MenuButton(ui, {
                    .text = ui.Format("Group: {}", filesystemGroupModeLabel(m_groupMode)),
                    .trailingIcon = guikit::Icon::ChevronDown(),
                    .tooltip = "Group files by category or size",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    keel::discard(grp_menu.Radio("None", m_groupMode, FilesystemGroupMode::None));
                    grp_menu.Separator();
                    keel::discard(grp_menu.Radio("Type", m_groupMode, FilesystemGroupMode::Type));
                    keel::discard(grp_menu.Radio("Size", m_groupMode, FilesystemGroupMode::Size));
                }

                if (!m_errorMsg.empty()) {
                    guikit::Tag(ui, m_errorMsg.as_ref(), {
                        .size = guikit::UiSize::Sm,
                        .variant = guikit::UiVariant::Danger
                    });
                }
                tb.Spacer();
            }
        } else {
            if (auto top_row = guikit::Row(ui, {
                .gap = 3.0f,
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch
            })) {
                renderFilterAndActionButtons(guikit::SizeMode::Stretch);
            }

            if (!m_errorMsg.empty()) {
                guikit::Tag(ui, m_errorMsg.as_ref(), {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
                });
            }
        }

        // ── 2. Persistent Column Header (`Name` always visible + optional `Show` columns) ──
        const bool has_extra_cols = m_showDateModified || m_showType || m_showSize;
        guikit::TableColumn cols[4]{};
        FilesystemSortKey col_keys[4]{};
        keel::usize col_count = 0u;
        cols[col_count] = {
            .title = "Name",
            .width = 0.0f,
            .flex = 1.6f,
            .minWidth = 100.0f,
            .sortable = true,
            .resizable = has_extra_cols
        };
        col_keys[col_count++] = FilesystemSortKey::Name;

        if (m_showDateModified) {
            cols[col_count] = {
                .title = "Date Modified",
                .width = modal_layout ? 148.0f : 114.0f,
                .minWidth = 84.0f,
                .sortable = true
            };
            col_keys[col_count++] = FilesystemSortKey::DateModified;
        }
        if (m_showType) {
            cols[col_count] = {
                .title = "Type",
                .width = modal_layout ? 112.0f : 84.0f,
                .minWidth = 56.0f,
                .sortable = true
            };
            col_keys[col_count++] = FilesystemSortKey::Type;
        }
        if (m_showSize) {
            cols[col_count] = {
                .title = "Size",
                .width = modal_layout ? 92.0f : 68.0f,
                .minWidth = 50.0f,
                .align = guikit::Alignment::End,
                .sortable = true
            };
            col_keys[col_count++] = FilesystemSortKey::Size;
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
        const keel::StringRef parent_dir = keel::path_dirname(m_rootPath.as_ref());
        const bool has_parent_dir = !m_rootPath.empty() &&
                                    !parent_dir.empty() &&
                                    parent_dir != m_rootPath.as_ref();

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

        bool revealed_this_frame = false;
        const bool root_ready_for_reveal =
            m_pendingRevealRoot.empty() ||
            (!m_rootPath.empty() &&
             (keel::ascii_equals_ignore_case(m_rootPath.as_ref(), m_pendingRevealRoot.as_ref()) ||
              keel::fs_same_file(m_rootPath.as_ref(), m_pendingRevealRoot.as_ref())));

        if (!m_pendingRevealPath.empty() && root_ready_for_reveal) {
            expandAncestorsForReveal(m_rootChildren, m_pendingRevealPath.as_ref());
            keel::i32 cur_idx = (has_parent_dir && m_filter.empty()) ? 1 : 0;
            keel::i32 found_idx = -1;
            const keel::StringRef target_rev = m_pendingRevealPath.as_ref();

            auto scanNode = [&](auto& self_scan, CachedDirNode& node) -> void {
                const keel::i32 this_idx = cur_idx++;
                if (found_idx < 0 && keel::ascii_equals_ignore_case(node.full_path.as_ref(), target_rev)) {
                    found_idx = this_idx;
                }
                if (node.is_dir && node.expanded) {
                    if (!node.loaded) {
                        populateDirectory(node);
                    }
                    keel::Array<keel::usize> child_order;
                    collectSortedVisible(node.children, child_order);
                    for (keel::usize ci = 0u; ci < child_order.size(); ++ci) {
                        self_scan(self_scan, *node.children[child_order[ci]]);
                    }
                }
            };

            keel::Array<keel::usize> rev_root_order;
            collectSortedVisible(m_rootChildren, rev_root_order);
            if (m_groupMode == FilesystemGroupMode::None) {
                for (keel::usize ri = 0u; ri < rev_root_order.size(); ++ri) {
                    scanNode(scanNode, *m_rootChildren[rev_root_order[ri]]);
                }
            } else {
                constexpr keel::usize kMaxBuckets = 5u;
                for (keel::usize b = 0u; b < kMaxBuckets; ++b) {
                    keel::usize bucket_count = 0u;
                    for (keel::usize ri = 0u; ri < rev_root_order.size(); ++ri) {
                        if (classifyGroupBucket(*m_rootChildren[rev_root_order[ri]], m_groupMode) == b) {
                            ++bucket_count;
                        }
                    }
                    if (bucket_count == 0u) continue;
                    ++cur_idx; // Group header row
                    for (keel::usize ri = 0u; ri < rev_root_order.size(); ++ri) {
                        CachedDirNode& child = *m_rootChildren[rev_root_order[ri]];
                        if (classifyGroupBucket(child, m_groupMode) == b) {
                            scanNode(scanNode, child);
                        }
                    }
                }
            }
            if (found_idx >= 0) {
                m_selectedRowIdx = found_idx;
                revealed_this_frame = true;
            }
            m_pendingRevealPath.clear();
            m_pendingRevealRoot.clear();
        }

        guikit::TreeViewOptions tv_opts;
        tv_opts.columns = keel::ArrayRef<guikit::TableColumn>(cols, col_count);
        tv_opts.stickyHeader = true;
        tv_opts.resizableColumns = has_extra_cols;
        tv_opts.selectedIndex = m_selectedRowIdx;
        tv_opts.scrollToSelected = revealed_this_frame;
        tv_opts.sortColumn = bound_sort_col;
        tv_opts.sortDirection = bound_sort_dir;
        tv_opts.guides = guikit::TreeGuides::Connected;
        tv_opts.searchable = false;
        tv_opts.filterText = m_filter;
        tv_opts.size = guikit::UiSize::Sm;
        tv_opts.width = guikit::SizeMode::Stretch;
        tv_opts.height = guikit::SizeMode::Stretch;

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
                keel::discard(guikit::Text(ui, s, {.variant = guikit::UiVariant::Secondary}));
            }
            if (m_showType) {
                const keel::StringRef s = (node_ptr != nullptr)
                    ? formatFileType(node_ptr->name.as_ref(), node_ptr->is_dir, arena)
                    : keel::StringRef{};
                keel::discard(guikit::Text(ui, s, {.variant = guikit::UiVariant::Secondary}));
            }
            if (m_showSize) {
                const keel::StringRef s = (node_ptr != nullptr)
                    ? formatFileSize(node_ptr->size_bytes, node_ptr->is_dir, arena)
                    : keel::StringRef{};
                keel::discard(guikit::Text(ui, s, {.variant = guikit::UiVariant::Secondary}));
            }
        };

        const bool tree_enter_pressed =
            m_lastTreeId.IsValid() &&
            ui.IsFocused(m_lastTreeId) &&
            !ui.WantsTextInput() &&
            !ui.GetOpenPopupId().IsValid() &&
            (ui.IsKeyPressed(guikit::Key::Enter) || ui.IsKeyPressed(guikit::Key::NumpadEnter));
        const bool tree_ctrl_enter = tree_enter_pressed && ui.GetKeyModifiers().ctrl;

        if (auto tree = guikit::TreeView(ui, tv_opts)) {
            tree_id = tree.GetId();
            m_lastTreeId = tree_id;
            m_selectedNodePath.clear();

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
                if (up_row->doubleClicked || (tree_enter_pressed && up_row.selected)) {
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
                    if (up_menu.Item("Open Parent in Explorer", {
                        .icon = guikit::Icon::ExternalLink(),
                        .disabled = !guikit::SupportsFileManagerReveal(ui)
                    })) {
                        action.kind = PendingAction::Kind::OpenExplorerDir;
                        action.path = keel::String::from(parent_dir);
                    }
                }
            }

            auto emitNodeEntry = [&](auto& self_fn, CachedDirNode& node) -> void {
                auto scope_id = ui.IdScope(node.full_path.as_ref());

                if (node.is_dir) {
                    const bool exact_on_path = session.isDirOnSearchPath(node.full_path.as_ref());
                    const bool any_on_path = session.hasSubtreeOnSearchPath(node.full_path.as_ref());
                    guikit::TreeItemScope item = tree.Item(node.expanded, node.name.as_ref(), {
                        .badge = exact_on_path ? keel::StringRef("PATH") : keel::StringRef{},
                        .icon = guikit::Icon::Folder(),
                        .forceBranch = true
                    });
                    if (item.selected) {
                        m_selectedNodePath = node.full_path.clone();
                    }
                    if (has_extra_cols) {
                        item.RowCells([&]() {
                            emitTrailingMetaCells(&node);
                        });
                    }
                    if (item->doubleClicked || (tree_ctrl_enter && item.selected)) {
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
                        if (auto add_sub = menu.SubMenu("Add to Path", {.icon = guikit::Icon::Plus()})) {
                            if (add_sub.Item("Selected Folder", {.checked = exact_on_path, .hasCheck = true})) {
                                action.kind = PendingAction::Kind::AddPathDir;
                                action.path = node.full_path.clone();
                            }
                            if (add_sub.Item("Selected Folder and Subfolders")) {
                                action.kind = PendingAction::Kind::AddPathSubfolders;
                                action.path = node.full_path.clone();
                            }
                        }
                        if (auto rm_sub = menu.SubMenu("Remove from Path", {.disabled = !any_on_path})) {
                            if (rm_sub.Item("Selected Folder", {.disabled = !exact_on_path})) {
                                action.kind = PendingAction::Kind::RemovePathDir;
                                action.path = node.full_path.clone();
                            }
                            if (rm_sub.Item("Selected Folder and Subfolders", {.disabled = !any_on_path})) {
                                action.kind = PendingAction::Kind::RemovePathSubfolders;
                                action.path = node.full_path.clone();
                            }
                        }
                        if (menu.Item("Open in Explorer", {
                            .icon = guikit::Icon::ExternalLink(),
                            .disabled = !guikit::SupportsFileManagerReveal(ui)
                        })) {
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
                    if (leaf.selected) {
                        m_selectedNodePath = node.full_path.clone();
                    }
                    if (leaf) {
                        emitTrailingMetaCells(&node);
                    }
                    if (leaf->doubleClicked || (tree_enter_pressed && leaf.selected)) {
                        if (ext == ".mat") {
                            if (session.isConnected()) {
                                action.kind = PendingAction::Kind::LoadMat;
                                action.path = node.full_path.clone();
                            }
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
                            if (menu.Item("Run Script", {
                                .icon = guikit::Icon::Play(),
                                .disabled = !session.isConnected()
                            })) {
                                action.kind = PendingAction::Kind::RunFile;
                                action.path = node.full_path.clone();
                            }
                        }
                        if (ext == ".mat") {
                            if (menu.Item("Load into Workspace", {
                                .icon = guikit::Icon::Download(),
                                .disabled = !session.isConnected()
                            })) {
                                action.kind = PendingAction::Kind::LoadMat;
                                action.path = node.full_path.clone();
                            }
                        }
                        if (menu.Item("Reveal in Explorer", {
                            .icon = guikit::Icon::ExternalLink(),
                            .disabled = !guikit::SupportsFileManagerReveal(ui)
                        })) {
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

            if (m_groupMode == FilesystemGroupMode::None) {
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
            if (!modal_layout && on_open_filesystem) {
                if (bg_menu.Item("Open Filesystem", {.icon = guikit::Icon::Folder()})) {
                    action.kind = PendingAction::Kind::OpenFilesystem;
                }
                bg_menu.Separator();
            }
            const bool root_exact_on_path = !m_rootPath.empty() && session.isDirOnSearchPath(m_rootPath.as_ref());
            const bool root_any_on_path = !m_rootPath.empty() && session.hasSubtreeOnSearchPath(m_rootPath.as_ref());
            if (auto add_root_sub = bg_menu.SubMenu("Add Working Directory to Path", {
                .icon = guikit::Icon::Plus(),
                .disabled = m_rootPath.empty()
            })) {
                if (add_root_sub.Item("Working Directory", {.checked = root_exact_on_path, .hasCheck = true})) {
                    action.kind = PendingAction::Kind::AddPathDir;
                    action.path = m_rootPath.clone();
                }
                if (add_root_sub.Item("Working Directory and Subfolders")) {
                    action.kind = PendingAction::Kind::AddPathSubfolders;
                    action.path = m_rootPath.clone();
                }
            }
            if (auto rm_root_sub = bg_menu.SubMenu("Remove Working Directory from Path", {
                .disabled = m_rootPath.empty() || !root_any_on_path
            })) {
                if (rm_root_sub.Item("Working Directory", {.disabled = !root_exact_on_path})) {
                    action.kind = PendingAction::Kind::RemovePathDir;
                    action.path = m_rootPath.clone();
                }
                if (rm_root_sub.Item("Working Directory and Subfolders", {.disabled = !root_any_on_path})) {
                    action.kind = PendingAction::Kind::RemovePathSubfolders;
                    action.path = m_rootPath.clone();
                }
            }
            bg_menu.Separator();
            if (bg_menu.Item("Open Working Directory in Explorer", {
                .icon = guikit::Icon::ExternalLink(),
                .disabled = m_rootPath.empty() || !guikit::SupportsFileManagerReveal(ui)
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
                                if (on_fs_mutated) {
                                    on_fs_mutated();
                                }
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
                            if (on_fs_mutated) {
                                on_fs_mutated();
                            }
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
                        const keel::String dst = keel::path_normalize(keel::path_join(dir, m_renameNewName.as_ref()).as_ref());
                        const bool rename_is_dir = keel::fs_is_dir(m_renameOldPath.as_ref());
                        bool was_exact_path = false;
                        bool had_subfolders_path = false;
                        if (rename_is_dir && session.hasSubtreeOnSearchPath(m_renameOldPath.as_ref())) {
                            was_exact_path = session.isDirOnSearchPath(m_renameOldPath.as_ref());
                            const auto active_list = session.isConnected()
                                ? session.searchPaths()
                                : session.configuredSearchPaths();
                            const keel::String old_norm = keel::path_normalize(m_renameOldPath.as_ref());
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
                            had_subfolders_path = (!was_exact_path) || (subtree_hits > 1u);
                        }
                        const keel::Error err = keel::fs_rename(m_renameOldPath.as_ref(), dst.as_ref());
                        if (!err.is_ok()) {
                            m_errorMsg = keel::String::from("Rename failed");
                        } else {
                            if (was_exact_path || had_subfolders_path) {
                                keel::discard(session.removeSearchPath(m_renameOldPath.as_ref(), true));
                                if (keel::fs_is_dir(dst.as_ref())) {
                                    keel::discard(session.addSearchPath(dst.as_ref(), had_subfolders_path));
                                }
                            }
                            m_errorMsg.clear();
                            m_needsReload = true;
                            if (on_fs_mutated) {
                                on_fs_mutated();
                            }
                        }
                        m_renameOpen = false;
                    }
                }
            }
        }

        if (modal_layout) {
            keel::usize dir_count = 0u;
            keel::usize file_count = 0u;
            keel::u64 file_bytes = 0u;
            for (keel::usize i = 0u; i < m_rootChildren.size(); ++i) {
                const CachedDirNode& n = *m_rootChildren[i];
                if (!m_showHiddenFiles && isHiddenEntry(n.name.as_ref())) {
                    continue;
                }
                if (!m_filter.empty() &&
                    keel::utf8_find_case_insensitive(n.name.as_ref(), m_filter.as_ref()) == keel::kInvalidIndex) {
                    continue;
                }
                if (n.is_dir) {
                    ++dir_count;
                } else {
                    ++file_count;
                    file_bytes += n.size_bytes;
                }
            }

            if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
                sb.Segment({
                    .text = ui.Format(
                        "{} {}, {} {}",
                        dir_count,
                        dir_count == 1u ? "folder" : "folders",
                        file_count,
                        file_count == 1u ? "file" : "files"
                    ),
                    .priority = 10
                });
                sb.Separator();
                sb.Segment({
                    .text = formatFileSize(file_bytes, false, arena),
                    .priority = 5
                });
                if (!m_filter.empty()) {
                    sb.Separator();
                    sb.Segment({
                        .text = ui.Format("Filter: \"{}\"", m_filter),
                        .priority = 0
                    });
                }
                sb.Spacer();
                if (!window_metrics_text.empty()) {
                    sb.Segment({
                        .text = window_metrics_text,
                        .priority = -1
                    });
                }
            }
        }
    }

    // Apply deferred action safely outside tree iteration
    switch (action.kind) {
        case PendingAction::Kind::OpenFilesystem:
            if (on_open_filesystem) {
                on_open_filesystem();
            }
            break;
        case PendingAction::Kind::SetCwd: {
            const keel::String norm_target = keel::path_normalize(action.path.as_ref());
            if (session.isConnected()) {
                keel::discard(session.setCwd(norm_target.as_ref()));
            } else if (keel::fs_is_dir(norm_target.as_ref())) {
                session.setInitialCwd(norm_target.as_ref());
            }
            if (on_cwd_changed) {
                on_cwd_changed(norm_target.as_ref());
            }
            m_needsReload = true;
            break;
        }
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
            keel::discard(session.eval(keel::format("load('{}');", esc).as_ref(), false));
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
                if (action.is_dir && session.hasSubtreeOnSearchPath(action.path.as_ref())) {
                    keel::discard(session.removeSearchPath(action.path.as_ref(), true));
                }
                m_errorMsg.clear();
                m_needsReload = true;
                if (on_fs_mutated) {
                    on_fs_mutated();
                }
            }
            break;
        }
        case PendingAction::Kind::OpenExplorerDir:
            keel::discard(guikit::RevealInFileManager(ui, action.path.as_ref(), false));
            break;
        case PendingAction::Kind::RevealExplorerItem:
            keel::discard(guikit::RevealInFileManager(ui, action.path.as_ref(), true));
            break;
        case PendingAction::Kind::CopyPath:
            ui.SetClipboardText(action.path.as_ref());
            break;
        case PendingAction::Kind::AddPathDir:
            keel::discard(session.addSearchPath(action.path.as_ref(), false));
            break;
        case PendingAction::Kind::AddPathSubfolders:
            keel::discard(session.addSearchPath(action.path.as_ref(), true));
            break;
        case PendingAction::Kind::RemovePathDir:
            keel::discard(session.removeSearchPath(action.path.as_ref(), false));
            break;
        case PendingAction::Kind::RemovePathSubfolders:
            keel::discard(session.removeSearchPath(action.path.as_ref(), true));
            break;
        case PendingAction::Kind::None:
        default:
            break;
    }
}

} // namespace numkit::ide
