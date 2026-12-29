#include <numkit/ide/views/modals/inspector_modal.hpp>

#include <numkit/ide/views/modals/modal_surface_host.hpp>

namespace numkit::ide {

void InspectorModal::openWorkspace() {
    m_open = true;
    m_view.openWorkspace();
}

void InspectorModal::openTarget(const InspectRoot& root, keel::ArrayRef<InspectStep> path) {
    if (root.empty()) {
        openWorkspace();
        return;
    }
    m_open = true;
    m_view.openTarget(root, path);
}

void InspectorModal::openVariable(keel::StringRef var_name, keel::ArrayRef<InspectStep> path) {
    if (var_name.empty()) {
        openWorkspace();
        return;
    }
    m_open = true;
    m_view.openVariable(var_name, path);
}

void InspectorModal::openDataFile(keel::StringRef file_path, keel::ArrayRef<InspectStep> path) {
    if (file_path.empty()) {
        return;
    }
    m_open = true;
    m_view.openDataFile(file_path, path);
}

void InspectorModal::closeVariable(keel::StringRef var_name) noexcept {
    if (m_view.activeDocument() != nullptr &&
        m_view.activeDocument()->root.isWorkspaceVar() &&
        m_view.activeDocument()->root.target == var_name) {
        close();
    }
}

void InspectorModal::closeTarget(const InspectRoot& root) noexcept {
    if (m_view.activeDocument() != nullptr && m_view.activeDocument()->root == root) {
        close();
    }
}

void InspectorModal::close() noexcept {
    m_open = false;
    m_fullscreen = false;
    m_view.clear();
}

void InspectorModal::render(
    guikit::Context& ui,
    EngineSession& session,
    PopOutCallback on_popout,
    keel::FunctionRef<void()> on_restart_engine
) {
    if (!m_view.hasTarget()) {
        m_open = false;
    }

    const bool modal_busy = m_open && m_view.isModalBusy();
    const bool can_go_back = m_open && m_view.canGoBack();
    const ModalSurfaceFrame frame = prepareModalSurfaceFrame(ui, m_open, m_fullscreen, modal_busy, can_go_back);

    bool pending_popout = false;
    InspectRoot popout_root{};
    keel::Array<InspectStep> popout_path{};
    bool pending_open_var_window = false;
    keel::String open_var_window_name{};

    if (auto modal = guikit::Modal(ui, m_open, frame.modal_opts)) {
        InspectorViewOptions vopts;
        vopts.show_title_bar = true;
        vopts.bind_to_window = false;
        vopts.show_var_switcher = true;
        vopts.show_popout_button = on_popout ? true : false;
        vopts.show_fullscreen_button = true;
        vopts.show_close_button = true;
        vopts.is_fullscreen = m_fullscreen;
        vopts.can_escape_close = true;
        vopts.width = frame.width;
        vopts.height = frame.height;
        vopts.border = frame.border;
        vopts.on_popout = [&]() {
            if (const InspectorDocument* doc = m_view.activeDocument()) {
                pending_popout = true;
                popout_root = doc->root.clone();
                popout_path.clear();
                for (keel::usize i = 0u; i < doc->path.size(); ++i) {
                    popout_path.push_back(doc->path[i].clone());
                }
            } else if (m_view.isWorkspaceRoot()) {
                pending_popout = true;
                popout_root = InspectRoot{};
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
    finalizeModalSurfaceFrame(ui, frame);

    if (pending_open_var_window && on_popout && !open_var_window_name.empty()) {
        on_popout(InspectRoot::workspaceVar(open_var_window_name.as_ref()), {});
    }
    if (pending_popout && on_popout) {
        on_popout(popout_root, popout_path.as_ref());
        close();
    } else if (!m_open && m_view.hasTarget()) {
        close();
    }
}

} // namespace numkit::ide
