#include <numkit/ide/views/widgets/figure/figures_gallery_widget.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/canvas_widget.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/fields/select.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/scroll_area.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/status_bar.hpp>
#include <guikit/surfaces/toolbar.hpp>
#include <keel/algo.h>
#include <keel/format.h>
#include <keel/hash.h>
#include <keel/math.h>
#include <keel/utf8.h>
#include <numkit/ide/views/widgets/figure/figures_view.hpp>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::f32 aspectRatioValue(FigurePreviewAspect aspect) noexcept {
    switch (aspect) {
        case FigurePreviewAspect::Standard4x3:
            return 4.0f / 3.0f;
        case FigurePreviewAspect::Wide16x10:
            return 16.0f / 10.0f;
        case FigurePreviewAspect::Square1x1:
            return 1.0f;
        case FigurePreviewAspect::Widescreen16x9:
        default:
            return 16.0f / 9.0f;
    }
}

void collectVisualSubplotOrder(
    keel::ArrayRef<WireAxesData> axes,
    keel::Array<keel::usize>& out_order
) {
    out_order.clear();
    out_order.reserve(axes.size());
    for (keel::usize i = 0u; i < axes.size(); ++i) {
        if (axes[i].visible) {
            out_order.push_back(i);
        }
    }
    if (out_order.empty()) {
        for (keel::usize i = 0u; i < axes.size(); ++i) {
            out_order.push_back(i);
        }
    }
    // Sort top-to-bottom (descending `pos_bottom + pos_height`), then left-to-right (ascending `pos_left`)
    keel::sort(out_order.begin(), out_order.end(), [&](keel::usize ia, keel::usize ib) {
        const WireAxesData& a = axes[ia];
        const WireAxesData& b = axes[ib];
        const keel::f64 top_a = a.pos_bottom + a.pos_height;
        const keel::f64 top_b = b.pos_bottom + b.pos_height;
        if (keel::abs(top_a - top_b) > 0.04) {
            return top_a > top_b;
        }
        if (keel::abs(a.pos_left - b.pos_left) > 0.02) {
            return a.pos_left < b.pos_left;
        }
        return ia < ib;
    });
}

} // namespace

FiguresGalleryWidget::PreviewEntry* FiguresGalleryWidget::findOrCreateEntry(keel::i32 fig_node_id) {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->fig_node_id == fig_node_id) {
            return m_entries[i].get();
        }
    }
    auto entry = keel::make_unique<PreviewEntry>();
    entry->fig_node_id = fig_node_id;
    PreviewEntry* ptr = entry.get();
    m_entries.push_back(keel::move(entry));
    return ptr;
}

guikit::Rect FiguresGalleryWidget::cardRect(keel::i32 fig_node_id) const noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->fig_node_id == fig_node_id) {
            return m_entries[i]->last_card_rect;
        }
    }
    return {};
}

bool FiguresGalleryWidget::hasPreviewData(keel::i32 fig_node_id) const noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->fig_node_id == fig_node_id) {
            return m_entries[i]->has_data;
        }
    }
    return false;
}

const FigureViewResponse* FiguresGalleryWidget::previewFigureData(keel::i32 fig_node_id) const noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->fig_node_id == fig_node_id && m_entries[i]->has_data) {
            return &m_entries[i]->fig_data;
        }
    }
    return nullptr;
}

void FiguresGalleryWidget::pruneClosedEntries(keel::ArrayRef<WireFigureSummary> figs) {
    keel::usize idx = 0u;
    while (idx < m_entries.size()) {
        bool alive_fig = false;
        for (keel::usize j = 0u; j < figs.size(); ++j) {
            if (figs[j].node_id == m_entries[idx]->fig_node_id) {
                alive_fig = true;
                break;
            }
        }
        if (!alive_fig) {
            m_entries.swap_remove(idx);
        } else {
            ++idx;
        }
    }
}

