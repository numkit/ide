#include <numkit/ide/views/widgets/struct_inspector_view.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/actions/segmented.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/surfaces/card.hpp>
#include <keel/format.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

StructInspectorView::~StructInspectorView() noexcept {
    if (m_alive) {
        *m_alive = false;
    }
}

void StructInspectorView::resetForTarget() noexcept {
    m_cellGridView.resetForTarget();
    m_errorMsg.clear();
}

void StructInspectorView::issueStructMutate(
    EngineSession& session,
    MutateKind kind,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    keel::StringRef target_name,
    keel::StringRef new_name
) {
    MutateVarRequest req;
    req.kind = kind;
    req.root_name = keel::String::from(root_name);
    req.path.reserve(path.size());
    for (keel::usize i = 0u; i < path.size(); ++i) {
        req.path.push_back(path[i].clone());
    }
    req.target_name = keel::String::from(target_name);
    req.new_name = keel::String::from(new_name);

    keel::Arc<bool> alive = m_alive;
    StructInspectorView* self = this;
    keel::discard(session.mutateVar(req, [alive, self](keel::u32, MutateVarResponse mr) {
        if (!*alive) return;
        if (mr.ok) {
            self->m_errorMsg.clear();
        } else {
            self->m_errorMsg = keel::move(mr.error_msg);
        }
    }));
}

void StructInspectorView::renderStructScalar(
    guikit::Context& ui,
    EngineSession& session,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const InspectPathResponse& inspect,
    const DrillStepCallback& on_drill
) {
    // ── Toolbar ─────────────────────────────────────────────────────────────
    if (auto tb = guikit::Row(ui, {
        .gap = 6.0f,
        .padding = guikit::Padding::Symmetric(6.0f, 4.0f),
        .align = guikit::Alignment::Center
    })) {
        guikit::Tag(ui, ui.Format("1x1 struct ({} fields)", inspect.children.size()), {
            .size = guikit::UiSize::Sm,
            .variant = guikit::UiVariant::Info
        });

        guikit::InputFieldOptions f_opts;
        f_opts.placeholder = "New field name...";
        f_opts.size = guikit::UiSize::Sm;
        f_opts.width = 160.0f;
        const guikit::Response nf_res = guikit::InputField(ui, m_addFieldName, f_opts);
        const bool add_click = guikit::Button(ui, {
            .text = "Add Field",
            .icon = guikit::Icon::Plus(),
            .disabled = m_addFieldName.empty(),
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Soft,
            .variant = guikit::UiVariant::Primary
        });
        if ((nf_res.submitted || add_click) && !m_addFieldName.empty()) {
            issueStructMutate(session, MutateKind::StructAddField, root_name, path, {}, m_addFieldName.as_ref());
            m_addFieldName.clear();
        }

        if (!m_errorMsg.empty()) {
            guikit::Tag(ui, m_errorMsg.as_ref(), {.size = guikit::UiSize::Sm, .variant = guikit::UiVariant::Danger});
        }
    }

    // ── Fields Table ────────────────────────────────────────────────────────
    const guikit::TableColumn cols[] = {
        {.title = "Field", .width = 160.0f, .minWidth = 80.0f},
        {.title = "Value", .width = 0.0f, .flex = 1.6f, .minWidth = 100.0f},
        {.title = "Size", .width = 92.0f, .minWidth = 64.0f},
        {.title = "Bytes", .width = 82.0f, .minWidth = 56.0f, .align = guikit::Alignment::End},
        {.title = "Class", .width = 96.0f, .minWidth = 64.0f},
        {.title = "Min", .width = 84.0f, .minWidth = 56.0f, .align = guikit::Alignment::End},
        {.title = "Max", .width = 84.0f, .minWidth = 56.0f, .align = guikit::Alignment::End},
        {.title = "Mean", .width = 84.0f, .minWidth = 56.0f, .align = guikit::Alignment::End},
    };

    guikit::TableOptions topts;
    topts.totalRows = inspect.children.size();
    topts.size = guikit::UiSize::Sm;
    topts.stickyHeader = true;
    topts.striped = true;
    topts.gridLines = true;
    topts.hoverableRows = true;
    topts.emptyText = "(struct with 0 fields)";

    keel::Arena& arena = ui.GetArena();
    keel::Optional<InspectStep> pending_drill;
    keel::Optional<MutateKind> pending_mut;
    keel::String pending_target;

    if (auto tbl = guikit::Table(ui, m_tableState, cols, topts)) {
        while (auto row = tbl.NextRow()) {
            const keel::usize idx = row.RowIndex();
            const WorkspaceVarEntry& entry = inspect.children[idx];

            tbl.TextCellAt(0u, entry.name.as_ref(), {});
            tbl.TextCellAt(1u, entry.preview.as_ref(), {});
            tbl.TextCellAt(2u, formatDims(entry.dims, arena), {});
            tbl.TextCellAt(3u, formatBytes(entry.bytes, arena), {});
            tbl.TextCellAt(4u, entry.class_name.as_ref(), {});
            tbl.TextCellAt(5u, formatStat(entry.stats.min_val, entry.stats.has_basic, arena), {});
            tbl.TextCellAt(6u, formatStat(entry.stats.max_val, entry.stats.has_basic, arena), {});
            tbl.TextCellAt(7u, formatStat(entry.stats.mean_val, entry.stats.has_basic, arena), {});

            if (row.DoubleClicked() && entry.can_drill) {
                pending_drill = InspectStep{StepKind::Field, 0u, entry.name.clone()};
            }

            if (auto menu = guikit::ContextMenuOnRightClick(ui, row.GetResponse(), {.size = guikit::UiSize::Sm})) {
                if (entry.can_drill && menu.Item("Inspect Field", {.icon = guikit::Icon::ArrowRight()})) {
                    pending_drill = InspectStep{StepKind::Field, 0u, entry.name.clone()};
                }
                if (menu.Item("Rename Field...", {.icon = guikit::Icon::Edit()})) {
                    m_renameTargetField = entry.name.clone();
                    m_renameNewField = entry.name.clone();
                    m_renameFieldOpen = true;
                }
                if (menu.Item("Duplicate Field", {.icon = guikit::Icon::Copy()})) {
                    pending_mut = MutateKind::StructDuplicateField;
                    pending_target = entry.name.clone();
                }
                menu.Separator();
                if (menu.Item("Delete Field", {.icon = guikit::Icon::Trash(), .variant = guikit::UiVariant::Danger})) {
                    pending_mut = MutateKind::StructDeleteField;
                    pending_target = entry.name.clone();
                }
            }
        }
    }

    if (pending_mut.has_value()) {
        if (*pending_mut == MutateKind::StructDuplicateField) {
            const keel::String dup_name = keel::format("{}_copy", pending_target);
            issueStructMutate(session, *pending_mut, root_name, path, pending_target.as_ref(), dup_name.as_ref());
        } else {
            issueStructMutate(session, *pending_mut, root_name, path, pending_target.as_ref(), {});
        }
    }

    if (m_renameFieldOpen) {
        if (auto modal = guikit::Modal(ui, m_renameFieldOpen)) {
            if (auto card = guikit::Card(ui, {
                .gap = 10.0f,
                .padding = guikit::Padding::All(16.0f),
                .width = 360.0f,
                .surface = guikit::SurfaceRole::Raised
            })) {
                guikit::Heading(ui, {.label = ui.Format("Rename field '{}'", m_renameTargetField)});
                const guikit::Response rn_res = guikit::InputField(ui, m_renameNewField, {
                    .placeholder = "New field name...",
                    .selectAllOnFocus = true
                });
                bool commit = rn_res.submitted;
                if (auto row = guikit::Row(ui, {.gap = 8.0f, .justify = guikit::Justify::End})) {
                    if (guikit::Button(ui, "Cancel", {.style = guikit::ButtonStyle::Ghost})) {
                        m_renameFieldOpen = false;
                    }
                    if (guikit::Button(ui, "Rename", {.disabled = m_renameNewField.empty(), .variant = guikit::UiVariant::Primary})) {
                        commit = true;
                    }
                }
                if (commit && !m_renameNewField.empty()) {
                    issueStructMutate(session, MutateKind::StructRenameField, root_name, path,
                                      m_renameTargetField.as_ref(), m_renameNewField.as_ref());
                    m_renameFieldOpen = false;
                }
            }
        }
    }

    if (pending_drill.has_value() && on_drill) {
        on_drill(keel::move(*pending_drill));
    }
}

