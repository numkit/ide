#include <numkit/ide/views/panels/inspector_panel.hpp>

#include <guikit/overlays/modal.hpp>
#include <keel/math.h>

namespace numkit::ide {

void InspectorPanel::openWorkspace() {
    m_open = true;
    m_view.openWorkspace();
}

void InspectorPanel::openVariable(keel::StringRef root_name, keel::ArrayRef<InspectStep> path) {
    if (root_name.empty()) {
        openWorkspace();
        return;
    }
    m_open = true;
    m_view.openVariable(root_name, path);
}

void InspectorPanel::closeVariable(keel::StringRef root_name) noexcept {
    if (m_view.activeDocument() != nullptr && m_view.activeDocument()->root_name == root_name) {
        close();
    }
}

void InspectorPanel::close() noexcept {
    m_open = false;
    m_fullscreen = false;
    m_view.clear();
}

void InspectorPanel::render(
    guikit::Context& ui,
    EngineSession& session,
    PopOutCallback on_popout,
    keel::FunctionRef<void()> on_restart_engine
) {
    if (!m_view.hasTarget()) {
        m_open = false;
    }

    // If a text input inside the modal is focused (e.g. inline cell edit or struct field name),
    // a child sub-modal is open (e.g. variable Rename), or the inspector is drilled into a nested path,
    // Escape cancels edit / closes sub-modal / navigates back first.
    const bool modal_busy = m_open && m_view.isModalBusy();
    const bool editing_text = m_open && ui.WantsTextInput();
    const bool can_go_back = m_open && m_view.canGoBack();
    if (editing_text && !modal_busy && !ui.GetOpenPopupId().IsValid() && ui.ConsumeKey(guikit::Key::Escape)) {
        ui.ClearFocus();
    }

    bool pending_popout = false;
    keel::String popout_root{};
    keel::Array<InspectStep> popout_path{};
    bool pending_open_var_window = false;
    keel::String open_var_window_name{};

    if (auto modal = guikit::Modal(ui, m_open, {
        .backdropOpacity = 0.55f,
        .closeOnBackdrop = !modal_busy,
        .closeOnEscape = !editing_text && !modal_busy && !can_go_back
    })) {
        const guikit::Vec2 vp = ui.GetLogicalViewport();
        const keel::f32 max_w = keel::max(240.0f, vp.x - 32.0f);
        const keel::f32 max_h = keel::max(200.0f, vp.y - 32.0f);
        const keel::f32 card_w = m_fullscreen
            ? vp.x
            : keel::clamp(vp.x * 0.82f, keel::min(560.0f, max_w), max_w);
        const keel::f32 card_h = m_fullscreen
            ? vp.y
            : keel::clamp(vp.y * 0.82f, keel::min(400.0f, max_h), max_h);

        const guikit::Border card_border = m_fullscreen
            ? guikit::Border{.width = 0.0f, .radius = 0.0f}
            : guikit::Border{.width = 1.0f};

        InspectorViewOptions vopts;
        vopts.show_title_bar = true;
        vopts.bind_to_window = false;
        vopts.show_var_switcher = true;
        vopts.show_popout_button = static_cast<bool>(on_popout);
        vopts.show_fullscreen_button = true;
        vopts.show_close_button = true;
        vopts.is_fullscreen = m_fullscreen;
        vopts.can_escape_close = true;
        vopts.width = card_w;
        vopts.height = card_h;
        vopts.border = card_border;
        vopts.on_popout = [&]() {
            if (const InspectorDocument* doc = m_view.activeDocument()) {
                pending_popout = true;
                popout_root = doc->root_name.clone();
                popout_path.clear();
                for (keel::usize i = 0u; i < doc->path.size(); ++i) {
                    popout_path.push_back(doc->path[i].clone());
                }
            } else if (m_view.isWorkspaceRoot()) {
                pending_popout = true;
                popout_root.clear();
                popout_path.clear();
            }
        };
        if (on_popout) {
            vopts.on_open_var_in_window = [&](keel::StringRef var_name) {
                if (!var_name.empty()) {
                    pending_open_var_window = true;
                    open_var_window_name = keel::String::from(var_name);
                }
            };
        }
        vopts.on_toggle_fullscreen = [this]() {
            m_fullscreen = !m_fullscreen;
        };
        vopts.on_close = [&modal]() {
            modal.Close();
        };
        vopts.on_restart_engine = on_restart_engine;

        m_view.render(ui, session, vopts);
    }

    if (pending_open_var_window && on_popout && !open_var_window_name.empty()) {
        on_popout(open_var_window_name.as_ref(), {});
    }
    if (pending_popout && on_popout) {
        on_popout(popout_root.as_ref(), popout_path.as_ref());
        close();
    } else if (!m_open && m_view.hasTarget()) {
        close();
    }
}

} // namespace numkit::ide