void FiguresGalleryWidget::requestPreviewRefresh(
    EngineSession& session,
    PreviewEntry& entry,
    keel::u64 fig_gen,
    keel::u64 scene_gen
) {
    if (!session.isConnected() || entry.query_pending) {
        return;
    }

    FigureViewRequest req;
    req.fig_node_id = entry.fig_node_id;
    req.viewport_w_px = 560u;
    req.viewport_h_px = 360u;

    entry.query_pending = true;
    keel::Arc<bool> alive = m_alive;
    FiguresGalleryWidget* self = this;
    const keel::i32 target_id = entry.fig_node_id;

    const keel::u32 rid = session.queryFigureView(
        req,
        [alive, self, target_id, fig_gen, scene_gen](
            keel::u32,
            bool ok,
            FigureViewResponse resp,
            keel::StringRef
        ) {
            if (!*alive) return;
            for (keel::usize i = 0u; i < self->m_entries.size(); ++i) {
                PreviewEntry& dst = *self->m_entries[i];
                if (dst.fig_node_id == target_id) {
                    dst.query_pending = false;
                    dst.synced_fig_gen = fig_gen;
                    dst.synced_scene_gen = scene_gen;
                    if (ok && resp.ok) {
                        dst.fig_data = keel::move(resp);
                        dst.has_data = true;
                        dst.pixel_cache.invalidate();
                    }
                    break;
                }
            }
        }
    );
    if (rid == 0u) {
        entry.query_pending = false;
    }
}

