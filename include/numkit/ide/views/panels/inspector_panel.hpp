#pragma once

#include <guikit/context.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/function_ref.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/variable_inspector_view.hpp>

namespace numkit::ide {

/// Modal (~82% viewport, expandable to fullscreen, with one-click pop-out to standalone window)
/// hosting the shared `VariableInspectorView`.
class InspectorPanel {
public:
    using PopOutCallback = keel::Function<void(keel::StringRef root_name, keel::ArrayRef<InspectStep> path)>;

    /// Opens the Variable Inspector modal directly on the Workspace overview page.
    void openWorkspace();

    /// Opens the Variable Inspector modal on `root_name` at the given optional drill-in `path`.
    void openVariable(keel::StringRef root_name, keel::ArrayRef<InspectStep> path = {});

    /// Closes the modal if the currently inspected variable matches `root_name` (e.g. after deletion).
    void closeVariable(keel::StringRef root_name) noexcept;

    /// Closes the Variable Inspector modal and resets fullscreen state.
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

    [[nodiscard]] VariableInspectorView& view() noexcept { return m_view; }
    [[nodiscard]] const VariableInspectorView& view() const noexcept { return m_view; }

private:
    VariableInspectorView m_view{};
    bool m_open = false;
    bool m_fullscreen = false;
};

} // namespace numkit::ide
