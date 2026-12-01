#pragma once

#include <guikit/context.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/matrix_grid_view.hpp>
#include <numkit/ide/views/widgets/struct_inspector_view.hpp>

namespace numkit::ide {

/// Active variable inspection session rendered inside the Variable Inspector modal.
struct InspectorDocument {
    InspectorDocument() = default;
    ~InspectorDocument() noexcept {
        if (alive) {
            *alive = false;
        }
    }

    InspectorDocument(const InspectorDocument&) = delete;
    InspectorDocument& operator=(const InspectorDocument&) = delete;

    keel::Arc<bool> alive{keel::make_arc<bool>(true)};
    keel::String root_name{};
    keel::Array<InspectStep> path{};

    InspectPathResponse inspect_data{};
    bool has_data = false;
    bool inspect_pending = false;
    keel::u64 synced_generation = 0u;
    keel::String error_msg{};

    MatrixGridView matrix_view{};
    StructInspectorView struct_view{};

    void resetViewsForTarget() noexcept {
        matrix_view.resetForTarget();
        struct_view.resetForTarget();
    }

    void invalidateInspect() noexcept {
        inspect_pending = false;
        synced_generation = 0u;
    }
};

/// Modal (~82% viewport, expandable to fullscreen) Variable Inspector with Workspace variable switcher,
/// Breadcrumb drill-in, and MatrixGrid / StructInspector dispatch.
class InspectorPanel {
public:
    /// Opens the Variable Inspector modal on `root_name` at the given optional drill-in `path`.
    void openVariable(keel::StringRef root_name, keel::ArrayRef<InspectStep> path = {});

    /// Closes the modal if the currently inspected variable matches `root_name` (e.g. after deletion).
    void closeVariable(keel::StringRef root_name) noexcept;

    /// Closes the Variable Inspector modal and resets fullscreen state.
    void close() noexcept;

    /// Renders the modal overlay when open.
    void render(guikit::Context& ui, EngineSession& session);

    [[nodiscard]] bool isOpen() const noexcept { return m_open && m_doc != nullptr; }
    [[nodiscard]] bool isFullscreen() const noexcept { return m_fullscreen; }
    void setFullscreen(bool fullscreen) noexcept { m_fullscreen = fullscreen; }

    [[nodiscard]] const InspectorDocument* activeDocument() const noexcept {
        return isOpen() ? m_doc.get() : nullptr;
    }
    [[nodiscard]] InspectorDocument* activeDocument() noexcept {
        return isOpen() ? m_doc.get() : nullptr;
    }

private:
    void requestDocumentInspect(EngineSession& session, InspectorDocument& doc);

    keel::Arc<InspectorDocument> m_doc{};
    bool m_open = false;
    bool m_fullscreen = false;
};

} // namespace numkit::ide
