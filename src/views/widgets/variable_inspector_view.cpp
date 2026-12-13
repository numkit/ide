#include <numkit/ide/views/widgets/variable_inspector_view.hpp>

#include <guikit/actions/breadcrumb.hpp>
#include <guikit/actions/button.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/select.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/header_bar.hpp>
#include <guikit/surfaces/toolbar.hpp>
#include <keel/format.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

void VariableInspectorView::openVariable(keel::StringRef root_name, keel::ArrayRef<InspectStep> path) {
    if (root_name.empty()) {
        return;
    }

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
    doc->matrix_view.setCopySettings(m_copySettings);
    m_doc = keel::move(doc);
}

void VariableInspectorView::closeVariable(keel::StringRef root_name) noexcept {
    if (m_doc != nullptr && m_doc->root_name == root_name) {
        clear();
    }
}

void VariableInspectorView::clear() noexcept {
    m_doc.reset();
}

bool VariableInspectorView::goBack(EngineSession& session) {
    if (m_doc == nullptr || m_doc->path.empty()) {
        return false;
    }
    m_doc->path.pop_back();
    m_doc->resetViewsForTarget();
    m_doc->invalidateInspect();
    requestDocumentInspect(session, *m_doc);
    return true;
}

keel::String VariableInspectorView::buildWindowTitle() const {
    if (m_doc == nullptr || m_doc->root_name.empty()) {
        return keel::String::from("Inspector");
    }
    const keel::String target = formatInspectTargetTitle(m_doc->root_name.as_ref(), m_doc->path.as_ref());
    return keel::format("Inspector {}", target);
}

