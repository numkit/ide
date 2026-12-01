#pragma once

#include <guikit/context.hpp>
#include <guikit/views/table.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/ref.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/matrix_grid.hpp>

namespace numkit::ide {

/// View state for Struct (scalar/array) and Cell Array inspector sub-views.
struct StructInspectorState {
    StructInspectorState() = default;
    ~StructInspectorState() noexcept {
        if (alive) {
            *alive = false;
        }
    }

    StructInspectorState(const StructInspectorState&) = delete;
    StructInspectorState& operator=(const StructInspectorState&) = delete;

    keel::Arc<bool> alive{keel::make_arc<bool>(true)};
    keel::i32 cell_view_mode = 0; // 0 = 2D Grid, 1 = Element List
    guikit::TableViewState table_state{};

    bool add_field_open = false;
    keel::String add_field_name{};
    bool rename_field_open = false;
    keel::String rename_target_field{};
    keel::String rename_new_field{};
    keel::String error_msg{};

    MatrixGridState cell_grid_state{};
};

using DrillStepCallback = keel::Function<void(InspectStep step)>;

/// Renders `StructScalar`, `StructArray`, or `CellArray` views with field mutations & drill-in navigation.
void renderStructInspector(
    guikit::Context& ui,
    EngineSession& session,
    StructInspectorState& st,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const InspectPathResponse& inspect,
    DrillStepCallback on_drill
);

} // namespace numkit::ide
