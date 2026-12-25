#include <numkit/ide/ide_host_capabilities.hpp>

#include <guikit/app/main_window.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/context.hpp>
#include <keel/process.h>

namespace numkit::ide {

IdeHostCapabilities IdeHostCapabilities::defaults() noexcept {
    IdeHostCapabilities caps{};
    caps.companion_windows = keel::process_spawn_supported();
    return caps;
}

IdeHostCapabilities IdeHostCapabilities::detect(
    const guikit::Context& ui,
    const guikit::MainWindow* window
) noexcept {
    const guikit::WindowHostService& host = ui.GetWindowHostService();
    const bool vfs_transfer = guikit::SupportsVirtualFileTransfer(ui);

    IdeHostCapabilities caps{};
    caps.virtual_file_transfer = vfs_transfer;
    caps.native_file_dialogs = host.supportsFileDialogs
        ? guikit::SupportsFileDialogs(ui)
        : (window != nullptr && !host.showFileDialog);
    caps.host_folder_navigation = !vfs_transfer;
    caps.file_manager_reveal = guikit::SupportsFileManagerReveal(ui);

    const bool host_multi_window = host.supportsMultiWindow
        ? guikit::SupportsMultiWindow(ui)
        : !vfs_transfer;
    caps.companion_windows = keel::process_spawn_supported() && host_multi_window;

    caps.window_close = host.supportsWindowClose
        ? guikit::SupportsWindowClose(ui)
        : !vfs_transfer;
    return caps;
}

} // namespace numkit::ide