void VariableInspectorView::requestDocumentInspect(EngineSession& session, InspectorDocument& doc) {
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

void VariableInspectorView::render(
    guikit::Context& ui,
    EngineSession& session,
    const InspectorViewOptions& opts
) {
    const auto ws_vars = session.workspace();
    if (m_doc == nullptr && !ws_vars.empty()) {
        // Standalone inspector launched without `--var`: pick the first available workspace variable.
        openVariable(ws_vars[0u].name.as_ref());
    }

    // Pre-frame sync, Escape breadcrumb step-back, and matrix stats preparation so all bars stay consistent.
    if (m_doc != nullptr) {
        InspectorDocument& doc = *m_doc;
        const keel::u64 ws_gen = session.workspaceGeneration();
        if (!doc.has_data || doc.synced_generation != ws_gen) {
            requestDocumentInspect(session, doc);
        }

        if (!doc.path.empty() &&
            !doc.matrix_view.isEditingCell() &&
            !ui.WantsTextInput() &&
            !ui.GetOpenPopupId().IsValid() &&
            ui.ConsumeKey(guikit::Key::Escape)) {
            keel::discard(goBack(session));
        }

        if (doc.has_data &&
            doc.error_msg.empty() &&
            doc.inspect_data.node_kind == InspectNodeKind::MatrixOrScalar) {
            doc.matrix_view.prepareFrame(
                session,
                doc.root_name.as_ref(),
                doc.path.as_ref(),
                doc.inspect_data.self_meta
            );
        }
    }

    const guikit::ThemePalette& pal = ui.GetTheme().palette;
    const keel::String target_title = (m_doc != nullptr && !m_doc->root_name.empty())
        ? formatInspectTargetTitle(m_doc->root_name.as_ref(), m_doc->path.as_ref())
        : keel::String{};

    const bool is_matrix_doc = (m_doc != nullptr) &&
        m_doc->has_data &&
        m_doc->error_msg.empty() &&
        m_doc->inspect_data.node_kind == InspectNodeKind::MatrixOrScalar;

    keel::String pending_switch_var{};

    if (auto shell = guikit::Card(ui, {
        .gap = 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = opts.width,
        .height = opts.height,
        .border = opts.border,
        .surface = guikit::SurfaceRole::Flat,
        .clipChildren = true
    })) {
        // ── 1. Top Window Title Bar (identical in embedded modal & standalone CSD window) ─
        if (opts.show_title_bar) {
            if (auto hb = guikit::HeaderBar(ui, {
                .title = "Inspector",
                .icon = guikit::Icon::Flash(),
                .showWindowTitle = false,
                .centerTitle = target_title.empty(),
                .showWindowControls = opts.bind_to_window,
                .bindToWindow = opts.bind_to_window,
                .allowDrag = opts.bind_to_window,
                .allowDoubleClickMaximize = opts.bind_to_window,
                .size = guikit::UiSize::Sm,
                .centerText = target_title.as_ref()
            })) {
                hb.Spacer();

                if (!opts.bind_to_window) {
                    const guikit::Vec2 mouse_pos = ui.GetMousePos();
                    bool on_action_btn = false;

                    if (opts.show_popout_button && m_doc != nullptr) {
                        const guikit::Response btn = guikit::Button(ui, {
                            .icon = guikit::Icon::ExternalLink(),
                            .square = true,
                            .tooltip = "Open in separate window",
                            .disabled = !session.isConnected(),
                            .size = guikit::UiSize::Sm,
                            .style = guikit::ButtonStyle::Ghost
                        });
                        on_action_btn = on_action_btn || btn.hovered || btn.clicked || btn.rect.Contains(mouse_pos);
                        if (btn.clicked && opts.on_popout) {
                            opts.on_popout();
                        }
                    }

                    if (opts.show_fullscreen_button) {
                        const guikit::Response btn = guikit::Button(ui, {
                            .icon = opts.is_fullscreen ? guikit::Icon::Collapse() : guikit::Icon::Expand(),
                            .square = true,
                            .tooltip = opts.is_fullscreen ? "Restore window size" : "Expand to full window",
                            .size = guikit::UiSize::Sm,
                            .style = guikit::ButtonStyle::Ghost
                        });
                        on_action_btn = on_action_btn || btn.hovered || btn.clicked || btn.rect.Contains(mouse_pos);
                        if (btn.clicked && opts.on_toggle_fullscreen) {
                            opts.on_toggle_fullscreen();
                        }
                    }

                    if (opts.show_close_button) {
                        const guikit::Response btn = guikit::Button(ui, {
                            .icon = guikit::Icon::Close(),
                            .square = true,
                            .tooltip = "Close (Esc)",
                            .size = guikit::UiSize::Sm,
                            .style = guikit::ButtonStyle::Ghost
                        });
                        on_action_btn = on_action_btn || btn.hovered || btn.clicked || btn.rect.Contains(mouse_pos);
                        if (btn.clicked && opts.on_close) {
                            opts.on_close();
                        }
                    }

                    // Double-clicking free space in the modal header bar expands/restores fullscreen,
                    // matching native CSD double-click maximize in the standalone window.
                    if (opts.show_fullscreen_button &&
                        opts.on_toggle_fullscreen &&
                        !on_action_btn &&
                        !ui.GetOpenPopupId().IsValid() &&
                        hb.response.rect.w > 1.0f &&
                        hb.response.rect.Contains(mouse_pos) &&
                        ui.IsMouseDoubleClicked()) {
                        ui.ConsumeMouseClick();
                        opts.on_toggle_fullscreen();
                    }
                }
            }
        }

        // ── 2. Unified Single-Row Toolbar (Tools | Spacer | Variable Switcher flush right) ─
        const keel::f32 avail_w = opts.width.IsFixed() ? opts.width.Dp() : ui.GetLogicalViewport().x;
        const bool compact_labels = (avail_w < 860.0f);
        const guikit::Border tb_border = opts.show_title_bar
            ? guikit::Border{.width = 1.0f, .radius = 0.0f}
            : guikit::Border{.width = 1.0f};

        if (auto tb = guikit::Toolbar(ui, {
            .style = guikit::ToolbarStyle::Header,
            .overflow = guikit::ToolbarOverflow::Clip,
            .gap = 8.0f,
            .padding = guikit::Padding::Symmetric(10.0f, 0.0f),
            .border = tb_border,
            .size = guikit::UiSize::Sm
        })) {
            if (is_matrix_doc && m_doc->matrix_view.hasToolbarControls(m_doc->inspect_data.self_meta)) {
                m_doc->matrix_view.renderToolbarControls(
                    ui,
                    session,
                    m_doc->root_name.as_ref(),
                    m_doc->path.as_ref(),
                    m_doc->inspect_data.self_meta,
                    compact_labels
                );
                m_copySettings = m_doc->matrix_view.copySettings();
            }

            tb.Spacer();

            if (!session.isConnected()) {
                guikit::Tag(ui, "Engine disconnected", {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
                });
            }

            if (!opts.show_title_bar && opts.show_popout_button && m_doc != nullptr) {
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::ExternalLink(),
                    .square = true,
                    .tooltip = "Open in separate window",
                    .disabled = !session.isConnected(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    if (opts.on_popout) {
                        opts.on_popout();
                    }
                }
            }

            guikit::Text(ui, "Variable:", {
                .role = guikit::TextRole::LabelMedium,
                .variant = guikit::UiVariant::Secondary
            });

            if (opts.show_var_switcher && m_doc != nullptr) {
                keel::Array<guikit::SelectItem> var_items;
                var_items.reserve(ws_vars.size() + 1u);
                keel::usize selected_idx = keel::kInvalidIndex;
                for (keel::usize i = 0u; i < ws_vars.size(); ++i) {
                    const WorkspaceVarEntry& v = ws_vars[i];
                    if (v.name == m_doc->root_name) {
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
                    var_items.push_back(guikit::SelectItem{.text = m_doc->root_name.as_ref()});
                }

                const guikit::Response sel_res = guikit::Select(ui, selected_idx, var_items.as_ref(), {
                    .searchable = (ws_vars.size() > 8u),
                    .tooltip = "Switch inspected workspace variable",
                    .size = guikit::UiSize::Sm,
                    .width = 200.0f
                });
                if (sel_res.changed && selected_idx < ws_vars.size() && ws_vars[selected_idx].name != m_doc->root_name) {
                    pending_switch_var = ws_vars[selected_idx].name.clone();
                }
            } else if (m_doc != nullptr) {
                guikit::Text(ui, m_doc->root_name.as_ref(), {
                    .role = guikit::TextRole::CodeMedium,
                    .variant = guikit::UiVariant::Default
                });
            }
        }

        if (m_doc == nullptr) {
            if (auto empty = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .gap = 8.0f,
                .padding = guikit::Padding::All(24.0f),
                .align = guikit::Alignment::Center,
                .justify = guikit::Justify::Center,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch,
                .background = guikit::StateColor{pal.background}
            })) {
                guikit::Text(
                    ui,
                    session.isConnected()
                        ? "No workspace variable selected."
                        : "Not connected to a numkit engine session.",
                    {.role = guikit::TextRole::BodySmall, .variant = guikit::UiVariant::Muted}
                );
            }
            return;
        }

        InspectorDocument& doc = *m_doc;

        // ── 2b. Dedicated N-D Slice Toolbar (3D+ arrays only) ────────────────
        const bool show_breadcrumbs = !doc.path.empty() ||
            (doc.has_data && doc.inspect_data.node_kind != InspectNodeKind::MatrixOrScalar);
        const bool has_slice = is_matrix_doc && doc.matrix_view.hasSliceControls(doc.inspect_data.self_meta);
        const bool has_stats = is_matrix_doc && doc.matrix_view.hasVisibleStats(doc.inspect_data.self_meta);

        if (has_slice) {
            if (auto slice_bar = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Row,
                .gap = 8.0f,
                .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Fit,
                .background = guikit::StateColor{pal.surface}
            })) {
                doc.matrix_view.renderSliceControls(ui, doc.inspect_data.self_meta);
            }

            guikit::Separator(ui);
        }

        // ── 3. Recessed Sunken Info Strip (Breadcrumbs | Live Summary Stats) ─
        if (show_breadcrumbs || has_stats) {
            if (auto sunken = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Row,
                .gap = 12.0f,
                .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Fit,
                .background = guikit::StateColor{pal.background}
            })) {
                if (show_breadcrumbs) {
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

                if (show_breadcrumbs && has_stats) {
                    guikit::Text(ui, "|", {
                        .role = guikit::TextRole::CodeSmall,
                        .variant = guikit::UiVariant::Muted
                    });
                }

                if (has_stats) {
                    doc.matrix_view.renderStatsStripItems(ui, doc.inspect_data.self_meta);
                }

                guikit::Spacer(ui);
            }

            guikit::Separator(ui);
        }

        // ── 4 & 5. Main Content Area (MatrixGridView + StatusBar, or StructInspectorView) ─
        if (!doc.error_msg.empty()) {
            if (auto err_box = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .padding = guikit::Padding::All(12.0f),
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch,
                .background = guikit::StateColor{pal.background}
            })) {
                guikit::Tag(ui, doc.error_msg.as_ref(), {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
                });
            }
        } else if (!doc.has_data) {
            if (auto load_box = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .padding = guikit::Padding::All(12.0f),
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch,
                .background = guikit::StateColor{pal.background}
            })) {
                guikit::Text(ui, "Loading variable...", {
                    .role = guikit::TextRole::BodySmall,
                    .variant = guikit::UiVariant::Muted
                });
            }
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
                    doc.inspect_data.self_meta,
                    {},
                    !doc.path.empty() || !opts.can_escape_close,
                    !session.isConnected(),
                    false
                );
            } else {
                if (auto struct_box = guikit::Box(ui, {
                    .direction = guikit::FlexDirection::Column,
                    .gap = 4.0f,
                    .padding = guikit::Padding::All(6.0f),
                    .width = guikit::SizeMode::Stretch,
                    .height = guikit::SizeMode::Stretch,
                    .background = guikit::StateColor{pal.background}
                })) {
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

    if (m_doc != nullptr) {
        m_copySettings = m_doc->matrix_view.copySettings();
    }
    if (!pending_switch_var.empty()) {
        openVariable(pending_switch_var.as_ref());
    }
}

} // namespace numkit::ide
