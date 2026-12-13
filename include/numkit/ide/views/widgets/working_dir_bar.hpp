#pragma once

#include <guikit/context.hpp>
#include <guikit/app/main_window.hpp>
#include <keel/array.h>
#include <keel/core.h>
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

    [[nodiscard]] keel::StringRef currentPath() const noexcept { return m_rootPath.as_ref(); }

    [[nodiscard]] bool canGoBack() const noexcept { return m_history.canGoBack(); }
    [[nodiscard]] bool canGoForward() const noexcept { return m_history.canGoForward(); }

    [[nodiscard]] keel::ArrayRef<keel::String> recentDirectories() const noexcept {
        return m_history.recent();
    }
    void setRecentDirectories(keel::ArrayRef<keel::String> dirs) {
        m_history.setRecent(dirs);
    }
    [[nodiscard]] keel::u64 historyRevision() const noexcept {
        return m_history.recentRevision();
    }

private:
    void syncToCwdIfNeeded(const EngineSession& session);
    void rebuildSegments();

    keel::String m_rootPath{};
    keel::String m_pathInput{};
    keel::Array<keel::String> m_segmentLabels{};
    keel::Array<keel::String> m_segmentPaths{};
    NavigationHistory m_history{};
    keel::u64 m_syncedCwdRev = 0u;
    bool m_hasChildDirs = false;
};

} // namespace numkit::ide
