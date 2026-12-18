#include <numkit/ide/views/widgets/working_dir_bar.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/fields/address_bar.hpp>
#include <guikit/overlays/toast.hpp>
#include <keel/algo.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/utf8.h>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::String formatNativePath(keel::StringRef normalized_path) {
    keel::String out = keel::String::from(normalized_path);
    constexpr char native_sep = keel::fs_native_sep();
    if constexpr (native_sep != '/') {
        for (keel::usize i = 0u; i < out.size(); ++i) {
            if (out[i] == '/') {
                out[i] = native_sep;
            }
        }
    }
    return out;
}

[[nodiscard]] bool isAsciiDrivePrefix(keel::StringRef p) noexcept {
    if (p.size() < 2u || p[1u] != ':') {
        return false;
    }
    const char c = p[0u];
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

/// Splits a normalized forward-slash path into display labels and cumulative normalized full paths.
/// Handles Windows drive roots (`C:/...`), UNC roots (`//server/share/...`), and POSIX roots (`/...`).
void splitNormalizedPath(
    keel::StringRef normalized,
    keel::Array<keel::String>& out_labels,
    keel::Array<keel::String>& out_paths
) {
    out_labels.clear();
    out_paths.clear();
    if (normalized.empty()) {
        return;
    }

    keel::usize pos = 0u;
    keel::String accum;

    if (normalized.size() >= 2u && normalized[0u] == '/' && normalized[1u] == '/') {
        // UNC root: `//server/share`
        pos = 2u;
        const keel::usize s1 = normalized.find('/', pos);
        if (s1 == keel::StringRef::npos) {
            out_labels.push_back(keel::String::from(normalized));
            out_paths.push_back(keel::String::from(normalized));
            return;
        }
        const keel::usize s2 = normalized.find('/', s1 + 1u);
        const keel::usize root_end = (s2 == keel::StringRef::npos) ? normalized.size() : s2;
        accum = keel::String::from(normalized.substr(0u, root_end));
        out_labels.push_back(accum.clone());
        out_paths.push_back(accum.clone());
        pos = (s2 == keel::StringRef::npos) ? normalized.size() : (s2 + 1u);
    } else if (isAsciiDrivePrefix(normalized)) {
        // Drive root: `C:` -> full path `C:/`
        out_labels.push_back(keel::String::from(normalized.substr(0u, 2u)));
        accum = keel::String::from(normalized.substr(0u, 2u));
        accum.push_back('/');
        out_paths.push_back(accum.clone());
        pos = 2u;
        while (pos < normalized.size() && normalized[pos] == '/') {
            ++pos;
        }
    } else if (normalized[0u] == '/') {
        // POSIX root: `/`
        out_labels.push_back(keel::String::from("/"));
        accum = keel::String::from("/");
        out_paths.push_back(accum.clone());
        pos = 1u;
        while (pos < normalized.size() && normalized[pos] == '/') {
            ++pos;
        }
    }

    while (pos < normalized.size()) {
        const keel::usize slash = normalized.find('/', pos);
        const keel::usize end = (slash == keel::StringRef::npos) ? normalized.size() : slash;
        if (end > pos) {
            const keel::StringRef part = normalized.substr(pos, end - pos);
            if (!accum.empty() && accum.back() != '/') {
                accum.push_back('/');
            }
            accum.append(part);
            out_labels.push_back(keel::String::from(part));
            out_paths.push_back(accum.clone());
        }
        if (slash == keel::StringRef::npos) {
            break;
        }
        pos = slash + 1u;
    }
}

[[nodiscard]] keel::StringRef trimAsciiWhitespace(keel::StringRef s) noexcept {
    keel::usize lo = 0u;
    keel::usize hi = s.size();
    while (lo < hi && (s[lo] == ' ' || s[lo] == '\t' || s[lo] == '\r' || s[lo] == '\n')) {
        ++lo;
    }
    while (hi > lo && (s[hi - 1u] == ' ' || s[hi - 1u] == '\t' || s[hi - 1u] == '\r' || s[hi - 1u] == '\n')) {
        --hi;
    }
    return s.substr(lo, hi - lo);
}

[[nodiscard]] constexpr char asciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? keel::as<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] bool asciiLessIgnoreCase(keel::StringRef a, keel::StringRef b) noexcept {
    const keel::usize n = keel::min(a.size(), b.size());
    for (keel::usize i = 0u; i < n; ++i) {
        const char ca = asciiLower(a[i]);
        const char cb = asciiLower(b[i]);
        if (ca != cb) {
            return ca < cb;
        }
    }
    return a.size() < b.size();
}

