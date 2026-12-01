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

/// One open variable tab inside the Variable Inspector dock panel.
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
    keel::String dock_id{};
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

/// Multi-tab Variable Inspector panel with Breadcrumb drill-in and MatrixGrid / StructInspector dispatch.
class InspectorPanel {
public:
    /// Opens (or activates if already open) an inspector tab for `root_name` at the given `path`.
    void openVariable(keel::StringRef root_name, keel::ArrayRef<InspectStep> path = {});

    /// Closes an inspector tab if the variable was deleted.
    void closeVariable(keel::StringRef root_name) noexcept;

    /// Closes the inspector tab at `idx`.
    void closeDocument(keel::usize idx) noexcept;

    /// Renders a single variable document (Breadcrumb + MatrixGridView/StructInspectorView) inside its DockArea tab.
    void renderDocument(guikit::Context& ui, InspectorDocument& doc, EngineSession& session);

    [[nodiscard]] keel::ArrayRef<keel::Arc<InspectorDocument>> documents() const noexcept { return m_docs; }
    [[nodiscard]] keel::usize documentCount() const noexcept { return m_docs.size(); }
    [[nodiscard]] keel::i32 activeIndex() const noexcept { return m_activeTab; }
    void setActiveIndex(keel::i32 idx) noexcept;
    [[nodiscard]] bool consumeActivationRequest() noexcept;
    [[nodiscard]] const InspectorDocument* activeDocument() const noexcept {
        if (m_activeTab >= 0 && keel::as<keel::usize>(m_activeTab) < m_docs.size()) {
            return m_docs[keel::as<keel::usize>(m_activeTab)].get();
        }
        return nullptr;
    }
    [[nodiscard]] InspectorDocument* activeDocument() noexcept {
        if (m_activeTab >= 0 && keel::as<keel::usize>(m_activeTab) < m_docs.size()) {
            return m_docs[keel::as<keel::usize>(m_activeTab)].get();
        }
        return nullptr;
    }

private:
    void requestDocumentInspect(EngineSession& session, InspectorDocument& doc);

    keel::Array<keel::Arc<InspectorDocument>> m_docs{};
    keel::i32 m_activeTab = 0;
    keel::u64 m_nextDockId = 1u;
    bool m_activationPending = false;
};

} // namespace numkit::ide
