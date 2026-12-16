#include <numkit/ide/views/panels/files_panel.hpp>

#include <guikit/overlays/modal.hpp>
#include <keel/math.h>

namespace numkit::ide {

void FilesPanel::open() noexcept {
    m_open = true;
    m_view.refresh();
}

void FilesPanel::close() noexcept {
    m_open = false;
    m_fullscreen = false;
}

void FilesPanel::render(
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
    keel::FunctionRef<void()> on_restart_engine
) {
    const bool modal_busy = m_open && (m_view.isModalBusy() || external_modal_busy);
    const bool editing_text = m_open && ui.WantsTextInput();
    const bool has_popup = ui.GetOpenPopupId().IsValid();
    if (editing_text && !modal_busy && !has_popup && ui.ConsumeKey(guikit::Key::Escape)) {
        ui.ClearFocus();
    }

    const bool was_open = m_open;
    bool close_after_open = false;
    bool pending_popout = false;
    keel::String popout_dir{};
    keel::String popout_selected{};

    if (auto modal = guikit::Modal(ui, m_open, {
        .backdropOpacity = 0.55f,
        .closeOnBackdrop = !modal_busy,
        .closeOnEscape = !editing_text && !modal_busy && !has_popup
    })) {
        const guikit::Vec2 vp = ui.GetLogicalViewport();
        const keel::f32 max_w = keel::max(280.0f, vp.x - 32.0f);
        const keel::f32 max_h = keel::max(220.0f, vp.y - 32.0f);
        const keel::f32 card_w = m_fullscreen
            ? vp.x
            : keel::clamp(vp.x * 0.82f, keel::min(560.0f, max_w), max_w);
        const keel::f32 card_h = m_fullscreen
            ? vp.y
            : keel::clamp(vp.y * 0.82f, keel::min(400.0f, max_h), max_h);

        const guikit::Border card_border = m_fullscreen
            ? guikit::Border{.width = 0.0f, .radius = 0.0f}
            : guikit::Border{.width = 1.0f};

        FilesViewOptions vopts;
        vopts.show_title_bar = true;
        vopts.bind_to_window = false;
        vopts.show_popout_button = static_cast<bool>(on_popout);
        vopts.show_fullscreen_button = true;
        vopts.show_close_button = true;
        vopts.is_fullscreen = m_fullscreen;
        vopts.width = card_w;
        vopts.height = card_h;
        vopts.border = card_border;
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

    if (pending_popout && on_popout) {
        on_popout(popout_dir.as_ref(), popout_selected.as_ref());
        close();
    } else if (close_after_open || (was_open && !m_open)) {
        close();
    }
}

} // namespace numkit::ide
