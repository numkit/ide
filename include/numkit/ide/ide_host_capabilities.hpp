#pragma once

#include <keel/core.h>

namespace guikit {
class Context;
class MainWindow;
} // namespace guikit

namespace numkit::ide {

/// Orthogonal runtime capabilities of the active OS, browser, or embedded host driving `IdeApp`.
struct IdeHostCapabilities {
    bool native_file_dialogs = false;    ///< Native OS file open/save picker (`Open...`, `Select numkit Executable...`)
    bool virtual_file_transfer = false;  ///< Sandboxed VFS <-> host bridge (`Import...`, `Download Script`, IDBFS sync)
    bool host_folder_navigation = true;  ///< Arbitrary host directory navigation (`Open Folder...`, `Open Recent Folder`, `Ctrl+Shift+O`)
    bool file_manager_reveal = false;    ///< Reveal file/folder in OS desktop file manager
    bool companion_windows = true;       ///< Spawning standalone companion processes (`Separate Window`, Pop-Out, `IdeCompanionServer`)
    bool window_close = true;            ///< Programmatic main window exit (`File -> Exit`, `Alt+F4`)

    /// Queries default process capabilities before a `guikit::Context` frame is active.
    [[nodiscard]] static IdeHostCapabilities defaults() noexcept;

    /// Resolves capabilities from `ui`'s `WindowHostService`, optional `window`, and `keel` OS process support.
    [[nodiscard]] static IdeHostCapabilities detect(
        const guikit::Context& ui,
        const guikit::MainWindow* window = nullptr
    ) noexcept;
};

} // namespace numkit::ide
