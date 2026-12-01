#include <numkit/ide/views/panels/inspector_panel.hpp>

#include <guikit/actions/breadcrumb.hpp>
#include <guikit/actions/button.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/select.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/surfaces/card.hpp>
#include <keel/math.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

void InspectorPanel::openVariable(keel::StringRef root_name, keel::ArrayRef<InspectStep> path) {
    if (root_name.empty()) {
        return;
    }

    m_open = true;

    if (m_doc != nullptr && m_doc->root_name == root_name) {
        if (!path.empty()) {
            m_doc->path.clear();
            for (keel::usize s = 0u; s < path.size(); ++s) {
                m_doc->path.push_back(path[s].clone());
            }
            m_doc->resetViewsForTarget();
            m_doc->invalidateInspect();
        }
        return;
    }

    keel::Arc<InspectorDocument> doc = keel::make_arc<InspectorDocument>();
    doc->root_name = keel::String::from(root_name);
    for (keel::usize s = 0u; s < path.size(); ++s) {
        doc->path.push_back(path[s].clone());
    }
    m_doc = keel::move(doc);
}

void InspectorPanel::closeVariable(keel::StringRef root_name) noexcept {
    if (m_doc != nullptr && m_doc->root_name == root_name) {
        close();
    }
}

void InspectorPanel::close() noexcept {
    m_open = false;
    m_fullscreen = false;
    m_doc.reset();
}

void InspectorPanel::requestDocumentInspect(EngineSession& session, InspectorDocument& doc) {
    if (!session.isConnected() || doc.inspect_pending) {
        return;
    }

    doc.inspect_pending = true;
    const keel::u64 req_gen = session.workspaceGeneration();

    InspectPathRequest req;
    req.root_name = doc.root_name.clone();
    req.path.reserve(doc.path.size());
    for (keel::usize i = 0u; i < doc.path.size(); ++i) {
        req.path.push_back(doc.path[i].clone());
    }
    req.page = 0u;

    keel::Arc<bool> alive = doc.alive;
    InspectorDocument* doc_ptr = &doc;
    const keel::u32 req_id = session.requestInspect(
        req,
        [alive, doc_ptr, req_gen](keel::u32, bool ok, InspectPathResponse ir, keel::StringRef err) {
            if (!*alive) return;
            doc_ptr->inspect_pending = false;
            doc_ptr->synced_generation = req_gen;
            if (ok) {
                doc_ptr->inspect_data = keel::move(ir);
                doc_ptr->has_data = true;
                doc_ptr->error_msg.clear();
            } else {
                doc_ptr->error_msg = keel::String::from(err);
            }
        }
    );
    if (req_id == 0u) {
        doc.inspect_pending = false;
    }
}

