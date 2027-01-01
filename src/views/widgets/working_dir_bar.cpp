#include <numkit/ide/views/widgets/working_dir_bar.hpp>

#include <keel/fs.h>

namespace numkit::ide {

void WorkingDirBar::applyCwdToSession(
    EngineSession& session,
    keel::StringRef norm_dir,
    const CwdChangedCallback& on_cwd_changed
) {
    if (norm_dir.empty()) {
        return;
    }
    if (session.isConnected()) {
        keel::discard(session.setCwd(norm_dir));
    } else if (keel::fs_is_dir(norm_dir)) {
        session.setInitialCwd(norm_dir);
    }
    m_syncedCwdRev = session.cwdRevision();
    m_lastSessionCwd = keel::String::from(norm_dir);
    if (on_cwd_changed) {
        on_cwd_changed(norm_dir);
    }
}

void WorkingDirBar::render(
    guikit::Context& ui,
    EngineSession& session,
    guikit::MainWindow* window,
    BrowseVirtualCallback on_open_virtual_picker,
    CwdChangedCallback on_cwd_changed
) {
    keel::StringRef cur = session.cwd();
    if (cur.empty()) {
        cur = m_bar.CurrentPath();
    }
    if (m_syncedCwdRev != session.cwdRevision()) {
        m_syncedCwdRev = session.cwdRevision();
        m_lastSessionCwd = keel::String::from(cur);
    }

    guikit::PathAddressBarOptions opts{};
    opts.placeholder = "Working directory...";
    opts.browseTooltip = "Choose working directory...";
    opts.virtualBrowseTooltip = "Choose working directory (virtual filesystem)...";
    opts.dialogTitle = "Choose Working Directory";
    opts.rootBoundary = m_bar.RootBoundary();
    opts.showHiddenFiles = m_showHiddenFiles;

    m_bar.Render(
        ui,
        cur,
        window ? keel::Optional<guikit::MainWindow&>(*window) : keel::kNullOpt,
        opts,
        [this, &session, on_cwd_changed = keel::move(on_cwd_changed)](keel::StringRef next_dir) {
            applyCwdToSession(session, next_dir, on_cwd_changed);
        },
        keel::move(on_open_virtual_picker)
    );
}

void WorkingDirBar::promptAndSelectDirectory(
    guikit::Context& ui,
    EngineSession& session,
    guikit::MainWindow* window,
    BrowseVirtualCallback on_open_virtual_picker,
    CwdChangedCallback on_cwd_changed,
    keel::StringRef dialog_title
) {
    const keel::StringRef cur = !session.cwd().empty() ? session.cwd() : m_bar.CurrentPath();
    m_bar.PromptAndSelectDirectory(
        ui,
        cur,
        window ? keel::Optional<guikit::MainWindow&>(*window) : keel::kNullOpt,
        [this, &session, on_cwd_changed = keel::move(on_cwd_changed)](keel::StringRef next_dir) {
            applyCwdToSession(session, next_dir, on_cwd_changed);
        },
        keel::move(on_open_virtual_picker),
        dialog_title
    );
}

void WorkingDirBar::selectDirectory(
    guikit::Context& ui,
    EngineSession& session,
    keel::StringRef dir,
    CwdChangedCallback on_cwd_changed
) {
    m_bar.SelectDirectory(
        ui,
        dir,
        [this, &session, on_cwd_changed = keel::move(on_cwd_changed)](keel::StringRef next_dir) {
            applyCwdToSession(session, next_dir, on_cwd_changed);
        },
        true,
        false
    );
}

} // namespace numkit::ide
