#pragma once

#include <guikit/context.hpp>
#include <guikit/views/table.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/ref.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/matrix_grid_view.hpp>

namespace numkit::ide {

/// Inspector widget for `StructScalar`, `StructArray`, and `CellArray` values with field mutations and drill-in.
class StructInspectorView {
public:
    using DrillStepCallback = keel::Function<void(InspectStep step)>;

    StructInspectorView() = default;
    ~StructInspectorView() noexcept;

    StructInspectorView(const StructInspectorView&) = delete;
    StructInspectorView& operator=(const StructInspectorView&) = delete;

    void resetForTarget() noexcept;

    void render(
        guikit::Context& ui,
        EngineSession& session,
        keel::StringRef root_name,
        keel::ArrayRef<InspectStep> path,
        const InspectPathResponse& inspect,
        DrillStepCallback on_drill
    );

private:
    void issueStructMutate(
        EngineSession& session,
        MutateKind kind,
        keel::StringRef root_name,
        keel::ArrayRef<InspectStep> path,
        keel::StringRef target_name,
        keel::StringRef new_name
    );

    void renderStructScalar(
        guikit::Context& ui,
        EngineSession& session,
        keel::StringRef root_name,
        keel::ArrayRef<InspectStep> path,
        const InspectPathResponse& inspect,
        const DrillStepCallback& on_drill
    );

    void renderStructArray(
        guikit::Context& ui,
        const InspectPathResponse& inspect,
        const DrillStepCallback& on_drill
    );

    void renderCellArray(
        guikit::Context& ui,
        EngineSession& session,
        keel::StringRef root_name,
        keel::ArrayRef<InspectStep> path,
        const InspectPathResponse& inspect,
        const DrillStepCallback& on_drill
    );

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    keel::i32 m_cellViewMode = 0; // 0 = 2D Grid, 1 = Element List
    guikit::TableViewState m_tableState{};

    keel::String m_addFieldName{};
    bool m_renameFieldOpen = false;
    keel::String m_renameTargetField{};
    keel::String m_renameNewField{};
    keel::String m_errorMsg{};

    MatrixGridView m_cellGridView{};
};

} // namespace numkit::ide