void FiguresGalleryWidget::render(
    guikit::Context& ui,
    EngineSession& session,
    bool compact_layout,
    const FiguresGalleryCallbacks& cb,
    keel::StringRef window_metrics_text
) {
    const guikit::ThemePalette& pal = ui.GetTheme().palette;
    const keel::ArrayRef<WireFigureSummary> all_figs = session.figures();
    const keel::u64 scene_gen = session.figureSceneGeneration();

    pruneClosedEntries(all_figs);

    if (m_selectedFigId > 0) {
        bool sel_exists = false;
        for (keel::usize i = 0u; i < all_figs.size(); ++i) {
            if (all_figs[i].node_id == m_selectedFigId) {
                sel_exists = true;
                break;
            }
        }
        if (!sel_exists) {
            m_selectedFigId = -1;
        }
    }

    keel::Array<keel::usize> visible_fig_indices;
    visible_fig_indices.reserve(all_figs.size());
    for (keel::usize i = 0u; i < all_figs.size(); ++i) {
        if (!compact_layout && !m_filter.empty()) {
            const WireFigureSummary& f = all_figs[i];
            const keel::String fallback_title = keel::format("Figure {}", f.number);
            const keel::StringRef check_title = f.display_title.empty()
                ? fallback_title.as_ref()
                : f.display_title.as_ref();
            if (keel::utf8_find_case_insensitive(check_title, m_filter.as_ref()) == keel::kInvalidIndex &&
                keel::utf8_find_case_insensitive(f.name.as_ref(), m_filter.as_ref()) == keel::kInvalidIndex) {
                continue;
            }
        }
        visible_fig_indices.push_back(i);
    }

    auto emitControls = [&]() {
        if (!compact_layout) {
            guikit::InputFieldOptions fopts;
            fopts.placeholder = "Filter figures...";
            fopts.prefix.icon = guikit::Icon::Search();
            fopts.clearable = true;
            fopts.size = guikit::UiSize::Sm;
            fopts.width = 210.0f;
            keel::discard(guikit::InputField(ui, m_filter, fopts));
        }

        const keel::StringRef col_items[4] = {"1x", "2x", "3x", "4x"};
        keel::usize col_idx = keel::as<keel::usize>(keel::clamp(m_columns, 1u, 4u) - 1u);
        guikit::SelectOptions col_opts;
        col_opts.tooltip = "Number of preview columns";
        col_opts.size = guikit::UiSize::Sm;
        col_opts.width = guikit::SizeMode::Fit;
        if (guikit::Select(ui, col_idx, keel::ArrayRef<keel::StringRef>(col_items, 4u), col_opts).changed) {
            m_columns = keel::as<keel::u32>(col_idx + 1u);
        }

        const keel::StringRef aspect_items[4] = {"16:9", "4:3", "16:10", "1:1"};
        keel::usize aspect_idx = keel::as<keel::usize>(keel::to_underlying(m_aspect));
        guikit::SelectOptions aspect_opts;
        aspect_opts.tooltip = "Aspect ratio for figure previews";
        aspect_opts.size = guikit::UiSize::Sm;
        aspect_opts.width = guikit::SizeMode::Fit;
        if (guikit::Select(ui, aspect_idx, keel::ArrayRef<keel::StringRef>(aspect_items, 4u), aspect_opts).changed) {
            m_aspect = keel::from_underlying<FigurePreviewAspect>(aspect_idx);
        }

        guikit::Spacer(ui);

        if (guikit::Button(ui, {
            .icon = guikit::Icon::Plus(),
            .square = true,
            .tooltip = "New figure",
            .disabled = !session.isConnected(),
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Ghost
        })) {
            keel::discard(session.eval("figure;", true));
            keel::discard(session.requestFigureList());
        }

        if (guikit::Button(ui, {
            .icon = guikit::Icon::Refresh(),
            .square = true,
            .tooltip = "Refresh figures",
            .disabled = !session.isConnected(),
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Ghost
        })) {
            keel::discard(session.requestFigureList());
            for (keel::usize i = 0u; i < m_entries.size(); ++i) {
                m_entries[i]->synced_scene_gen = 0u;
            }
        }

        if (guikit::Button(ui, {
            .icon = guikit::Icon::Trash(),
            .square = true,
            .tooltip = "Close all figures",
            .disabled = !session.isConnected() || all_figs.empty(),
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Ghost,
            .variant = guikit::UiVariant::Danger
        })) {
            keel::discard(session.eval("close all;", true));
            keel::discard(session.requestFigureList());
        }
    };

    if (auto root = guikit::Column(ui, {
        .gap = compact_layout ? 6.0f : 0.0f,
        .padding = compact_layout ? guikit::Padding::All(4.0f) : guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        // ── 1. Columns, Aspect Ratio & Figure Actions Bar ───────────────────
        if (compact_layout) {
            if (auto bar_row = guikit::Row(ui, {
                .gap = 2.0f,
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch
            })) {
                emitControls();
            }
        } else {
            if (auto tb = guikit::Toolbar(ui, {
                .style = guikit::ToolbarStyle::Header,
                .overflow = guikit::ToolbarOverflow::Clip,
                .gap = 6.0f,
                .padding = guikit::Padding::Symmetric(10.0f, 0.0f),
                .border = guikit::Border{.width = 1.0f, .radius = 0.0f},
                .size = guikit::UiSize::Sm
            })) {
                emitControls();
            }
        }

        keel::i32 pending_open = -1;
        keel::i32 pending_subplot_fig = -1;
        keel::i32 pending_subplot_axes = -1;
        keel::i32 pending_window = -1;
        keel::i32 pending_clear = -1;
        keel::i32 pending_close = -1;
        bool any_card_right_clicked = false;

        const keel::u32 cols = keel::clamp(m_columns, 1u, 4u);
        const keel::f32 row_gap = compact_layout ? 8.0f : 12.0f;
        const keel::f32 outer_pad = compact_layout ? 8.0f : 24.0f;
        const keel::f32 avail_w = keel::max(120.0f, m_lastContentWidth - outer_pad);
        const keel::f32 col_w = keel::max(
            60.0f,
            (avail_w - row_gap * keel::as<keel::f32>(cols - 1u)) / keel::as<keel::f32>(cols)
        );
        const keel::f32 canvas_w = keel::max(48.0f, col_w - 12.0f);
        const keel::f32 canvas_h = keel::clamp(
            keel::round(canvas_w / aspectRatioValue(m_aspect)),
            56.0f,
            compact_layout ? 480.0f : 560.0f
        );

        // ── 2. Scrollable Multi-Column Live Thumbnail Grid ──────────────────
        if (auto scroll = guikit::ScrollArea(ui, {
            .gap = row_gap,
            .padding = compact_layout ? guikit::Padding::All(2.0f) : guikit::Padding::All(12.0f),
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Stretch,
            .size = guikit::UiSize::Sm
        })) {
            if (visible_fig_indices.empty()) {
                if (auto empty = guikit::Box(ui, {
                    .direction = guikit::FlexDirection::Column,
                    .gap = 6.0f,
                    .padding = guikit::Padding::All(compact_layout ? 10.0f : 24.0f),
                    .align = guikit::Alignment::Center,
                    .justify = guikit::Justify::Center,
                    .width = guikit::SizeMode::Stretch,
                    .height = compact_layout ? guikit::AxisSize(140.0f) : guikit::AxisSize(guikit::SizeMode::Stretch)
                })) {
                    const keel::StringRef empty_msg = all_figs.empty()
                        ? (compact_layout
                               ? keel::StringRef("No figures. Run a script to create plots.")
                               : keel::StringRef("No open figures. Run plot(...) or click + to create a Figure."))
                        : keel::StringRef("No figures match the active filter.");
                    guikit::Text(
                        ui,
                        {empty_msg, guikit::TextWrap::Word()},
                        {.role = guikit::TextRole::LabelMedium, .variant = guikit::UiVariant::Muted, .align = guikit::Alignment::Center}
                    );
                }
            } else {
                const guikit::Vec2 mouse_pos = ui.GetMousePos();

                for (keel::usize row_start = 0u; row_start < visible_fig_indices.size(); row_start += cols) {
                    ui.PushId(keel::as<keel::i32>(row_start));
                    if (auto grid_row = guikit::Row(ui, {
                        .gap = row_gap,
                        .align = guikit::Alignment::Start,
                        .width = guikit::SizeMode::Stretch
                    })) {
                        for (keel::u32 col = 0u; col < cols; ++col) {
                            const keel::usize vfi = row_start + col;
                            if (vfi >= visible_fig_indices.size()) {
                                ui.PushId(keel::as<keel::i32>(col));
                                keel::discard(guikit::Box(ui, {
                                    .width = guikit::SizeMode::Stretch,
                                    .height = 1.0f
                                }));
                                ui.PopId();
                                continue;
                            }

                            const WireFigureSummary& f = all_figs[visible_fig_indices[vfi]];
                            ui.PushId(f.node_id);

                            PreviewEntry* entry = findOrCreateEntry(f.node_id);
                            if (!entry->has_data ||
                                entry->synced_fig_gen != f.generation ||
                                entry->synced_scene_gen != scene_gen) {
                                requestPreviewRefresh(session, *entry, f.generation, scene_gen);
                            }

                            const bool is_gcf = (f.node_id == session.currentFigureId());
                            const bool is_selected = (f.node_id == m_selectedFigId) || (m_selectedFigId <= 0 && is_gcf);
                            const guikit::Border card_border = is_selected
                                ? guikit::Border{.width = 1.5f, .color = guikit::StateColor{pal.accent}}
                                : guikit::Border{.width = 1.0f, .color = guikit::StateColor{pal.border}};

                            bool on_action_btn = false;
                            const keel::usize axes_count = entry->has_data ? entry->fig_data.axes.size() : 0u;

                            if (auto card = guikit::Card(ui, {
                                .gap = 4.0f,
                                .padding = guikit::Padding::All(6.0f),
                                .width = guikit::SizeMode::Stretch,
                                .border = card_border,
                                .surface = guikit::SurfaceRole::Flat
                            })) {
                                if (auto hdr = guikit::Row(ui, {
                                    .gap = 4.0f,
                                    .align = guikit::Alignment::Center,
                                    .width = guikit::SizeMode::Stretch
                                })) {
                                    const keel::StringRef title_text = f.display_title.empty()
                                        ? ui.Format("Figure {}", f.number)
                                        : f.display_title.as_ref();
                                    if (auto title_box = guikit::Box(ui, {
                                        .width = guikit::SizeMode::Stretch,
                                        .clipChildren = true
                                    })) {
                                        guikit::Text(ui, title_text, {
                                            .role = guikit::TextRole::LabelMedium,
                                            .variant = is_gcf ? guikit::UiVariant::Primary : guikit::UiVariant::Default
                                        });
                                    }

                                    if (!compact_layout && axes_count > 1u) {
                                        keel::discard(guikit::Tag(ui, ui.Format("{} subplots", axes_count), {
                                            .size = guikit::UiSize::Xs,
                                            .variant = guikit::UiVariant::Secondary
                                        }));
                                    }

                                    if (is_gcf && cols <= 2u) {
                                        keel::discard(guikit::Tag(ui, "gcf", {
                                            .size = guikit::UiSize::Xs,
                                            .variant = guikit::UiVariant::Primary
                                        }));
                                    }

                                    const guikit::Response cls_btn = guikit::Button(ui, {
                                        .icon = guikit::Icon::Close(),
                                        .square = true,
                                        .tooltip = "Close figure",
                                        .disabled = !session.isConnected(),
                                        .size = guikit::UiSize::Xs,
                                        .style = guikit::ButtonStyle::Ghost
                                    });
                                    on_action_btn = on_action_btn ||
                                                    cls_btn.hovered ||
                                                    cls_btn.clicked ||
                                                    cls_btn.rect.Contains(mouse_pos);
                                    if (cls_btn.clicked) {
                                        pending_close = f.node_id;
                                    }
                                }

                                // Thumbnail Canvas
                                const keel::u64 preview_hash = keel::hash_u64(keel::hash_args(
                                    f.node_id, entry->synced_fig_gen, entry->synced_scene_gen,
                                    entry->has_data, cols, m_aspect));

                                const guikit::Response cres = guikit::CanvasWidget(
                                    ui,
                                    {
                                        .intrinsicSize = {canvas_w, canvas_h},
                                        .focusable = false,
                                        .clip = true,
                                        .contentHash = preview_hash,
                                        .alwaysDirty = false,
                                        .size = guikit::UiSize::Sm,
                                        .width = guikit::SizeMode::Stretch,
                                        .height = canvas_h
                                    },
                                    [entry, preview_hash](
                                        guikit::ICanvas& canvas,
                                        guikit::Rect bounds,
                                        const guikit::Response&,
                                        const guikit::UiTheme& theme
                                    ) {
                                        if (!entry->has_data) {
                                            canvas.DrawRoundRect(
                                                bounds,
                                                3.0f,
                                                theme.palette.inputBackground,
                                                theme.palette.borderSubtle,
                                                1.0f
                                            );
                                            canvas.DrawTextBox(
                                                "Loading...",
                                                bounds,
                                                11.0f,
                                                theme.palette.textMuted,
                                                0.5f,
                                                0.5f
                                            );
                                            return;
                                        }

                                        bool restored = false;
                                        if (canvas.UsesCpuFramebuffer() &&
                                            entry->pixel_cache.valid &&
                                            entry->pixel_cache.state_hash == preview_hash &&
                                            entry->pixel_cache.rect.x == bounds.x &&
                                            entry->pixel_cache.rect.y == bounds.y &&
                                            entry->pixel_cache.rect.w == bounds.w &&
                                            entry->pixel_cache.rect.h == bounds.h) {
                                            const guikit::PixelRef px(
                                                entry->pixel_cache.pixels.as_ref(),
                                                entry->pixel_cache.width,
                                                entry->pixel_cache.height
                                            );
                                            if (!px.Empty()) {
                                                restored = canvas.RestoreRegion(bounds, px);
                                            }
                                        }

                                        if (!restored) {
                                            FiguresView::renderPreview(canvas, bounds, entry->fig_data);
                                            if (canvas.UsesCpuFramebuffer()) {
                                                if (canvas.CaptureRegion(
                                                    bounds,
                                                    entry->pixel_cache.pixels,
                                                    entry->pixel_cache.width,
                                                    entry->pixel_cache.height
                                                )) {
                                                    entry->pixel_cache.rect = bounds;
                                                    entry->pixel_cache.state_hash = preview_hash;
                                                    entry->pixel_cache.valid = true;
                                                }
                                            }
                                        }
                                    }
                                );

                                const guikit::Rect card_rect = card.GetBounds();
                                entry->last_card_rect = card_rect;
                                const bool card_hovered = !on_action_btn &&
                                                          !ui.GetOpenPopupId().IsValid() &&
                                                          card_rect.w > 1.0f &&
                                                          card_rect.Contains(mouse_pos);

                                // Single click anywhere on the preview card (outside `[x]`) opens the Figure
                                if (!on_action_btn && (cres.clicked || (card_hovered && ui.IsMouseClicked()))) {
                                    m_selectedFigId = f.node_id;
                                    pending_open = f.node_id;
                                }

                                guikit::Response ctx_trigger{};
                                ctx_trigger.rect = card_rect;
                                ctx_trigger.rightClicked = cres.rightClicked || (card_hovered && ui.IsRightMouseClicked());
                                if (ctx_trigger.rightClicked) {
                                    m_selectedFigId = f.node_id;
                                    any_card_right_clicked = true;
                                }

                                if (auto cmenu = guikit::ContextMenuOnRightClick(ui, ctx_trigger, {.size = guikit::UiSize::Sm})) {
                                    if (cmenu.Item("Open Figure", {.icon = guikit::Icon::LineChart()})) {
                                        pending_open = f.node_id;
                                    }
                                    if (axes_count > 1u && cb.on_open_subplot) {
                                        if (auto sub = cmenu.SubMenu("Open Subplot")) {
                                            keel::Array<keel::usize> sp_order;
                                            collectVisualSubplotOrder(entry->fig_data.axes.as_ref(), sp_order);
                                            for (keel::usize si = 0u; si < sp_order.size(); ++si) {
                                                const WireAxesData& ax = entry->fig_data.axes[sp_order[si]];
                                                const keel::StringRef sp_lbl = ax.title.empty()
                                                    ? ui.Format("Subplot {}", si + 1u)
                                                    : ui.Format("Subplot {}: {}", si + 1u, ax.title);
                                                if (sub.Item(sp_lbl)) {
                                                    pending_subplot_fig = f.node_id;
                                                    pending_subplot_axes = ax.node_id;
                                                }
                                            }
                                        }
                                    }
                                    if (cmenu.Item("Open in Separate Window", {
                                        .icon = guikit::Icon::ExternalLink(),
                                        .disabled = !session.isConnected() || !cb.on_open_window
                                    })) {
                                        pending_window = f.node_id;
                                    }
                                    cmenu.Separator();
                                    if (cmenu.Item("Clear Figure (clf)", {.disabled = !session.isConnected()})) {
                                        pending_clear = f.node_id;
                                    }
                                    if (cmenu.Item("Close Figure", {
                                        .icon = guikit::Icon::Trash(),
                                        .variant = guikit::UiVariant::Danger,
                                        .disabled = !session.isConnected()
                                    })) {
                                        pending_close = f.node_id;
                                    }
                                }
                            }

                            ui.PopId();
                        }
                    }
                    ui.PopId();
                }
            }

            const guikit::Rect scroll_rect = scroll.GetBounds();
            if (scroll_rect.w > 20.0f && keel::abs(scroll_rect.w - m_lastContentWidth) > 1.0f) {
                m_lastContentWidth = scroll_rect.w;
            }

            // Panel-level right-click menu on empty space inside ScrollArea
            guikit::Response bg_trigger{};
            bg_trigger.rect = scroll_rect;
            bg_trigger.rightClicked = !any_card_right_clicked &&
                                      !ui.GetOpenPopupId().IsValid() &&
                                      scroll_rect.w > 1.0f &&
                                      scroll_rect.h > 1.0f &&
                                      scroll_rect.Contains(ui.GetMousePos()) &&
                                      ui.IsRightMouseClicked();
            if (auto bg_menu = guikit::ContextMenuOnRightClick(ui, bg_trigger, {.size = guikit::UiSize::Sm})) {
                if (auto cm_cols = bg_menu.SubMenu("Columns")) {
                    keel::u32 cur_cols = m_columns;
                    bool changed = false;
                    changed = cm_cols.Radio("1 Column", cur_cols, 1u, {.keepOpen = true}).changed || changed;
                    changed = cm_cols.Radio("2 Columns", cur_cols, 2u, {.keepOpen = true}).changed || changed;
                    changed = cm_cols.Radio("3 Columns", cur_cols, 3u, {.keepOpen = true}).changed || changed;
                    changed = cm_cols.Radio("4 Columns", cur_cols, 4u, {.keepOpen = true}).changed || changed;
                    if (changed) {
                        m_columns = cur_cols;
                    }
                }
                if (auto cm_asp = bg_menu.SubMenu("Aspect Ratio")) {
                    FigurePreviewAspect cur_asp = m_aspect;
                    bool changed = false;
                    changed = cm_asp.Radio("16:9", cur_asp, FigurePreviewAspect::Widescreen16x9, {.keepOpen = true}).changed || changed;
                    changed = cm_asp.Radio("4:3", cur_asp, FigurePreviewAspect::Standard4x3, {.keepOpen = true}).changed || changed;
                    changed = cm_asp.Radio("16:10", cur_asp, FigurePreviewAspect::Wide16x10, {.keepOpen = true}).changed || changed;
                    changed = cm_asp.Radio("1:1", cur_asp, FigurePreviewAspect::Square1x1, {.keepOpen = true}).changed || changed;
                    if (changed) {
                        m_aspect = cur_asp;
                    }
                }
                bg_menu.Separator();
                if (bg_menu.Item("New Figure", {
                    .icon = guikit::Icon::Plus(),
                    .disabled = !session.isConnected()
                })) {
                    keel::discard(session.eval("figure;", true));
                    keel::discard(session.requestFigureList());
                }
                if (bg_menu.Item("Refresh Figures", {
                    .icon = guikit::Icon::Refresh(),
                    .disabled = !session.isConnected()
                })) {
                    keel::discard(session.requestFigureList());
                    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
                        m_entries[i]->synced_scene_gen = 0u;
                    }
                }
                bg_menu.Separator();
                if (bg_menu.Item("Close All Figures", {
                    .icon = guikit::Icon::Trash(),
                    .variant = guikit::UiVariant::Danger,
                    .disabled = !session.isConnected() || all_figs.empty()
                })) {
                    keel::discard(session.eval("close all;", true));
                    keel::discard(session.requestFigureList());
                }
            }
        }

        if (!compact_layout) {
            if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
                if (!session.isConnected()) {
                    sb.Segment({
                        .text = "Disconnected",
                        .dotColor = ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Danger),
                        .priority = 10
                    });
                    sb.Separator();
                }
                const keel::usize total_figs = all_figs.size();
                const keel::StringRef fig_count_text = !m_filter.empty()
                    ? ui.Format(
                        "{} of {} {}",
                        visible_fig_indices.size(),
                        total_figs,
                        total_figs == 1u ? "figure" : "figures"
                    )
                    : ui.Format(
                        "{} {}",
                        total_figs,
                        total_figs == 1u ? "figure" : "figures"
                    );
                sb.Segment({
                    .text = fig_count_text,
                    .priority = 10
                });
                if (session.currentFigureId() > 0) {
                    for (keel::usize i = 0u; i < all_figs.size(); ++i) {
                        if (all_figs[i].node_id == session.currentFigureId()) {
                            sb.Separator();
                            sb.Segment({
                                .text = ui.Format("Active: Figure {}", all_figs[i].number),
                                .priority = 5
                            });
                            break;
                        }
                    }
                }
                if (!m_filter.empty()) {
                    sb.Separator();
                    sb.Segment({
                        .text = ui.Format("Filter: \"{}\"", m_filter),
                        .priority = 0
                    });
                }
                sb.Spacer();
                if (!window_metrics_text.empty()) {
                    sb.Segment({
                        .text = window_metrics_text,
                        .priority = -1
                    });
                }
            }
        }

        if (pending_subplot_fig > 0 && pending_subplot_axes >= 0 && cb.on_open_subplot) {
            cb.on_open_subplot(pending_subplot_fig, pending_subplot_axes);
        } else if (pending_open > 0 && cb.on_open_figure) {
            cb.on_open_figure(pending_open);
        }
        if (pending_window > 0 && cb.on_open_window) {
            cb.on_open_window(pending_window);
        }
        if (pending_clear > 0) {
            FigureInteractRequest ireq;
            ireq.kind = FigureInteractKind::ClearFigure;
            ireq.fig_node_id = pending_clear;
            for (keel::usize i = 0u; i < m_entries.size(); ++i) {
                if (m_entries[i]->fig_node_id == pending_clear) {
                    m_entries[i]->synced_scene_gen = 0u;
                    m_entries[i]->pixel_cache.invalidate();
                    break;
                }
            }
            EngineSession* sp = &session;
            keel::Arc<bool> alive = m_alive;
            keel::discard(session.figureInteract(ireq, [alive, sp](keel::u32, FigureInteractResponse) {
                if (*alive) {
                    keel::discard(sp->requestFigureList());
                }
            }));
        }
        if (pending_close > 0) {
            FigureInteractRequest ireq;
            ireq.kind = FigureInteractKind::CloseFigure;
            ireq.fig_node_id = pending_close;
            EngineSession* sp = &session;
            keel::Arc<bool> alive = m_alive;
            keel::discard(session.figureInteract(ireq, [alive, sp](keel::u32, FigureInteractResponse) {
                if (*alive) {
                    keel::discard(sp->requestFigureList());
                }
            }));
        }
    }
}

} // namespace numkit::ide
