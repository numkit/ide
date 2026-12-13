#include <numkit/ide/views/widgets/working_dir_bar.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/fields/address_bar.hpp>
#include <guikit/layout/row.hpp>
#include <keel/algo.h>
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

} // namespace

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

    if (auto nav_row = guikit::Row(ui, {
        .gap = 4.0f,
        .align = guikit::Alignment::Center,
        .width = guikit::SizeMode::Stretch
    })) {
        if (guikit::Button(ui, {
            .icon = guikit::Icon::ArrowLeft(),
            .square = true,
            .tooltip = "Back",
            .disabled = !m_history.canGoBack(),
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Outline
        })) {
            const keel::StringRef back = m_history.goBack();
            if (!back.empty()) {
                pending_cwd = keel::String::from(back);
                from_history_step = true;
            }
        }

        if (guikit::Button(ui, {
            .icon = guikit::Icon::ArrowRight(),
            .square = true,
            .tooltip = "Forward",
            .disabled = !m_history.canGoForward(),
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Outline
        })) {
            const keel::StringRef fwd = m_history.goForward();
            if (!fwd.empty()) {
                pending_cwd = keel::String::from(fwd);
                from_history_step = true;
            }
        }

        if (guikit::Button(ui, {
            .icon = guikit::Icon::ArrowUp(),
            .square = true,
            .tooltip = "Parent folder",
            .disabled = !can_go_up,
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Outline
        })) {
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
            [this](keel::usize seg_idx, keel::Array<guikit::AddressBarEntry>& out) {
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
            {
                .leadingIcon = guikit::Icon::Folder(),
                .placeholder = "Working directory...",
                .editable = true,
                .showTrailingSeparator = m_hasChildDirs,
                .size = guikit::UiSize::Sm,
                .width = guikit::SizeMode::Stretch
            }
        );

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

        if (guikit::Button(ui, {
            .text = "Browse",
            .icon = guikit::Icon::Folder(),
            .tooltip = supports_native_dialogs
                ? "Choose working directory..."
                : "Choose working directory (virtual filesystem)...",
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Outline
        })) {
            if (supports_native_dialogs) {
                guikit::FileDialogOptions fopts;
                fopts.kind = guikit::FileDialogKind::SelectFolder;
                fopts.title = "Choose Working Directory";
                fopts.defaultPath = m_rootPath.as_ref();
                const guikit::FileDialogResult res = host.showFileDialog
                    ? guikit::ShowSelectFolderDialog(ui, fopts)
                    : (window != nullptr ? window->ShowFileDialog(fopts) : guikit::FileDialogResult{});
                if (res.supported) {
                    if (res.accepted && !res.paths.empty()) {
                        pending_cwd = keel::path_normalize(res.paths[0u].as_ref());
                    }
                } else if (on_open_virtual_picker) {
                    on_open_virtual_picker(m_rootPath.as_ref());
                }
            } else if (on_open_virtual_picker) {
                on_open_virtual_picker(m_rootPath.as_ref());
            }
        }
    }

    if (!pending_cwd.empty()) {
        if (session.isConnected()) {
            keel::discard(session.setCwd(pending_cwd.as_ref()));
        } else if (keel::fs_is_dir(pending_cwd.as_ref())) {
            session.setInitialCwd(pending_cwd.as_ref());
            syncToCwdIfNeeded(session);
        }
        if (from_history_step) {
            m_pathInput = formatNativePath(pending_cwd.as_ref());
        }
        if (on_cwd_changed) {
            on_cwd_changed(pending_cwd.as_ref());
        }
    }
}

} // namespace numkit::ide
