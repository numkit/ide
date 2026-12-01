#pragma once

#include <guikit/context.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>

namespace numkit::ide {

/// Cached directory tree node representing a folder or file in the Current Folder panel.
struct CachedDirNode {
    keel::String name{};
    keel::String full_path{};
    bool is_dir = false;
    bool expanded = false;
    bool loaded = false;
    keel::Array<keel::Arc<CachedDirNode>> children{};
};

/// Current Folder file browser dock panel with cached directory tree, file actions, and New/Rename modals.
class CurrentFolderPanel {
public:
    using OpenFileCallback = keel::Function<void(keel::StringRef full_path)>;
    using RunScriptCallback = keel::Function<void(keel::StringRef full_path)>;

    /// Forces reloading the cached directory tree from the active engine CWD.
    void refresh() noexcept { m_needsReload = true; }

    void render(
        guikit::Context& ui,
        EngineSession& session,
        OpenFileCallback on_open_file,
        RunScriptCallback on_run_script = {}
    );

    [[nodiscard]] keel::StringRef displayedPath() const noexcept { return m_rootPath.as_ref(); }

private:
    void populateDirectory(CachedDirNode& dir_node) const;
    void syncToCwd(keel::StringRef cwd);
    void syncToCwdIfNeeded(const EngineSession& session);

    keel::String m_rootPath{};
    keel::String m_filter{};
    keel::u64 m_syncedCwdRev = 0u;
    bool m_needsReload = true;

    keel::Array<keel::Arc<CachedDirNode>> m_rootChildren{};

    bool m_newFileOpen = false;
    keel::String m_newFileName{};
    bool m_renameOpen = false;
    keel::String m_renameOldPath{};
    keel::String m_renameOldName{};
    keel::String m_renameNewName{};
    keel::String m_errorMsg{};
};

} // namespace numkit::ide