void InspectorPanel::render(guikit::Context& ui, EngineSession& session) {
    if (m_doc == nullptr) {
        m_open = false;
    }

    // If a text input inside the modal is focused (e.g. matrix formula bar or struct field editor),
    // the first Escape blurs text editing rather than dismissing the entire Variable Inspector.
    const bool editing_text = m_open && ui.WantsTextInput();
    if (editing_text && !ui.GetOpenPopupId().IsValid() && ui.ConsumeKey(guikit::Key::Escape)) {
        ui.ClearFocus();
    }

    keel::String pending_switch_var{};

    if (auto modal = guikit::Modal(ui, m_open, {
        .backdropOpacity = 0.55f,
        .closeOnBackdrop = true,
        .closeOnEscape = !editing_text
    })) {
        const guikit::Vec2 vp = ui.GetLogicalViewport();
        const keel::f32 max_w = keel::max(240.0f, vp.x - 32.0f);
        const keel::f32 max_h = keel::max(200.0f, vp.y - 32.0f);
        const keel::f32 card_w = m_fullscreen
            ? vp.x
            : keel::clamp(vp.x * 0.82f, keel::min(520.0f, max_w), max_w);
        const keel::f32 card_h = m_fullscreen
            ? vp.y
            : keel::clamp(vp.y * 0.82f, keel::min(380.0f, max_h), max_h);

        InspectorDocument& doc = *m_doc;
        const keel::u64 ws_gen = session.workspaceGeneration();
        if (!doc.has_data || doc.synced_generation != ws_gen) {
            requestDocumentInspect(session, doc);
        }

        const guikit::Border card_border = m_fullscreen
            ? guikit::Border{.width = 0.0f, .radius = 0.0f}
            : guikit::Border{.width = 1.0f};

        if (auto card = guikit::Card(ui, {
            .gap = 6.0f,
            .padding = guikit::Padding::All(12.0f),
            .width = card_w,
            .height = card_h,
            .border = card_border,
            .surface = guikit::SurfaceRole::Raised
        })) {
            // ── 1. Modal Header: Workspace Variable Switcher + Metadata + Window Actions ─
            if (auto hdr = guikit::Row(ui, {
                .gap = 8.0f,
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch
            })) {
                const auto ws_vars = session.workspace();
                keel::Array<guikit::SelectItem> var_items;
                var_items.reserve(ws_vars.size() + 1u);
                keel::usize selected_idx = keel::kInvalidIndex;
                for (keel::usize i = 0u; i < ws_vars.size(); ++i) {
                    const WorkspaceVarEntry& v = ws_vars[i];
                    if (v.name == doc.root_name) {
                        selected_idx = i;
                    }
                    const keel::StringRef dims_str = formatDims(v.dims, ui.GetArena());
                    var_items.push_back(guikit::SelectItem{
                        .text = v.name.as_ref(),
                        .suffix = {ui.Format("{} {}", dims_str, v.class_name), guikit::UiVariant::Muted}
                    });
                }
                if (selected_idx == keel::kInvalidIndex) {
                    selected_idx = var_items.size();
                    var_items.push_back(guikit::SelectItem{.text = doc.root_name.as_ref()});
                }

                const guikit::Response sel_res = guikit::Select(ui, selected_idx, var_items.as_ref(), {
                    .searchable = (ws_vars.size() > 8u),
                    .tooltip = "Switch inspected workspace variable",
                    .size = guikit::UiSize::Sm,
                    .width = 240.0f
                });
                if (sel_res.changed && selected_idx < ws_vars.size() && ws_vars[selected_idx].name != doc.root_name) {
                    pending_switch_var = ws_vars[selected_idx].name.clone();
                }

                if (doc.has_data) {
                    const WorkspaceVarEntry& meta = doc.inspect_data.self_meta;
                    const keel::StringRef dims_str = formatDims(meta.dims, ui.GetArena());
                    const keel::StringRef bytes_str = formatBytes(meta.bytes, ui.GetArena());
                    guikit::Tag(ui, ui.Format("{} {} ({})", dims_str, meta.class_name, bytes_str), {
                        .size = guikit::UiSize::Sm
                    });
                }

                guikit::Spacer(ui);

                if (guikit::Button(ui, {
                    .icon = m_fullscreen ? guikit::Icon::Collapse() : guikit::Icon::Expand(),
                    .square = true,
                    .tooltip = m_fullscreen ? "Restore window size" : "Expand to full window",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    m_fullscreen = !m_fullscreen;
                }

                if (guikit::Button(ui, {
                    .icon = guikit::Icon::Close(),
                    .square = true,
                    .tooltip = "Close (Esc)",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    modal.Close();
                }
            }

            guikit::Separator(ui);

            // ── 2. Breadcrumb Navigation Trail ──────────────────────────────────
            if (auto bc_row = guikit::Row(ui, {
                .gap = 8.0f,
                .padding = guikit::Padding::Symmetric(4.0f, 0.0f),
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch
            })) {
                keel::Array<guikit::BreadcrumbItem> bc_items;
                bc_items.reserve(1u + doc.path.size());
                bc_items.push_back({.text = doc.root_name.as_ref()});
                for (keel::usize i = 0u; i < doc.path.size(); ++i) {
                    const InspectStep& step = doc.path[i];
                    if (step.kind == StepKind::Field) {
                        bc_items.push_back({.text = ui.Format(".{}", step.field_name)});
                    } else if (step.kind == StepKind::StructElem) {
                        bc_items.push_back({.text = ui.Format("({})", step.index + 1u)});
                    } else {
                        bc_items.push_back({.text = ui.Format("{{{}}}", step.index + 1u)});
                    }
                }
                keel::usize active_bc = bc_items.size() - 1u;
                const guikit::Response bc_res = guikit::Breadcrumb(ui, active_bc, bc_items.as_ref(), {
                    .size = guikit::UiSize::Sm
                });
                if (bc_res.changed && active_bc < doc.path.size()) {
                    doc.path.resize(active_bc);
                    doc.resetViewsForTarget();
                    doc.invalidateInspect();
                    requestDocumentInspect(session, doc);
                }
            }

            // ── 3. Content Area (MatrixGridView vs StructInspectorView) ─────────
            if (auto body = guikit::Column(ui, {
                .gap = 4.0f,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch
            })) {
                if (!doc.error_msg.empty()) {
                    guikit::Tag(ui, doc.error_msg.as_ref(), {
                        .size = guikit::UiSize::Sm,
                        .variant = guikit::UiVariant::Danger
                    });
                } else if (!doc.has_data) {
                    guikit::Text(ui, "Loading variable...", {
                        .role = guikit::TextRole::BodySmall,
                        .variant = guikit::UiVariant::Muted
                    });
                } else {
                    auto pushDrillStep = [&doc, this, &session](InspectStep step) {
                        doc.path.push_back(keel::move(step));
                        doc.resetViewsForTarget();
                        doc.invalidateInspect();
                        requestDocumentInspect(session, doc);
                    };

                    if (doc.inspect_data.node_kind == InspectNodeKind::MatrixOrScalar) {
                        doc.matrix_view.render(
                            ui,
                            session,
                            doc.root_name.as_ref(),
                            doc.path.as_ref(),
                            doc.inspect_data.self_meta
                        );
                    } else {
                        doc.struct_view.render(
                            ui,
                            session,
                            doc.root_name.as_ref(),
                            doc.path.as_ref(),
                            doc.inspect_data,
                            pushDrillStep
                        );
                    }
                }
            }
        }
    }

    if (!m_open && m_doc != nullptr) {
        close();
    } else if (!pending_switch_var.empty()) {
        openVariable(pending_switch_var.as_ref());
    }
}

} // namespace numkit::ide