void StructInspectorView::renderStructArray(
    guikit::Context& ui,
    const InspectPathResponse& inspect,
    const DrillStepCallback& on_drill
) {
    keel::Arena& arena = ui.GetArena();
    const keel::usize n_fields = inspect.fields.size();
    const keel::usize n_elems = (n_fields > 0u) ? (inspect.children.size() / n_fields) : 0u;

    if (auto tb = guikit::Row(ui, {
        .gap = 6.0f,
        .padding = guikit::Padding::Symmetric(6.0f, 4.0f),
        .align = guikit::Alignment::Center
    })) {
        guikit::Tag(ui, ui.Format("{} struct array ({} elems, {} fields)",
                                  formatDims(inspect.self_meta.dims, arena), n_elems, n_fields), {
            .size = guikit::UiSize::Sm,
            .variant = guikit::UiVariant::Info
        });
        if (inspect.truncated) {
            guikit::Tag(ui, "Truncated preview", {.size = guikit::UiSize::Sm, .variant = guikit::UiVariant::Warning});
        }
    }

    keel::Array<guikit::TableColumn> cols;
    cols.reserve(1u + n_fields);
    cols.push_back({.title = "Element", .width = 88.0f, .minWidth = 64.0f});
    for (keel::usize f = 0u; f < n_fields; ++f) {
        cols.push_back({.title = inspect.fields[f].as_ref(), .width = 130.0f, .minWidth = 72.0f});
    }

    guikit::TableOptions topts;
    topts.totalRows = n_elems;
    topts.size = guikit::UiSize::Sm;
    topts.stickyHeader = true;
    topts.striped = true;
    topts.gridLines = true;
    topts.hoverableRows = true;
    topts.emptyText = "(empty struct array)";

    keel::Optional<InspectStep> pending_drill;
    if (auto tbl = guikit::Table(ui, m_tableState, cols.as_ref(), topts)) {
        while (auto row = tbl.NextRow()) {
            const keel::usize e = row.RowIndex();
            tbl.TextCellAt(0u, ui.Format("({})", e + 1u), {});
            for (keel::usize f = 0u; f < n_fields; ++f) {
                const keel::usize ci = e * n_fields + f;
                if (ci < inspect.children.size()) {
                    tbl.TextCellAt(1u + f, inspect.children[ci].preview.as_ref(), {});
                }
            }
            if (row.DoubleClicked()) {
                pending_drill = InspectStep{StepKind::StructElem, keel::as<keel::u64>(e), {}};
            }
        }
    }

    if (pending_drill.has_value() && on_drill) {
        on_drill(keel::move(*pending_drill));
    }
}

