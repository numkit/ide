#include <numkit/ide/views/panels/inspector_panel.hpp>

#include <guikit/actions/breadcrumb.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <keel/format.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

void InspectorPanel::openVariable(keel::StringRef root_name, keel::ArrayRef<InspectStep> path) {
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        if (m_docs[i]->root_name == root_name) {
            m_activeTab = keel::as<keel::i32>(i);
            m_activationPending = true;
            if (!path.empty()) {
                m_docs[i]->path.clear();
                for (keel::usize s = 0u; s < path.size(); ++s) {
                    m_docs[i]->path.push_back(path[s].clone());
                }
                m_docs[i]->resetViewsForTarget();
                m_docs[i]->invalidateInspect();
            }
            return;
        }
    }

    keel::Arc<InspectorDocument> doc = keel::make_arc<InspectorDocument>();
    doc->dock_id = keel::format("var_{}", m_nextDockId++);
    doc->root_name = keel::String::from(root_name);
    for (keel::usize s = 0u; s < path.size(); ++s) {
        doc->path.push_back(path[s].clone());
    }
    m_docs.push_back(keel::move(doc));
    m_activeTab = keel::as<keel::i32>(m_docs.size() - 1u);
    m_activationPending = true;
}

void InspectorPanel::closeVariable(keel::StringRef root_name) noexcept {
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        if (m_docs[i]->root_name == root_name) {
            closeDocument(i);
            return;
        }
    }
}

void InspectorPanel::closeDocument(keel::usize idx) noexcept {
    if (idx >= m_docs.size()) {
        return;
    }
    m_docs.erase(idx);
    if (m_docs.empty()) {
        m_activeTab = 0;
    } else if (m_activeTab >= keel::as<keel::i32>(m_docs.size())) {
        m_activeTab = keel::as<keel::i32>(m_docs.size()) - 1;
    }
}

void InspectorPanel::setActiveIndex(keel::i32 idx) noexcept {
    if (m_docs.empty()) {
        m_activeTab = 0;
        return;
    }
    m_activeTab = keel::clamp(idx, 0, keel::as<keel::i32>(m_docs.size()) - 1);
}

bool InspectorPanel::consumeActivationRequest() noexcept {
    const bool pending = m_activationPending;
    m_activationPending = false;
    return pending;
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

void InspectorPanel::renderDocument(guikit::Context& ui, InspectorDocument& doc, EngineSession& session) {
    if (auto root = guikit::Column(ui, {
        .gap = 4.0f,
        .padding = guikit::Padding::All(4.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        const keel::u64 ws_gen = session.workspaceGeneration();
        if (!doc.has_data || doc.synced_generation != ws_gen) {
            requestDocumentInspect(session, doc);
        }

        // ── 1. Breadcrumb Navigation Trail ──────────────────────────────────
        if (auto bc_row = guikit::Row(ui, {
            .gap = 8.0f,
            .padding = guikit::Padding::Symmetric(6.0f, 2.0f),
            .align = guikit::Alignment::Center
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

        if (!doc.error_msg.empty()) {
            guikit::Tag(ui, doc.error_msg.as_ref(), {
                .size = guikit::UiSize::Sm,
                .variant = guikit::UiVariant::Danger
            });
            return;
        }

        if (!doc.has_data) {
            guikit::Text(ui, "Loading variable...", {.role = guikit::TextRole::BodySmall, .variant = guikit::UiVariant::Muted});
            return;
        }

        // ── 2. Content View (MatrixGridView vs StructInspectorView) ─────────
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

} // namespace numkit::ide
