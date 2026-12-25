#include <numkit/ide/views/modals/terminal_modal.hpp>

#include <numkit/ide/views/modals/modal_surface_host.hpp>

namespace numkit::ide {

void TerminalModal::open() noexcept {
    m_open = true;
    m_requestInitialFocus = true;
}

void TerminalModal::close() noexcept {
    m_open = false;
    m_fullscreen = false;
    m_requestInitialFocus = false;
}

void TerminalModal::render(
    guikit::Context& ui,
    EngineSession& session,
    WorkingDirBar& working_dir_bar,
    guikit::MainWindow* window,
    LocationClickCallback on_location_click,
    BrowseVirtualCallback on_open_virtual_picker,
    CwdChangedCallback on_cwd_changed,
    bool external_modal_busy,
    PopOutCallback on_popout,
    keel::FunctionRef<void()> on_restart_engine,
    keel::FunctionRef<void(bool)> on_auto_execute_changed,
    bool allow_open_folder_shortcut
) {
    const guikit::Id term_id = m_view.console().terminalId();
    const bool console_focused = term_id.IsValid() && ui.IsFocused(term_id);
    const bool has_nonempty_prompt = console_focused && !session.consoleBuffer().Input().empty();
    const bool modal_busy = m_open && (
        m_view.isModalBusy() ||
        external_modal_busy ||
        session.consoleBuffer().HasCompletions() ||
        has_nonempty_prompt
    );
    const bool empty_prompt_focus = m_open && !modal_busy && console_focused && session.consoleBuffer().Input().empty();
    const ModalSurfaceFrame frame = prepareModalSurfaceFrame(
        ui,
        m_open,
        m_fullscreen,
        modal_busy,
        /*can_step_up=*/false,
        /*allow_escape_close_while_focused=*/empty_prompt_focus
    );

    const bool was_open = m_open;
    bool pending_popout = false;
    bool close_after_jump = false;

    if (auto modal = guikit::Modal(ui, m_open, frame.modal_opts)) {
        auto loc_cb = [&on_location_click, &close_after_jump](keel::StringRef file, keel::u32 line, keel::u32 col) {
            if (on_location_click) {
                on_location_click(file, line, col);
            }
            close_after_jump = true;
        };

        TerminalViewOptions vopts;
        vopts.show_title_bar = true;
        vopts.bind_to_window = false;
        vopts.show_working_dir_bar = true;
        vopts.external_working_dir_bar = &working_dir_bar;
        vopts.window = window;
        vopts.show_popout_button = on_popout ? true : false;
        vopts.show_fullscreen_button = true;
        vopts.show_close_button = true;
        vopts.is_fullscreen = m_fullscreen;
        vopts.external_modal_busy = external_modal_busy;
        vopts.allow_open_folder_shortcut = allow_open_folder_shortcut;
        vopts.width = frame.width;
        vopts.height = frame.height;
        vopts.border = frame.border;
        vopts.on_location_click = keel::FunctionRef<void(keel::StringRef, keel::u32, keel::u32)>(loc_cb);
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
        vopts.on_auto_execute_changed = on_auto_execute_changed;
        vopts.on_popout = [&]() {
            pending_popout = true;
        };
        vopts.on_toggle_fullscreen = [this]() {
            m_fullscreen = !m_fullscreen;
        };
        vopts.on_close = [&modal]() {
            modal.Close();
        };
        vopts.on_restart_engine = on_restart_engine;

        m_view.render(ui, session, vopts);
        if (m_requestInitialFocus && m_view.console().terminalId().IsValid()) {
            ui.RequestFocus(m_view.console().terminalId());
            m_requestInitialFocus = false;
        }
    }
    finalizeModalSurfaceFrame(ui, frame);

    if (pending_popout && on_popout) {
        if (console_focused) {
            ui.ClearFocus();
        }
        on_popout();
        close();
    } else if (close_after_jump || (was_open && !m_open)) {
        if (console_focused) {
            ui.ClearFocus();
        }
        close();
    }
}

} // namespace numkit::ide