void StructInspectorView::renderCellArray(
    guikit::Context& ui,
    EngineSession& session,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const InspectPathResponse& inspect,
    const DrillStepCallback& on_drill
) {
    keel::Arena& arena = ui.GetArena();
    if (auto hdr = guikit::Row(ui, {
        .gap = 8.0f,
        .padding = guikit::Padding::Symmetric(6.0f, 2.0f),
        .align = guikit::Alignment::Center
    })) {
        const keel::StringRef modes[] = {"2D Grid", "Element List"};
        guikit::Segmented(ui, m_cellViewMode, modes, {.size = guikit::UiSize::Sm});
        guikit::Text(
            ui,
            ui.Format("Double-click any cell to drill in ({})", formatDims(inspect.self_meta.dims, arena)),
            {.role = guikit::TextRole::BodySmall, .variant = guikit::UiVariant::Muted}
        );
    }

    if (m_cellViewMode == 0) {
        m_cellGridView.render(
            ui,
            session,
            root_name,
            path,
            inspect.self_meta,
            [on_drill_ref = &on_drill](keel::u64 lin) {
                if (*on_drill_ref) {
                    (*on_drill_ref)(InspectStep{StepKind::CellElem, lin, {}});
                }
            }
        );
        return;
    }

    const guikit::TableColumn cols[] = {
        {.title = "Index", .width = 88.0f, .minWidth = 60.0f},
        {.title = "Value", .width = 0.0f, .flex = 1.6f, .minWidth = 100.0f},
        {.title = "Size", .width = 92.0f, .minWidth = 64.0f},
        {.title = "Bytes", .width = 82.0f, .minWidth = 56.0f, .align = guikit::Alignment::End},
        {.title = "Class", .width = 96.0f, .minWidth = 64.0f},
    };
    guikit::TableOptions topts;
    topts.totalRows = inspect.children.size();
    topts.size = guikit::UiSize::Sm;
    topts.stickyHeader = true;
    topts.striped = true;
    topts.gridLines = true;
    topts.hoverableRows = true;

    const keel::u64 rows_dim = (!inspect.self_meta.dims.empty() && inspect.self_meta.dims[0u] > 0u)
        ? inspect.self_meta.dims[0u]
        : 1u;

    keel::Optional<InspectStep> pending_drill;
    if (auto tbl = guikit::Table(ui, m_tableState, cols, topts)) {
        while (auto row = tbl.NextRow()) {
            const keel::usize idx = row.RowIndex();
            const WorkspaceVarEntry& entry = inspect.children[idx];
            const keel::u64 r = (keel::as<keel::u64>(idx) % rows_dim) + 1u;
            const keel::u64 c = (keel::as<keel::u64>(idx) / rows_dim) + 1u;

            tbl.TextCellAt(0u, ui.Format("{{{},{}}}", r, c), {});
            tbl.TextCellAt(1u, entry.preview.as_ref(), {});
            tbl.TextCellAt(2u, formatDims(entry.dims, arena), {});
            tbl.TextCellAt(3u, formatBytes(entry.bytes, arena), {});
            tbl.TextCellAt(4u, entry.class_name.as_ref(), {});

            if (row.DoubleClicked() && entry.can_drill) {
                pending_drill = InspectStep{StepKind::CellElem, keel::as<keel::u64>(idx), {}};
            }
        }
    }

    if (pending_drill.has_value() && on_drill) {
        on_drill(keel::move(*pending_drill));
    }
}

void StructInspectorView::render(
    guikit::Context& ui,
    EngineSession& session,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const InspectPathResponse& inspect,
    DrillStepCallback on_drill
) {
    if (auto root = guikit::Column(ui, {
        .gap = 4.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        switch (inspect.node_kind) {
            case InspectNodeKind::StructScalar:
                renderStructScalar(ui, session, root_name, path, inspect, on_drill);
                break;
            case InspectNodeKind::StructArray:
                renderStructArray(ui, inspect, on_drill);
                break;
            case InspectNodeKind::CellArray:
                renderCellArray(ui, session, root_name, path, inspect, on_drill);
                break;
            case InspectNodeKind::MatrixOrScalar:
            default:
                break;
        }
    }
}

} // namespace numkit::ide
