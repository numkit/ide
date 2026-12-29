#pragma once

#include <guikit/context.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/function_ref.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/inspector_view.hpp>

namespace numkit::ide {

/// Modal (~82% viewport, expandable to fullscreen, with one-click pop-out to standalone `numkit_workspace` window)
/// hosting the shared `InspectorView` for Workspace overview, variables, MAT/HDF5/NDE files, and audio signals.
class InspectorModal {
public:
    using PopOutCallback = keel::Function<void(const InspectRoot& root, keel::ArrayRef<InspectStep> path)>;

    /// Opens the Inspector modal directly on the root Workspace overview page.
    void openWorkspace();

    /// Opens the Inspector modal on a typed `InspectRoot` (`WorkspaceVar` or `DataFile`) at optional drill-in `path`.
    void openTarget(const InspectRoot& root, keel::ArrayRef<InspectStep> path = {});

    /// Convenience wrapper opening Workspace variable `var_name` at optional drill-in `path`.
    void openVariable(keel::StringRef var_name, keel::ArrayRef<InspectStep> path = {});

    /// Convenience wrapper opening external data or audio file `file_path` at optional drill-in `path`.
    void openDataFile(keel::StringRef file_path, keel::ArrayRef<InspectStep> path = {});

    /// Closes the modal if the currently inspected variable matches `var_name` (e.g. after deletion).
    void closeVariable(keel::StringRef var_name) noexcept;

    /// Closes the modal if the currently inspected root matches `root`.
    void closeTarget(const InspectRoot& root) noexcept;

    /// Closes the Inspector modal and resets fullscreen state.
    void close() noexcept;

    /// Renders the modal overlay when open.
    void render(
        guikit::Context& ui,
        EngineSession& session,
        PopOutCallback on_popout = {},
        keel::FunctionRef<void()> on_restart_engine = {}
    );

    [[nodiscard]] bool isOpen() const noexcept { return m_open && m_view.hasTarget(); }
    [[nodiscard]] bool isFullscreen() const noexcept { return m_fullscreen; }
    void setFullscreen(bool fullscreen) noexcept { m_fullscreen = fullscreen; }

    [[nodiscard]] VarStatsScope requiredWorkspaceStatsScope() const noexcept {
        return isOpen() ? m_view.requiredWorkspaceStatsScope() : VarStatsScope::None;
    }

    [[nodiscard]] const InspectorDocument* activeDocument() const noexcept {
        return isOpen() ? m_view.activeDocument() : nullptr;
    }
    [[nodiscard]] InspectorDocument* activeDocument() noexcept {
        return isOpen() ? m_view.activeDocument() : nullptr;
    }

    [[nodiscard]] InspectorView& view() noexcept { return m_view; }
    [[nodiscard]] const InspectorView& view() const noexcept { return m_view; }

private:
    InspectorView m_view{};
    bool m_open = false;
    bool m_fullscreen = false;
};

} // namespace numkit::ide
