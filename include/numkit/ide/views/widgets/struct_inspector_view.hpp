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
#include <numkit/ide/value_formatter.hpp>
#include <numkit/ide/views/widgets/var_table_columns.hpp>

namespace guikit {
class ToolbarScope;
} // namespace guikit

namespace numkit::ide {

/// Inspector widget for `StructScalar`, `StructArray`, `CellArray` (Element List), and `Table` (Columns summary)
/// with field mutations, header column customization, sorting, and drill-in.
class StructInspectorView {
public:
    using DrillStepCallback = keel::Function<void(InspectStep step)>;

    StructInspectorView() = default;
    ~StructInspectorView() noexcept;

    StructInspectorView(const StructInspectorView&) = delete;
    StructInspectorView& operator=(const StructInspectorView&) = delete;

    void resetForTarget() noexcept;

    /// Emits node-appropriate toolbar controls inline inside the shared inspector `guikit::Toolbar`.
    void renderToolbarControls(
        guikit::ToolbarScope& tb,
        const InspectRoot& root,
        const InspectPathResponse& inspect,
        InspectorColumnWidthSettings& col_widths,
        InspectorArrayViewMode& cell_view_mode,
        InspectorArrayViewMode& struct_view_mode,
        InspectorTableViewMode& table_view_mode,
        keel::u32& list_cols_mask,
        keel::u32& saved_list_stats_mask
    );

    void render(
        guikit::Context& ui,
        EngineSession& session,
        const InspectRoot& root,
        keel::ArrayRef<InspectStep> path,
        const InspectPathResponse& inspect,
        const InspectorColumnWidthSettings& col_widths,
        keel::u32& list_cols_mask,
        DrillStepCallback on_drill
    );

    [[nodiscard]] VarTableSortKey sortKey() const noexcept { return m_sortKey; }

    /// Computes reactive per-column widths for `StructArray` based on headers and visible/preview rows.
    void autoFitStructArrayColumns(guikit::Context& ui, const InspectPathResponse& inspect);
    void toggleStructArrayAutoFit(guikit::Context& ui, const InspectPathResponse& inspect);
    void resetStructArrayColumnWidths() noexcept;
    [[nodiscard]] bool structArrayAutoFit() const noexcept { return m_structArrayAutoFit; }

    /// Returns the effective width (auto-fit override or default) for column `col` of `StructArray`.
    [[nodiscard]] keel::f32 structArrayColumnWidthFor(
        keel::usize col,
        const InspectorColumnWidthSettings& col_widths
    ) const noexcept;

private:
    [[nodiscard]] bool isStructArrayFieldHidden(keel::StringRef field_name) const noexcept;
    void setStructArrayFieldHidden(keel::StringRef field_name, bool hidden);
    void emitStructArrayColumnsMenuItems(
        guikit::Context& ui,
        guikit::MenuScope& menu,
        const InspectPathResponse& inspect
    );

    void issueStructMutate(
        EngineSession& session,
        MutateKind kind,
        const InspectRoot& root,
        keel::ArrayRef<InspectStep> path,
        keel::StringRef target_name,
        keel::StringRef new_name
    );

    void renderStructScalar(
        guikit::Context& ui,
        EngineSession& session,
        const InspectRoot& root,
        keel::ArrayRef<InspectStep> path,
        const InspectPathResponse& inspect,
        keel::u32& list_cols_mask,
        const DrillStepCallback& on_drill
    );

    void renderStructArray(
        guikit::Context& ui,
        const InspectPathResponse& inspect,
        const InspectorColumnWidthSettings& col_widths,
        const DrillStepCallback& on_drill
    );

    void renderCellElementList(
        guikit::Context& ui,
        const InspectPathResponse& inspect,
        keel::u32& list_cols_mask,
        const DrillStepCallback& on_drill
    );

    void renderTableColumnSummary(
        guikit::Context& ui,
        const InspectPathResponse& inspect,
        keel::u32& list_cols_mask,
        const DrillStepCallback& on_drill
    );

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    guikit::TableViewState m_tableState{};
    VarTableSortKey m_sortKey = VarTableSortKey::Name;
    bool m_sortAsc = true;
    keel::u64 m_tableResetRev = 0u;

    keel::Array<keel::f32> m_structArrayAutoWidths{};
    bool m_structArrayAutoFit = false;
    keel::u64 m_structArrayAutoFitHash = 0u;
    keel::Array<keel::String> m_structArrayHiddenFields{};
    keel::u64 m_structArrayColRev = 0u;
    keel::f32 m_monoCharPx = 7.2f;

    bool m_renameFieldOpen = false;
    keel::String m_renameTargetField{};
    keel::String m_renameNewField{};
    keel::String m_errorMsg{};
};

} // namespace numkit::ide
