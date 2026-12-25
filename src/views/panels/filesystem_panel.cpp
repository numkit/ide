#include <numkit/ide/views/panels/filesystem_panel.hpp>

namespace numkit::ide {

void FilesystemPanel::render(
    guikit::Context& ui,
    EngineSession& session,
    OpenFileCallback on_open_file,
    RunScriptCallback on_run_script,
    keel::FunctionRef<void()> on_open_filesystem,
    keel::FunctionRef<void()> on_fs_mutated,
    keel::FunctionRef<void(keel::StringRef)> on_cwd_changed,
    bool allow_virtual_file_transfer
) {
    m_tree.render(
        ui,
        session,
        keel::move(on_open_file),
        keel::move(on_run_script),
        /*modal_layout=*/false,
        on_open_filesystem,
        on_fs_mutated,
        on_cwd_changed,
        {},
        allow_virtual_file_transfer
    );
}

} // namespace numkit::ide