[[nodiscard]] bool asciiStartsWithIgnoreCase(keel::StringRef haystack, keel::StringRef needle) noexcept {
    if (needle.size() > haystack.size()) {
        return false;
    }
    for (keel::usize i = 0u; i < needle.size(); ++i) {
        if (asciiLower(haystack[i]) != asciiLower(needle[i])) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool asciiContainsIgnoreCase(keel::StringRef haystack, keel::StringRef needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > haystack.size()) {
        return false;
    }
    const keel::usize limit = haystack.size() - needle.size();
    for (keel::usize i = 0u; i <= limit; ++i) {
        bool match = true;
        for (keel::usize j = 0u; j < needle.size(); ++j) {
            if (asciiLower(haystack[i + j]) != asciiLower(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

} // namespace

void WorkingDirBar::populateCompletions(keel::StringRef query, keel::Array<guikit::AddressBarEntry>& out) {
    const keel::StringRef trimmed = trimAsciiWhitespace(query);
    if (trimmed.empty() && m_rootPath.empty()) {
        return;
    }

    keel::usize last_sep = keel::StringRef::npos;
    for (keel::usize i = trimmed.size(); i > 0u; --i) {
        const char c = trimmed[i - 1u];
        if (c == '/' || c == '\\') {
            last_sep = i - 1u;
            break;
        }
    }

    keel::String parent_dir;
    keel::StringRef prefix{};
    if (last_sep != keel::StringRef::npos) {
        const keel::StringRef raw_parent = trimmed.substr(0u, last_sep + 1u);
        prefix = trimmed.substr(last_sep + 1u);
        parent_dir = keel::path_is_absolute(raw_parent)
            ? keel::path_normalize(raw_parent)
            : (m_rootPath.empty()
                ? keel::path_normalize(raw_parent)
                : keel::path_normalize(keel::path_join(m_rootPath.as_ref(), raw_parent).as_ref()));
    } else {
        parent_dir = m_rootPath.clone();
        prefix = trimmed;
    }

    if (!parent_dir.empty() && m_completeCacheDir != parent_dir) {
        m_completeCacheDir = parent_dir.clone();
        m_completeCacheEntries.clear();
        if (keel::fs_is_dir(parent_dir.as_ref())) {
            keel::discard(keel::fs_read_dir(parent_dir.as_ref(), [&](const keel::DirEntry& e) {
                if (!e.is_dir) {
                    return true;
                }
                m_completeCacheEntries.push_back(CachedDirEntry{
                    .name = keel::String::from(e.name),
                    .normalized_path = keel::path_normalize(e.full_path)
                });
                return m_completeCacheEntries.size() < 512u;
            }));
            keel::sort(
                m_completeCacheEntries.begin(),
                m_completeCacheEntries.end(),
                [](const CachedDirEntry& a, const CachedDirEntry& b) {
                    return asciiLessIgnoreCase(a.name.as_ref(), b.name.as_ref());
                }
            );
        }
    }

    constexpr keel::usize kMaxSuggestions = 32u;
    auto pushDir = [&](const CachedDirEntry& entry) {
        if (out.size() >= kMaxSuggestions) {
            return;
        }
        keel::String native = formatNativePath(entry.normalized_path.as_ref());
        keel::String tab_val = native.clone();
        if (!tab_val.empty() && tab_val.back() != '/' && tab_val.back() != '\\') {
            tab_val.push_back(keel::fs_native_sep());
        }
        out.push_back(guikit::AddressBarEntry{
            .text = native.clone(),
            .value = keel::move(native),
            .tabValue = keel::move(tab_val),
            .icon = guikit::Icon::Folder()
        });
    };

    // Pass 1: prefix matches (starts_with)
    for (keel::usize i = 0u; i < m_completeCacheEntries.size() && out.size() < kMaxSuggestions; ++i) {
        if (prefix.empty() || asciiStartsWithIgnoreCase(m_completeCacheEntries[i].name.as_ref(), prefix)) {
            pushDir(m_completeCacheEntries[i]);
        }
    }
    // Pass 2: substring matches (contains)
    if (!prefix.empty()) {
        for (keel::usize i = 0u; i < m_completeCacheEntries.size() && out.size() < kMaxSuggestions; ++i) {
            const keel::StringRef name = m_completeCacheEntries[i].name.as_ref();
            if (!asciiStartsWithIgnoreCase(name, prefix) && asciiContainsIgnoreCase(name, prefix)) {
                pushDir(m_completeCacheEntries[i]);
            }
        }
    }

    // Pass 3: matching recent MRU directories not already listed
    if (!trimmed.empty() && out.size() < kMaxSuggestions) {
        const keel::ArrayRef<keel::String> recent = m_history.recent();
        for (keel::usize i = 0u; i < recent.size() && out.size() < kMaxSuggestions; ++i) {
            keel::String rec_native = formatNativePath(recent[i].as_ref());
            if (!asciiContainsIgnoreCase(rec_native.as_ref(), trimmed)) {
                continue;
            }
            bool dup = false;
            for (keel::usize j = 0u; j < out.size(); ++j) {
                if (keel::ascii_equals_ignore_case(out[j].value.as_ref(), rec_native.as_ref())) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                keel::String tab_val = rec_native.clone();
                if (!tab_val.empty() && tab_val.back() != '/' && tab_val.back() != '\\') {
                    tab_val.push_back(keel::fs_native_sep());
                }
                out.push_back(guikit::AddressBarEntry{
                    .text = rec_native.clone(),
                    .value = keel::move(rec_native),
                    .tabValue = keel::move(tab_val),
                    .suffix = keel::String::from("Recent"),
                    .icon = guikit::Icon::Folder()
                });
            }
        }
    }
}

void WorkingDirBar::rebuildSegments() {
    splitNormalizedPath(m_rootPath.as_ref(), m_segmentLabels, m_segmentPaths);
    m_hasChildDirs = false;
    if (!m_rootPath.empty()) {
        keel::discard(keel::fs_read_dir(m_rootPath.as_ref(), [&](const keel::DirEntry& e) {
            if (e.is_dir) {
                m_hasChildDirs = true;
                return false;
            }
            return true;
        }));
    }
}

void WorkingDirBar::syncToCwdIfNeeded(const EngineSession& session) {
    if (m_syncedCwdRev == session.cwdRevision() && !m_rootPath.empty()) {
        return;
    }
    m_syncedCwdRev = session.cwdRevision();
    keel::String norm = session.cwd().empty() ? keel::String{} : keel::path_normalize(session.cwd());
    if (norm.empty()) {
        if (auto cur = keel::fs_current_dir(); cur.is_ok()) {
            norm = keel::path_normalize(cur.value().as_ref());
        }
    }
    const bool path_changed = (norm != m_rootPath);
    m_rootPath = norm.clone();
    if (!m_rootPath.empty()) {
        m_history.visit(m_rootPath.as_ref());
    }
    if (path_changed || m_segmentLabels.empty()) {
        rebuildSegments();
    }
    if (path_changed || m_pathInput.empty()) {
        m_pathInput = formatNativePath(m_rootPath.as_ref());
    }
}

void WorkingDirBar::applyPendingCwd(
    guikit::Context& ui,
    EngineSession& session,
    keel::StringRef new_cwd,
    bool update_input_text,
    const CwdChangedCallback& on_cwd_changed
) {
    if (new_cwd.empty()) {
        return;
    }
    if (!keel::fs_is_dir(new_cwd)) {
        keel::discard(m_history.removeRecent(new_cwd));
        m_pathInput = formatNativePath(m_rootPath.as_ref());
        const keel::String msg = keel::format("Folder '{}' does not exist.", formatNativePath(new_cwd));
        keel::discard(guikit::ShowToast(ui, {
            .title = "Cannot Open Folder",
            .message = ui.AllocString(msg.as_ref()),
            .variant = guikit::UiVariant::Danger,
            .duration = 4.0f
        }));
        ui.RequestRepaint(2);
        return;
    }
    if (session.isConnected()) {
        keel::discard(session.setCwd(new_cwd));
    } else {
        session.setInitialCwd(new_cwd);
        syncToCwdIfNeeded(session);
    }
    if (update_input_text) {
        m_pathInput = formatNativePath(new_cwd);
    }
    if (on_cwd_changed) {
        on_cwd_changed(new_cwd);
    }
}

keel::String WorkingDirBar::formatDisplayPath(keel::StringRef normalized_path) {
    return formatNativePath(normalized_path);
}

void WorkingDirBar::selectDirectory(
    guikit::Context& ui,
    EngineSession& session,
    keel::StringRef dir,
    CwdChangedCallback on_cwd_changed
) {
    if (dir.empty()) {
        return;
    }
    const keel::String norm = keel::path_normalize(dir);
    applyPendingCwd(ui, session, norm.as_ref(), false, on_cwd_changed);
}

void WorkingDirBar::promptAndSelectDirectory(
    guikit::Context& ui,
    EngineSession& session,
    guikit::MainWindow* window,
    BrowseVirtualCallback on_open_virtual_picker,
    CwdChangedCallback on_cwd_changed,
    keel::StringRef dialog_title
) {
    syncToCwdIfNeeded(session);

    const auto& host = ui.GetWindowHostService();
    const bool supports_native_dialogs = host.supportsFileDialogs
        ? host.supportsFileDialogs()
        : (window != nullptr && !host.showFileDialog);

    if (supports_native_dialogs) {
        guikit::FileDialogOptions fopts;
        fopts.kind = guikit::FileDialogKind::SelectFolder;
        fopts.title = dialog_title;
        fopts.defaultPath = m_rootPath.as_ref();
        const guikit::FileDialogResult res = host.showFileDialog
            ? guikit::ShowSelectFolderDialog(ui, fopts)
            : (window != nullptr ? window->ShowFileDialog(fopts) : guikit::FileDialogResult{});
        if (res.supported) {
            if (res.accepted && !res.paths.empty()) {
                const keel::String chosen = keel::path_normalize(res.paths[0u].as_ref());
                applyPendingCwd(ui, session, chosen.as_ref(), false, on_cwd_changed);
            }
        } else if (on_open_virtual_picker) {
            on_open_virtual_picker(m_rootPath.as_ref());
        }
    } else if (on_open_virtual_picker) {
        on_open_virtual_picker(m_rootPath.as_ref());
    }
}

void WorkingDirBar::render(
    guikit::Context& ui,
    EngineSession& session,
    guikit::MainWindow* window,
    BrowseVirtualCallback on_open_virtual_picker,
    CwdChangedCallback on_cwd_changed
) {
    syncToCwdIfNeeded(session);

    const auto& host = ui.GetWindowHostService();
    const bool supports_native_dialogs = host.supportsFileDialogs
        ? host.supportsFileDialogs()
        : (window != nullptr && !host.showFileDialog);

    const keel::StringRef parent_dir = m_rootPath.empty()
        ? keel::StringRef{}
        : keel::path_dirname(m_rootPath.as_ref());
    const bool can_go_up = !parent_dir.empty() && parent_dir != m_rootPath.as_ref();

    keel::String pending_cwd{};
    bool from_history_step = false;

    const guikit::Response back_res = guikit::Button(ui, {
        .icon = guikit::Icon::ArrowLeft(),
        .square = true,
        .tooltip = "Back",
        .disabled = !m_history.canGoBack(),
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Ghost
    });
    m_backBtnId = back_res.id;
    if (back_res) {
        const keel::StringRef back = m_history.goBack();
        if (!back.empty()) {
            pending_cwd = keel::String::from(back);
            from_history_step = true;
        }
    }

    const guikit::Response fwd_res = guikit::Button(ui, {
        .icon = guikit::Icon::ArrowRight(),
        .square = true,
        .tooltip = "Forward",
        .disabled = !m_history.canGoForward(),
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Ghost
    });
    m_forwardBtnId = fwd_res.id;
    if (fwd_res) {
        const keel::StringRef fwd = m_history.goForward();
        if (!fwd.empty()) {
            pending_cwd = keel::String::from(fwd);
            from_history_step = true;
        }
    }

    const guikit::Response up_res = guikit::Button(ui, {
        .icon = guikit::Icon::ArrowUp(),
        .square = true,
        .tooltip = "Parent folder",
        .disabled = !can_go_up,
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Ghost
    });
    m_upBtnId = up_res.id;
    if (up_res) {
        pending_cwd = keel::String::from(parent_dir);
    }

    // Build transient view slices for guikit::AddressBar
    keel::Array<guikit::AddressBarSegment> seg_views;
    seg_views.reserve(m_segmentLabels.size());
    for (keel::usize i = 0u; i < m_segmentLabels.size(); ++i) {
        seg_views.push_back(guikit::AddressBarSegment{
            .text = m_segmentLabels[i].as_ref()
        });
    }

    const keel::ArrayRef<keel::String> recent_norm = m_history.recent();
    keel::Array<keel::String> hist_display;
    keel::Array<guikit::AddressBarHistoryItem> hist_views;
    hist_display.reserve(recent_norm.size());
    hist_views.reserve(recent_norm.size());
    for (keel::usize i = 0u; i < recent_norm.size(); ++i) {
        hist_display.push_back(formatNativePath(recent_norm[i].as_ref()));
    }
    for (keel::usize i = 0u; i < hist_display.size(); ++i) {
        hist_views.push_back(guikit::AddressBarHistoryItem{
            .text = hist_display[i].as_ref(),
            .icon = guikit::Icon::Folder()
        });
    }

    const guikit::AddressBarResult bar = guikit::AddressBar(
        ui,
        m_pathInput,
        seg_views.as_ref(),
        hist_views.as_ref(),
        guikit::AddressBarCallbacks{
            .onChildren = [this](keel::usize seg_idx, keel::Array<guikit::AddressBarEntry>& out) {
                if (seg_idx >= m_segmentPaths.size()) {
                    return;
                }
                const keel::StringRef dir_path = m_segmentPaths[seg_idx].as_ref();
                const keel::StringRef active_child = (seg_idx + 1u < m_segmentLabels.size())
                    ? m_segmentLabels[seg_idx + 1u].as_ref()
                    : keel::StringRef{};

                keel::Array<guikit::AddressBarEntry> dirs;
                keel::discard(keel::fs_read_dir(dir_path, [&](const keel::DirEntry& e) {
                    if (!e.is_dir) {
                        return true;
                    }
                    dirs.push_back(guikit::AddressBarEntry{
                        .text = keel::String::from(e.name),
                        .value = keel::path_normalize(e.full_path),
                        .icon = guikit::Icon::Folder(),
                        .active = !active_child.empty() && keel::ascii_equals_ignore_case(e.name, active_child)
                    });
                    return dirs.size() < 512u;
                }));

                keel::sort(dirs.begin(), dirs.end(), [](const guikit::AddressBarEntry& a, const guikit::AddressBarEntry& b) {
                    return asciiLessIgnoreCase(a.text.as_ref(), b.text.as_ref());
                });

                out.reserve(dirs.size());
                for (keel::usize i = 0u; i < dirs.size(); ++i) {
                    out.push_back(keel::move(dirs[i]));
                }
            },
            .onComplete = [this](keel::StringRef query, keel::Array<guikit::AddressBarEntry>& out) {
                populateCompletions(query, out);
            }
        },
        {
            .leadingIcon = guikit::Icon::Folder(),
            .placeholder = "Working directory...",
            .editable = true,
            .showTrailingSeparator = m_hasChildDirs,
            .size = guikit::UiSize::Sm,
            .width = guikit::SizeMode::Stretch
        }
    );

    if (!bar.isEditing && !m_completeCacheDir.empty()) {
        m_completeCacheDir.clear();
        m_completeCacheEntries.clear();
    }

    if (bar.clickedSegment.has_value() && *bar.clickedSegment < m_segmentPaths.size()) {
        pending_cwd = m_segmentPaths[*bar.clickedSegment].clone();
    } else if (bar.childSegment.has_value() && !bar.selectedChildValue.empty()) {
        pending_cwd = keel::path_normalize(bar.selectedChildValue);
    } else if (bar.selectedHistory.has_value() && *bar.selectedHistory < recent_norm.size()) {
        pending_cwd = recent_norm[*bar.selectedHistory].clone();
    } else if (bar.submittedText) {
        const keel::StringRef trimmed = trimAsciiWhitespace(m_pathInput.as_ref());
        if (!trimmed.empty()) {
            keel::String candidate = keel::path_is_absolute(trimmed)
                ? keel::path_normalize(trimmed)
                : (m_rootPath.empty()
                    ? keel::path_normalize(trimmed)
                    : keel::path_normalize(keel::path_join(m_rootPath.as_ref(), trimmed).as_ref()));
            if (keel::fs_is_dir(candidate.as_ref())) {
                pending_cwd = keel::move(candidate);
            } else {
                m_pathInput = formatNativePath(m_rootPath.as_ref());
            }
        } else {
            m_pathInput = formatNativePath(m_rootPath.as_ref());
        }
    }

    const guikit::Response browse_res = guikit::Button(ui, {
        .icon = guikit::Icon::Folder(),
        .square = true,
        .tooltip = supports_native_dialogs
            ? "Choose working directory..."
            : "Choose working directory (virtual filesystem)...",
        .size = guikit::UiSize::Sm,
        .style = guikit::ButtonStyle::Ghost
    });
    m_browseBtnId = browse_res.id;
    if (browse_res) {
        promptAndSelectDirectory(
            ui,
            session,
            window,
            keel::move(on_open_virtual_picker),
            [&on_cwd_changed](keel::StringRef new_dir) {
                if (on_cwd_changed) {
                    on_cwd_changed(new_dir);
                }
            }
        );
    }

    if (!pending_cwd.empty()) {
        applyPendingCwd(ui, session, pending_cwd.as_ref(), from_history_step, on_cwd_changed);
    }
}

} // namespace numkit::ide
