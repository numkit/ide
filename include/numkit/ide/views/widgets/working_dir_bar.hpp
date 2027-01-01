#pragma once

#include <guikit/app/main_window.hpp>
#include <guikit/context.hpp>
#include <guikit/fields/path_address_bar.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>

namespace numkit::ide {

/// Thin NumKit `EngineSession` adapter around `guikit::PathAddressBar`.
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

    void promptAndSelectDirectory(
        guikit::Context& ui,
        EngineSession& session,
        guikit::MainWindow* window,
        BrowseVirtualCallback on_open_virtual_picker = {},
        CwdChangedCallback on_cwd_changed = {},
        keel::StringRef dialog_title = "Choose Working Directory"
    );

    void selectDirectory(
        guikit::Context& ui,
        EngineSession& session,
        keel::StringRef dir,
        CwdChangedCallback on_cwd_changed = {}
    );

    void clearRecentDirectories() { m_bar.ClearRecentDirectories(); }

    [[nodiscard]] static keel::String formatDisplayPath(keel::StringRef normalized_path) {
        return guikit::PathAddressBar::FormatDisplayPath(normalized_path);
    }

    [[nodiscard]] keel::StringRef currentPath() const noexcept { return m_bar.CurrentPath(); }
    [[nodiscard]] keel::StringRef rootBoundary() const noexcept { return m_bar.RootBoundary(); }
    void setRootBoundary(keel::StringRef root_boundary) { m_bar.SetRootBoundary(root_boundary); }
    void setShowHiddenFiles(bool show) noexcept { m_showHiddenFiles = show; }

    [[nodiscard]] bool canGoBack() const noexcept { return m_bar.CanGoBack(); }
    [[nodiscard]] bool canGoForward() const noexcept { return m_bar.CanGoForward(); }

    [[nodiscard]] keel::ArrayRef<keel::String> recentDirectories() const noexcept {
        return m_bar.RecentDirectories();
    }
    void setRecentDirectories(keel::ArrayRef<keel::String> dirs) {
        m_bar.SetRecentDirectories(dirs);
    }
    void recordRecentDirectory(keel::StringRef dir) {
        m_bar.RecordRecentDirectory(dir);
    }
    [[nodiscard]] keel::u64 historyRevision() const noexcept {
        return m_bar.HistoryRevision();
    }

    [[nodiscard]] guikit::Id backButtonId() const noexcept { return m_bar.BackButtonId(); }
    [[nodiscard]] guikit::Id forwardButtonId() const noexcept { return m_bar.ForwardButtonId(); }
    [[nodiscard]] guikit::Id upButtonId() const noexcept { return m_bar.UpButtonId(); }
    [[nodiscard]] guikit::Id browseButtonId() const noexcept { return m_bar.BrowseButtonId(); }

private:
    void applyCwdToSession(
        EngineSession& session,
        keel::StringRef norm_dir,
        const CwdChangedCallback& on_cwd_changed
    );

    guikit::PathAddressBar m_bar{};
    bool m_showHiddenFiles = false;
    keel::u64 m_syncedCwdRev = 0u;
    keel::String m_lastSessionCwd{};
};

} // namespace numkit::ide
