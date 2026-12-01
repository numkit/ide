#pragma once

#include <guikit/context.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/matrix_grid.hpp>
#include <numkit/ide/views/struct_inspector.hpp>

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
    keel::String root_name{};
    keel::Array<InspectStep> path{};

    InspectPathResponse inspect_data{};
    bool has_data = false;
    bool inspect_pending = false;
    keel::u64 synced_generation = 0u;
    keel::String error_msg{};

    MatrixGridState matrix_state{};
    StructInspectorState struct_state{};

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

    /// Renders tabs, Breadcrumb trail, and active MatrixGrid / StructInspector.
    void render(guikit::Context& ui, EngineSession& session);

    [[nodiscard]] keel::usize documentCount() const noexcept { return m_docs.size(); }
    [[nodiscard]] keel::i32 activeIndex() const noexcept { return m_activeTab; }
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
};

} // namespace numkit::ide
