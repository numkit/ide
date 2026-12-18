#pragma once

#include <guikit/context.hpp>
#include <guikit/app/main_window.hpp>
#include <guikit/fields/address_bar.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/fs.h>
#include <keel/function.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/navigation_history.hpp>

namespace numkit::ide {

/// Stretchable working-directory toolbar widget with Back / Forward / Up navigation,
/// MATLAB-style breadcrumb AddressBar (with interactive `>` subfolder dropdowns, inline
/// text editing, and MRU history dropdown), and a Browse button.
class WorkingDirBar {
public:
    using BrowseVirtualCallback = keel::Function<void(keel::StringRef current_dir)>;
    using CwdChangedCallback = keel::Function<void(keel::StringRef new_dir)>;

    void render(
        guikit::Context& ui,
        EngineSession& session,
        guikit::MainWindow* window,
        BrowseVirtualCallback on_open_virtual_picker = {},
        CwdChangedCallback on_cwd_changed = {}
    );

    /// Opens the native OS folder selection dialog (or falls back to `on_open_virtual_picker`)
    /// and applies the chosen directory as the active working directory (`session.setCwd` when
    /// connected, or `session.setInitialCwd` offline), updating navigation history and invoking
    /// `on_cwd_changed`.
    void promptAndSelectDirectory(
        guikit::Context& ui,
        EngineSession& session,
        guikit::MainWindow* window,
        BrowseVirtualCallback on_open_virtual_picker = {},
        CwdChangedCallback on_cwd_changed = {},
        keel::StringRef dialog_title = "Choose Working Directory"
    );

    /// Switches the active working directory directly to `dir` (without opening a picker dialog).
    void selectDirectory(
        guikit::Context& ui,
        EngineSession& session,
        keel::StringRef dir,
        CwdChangedCallback on_cwd_changed = {}
    );

    void clearRecentDirectories() { m_history.setRecent({}); }

    [[nodiscard]] static keel::String formatDisplayPath(keel::StringRef normalized_path);

    [[nodiscard]] keel::StringRef currentPath() const noexcept { return m_rootPath.as_ref(); }

    [[nodiscard]] bool canGoBack() const noexcept { return m_history.canGoBack(); }
    [[nodiscard]] bool canGoForward() const noexcept { return m_history.canGoForward(); }

    [[nodiscard]] keel::ArrayRef<keel::String> recentDirectories() const noexcept {
        return m_history.recent();
    }
    void setRecentDirectories(keel::ArrayRef<keel::String> dirs) {
        m_history.setRecent(dirs);
    }
    void recordRecentDirectory(keel::StringRef dir) {
        if (!dir.empty()) {
            m_history.recordRecent(keel::path_normalize(dir));
        }
    }
    [[nodiscard]] keel::u64 historyRevision() const noexcept {
        return m_history.recentRevision();
    }

    [[nodiscard]] guikit::Id backButtonId() const noexcept { return m_backBtnId; }
    [[nodiscard]] guikit::Id forwardButtonId() const noexcept { return m_forwardBtnId; }
    [[nodiscard]] guikit::Id upButtonId() const noexcept { return m_upBtnId; }
    [[nodiscard]] guikit::Id browseButtonId() const noexcept { return m_browseBtnId; }

private:
    struct CachedDirEntry {
        keel::String name{};
        keel::String normalized_path{};
    };

    void syncToCwdIfNeeded(const EngineSession& session);
    void applyPendingCwd(
        guikit::Context& ui,
        EngineSession& session,
        keel::StringRef new_cwd,
        bool update_input_text,
        const CwdChangedCallback& on_cwd_changed
    );
    void rebuildSegments();
    void populateCompletions(keel::StringRef query, keel::Array<guikit::AddressBarEntry>& out);

    keel::String m_rootPath{};
    keel::String m_pathInput{};
    keel::Array<keel::String> m_segmentLabels{};
    keel::Array<keel::String> m_segmentPaths{};
    keel::String m_completeCacheDir{};
    keel::Array<CachedDirEntry> m_completeCacheEntries{};
    NavigationHistory m_history{};
    keel::u64 m_syncedCwdRev = 0u;
    guikit::Id m_backBtnId{};
    guikit::Id m_forwardBtnId{};
    guikit::Id m_upBtnId{};
    guikit::Id m_browseBtnId{};
    bool m_hasChildDirs = false;
};

} // namespace numkit::ide
