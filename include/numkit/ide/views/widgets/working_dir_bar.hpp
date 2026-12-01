#pragma once

#include <guikit/context.hpp>
#include <guikit/core/main_window.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>

namespace numkit::ide {

/// Stretchable working-directory toolbar widget (Up, editable path field, Browse via native dialog or virtual FS callback).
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

private:
    void syncToCwdIfNeeded(const EngineSession& session);

    keel::String m_rootPath{};
    keel::String m_pathInput{};
    keel::u64 m_syncedCwdRev = 0u;
};

} // namespace numkit::ide
