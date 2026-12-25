#include <numkit/ide/views/modals/filesystem_modal.hpp>

#include <numkit/ide/views/modals/modal_surface_host.hpp>

namespace numkit::ide {

FilesystemModal::FilesystemModal() {
    m_view.setInternalWatcherEnabled(false);
}

void FilesystemModal::open() noexcept {
    m_open = true;
    m_view.refresh();
}

void FilesystemModal::close() noexcept {
    m_open = false;
    m_fullscreen = false;
}

void FilesystemModal::render(
    guikit::Context& ui,
    EngineSession& session,
    WorkingDirBar& working_dir_bar,
    guikit::MainWindow* window,
    OpenFileCallback on_open_file,
    RunScriptCallback on_run_script,
    BrowseVirtualCallback on_open_virtual_picker,
    CwdChangedCallback on_cwd_changed,
    keel::FunctionRef<void()> on_fs_mutated,
    bool external_modal_busy,
    PopOutCallback on_popout,
    keel::FunctionRef<void()> on_restart_engine,
    bool allow_open_folder_shortcut,
    bool allow_virtual_file_transfer
) {
    const bool modal_busy = m_open && (m_view.isModalBusy() || external_modal_busy);
    const bool has_active_cut = m_open && m_view.tree().hasActiveCut();
    const bool has_popup = ui.GetOpenPopupId().IsValid() || ui.HasOpenTransientOverlay();
    const ModalSurfaceFrame frame = prepareModalSurfaceFrame(ui, m_open, m_fullscreen, modal_busy, has_active_cut);
    if (has_active_cut && !modal_busy && !has_popup && !ui.WantsTextInput() && ui.ConsumeKey(guikit::Key::Escape)) {
        m_view.tree().clearActiveCut();
        ui.RequestRepaint(2);
    }

    const bool was_open = m_open;
    bool close_after_open = false;
    bool pending_popout = false;
    keel::String popout_dir{};
    keel::String popout_selected{};

    if (auto modal = guikit::Modal(ui, m_open, frame.modal_opts)) {
        FilesystemViewOptions vopts;
        vopts.show_title_bar = true;
        vopts.bind_to_window = false;
        vopts.show_popout_button = on_popout ? true : false;
        vopts.show_fullscreen_button = true;
        vopts.show_close_button = true;
        vopts.is_fullscreen = m_fullscreen;
        vopts.external_modal_busy = external_modal_busy;
        vopts.allow_open_folder_shortcut = allow_open_folder_shortcut;
        vopts.allow_virtual_file_transfer = allow_virtual_file_transfer;
        vopts.width = frame.width;
        vopts.height = frame.height;
        vopts.border = frame.border;
        vopts.external_working_dir_bar = &working_dir_bar;
        vopts.window = window;
        vopts.on_open_file = [&on_open_file, &close_after_open](keel::StringRef full_path) {
            if (on_open_file) {
                on_open_file(full_path);
            }
            close_after_open = true;
        };
        vopts.on_run_script = [&on_run_script, &close_after_open](keel::StringRef full_path) {
            if (on_run_script) {
                on_run_script(full_path);
            }
            close_after_open = true;
        };
        vopts.on_open_virtual_picker = [&on_open_virtual_picker](keel::StringRef dir) {
            if (on_open_virtual_picker) {
                on_open_virtual_picker(dir);
            }
        };
        vopts.on_cwd_changed = [&on_cwd_changed](keel::StringRef new_dir) {
            if (on_cwd_changed) {
                on_cwd_changed(new_dir);
            }
        };
        vopts.on_fs_mutated = on_fs_mutated;
        vopts.on_popout = [&](keel::StringRef dir, keel::StringRef sel_path) {
            pending_popout = true;
            popout_dir = keel::String::from(dir);
            popout_selected = keel::String::from(sel_path);
        };
        vopts.on_toggle_fullscreen = [this]() {
            m_fullscreen = !m_fullscreen;
        };
        vopts.on_close = [&modal]() {
            modal.Close();
        };
        vopts.on_restart_engine = on_restart_engine;

        m_view.render(ui, session, vopts);
    }
    finalizeModalSurfaceFrame(ui, frame);

    if (pending_popout && on_popout) {
        on_popout(popout_dir.as_ref(), popout_selected.as_ref());
        close();
    } else if (close_after_open || (was_open && !m_open)) {
        close();
    }
}

} // namespace numkit::ide
