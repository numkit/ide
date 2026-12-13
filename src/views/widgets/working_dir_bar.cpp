#include <numkit/ide/views/widgets/working_dir_bar.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/row.hpp>
#include <keel/fs.h>

namespace numkit::ide {

void WorkingDirBar::syncToCwdIfNeeded(const EngineSession& session) {
    if (m_syncedCwdRev == session.cwdRevision() && !m_rootPath.empty()) {
        return;
    }
    m_syncedCwdRev = session.cwdRevision();
    keel::String norm = session.cwd().empty() ? keel::String{} : keel::path_normalize(session.cwd());
    if (norm.empty()) {
        if (auto cur = keel::fs_current_dir(); cur.is_ok()) {
            norm = keel::path_normalize(cur.value().as_ref());
        }
    }
    const bool path_changed = (norm != m_rootPath);
    m_rootPath = norm.clone();
    if (path_changed || m_pathInput.empty()) {
        m_pathInput = norm.clone();
    }
}

void WorkingDirBar::render(
    guikit::Context& ui,
    EngineSession& session,
    guikit::MainWindow* window,
    BrowseVirtualCallback on_open_virtual_picker,
    CwdChangedCallback on_cwd_changed
) {
    syncToCwdIfNeeded(session);

    const auto& host = ui.GetWindowHostService();
    const bool supports_native_dialogs = host.supportsFileDialogs
        ? host.supportsFileDialogs()
        : (window != nullptr && !host.showFileDialog);

    keel::String pending_cwd{};

    if (auto nav_row = guikit::Row(ui, {
        .gap = 4.0f,
        .align = guikit::Alignment::Center,
        .width = guikit::SizeMode::Stretch
    })) {
        if (guikit::Button(ui, {
            .icon = guikit::Icon::ArrowUp(),
            .square = true,
            .tooltip = "Parent folder",
            .disabled = m_rootPath.empty(),
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Outline
        })) {
            const keel::StringRef parent = keel::path_dirname(m_rootPath.as_ref());
            if (!parent.empty() && parent != m_rootPath.as_ref()) {
                pending_cwd = keel::String::from(parent);
            }
        }

        const guikit::Response p_res = guikit::InputField(ui, m_pathInput, {
            .placeholder = "Working directory...",
            .size = guikit::UiSize::Sm,
            .width = guikit::SizeMode::Stretch
        });
        if (p_res.submitted && !m_pathInput.empty()) {
            pending_cwd = m_pathInput.clone();
        }

        if (guikit::Button(ui, {
            .text = "Browse",
            .icon = guikit::Icon::Folder(),
            .tooltip = supports_native_dialogs
                ? "Choose working directory..."
                : "Choose working directory (virtual filesystem)...",
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Outline
        })) {
            if (supports_native_dialogs) {
                guikit::FileDialogOptions fopts;
                fopts.kind = guikit::FileDialogKind::SelectFolder;
                fopts.title = "Choose Working Directory";
                fopts.defaultPath = m_rootPath.as_ref();
                const guikit::FileDialogResult res = host.showFileDialog
                    ? guikit::ShowSelectFolderDialog(ui, fopts)
                    : (window != nullptr ? window->ShowFileDialog(fopts) : guikit::FileDialogResult{});
                if (res.supported) {
                    if (res.accepted && !res.paths.empty()) {
                        pending_cwd = res.paths[0u].clone();
                    }
                } else if (on_open_virtual_picker) {
                    on_open_virtual_picker(m_rootPath.as_ref());
                }
            } else if (on_open_virtual_picker) {
                on_open_virtual_picker(m_rootPath.as_ref());
            }
        }
    }

    if (!pending_cwd.empty()) {
        keel::discard(session.setCwd(pending_cwd.as_ref()));
        if (on_cwd_changed) {
            on_cwd_changed(pending_cwd.as_ref());
        }
    }
}

} // namespace numkit::ide
