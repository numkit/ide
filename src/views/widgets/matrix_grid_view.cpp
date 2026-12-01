#include <numkit/ide/views/widgets/matrix_grid_view.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/actions/menu_button.hpp>
#include <guikit/display/canvas_widget.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/style/tokens.hpp>
#include <keel/arena.h>
#include <keel/format.h>
#include <keel/math.h>

namespace numkit::ide {

namespace {

using MatrixGridState = MatrixGridView::State;

inline constexpr keel::f32 kRowHeight = 24.0f;
inline constexpr keel::f32 kColHeaderHeight = 26.0f;
inline constexpr keel::f32 kDefaultColWidth = 92.0f;
inline constexpr keel::f32 kMinColWidth = 44.0f;
inline constexpr keel::f32 kMaxColWidth = 480.0f;

[[nodiscard]] keel::f32 computeGutterWidth(keel::u64 total_rows) noexcept {
    keel::u64 digits = 1u;
    keel::u64 n = total_rows;
    while (n >= 10u) {
        n /= 10u;
        ++digits;
    }
    return keel::max(44.0f, 18.0f + keel::as<keel::f32>(digits) * 8.5f);
}

[[nodiscard]] keel::f32 getColWidth(const MatrixGridState& st, keel::u64 col) noexcept {
    if (const keel::f32* found = st.col_widths.get(col)) {
        return *found;
    }
    return kDefaultColWidth;
}

void resolve2DShape(
    const WorkspaceVarEntry& meta,
    keel::u64& out_rows,
    keel::u64& out_cols,
    keel::u64& out_pages
) noexcept {
    if (meta.dims.empty()) {
        out_rows = 0u;
        out_cols = 0u;
        out_pages = 1u;
        return;
    }
    if (meta.dims.size() == 1u) {
        out_rows = meta.dims[0u];
        out_cols = 1u;
        out_pages = 1u;
        return;
    }
    out_rows = meta.dims[0u];
    out_cols = meta.dims[1u];
    out_pages = 1u;
    for (keel::usize i = 2u; i < meta.dims.size(); ++i) {
        out_pages *= keel::max<keel::u64>(1u, meta.dims[i]);
    }
    out_pages = keel::max<keel::u64>(1u, out_pages);
}

[[nodiscard]] const VarTileResponse* lookupCellInCache(
    MatrixGridState& st,
    keel::u64 page,
    keel::u64 row,
    keel::u64 col,
    keel::u32& out_local_r,
    keel::u32& out_local_c
) noexcept {
    const keel::u64 tr0 = (row / kDefaultTileSize) * kDefaultTileSize;
    const keel::u64 tc0 = (col / kDefaultTileSize) * kDefaultTileSize;
    const VarTileResponse* tile = st.cache.findTile(page, tr0, tc0);
    if (!tile) {
        return nullptr;
    }
    out_local_r = keel::as<keel::u32>(row - tr0);
    out_local_c = keel::as<keel::u32>(col - tc0);
    return tile;
}

void computeColumnRangeX(
    const MatrixGridState& st,
    keel::u64 total_cols,
    keel::f32 avail_w,
    keel::u64& out_first_col,
    keel::u64& out_last_col,
    keel::f32& out_first_col_offset_px
) noexcept {
    if (total_cols == 0u || avail_w <= 1.0f) {
        out_first_col = 0u;
        out_last_col = 0u;
        out_first_col_offset_px = 0.0f;
        return;
    }
    const keel::u64 base_col = keel::min<keel::u64>(keel::as<keel::u64>(keel::max(0.0, st.scroll_col)), total_cols - 1u);
    const keel::f64 frac = keel::clamp(st.scroll_col - keel::as<keel::f64>(base_col), 0.0, 0.9999);
    const keel::f32 first_w = getColWidth(st, base_col);
    out_first_col = base_col;
    out_first_col_offset_px = -keel::as<keel::f32>(frac) * first_w;

    keel::f32 x = out_first_col_offset_px;
    keel::u64 c = base_col;
    while (c < total_cols && x < avail_w) {
        x += getColWidth(st, c);
        ++c;
    }
    out_last_col = (c > base_col) ? (c - 1u) : base_col;
}

[[nodiscard]] bool findColAtX(
    const MatrixGridState& st,
    keel::f32 local_x,
    keel::u64 first_col,
    keel::u64 total_cols,
    keel::f32 first_col_offset_px,
    keel::u64& out_col,
    keel::f32& out_col_left,
    keel::f32& out_col_right
) noexcept {
    keel::f32 x = first_col_offset_px;
    for (keel::u64 c = first_col; c < total_cols; ++c) {
        const keel::f32 w = getColWidth(st, c);
        if (local_x >= x && local_x < x + w) {
            out_col = c;
            out_col_left = x;
            out_col_right = x + w;
            return true;
        }
        x += w;
        if (x > 32768.0f) break;
    }
    return false;
}

[[nodiscard]] guikit::ScrollbarGeometry computeNormalizedScrollbar(
    guikit::Rect viewport,
    keel::f64 total_units,
    keel::f64 visible_units,
    keel::f64 scroll_units,
    bool is_horizontal,
    const guikit::ScrollbarMetrics& metrics,
    const guikit::ScrollbarStyleTokens& style,
    keel::f32 corner_reserve
) noexcept {
    if (total_units <= visible_units + 0.01) {
        return {};
    }
    const keel::f32 view_len = is_horizontal ? viewport.w : viewport.h;
    const keel::f32 max_scroll_units = keel::as<keel::f32>(keel::max(0.0, total_units - visible_units));
    const keel::f32 content_len = keel::max(view_len + 1.0f, keel::as<keel::f32>(view_len * (total_units / keel::max(1.0, visible_units))));
    const keel::f32 ratio = (max_scroll_units > 0.0f)
        ? keel::clamp(keel::as<keel::f32>(scroll_units) / max_scroll_units, 0.0f, 1.0f)
        : 0.0f;
    const keel::f32 scroll_px = ratio * keel::max(0.0f, content_len - view_len);
    return guikit::Scrollbar::ComputeAxis(
        viewport,
        content_len,
        scroll_px,
        is_horizontal,
        metrics,
        style,
        corner_reserve
    );
}

void updateAxisScrollbar(
    guikit::Context& ui,
    guikit::Id owner_id,
    guikit::Rect viewport,
    keel::f64 total_units,
    keel::f64 visible_units,
    keel::f64& io_scroll_units,
    guikit::ScrollbarState& io_state,
    bool is_horizontal,
    const guikit::ScrollbarMetrics& metrics,
    const guikit::ScrollbarStyleTokens& style,
    keel::f32 corner_reserve
) noexcept {
    const keel::f64 max_units = keel::max(0.0, total_units - visible_units);
    io_scroll_units = keel::clamp(io_scroll_units, 0.0, max_units);

    guikit::ScrollbarGeometry geom = computeNormalizedScrollbar(
        viewport, total_units, visible_units, io_scroll_units, is_horizontal, metrics, style, corner_reserve
    );
    if (!geom.visible) {
        io_state.dragging = false;
        io_state.hovered = false;
        io_state.hoveredPart = guikit::ScrollbarPart::None;
        io_state.pressedPart = guikit::ScrollbarPart::None;
        return;
    }

    const guikit::Vec2 mouse = ui.GetMousePos();
    const keel::f32 mouse_axis = is_horizontal ? mouse.x : mouse.y;
    const bool over_start = geom.hasButtons && geom.startButtonRect.Contains(mouse);
    const bool over_end = geom.hasButtons && geom.endButtonRect.Contains(mouse);
    const bool over_thumb = !over_start && !over_end && geom.hitThumbRect.Contains(mouse);
    const bool over_track = geom.hitTrackRect.Contains(mouse);
    io_state.hovered = over_start || over_end || over_thumb || over_track;

    if (over_start)      io_state.hoveredPart = guikit::ScrollbarPart::StartButton;
    else if (over_end)   io_state.hoveredPart = guikit::ScrollbarPart::EndButton;
    else if (over_thumb) io_state.hoveredPart = guikit::ScrollbarPart::Thumb;
    else if (over_track) io_state.hoveredPart = guikit::ScrollbarPart::Track;
    else                 io_state.hoveredPart = guikit::ScrollbarPart::None;

    const keel::f64 now = ui.GetCurrentTime();
    if (io_state.dragging) {
        if (ui.IsMouseDown()) {
            io_state.pressedPart = guikit::ScrollbarPart::Thumb;
            if (geom.travel > 0.5f) {
                const keel::f64 delta_px = keel::as<keel::f64>(mouse_axis - io_state.dragStartMouse);
                const keel::f64 frac_delta = delta_px / keel::as<keel::f64>(geom.travel);
                io_scroll_units = keel::clamp(
                    keel::as<keel::f64>(io_state.dragStartScroll) + frac_delta * max_units,
                    0.0,
                    max_units
                );
                ui.RequestRepaint(1);
            }
        } else {
            io_state.dragging = false;
            io_state.pressedPart = guikit::ScrollbarPart::None;
            if (ui.GetActiveId() == owner_id) ui.SetActiveId(guikit::Id::Null());
            ui.ConsumeMouseClick();
        }
        return;
    }

    if (ui.IsMouseClicked() && over_track) {
        if (over_start) {
            io_scroll_units = keel::max(0.0, io_scroll_units - 1.0);
            io_state.pressedPart = guikit::ScrollbarPart::StartButton;
            io_state.nextRepeatSec = now + 0.30;
        } else if (over_end) {
            io_scroll_units = keel::min(max_units, io_scroll_units + 1.0);
            io_state.pressedPart = guikit::ScrollbarPart::EndButton;
            io_state.nextRepeatSec = now + 0.30;
        } else if (over_thumb) {
            io_state.dragging = true;
            io_state.pressedPart = guikit::ScrollbarPart::Thumb;
            io_state.dragStartMouse = mouse_axis;
            io_state.dragStartScroll = keel::as<keel::f32>(io_scroll_units);
            if (owner_id.IsValid()) ui.SetActiveId(owner_id);
        } else {
            const keel::f32 thumb_start = is_horizontal ? geom.thumbRect.x : geom.thumbRect.y;
            const keel::f32 thumb_end = is_horizontal ? geom.thumbRect.Right() : geom.thumbRect.Bottom();
            const keel::f64 page_step = keel::max(1.0, visible_units * 0.85);
            if (mouse_axis < thumb_start) {
                io_scroll_units = keel::max(0.0, io_scroll_units - page_step);
            } else if (mouse_axis > thumb_end) {
                io_scroll_units = keel::min(max_units, io_scroll_units + page_step);
            }
        }
        ui.ConsumeMouseClick();
        ui.RequestRepaint(2);
    }
}

void requestVisibleTiles(
    EngineSession& session,
    MatrixGridState& st,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    keel::u64 page,
    keel::u64 first_row,
    keel::u64 last_row,
    keel::u64 first_col,
    keel::u64 last_col,
    keel::u64 total_rows,
    keel::u64 total_cols
) {
    if (total_rows == 0u || total_cols == 0u || !session.isConnected()) {
        return;
    }

    const keel::u64 tr_start = (first_row / kDefaultTileSize) * kDefaultTileSize;
    const keel::u64 tr_end = ((last_row + kDefaultTileSize) / kDefaultTileSize) * kDefaultTileSize;
    const keel::u64 tc_start = (first_col / kDefaultTileSize) * kDefaultTileSize;
    const keel::u64 tc_end = ((last_col + kDefaultTileSize) / kDefaultTileSize) * kDefaultTileSize;

    for (keel::u64 tr = tr_start; tr <= tr_end && tr < total_rows; tr += kDefaultTileSize) {
        for (keel::u64 tc = tc_start; tc <= tc_end && tc < total_cols; tc += kDefaultTileSize) {
            if (!st.cache.canIssueRequest()) {
                return;
            }
            if (st.cache.findTile(page, tr, tc) != nullptr || st.cache.isPending(page, tr, tc)) {
                continue;
            }

            VarTileRequest req;
            req.root_name = keel::String::from(root_name);
            req.path.reserve(path.size());
            for (keel::usize i = 0u; i < path.size(); ++i) {
                req.path.push_back(path[i].clone());
            }
            req.page = page;
            req.row0 = tr;
            req.col0 = tc;
            req.rows = kDefaultTileSize;
            req.cols = kDefaultTileSize;

            keel::Arc<bool> alive = st.alive;
            MatrixGridState* st_ptr = &st;
            const keel::u32 req_id = session.requestTile(
                req,
                [alive, st_ptr](keel::u32 rid, bool ok, VarTileResponse tile, keel::StringRef err) {
                    (void)err;
                    if (!*alive) return;
                    if (ok) {
                        st_ptr->cache.completeRequest(rid, keel::move(tile));
                    } else {
                        st_ptr->cache.clearPending(rid);
                    }
                }
            );
            if (req_id != 0u) {
                st.cache.markPending(req_id, page, tr, tc);
            }
        }
    }
}

void copySelectionTsv(
    guikit::Context& ui,
    MatrixGridState& st,
    keel::u64 page
) {
    if (!st.has_selection) return;
    const keel::u64 r0 = keel::min(st.sel_anchor_row, st.sel_active_row);
    const keel::u64 r1 = keel::max(st.sel_anchor_row, st.sel_active_row);
    const keel::u64 c0 = keel::min(st.sel_anchor_col, st.sel_active_col);
    const keel::u64 c1 = keel::max(st.sel_anchor_col, st.sel_active_col);

    // Cap clipboard copy to 200x200 cells to remain instantaneous.
    const keel::u64 max_r = keel::min(r1, r0 + 199u);
    const keel::u64 max_c = keel::min(c1, c0 + 199u);

    keel::Arena scratch(8192u);
    keel::String out;
    for (keel::u64 r = r0; r <= max_r; ++r) {
        if (r > r0) out.append("\n");
        for (keel::u64 c = c0; c <= max_c; ++c) {
            if (c > c0) out.append("\t");
            keel::u32 lr = 0u;
            keel::u32 lc = 0u;
            if (const VarTileResponse* tile = lookupCellInCache(st, page, r, c, lr, lc)) {
                scratch.reset();
                out.append(formatTileCell(*tile, lr, lc, NumericFormat::Long, scratch));
            }
        }
    }
    ui.SetClipboardText(out.as_ref());
}

void submitCellMutation(
    EngineSession& session,
    MatrixGridState& st,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    keel::u64 page,
    keel::u64 row,
    keel::u64 col,
    keel::StringRef expr
) {
    MutateVarRequest mreq;
    mreq.kind = MutateKind::SetCellExpr;
    mreq.root_name = keel::String::from(root_name);
    mreq.path.reserve(path.size());
    for (keel::usize i = 0u; i < path.size(); ++i) {
        mreq.path.push_back(path[i].clone());
    }
    mreq.page = page;
    mreq.row = row;
    mreq.col = col;
    mreq.new_name = keel::String::from(expr);

    keel::Arc<bool> alive = st.alive;
    MatrixGridState* st_ptr = &st;
    (void)session.mutateVar(mreq, [alive, st_ptr](keel::u32, MutateVarResponse mr) {
        if (!*alive) return;
        if (mr.ok) {
            st_ptr->mutation_error.clear();
            st_ptr->cache.invalidateAll();
            st_ptr->stats_fetched_page = MatrixGridState::kInvalidPage;
        } else {
            st_ptr->mutation_error = keel::move(mr.error_msg);
        }
    });
}

} // namespace

MatrixGridView::~MatrixGridView() noexcept {
    if (m_state.alive) {
        *m_state.alive = false;
    }
}

void MatrixGridView::resetForTarget() noexcept {
    m_state.cache.invalidateAll();
    m_state.scroll_row = 0.0;
    m_state.scroll_col = 0.0;
    m_state.current_page = 0u;
    m_state.stats_fetched_page = kInvalidPage;
    m_state.stats_pending_page = kInvalidPage;
    m_state.synced_generation = 0u;
    m_state.has_selection = false;
    m_state.dragging_selection = false;
    m_state.edit_seeded_valid = false;
    m_state.formula_buf.clear();
    m_state.mutation_error.clear();
    m_state.col_widths.clear();
    m_state.vscroll = {};
    m_state.hscroll = {};
}

void MatrixGridView::render(
    guikit::Context& ui,
    EngineSession& session,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    const WorkspaceVarEntry& meta,
    DrillCallback on_drill
) {
    State& st = m_state;
    keel::u64 total_rows = 0u;
    keel::u64 total_cols = 0u;
    keel::u64 total_pages = 1u;
    resolve2DShape(meta, total_rows, total_cols, total_pages);

    st.current_page = (total_pages > 0u) ? keel::min(st.current_page, total_pages - 1u) : 0u;
    const keel::u64 ws_gen = session.workspaceGeneration();
    if (st.synced_generation != ws_gen) {
        st.synced_generation = ws_gen;
        st.cache.invalidateAll();
        st.stats_fetched_page = MatrixGridState::kInvalidPage;
        st.edit_seeded_valid = false;
    }

    if (total_pages <= 1u && meta.stats.has_basic) {
        st.active_stats = meta.stats;
        st.stats_fetched_page = st.current_page;
    } else if (st.stats_fetched_page != st.current_page &&
               st.stats_pending_page != st.current_page &&
               session.isConnected()) {
        st.stats_pending_page = st.current_page;
        VarStatsRequest sreq;
        sreq.root_name = keel::String::from(root_name);
        sreq.path.reserve(path.size());
        for (keel::usize i = 0u; i < path.size(); ++i) {
            sreq.path.push_back(path[i].clone());
        }
        sreq.page = keel::as<keel::i64>(st.current_page);
        keel::Arc<bool> alive = st.alive;
        MatrixGridState* st_ptr = &st;
        const keel::u64 req_page = st.current_page;
        (void)session.requestStats(
            sreq,
            [alive, st_ptr, req_page](keel::u32, bool ok, VarStatsResponse sr, keel::StringRef) {
                if (!*alive) return;
                if (st_ptr->stats_pending_page == req_page) {
                    st_ptr->stats_pending_page = MatrixGridState::kInvalidPage;
                }
                if (ok) {
                    st_ptr->active_stats = sr.stats;
                    st_ptr->stats_fetched_page = req_page;
                }
            }
        );
    }

    const bool is_drillable = (meta.dtype == WireDType::Cell || meta.dtype == WireDType::Struct);

    if (auto col_root = guikit::Column(ui, {
        .gap = 6.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        // ── 1. Top Toolbar ──────────────────────────────────────────────────
        if (auto tb = guikit::Row(ui, {
            .gap = 6.0f,
            .padding = guikit::Padding::Symmetric(6.0f, 4.0f),
            .align = guikit::Alignment::Center
        })) {
            keel::Arena& arena = ui.GetArena();
            const keel::StringRef shape_s = formatDims(meta.dims, arena);
            guikit::Tag(ui, ui.Format("{} {}", shape_s, meta.class_name), {
                .size = guikit::UiSize::Sm,
                .variant = guikit::UiVariant::Info
            });

            if (total_pages > 1u) {
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::ChevronLeft(),
                    .square = true,
                    .tooltip = "Previous 2D slice",
                    .disabled = (st.current_page == 0u),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline
                })) {
                    --st.current_page;
                }
                guikit::Text(
                    ui,
                    ui.Format("Slice (:,:,{}) / {}", st.current_page + 1u, total_pages),
                    {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Secondary}
                );
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::ChevronRight(),
                    .square = true,
                    .tooltip = "Next 2D slice",
                    .disabled = (st.current_page + 1u >= total_pages),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline
                })) {
                    ++st.current_page;
                }
            }

            if (auto fmt_menu = guikit::MenuButton(ui, {
                .text = ui.Format("Fmt: {}", numericFormatLabel(st.num_fmt)),
                .trailingIcon = guikit::Icon::ChevronDown(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Outline
            })) {
                fmt_menu.Radio("Short (1.234)", st.num_fmt, NumericFormat::Short);
                fmt_menu.Radio("Long (15 digits)", st.num_fmt, NumericFormat::Long);
                fmt_menu.Radio("Compact (4 sig)", st.num_fmt, NumericFormat::Compact);
                fmt_menu.Radio("Scientific (1e+0)", st.num_fmt, NumericFormat::Scientific);
                fmt_menu.Radio("Hex", st.num_fmt, NumericFormat::Hex);
            }

            if (guikit::Button(ui, {
                .text = "Heatmap",
                .active = st.heatmap,
                .size = guikit::UiSize::Sm,
                .style = st.heatmap ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Outline,
                .variant = st.heatmap ? guikit::UiVariant::Primary : guikit::UiVariant::Default
            })) {
                st.heatmap = !st.heatmap;
            }

            if (st.heatmap) {
                if (auto cmap_menu = guikit::MenuButton(ui, {
                    .text = guikit::GetColormapName(st.colormap),
                    .trailingIcon = guikit::Icon::ChevronDown(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline
                })) {
                    const guikit::Colormap choices[] = {
                        guikit::Colormap::Viridis,
                        guikit::Colormap::Turbo,
                        guikit::Colormap::Plasma,
                        guikit::Colormap::Cividis,
                        guikit::Colormap::Inferno,
                        guikit::Colormap::Hot,
                        guikit::Colormap::Bone,
                        guikit::Colormap::Grayscale,
                    };
                    for (keel::usize i = 0u; i < sizeof(choices) / sizeof(choices[0]); ++i) {
                        cmap_menu.Radio(guikit::GetColormapName(choices[i]), st.colormap, choices[i]);
                    }
                }
            }

            guikit::Spacer(ui);

            if (st.has_selection && total_rows > 0u && total_cols > 0u) {
                if (guikit::Button(ui, {
                    .text = "Copy",
                    .icon = guikit::Icon::Copy(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    copySelectionTsv(ui, st, st.current_page);
                }
            }
        }

        // ── 2. Formula / Cell Edit Bar ──────────────────────────────────────
        if (total_rows > 0u && total_cols > 0u && !is_drillable) {
            if (st.has_selection && (!st.edit_seeded_valid ||
                                     st.edit_seeded_row != st.sel_active_row ||
                                     st.edit_seeded_col != st.sel_active_col ||
                                     st.edit_seeded_page != st.current_page)) {
                keel::u32 lr = 0u;
                keel::u32 lc = 0u;
                if (const VarTileResponse* tile = lookupCellInCache(
                        st, st.current_page, st.sel_active_row, st.sel_active_col, lr, lc)) {
                    st.formula_buf = formatTileCellForEdit(*tile, lr, lc);
                    st.edit_seeded_row = st.sel_active_row;
                    st.edit_seeded_col = st.sel_active_col;
                    st.edit_seeded_page = st.current_page;
                    st.edit_seeded_valid = true;
                }
            }

            if (auto fbar = guikit::Row(ui, {
                .gap = 6.0f,
                .padding = guikit::Padding::Symmetric(6.0f, 0.0f),
                .align = guikit::Alignment::Center
            })) {
                const keel::StringRef coord = st.has_selection
                    ? ui.Format("({}, {})", st.sel_active_row + 1u, st.sel_active_col + 1u)
                    : keel::StringRef("(none)");
                guikit::Tag(ui, coord, {.size = guikit::UiSize::Sm});

                guikit::Response f_res = guikit::InputField(ui, st.formula_buf, {
                    .placeholder = "Select a cell and enter MATLAB expression...",
                    .disabled = !st.has_selection,
                    .size = guikit::UiSize::Sm,
                    .width = guikit::SizeMode::Stretch
                });
                if (st.focus_formula_next) {
                    st.focus_formula_next = false;
                    f_res.Focus();
                }

                const bool apply_clicked = guikit::Button(ui, {
                    .text = "Apply",
                    .disabled = !st.has_selection || st.formula_buf.empty(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Soft,
                    .variant = guikit::UiVariant::Primary
                });
                if ((f_res.submitted || apply_clicked) && st.has_selection) {
                    submitCellMutation(
                        session,
                        st,
                        root_name,
                        path,
                        st.current_page,
                        st.sel_active_row,
                        st.sel_active_col,
                        st.formula_buf.as_ref()
                    );
                }

                if (!st.mutation_error.empty()) {
                    guikit::Tag(ui, st.mutation_error.as_ref(), {
                        .size = guikit::UiSize::Sm,
                        .variant = guikit::UiVariant::Danger
                    });
                }
            }
        }

        // ── 3. Main Virtualized 2D Canvas Grid ──────────────────────────────
        MatrixGridState* st_ptr = &st;
        const keel::u64 page_val = st.current_page;
        const keel::f32 gutter_w = computeGutterWidth(total_rows);

        const guikit::UiTheme& theme_pre = ui.GetTheme();
        const guikit::ScrollbarMetrics sb_metrics = theme_pre.GetScrollbar(guikit::UiSize::Sm);
        const guikit::ScrollbarStyleTokens sb_style = theme_pre.scrollbarStyle;
        const keel::f32 sb_reserve = sb_metrics.trackWidth + sb_metrics.margin * 2.0f + 2.0f;

        // Pre-compute visible range using previous frame bounds so missing tiles can be requested before paint.
        if (st.last_grid_bounds.w > gutter_w + 4.0f && st.last_grid_bounds.h > kColHeaderHeight + 4.0f) {
            const keel::f32 data_w = keel::max(1.0f, st.last_grid_bounds.w - gutter_w - sb_reserve);
            const keel::f32 data_h = keel::max(1.0f, st.last_grid_bounds.h - kColHeaderHeight - sb_reserve);
            const keel::f64 vis_rows = keel::as<keel::f64>(data_h / kRowHeight);
            const keel::u64 r0 = (total_rows > 0u) ? keel::min<keel::u64>(keel::as<keel::u64>(keel::max(0.0, st.scroll_row)), total_rows - 1u) : 0u;
            const keel::u64 r1 = (total_rows > 0u) ? keel::min<keel::u64>(total_rows - 1u, r0 + keel::as<keel::u64>(keel::ceil(vis_rows)) + 1u) : 0u;
            keel::u64 c0 = 0u;
            keel::u64 c1 = 0u;
            keel::f32 dummy_off = 0.0f;
            computeColumnRangeX(st, total_cols, data_w, c0, c1, dummy_off);
            requestVisibleTiles(session, st, root_name, path, page_val, r0, r1, c0, c1, total_rows, total_cols);
        }

        const guikit::Response grid_res = guikit::CanvasWidget(
            ui,
            {
                .intrinsicSize = {320.0f, 220.0f},
                .focusable = true,
                .clip = true,
                .contentHash = keel::as<keel::u64>(st.cache.generation() * 1315423911ULL) ^
                               keel::as<keel::u64>(st.current_page * 2654435761ULL),
                .alwaysDirty = true,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch
            },
            [st_ptr, page_val, total_rows, total_cols, gutter_w](
                guikit::ICanvas& canvas,
                guikit::Rect bounds,
                const guikit::Response& state,
                const guikit::UiTheme& theme
            ) {
                (void)state;
                const guikit::ThemePalette& pal = theme.palette;
                const keel::f32 corner_r = theme.GetMetrics(guikit::UiSize::Sm).cornerRadius;
                canvas.DrawRoundRect(bounds, corner_r, pal.inputBackground, pal.border, 1.0f);

                if (total_rows == 0u || total_cols == 0u) {
                    canvas.DrawTextBox(
                        "(empty matrix)",
                        bounds,
                        13.0f,
                        pal.textMuted,
                        0.5f,
                        0.5f,
                        guikit::FontStyle::Monospace
                    );
                    return;
                }

                const guikit::ScrollbarMetrics sm = theme.GetScrollbar(guikit::UiSize::Sm);
                const guikit::ScrollbarStyleTokens ss = theme.scrollbarStyle;
                const keel::f64 est_vis_rows = keel::max(1.0, keel::as<keel::f64>((bounds.h - kColHeaderHeight) / kRowHeight));
                const keel::f64 est_vis_cols = keel::max(1.0, keel::as<keel::f64>((bounds.w - gutter_w) / kDefaultColWidth));
                const bool need_v = total_rows > keel::as<keel::u64>(est_vis_rows);
                const bool need_h = total_cols > keel::as<keel::u64>(est_vis_cols);
                const keel::f32 sb_thick = sm.trackWidth + sm.margin * 2.0f + 2.0f;

                const guikit::Rect body_rect{
                    bounds.x + gutter_w,
                    bounds.y + kColHeaderHeight,
                    keel::max(1.0f, bounds.w - gutter_w - (need_v ? sb_thick : 0.0f)),
                    keel::max(1.0f, bounds.h - kColHeaderHeight - (need_h ? sb_thick : 0.0f))
                };

                const keel::f64 base_row_f = keel::floor(keel::clamp(
                    st_ptr->scroll_row, 0.0, keel::as<keel::f64>(total_rows - 1u)));
                const keel::u64 first_row = keel::as<keel::u64>(base_row_f);
                const keel::f32 row_sub_off = -keel::as<keel::f32>(st_ptr->scroll_row - base_row_f) * kRowHeight;
                const keel::u64 max_vis_rows = keel::as<keel::u64>(keel::ceil(body_rect.h / kRowHeight)) + 2u;
                const keel::u64 end_row = keel::min(total_rows, first_row + max_vis_rows);

                keel::u64 first_col = 0u;
                keel::u64 last_col = 0u;
                keel::f32 col_sub_off = 0.0f;
                computeColumnRangeX(*st_ptr, total_cols, body_rect.w, first_col, last_col, col_sub_off);

                const keel::u64 sel_r0 = st_ptr->has_selection ? keel::min(st_ptr->sel_anchor_row, st_ptr->sel_active_row) : 0u;
                const keel::u64 sel_r1 = st_ptr->has_selection ? keel::max(st_ptr->sel_anchor_row, st_ptr->sel_active_row) : 0u;
                const keel::u64 sel_c0 = st_ptr->has_selection ? keel::min(st_ptr->sel_anchor_col, st_ptr->sel_active_col) : 0u;
                const keel::u64 sel_c1 = st_ptr->has_selection ? keel::max(st_ptr->sel_anchor_col, st_ptr->sel_active_col) : 0u;

                const bool heat_ready = st_ptr->heatmap && st_ptr->active_stats.has_basic;
                const keel::f64 stat_min = st_ptr->active_stats.min_val;
                const keel::f64 stat_span = st_ptr->active_stats.max_val - stat_min;

                keel::Arena draw_arena(16384u);
                const guikit::Color grid_line = pal.borderSubtle;
                const guikit::Color stripe_bg = pal.surface.WithAlpha(110u);
                const guikit::Color header_bg = pal.surfaceElevated;
                const guikit::Color sel_fill = pal.accent.WithAlpha(52u);

                // ── Cells & Row Stripes ─────────────────────────────────────
                canvas.PushClip(body_rect);
                keel::f32 y = body_rect.y + row_sub_off;
                for (keel::u64 r = first_row; r < end_row; ++r) {
                    const guikit::Rect row_band{body_rect.x, y, body_rect.w, kRowHeight};
                    if (!heat_ready && (r % 2u == 1u)) {
                        canvas.DrawRect(row_band, stripe_bg);
                    }

                    keel::f32 x = body_rect.x + col_sub_off;
                    for (keel::u64 c = first_col; c <= last_col && c < total_cols; ++c) {
                        const keel::f32 cw = getColWidth(*st_ptr, c);
                        const guikit::Rect cell_rect{x, y, cw, kRowHeight};

                        keel::u32 lr = 0u;
                        keel::u32 lc = 0u;
                        const VarTileResponse* tile = lookupCellInCache(*st_ptr, page_val, r, c, lr, lc);

                        guikit::Color text_col = pal.textPrimary;
                        if (tile) {
                            keel::f64 scalar = 0.0;
                            bool is_nan = false;
                            bool is_inf = false;
                            const bool has_num = extractTileNumericScalar(*tile, lr, lc, scalar, is_nan, is_inf);
                            if (heat_ready && has_num) {
                                if (is_nan) {
                                    const guikit::Color warn_bg = theme.GetVariant(guikit::UiVariant::Warning).bg;
                                    canvas.DrawRect(cell_rect, warn_bg.WithAlpha(160u));
                                } else {
                                    keel::f64 norm = (stat_span > 1e-18) ? ((scalar - stat_min) / stat_span) : 0.5;
                                    norm = keel::clamp(norm, 0.0, 1.0);
                                    const guikit::Color hcol = guikit::SampleColormap(st_ptr->colormap, keel::as<keel::f32>(norm));
                                    canvas.DrawRect(cell_rect, hcol);
                                    text_col = guikit::Color::BestTextColor(
                                        hcol,
                                        guikit::Color::Hex(0x0F172AFF),
                                        guikit::Color::Hex(0xFFFFFFFF)
                                    );
                                }
                            } else if (is_nan) {
                                canvas.DrawRect(cell_rect, theme.GetVariant(guikit::UiVariant::Warning).bg.WithAlpha(70u));
                            } else if (is_inf) {
                                canvas.DrawRect(cell_rect, theme.GetVariant(guikit::UiVariant::Info).bg.WithAlpha(70u));
                            }
                        }

                        const bool in_sel = st_ptr->has_selection && r >= sel_r0 && r <= sel_r1 && c >= sel_c0 && c <= sel_c1;
                        if (in_sel) {
                            canvas.DrawRect(cell_rect, sel_fill);
                        }
                        if (st_ptr->has_selection && r == st_ptr->sel_active_row && c == st_ptr->sel_active_col) {
                            canvas.DrawRoundRect(
                                {cell_rect.x + 0.5f, cell_rect.y + 0.5f, cell_rect.w - 1.0f, cell_rect.h - 1.0f},
                                2.0f,
                                guikit::Color::Transparent(),
                                pal.accent,
                                1.5f
                            );
                        }

                        if (tile) {
                            draw_arena.reset();
                            const keel::StringRef cell_txt = formatTileCell(*tile, lr, lc, st_ptr->num_fmt, draw_arena);
                            if (!cell_txt.empty()) {
                                const guikit::Rect text_box{
                                    cell_rect.x + 6.0f,
                                    cell_rect.y,
                                    keel::max(2.0f, cell_rect.w - 12.0f),
                                    cell_rect.h
                                };
                                const keel::f32 ax = (tile->dtype == WireDType::String || tile->dtype == WireDType::Char ||
                                                      tile->dtype == WireDType::Cell || tile->dtype == WireDType::Struct)
                                    ? 0.0f
                                    : 1.0f;
                                canvas.DrawTextBox(
                                    cell_txt,
                                    text_box,
                                    12.0f,
                                    text_col,
                                    ax,
                                    0.5f,
                                    guikit::FontStyle::Monospace
                                );
                            }
                        } else {
                            canvas.DrawRect(
                                {cell_rect.x + 8.0f, cell_rect.y + 8.0f, keel::max(4.0f, cell_rect.w - 16.0f), 8.0f},
                                pal.borderSubtle.WithAlpha(80u)
                            );
                        }

                        canvas.DrawLine({cell_rect.Right(), cell_rect.y}, {cell_rect.Right(), cell_rect.Bottom()}, grid_line, 1.0f);
                        x += cw;
                    }

                    canvas.DrawLine({body_rect.x, y + kRowHeight}, {body_rect.Right(), y + kRowHeight}, grid_line, 1.0f);
                    y += kRowHeight;
                }
                canvas.PopClip();

                // ── Sticky Column Headers ───────────────────────────────────
                const guikit::Rect col_hdr_rect{body_rect.x, bounds.y, body_rect.w, kColHeaderHeight};
                canvas.DrawRect(col_hdr_rect, header_bg);
                canvas.PushClip(col_hdr_rect);
                {
                    keel::f32 x = body_rect.x + col_sub_off;
                    for (keel::u64 c = first_col; c <= last_col && c < total_cols; ++c) {
                        const keel::f32 cw = getColWidth(*st_ptr, c);
                        const guikit::Rect hdr_cell{x, bounds.y, cw, kColHeaderHeight};
                        const bool col_sel = st_ptr->has_selection && c >= sel_c0 && c <= sel_c1;
                        if (col_sel) {
                            canvas.DrawRect(hdr_cell, pal.accent.WithAlpha(36u));
                        }
                        draw_arena.reset();
                        const keel::StringRef label = keel::format_arena(draw_arena, "{}", c + 1u);
                        canvas.DrawTextBox(
                            label,
                            hdr_cell,
                            11.5f,
                            col_sel ? pal.accent : pal.textSecondary,
                            0.5f,
                            0.5f,
                            guikit::FontStyle::Bold
                        );
                        canvas.DrawLine({hdr_cell.Right(), bounds.y}, {hdr_cell.Right(), col_hdr_rect.Bottom()}, pal.border, 1.0f);
                        x += cw;
                    }
                }
                canvas.PopClip();
                canvas.DrawLine({bounds.x, col_hdr_rect.Bottom()}, {body_rect.Right(), col_hdr_rect.Bottom()}, pal.border, 1.0f);

                // ── Sticky Row Headers ──────────────────────────────────────
                const guikit::Rect row_hdr_rect{bounds.x, body_rect.y, gutter_w, body_rect.h};
                canvas.DrawRect(row_hdr_rect, header_bg);
                canvas.PushClip(row_hdr_rect);
                {
                    keel::f32 ry = body_rect.y + row_sub_off;
                    for (keel::u64 r = first_row; r < end_row; ++r) {
                        const guikit::Rect hdr_cell{bounds.x, ry, gutter_w, kRowHeight};
                        const bool row_sel = st_ptr->has_selection && r >= sel_r0 && r <= sel_r1;
                        if (row_sel) {
                            canvas.DrawRect(hdr_cell, pal.accent.WithAlpha(36u));
                        }
                        draw_arena.reset();
                        const keel::StringRef label = keel::format_arena(draw_arena, "{}", r + 1u);
                        canvas.DrawTextBox(
                            label,
                            {hdr_cell.x, hdr_cell.y, hdr_cell.w - 6.0f, hdr_cell.h},
                            11.5f,
                            row_sel ? pal.accent : pal.textSecondary,
                            1.0f,
                            0.5f,
                            guikit::FontStyle::Monospace
                        );
                        canvas.DrawLine({bounds.x, ry + kRowHeight}, {row_hdr_rect.Right(), ry + kRowHeight}, grid_line, 1.0f);
                        ry += kRowHeight;
                    }
                }
                canvas.PopClip();
                canvas.DrawLine({row_hdr_rect.Right(), bounds.y}, {row_hdr_rect.Right(), body_rect.Bottom()}, pal.border, 1.0f);

                // ── Top-Left Select-All Corner ──────────────────────────────
                canvas.DrawRect({bounds.x, bounds.y, gutter_w, kColHeaderHeight}, header_bg);
                canvas.DrawLine({bounds.x, bounds.y + kColHeaderHeight}, {bounds.x + gutter_w, bounds.y + kColHeaderHeight}, pal.border, 1.0f);
                canvas.DrawLine({bounds.x + gutter_w, bounds.y}, {bounds.x + gutter_w, bounds.y + kColHeaderHeight}, pal.border, 1.0f);

                // ── Scrollbars ──────────────────────────────────────────────
                if (need_v) {
                    const guikit::Rect v_vp{bounds.x, body_rect.y, bounds.w, body_rect.h};
                    const guikit::ScrollbarGeometry vg = computeNormalizedScrollbar(
                        v_vp,
                        keel::as<keel::f64>(total_rows),
                        keel::as<keel::f64>(body_rect.h / kRowHeight),
                        st_ptr->scroll_row,
                        false,
                        sm,
                        ss,
                        need_h ? sb_thick : 0.0f
                    );
                    guikit::Scrollbar::DrawAxis(
                        canvas, vg, false, st_ptr->vscroll.hovered, st_ptr->vscroll.dragging,
                        st_ptr->vscroll.hoveredPart, st_ptr->vscroll.pressedPart, sm, theme, pal.accent
                    );
                }
                if (need_h) {
                    const guikit::Rect h_vp{body_rect.x, bounds.y, body_rect.w, bounds.h};
                    const guikit::ScrollbarGeometry hg = computeNormalizedScrollbar(
                        h_vp,
                        keel::as<keel::f64>(total_cols),
                        est_vis_cols,
                        st_ptr->scroll_col,
                        true,
                        sm,
                        ss,
                        need_v ? sb_thick : 0.0f
                    );
                    guikit::Scrollbar::DrawAxis(
                        canvas, hg, true, st_ptr->hscroll.hovered, st_ptr->hscroll.dragging,
                        st_ptr->hscroll.hoveredPart, st_ptr->hscroll.pressedPart, sm, theme, pal.accent
                    );
                }
            }
        );

        // ── 4. Grid Pointer, Scrollbar, Wheel & Keyboard Interaction ─────────
        const guikit::Rect b = grid_res.rect;
        st.last_grid_bounds = b;
        if (b.w > gutter_w + 4.0f && b.h > kColHeaderHeight + 4.0f && total_rows > 0u && total_cols > 0u) {
            const keel::f64 est_vis_rows = keel::max(1.0, keel::as<keel::f64>((b.h - kColHeaderHeight) / kRowHeight));
            const keel::f64 est_vis_cols = keel::max(1.0, keel::as<keel::f64>((b.w - gutter_w) / kDefaultColWidth));
            const bool need_v = total_rows > keel::as<keel::u64>(est_vis_rows);
            const bool need_h = total_cols > keel::as<keel::u64>(est_vis_cols);
            const guikit::Rect body_rect{
                b.x + gutter_w,
                b.y + kColHeaderHeight,
                keel::max(1.0f, b.w - gutter_w - (need_v ? sb_reserve : 0.0f)),
                keel::max(1.0f, b.h - kColHeaderHeight - (need_h ? sb_reserve : 0.0f))
            };
            const keel::f64 vis_rows_exact = keel::max(1.0, keel::as<keel::f64>(body_rect.h / kRowHeight));

            if (need_v) {
                updateAxisScrollbar(
                    ui, grid_res.id, {b.x, body_rect.y, b.w, body_rect.h},
                    keel::as<keel::f64>(total_rows), vis_rows_exact,
                    st.scroll_row, st.vscroll, false, sb_metrics, sb_style, need_h ? sb_reserve : 0.0f
                );
            } else {
                st.scroll_row = 0.0;
            }
            if (need_h) {
                updateAxisScrollbar(
                    ui, grid_res.id, {body_rect.x, b.y, body_rect.w, b.h},
                    keel::as<keel::f64>(total_cols), est_vis_cols,
                    st.scroll_col, st.hscroll, true, sb_metrics, sb_style, need_v ? sb_reserve : 0.0f
                );
            } else {
                st.scroll_col = 0.0;
            }

            const guikit::Vec2 mouse = ui.GetMousePos();
            const bool mouse_in_widget = b.Contains(mouse) && !ui.IsMouseOccluded(grid_res.id, mouse);

            // Mouse wheel 2D scroll
            if (mouse_in_widget) {
                const guikit::Vec2 wheel = ui.GetMouseWheel();
                if (wheel.y != 0.0f || wheel.x != 0.0f) {
                    const guikit::KeyModifiers mods = ui.GetKeyModifiers();
                    if (mods.shift || wheel.x != 0.0f) {
                        const keel::f64 dx = keel::as<keel::f64>(wheel.x != 0.0f ? wheel.x : wheel.y);
                        const keel::f64 max_c = keel::max(0.0, keel::as<keel::f64>(total_cols) - est_vis_cols);
                        st.scroll_col = keel::clamp(st.scroll_col - dx * 2.0, 0.0, max_c);
                    }
                    if (!mods.shift && wheel.y != 0.0f) {
                        const keel::f64 max_r = keel::max(0.0, keel::as<keel::f64>(total_rows) - vis_rows_exact);
                        st.scroll_row = keel::clamp(st.scroll_row - keel::as<keel::f64>(wheel.y) * 3.0, 0.0, max_r);
                    }
                    ui.ConsumeMouseWheel();
                    ui.RequestRepaint(2);
                }
            }

            // Compute current column geometry for hit-testing
            keel::u64 first_col = 0u;
            keel::u64 last_col = 0u;
            keel::f32 col_sub_off = 0.0f;
            computeColumnRangeX(st, total_cols, body_rect.w, first_col, last_col, col_sub_off);
            (void)last_col;

            const keel::u64 first_row = keel::min<keel::u64>(keel::as<keel::u64>(keel::max(0.0, keel::floor(st.scroll_row))), total_rows - 1u);
            const keel::f32 row_sub_off = -keel::as<keel::f32>(st.scroll_row - keel::floor(st.scroll_row)) * kRowHeight;

            // Column resize drag continuation
            if (st.resizing_col) {
                if (ui.IsMouseDown()) {
                    const keel::f32 new_w = keel::clamp(
                        st.resize_start_width + (mouse.x - st.resize_start_mouse_x),
                        kMinColWidth,
                        kMaxColWidth
                    );
                    st.col_widths.put(st.resize_col_idx, new_w);
                    ui.SetCursor(guikit::CursorType::ResizeEW);
                    ui.RequestRepaint(1);
                } else {
                    st.resizing_col = false;
                }
            }

            // Cell & header pointer interaction
            const guikit::Rect col_hdr_rect{body_rect.x, b.y, body_rect.w, kColHeaderHeight};
            const guikit::Rect row_hdr_rect{b.x, body_rect.y, gutter_w, body_rect.h};
            const guikit::Rect corner_rect{b.x, b.y, gutter_w, kColHeaderHeight};

            if (!st.vscroll.dragging && !st.hscroll.dragging && !st.resizing_col && mouse_in_widget) {
                // Check column resize hover zone in header
                if (col_hdr_rect.Contains(mouse)) {
                    keel::u64 hit_c = 0u;
                    keel::f32 cl = 0.0f;
                    keel::f32 cr = 0.0f;
                    if (findColAtX(st, mouse.x - body_rect.x, first_col, total_cols, col_sub_off, hit_c, cl, cr)) {
                        const keel::f32 abs_right = body_rect.x + cr;
                        if (keel::abs(mouse.x - abs_right) <= 4.0f) {
                            ui.SetCursor(guikit::CursorType::ResizeEW);
                            if (ui.IsMouseClicked()) {
                                st.resizing_col = true;
                                st.resize_col_idx = hit_c;
                                st.resize_start_mouse_x = mouse.x;
                                st.resize_start_width = getColWidth(st, hit_c);
                                ui.ConsumeMouseClick();
                            }
                        } else if (ui.IsMouseClicked()) {
                            st.has_selection = true;
                            st.sel_anchor_row = 0u;
                            st.sel_anchor_col = hit_c;
                            st.sel_active_row = total_rows - 1u;
                            st.sel_active_col = hit_c;
                            ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                        }
                    }
                } else if (row_hdr_rect.Contains(mouse) && ui.IsMouseClicked()) {
                    const keel::f32 rel_y = mouse.y - (body_rect.y + row_sub_off);
                    if (rel_y >= 0.0f) {
                        const keel::u64 hit_r = keel::min<keel::u64>(total_rows - 1u, first_row + keel::as<keel::u64>(rel_y / kRowHeight));
                        st.has_selection = true;
                        st.sel_anchor_row = hit_r;
                        st.sel_anchor_col = 0u;
                        st.sel_active_row = hit_r;
                        st.sel_active_col = total_cols - 1u;
                        ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                    }
                } else if (corner_rect.Contains(mouse) && ui.IsMouseClicked()) {
                    st.has_selection = true;
                    st.sel_anchor_row = 0u;
                    st.sel_anchor_col = 0u;
                    st.sel_active_row = total_rows - 1u;
                    st.sel_active_col = total_cols - 1u;
                    ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                } else if (body_rect.Contains(mouse)) {
                    const keel::f32 rel_y = mouse.y - (body_rect.y + row_sub_off);
                    keel::u64 hit_c = 0u;
                    keel::f32 cl = 0.0f;
                    keel::f32 cr = 0.0f;
                    const bool got_col = findColAtX(st, mouse.x - body_rect.x, first_col, total_cols, col_sub_off, hit_c, cl, cr);
                    if (rel_y >= 0.0f && got_col) {
                        const keel::u64 hit_r = keel::min<keel::u64>(total_rows - 1u, first_row + keel::as<keel::u64>(rel_y / kRowHeight));
                        if (ui.IsMouseClicked()) {
                            const bool shift = ui.GetKeyModifiers().shift;
                            if (!shift || !st.has_selection) {
                                st.sel_anchor_row = hit_r;
                                st.sel_anchor_col = hit_c;
                            }
                            st.sel_active_row = hit_r;
                            st.sel_active_col = hit_c;
                            st.has_selection = true;
                            st.dragging_selection = true;
                            st.mutation_error.clear();
                            ui.RequestFocus(grid_res.id, guikit::FocusReason::Pointer);
                        } else if (ui.IsMouseDoubleClicked()) {
                            st.has_selection = true;
                            st.sel_anchor_row = hit_r;
                            st.sel_anchor_col = hit_c;
                            st.sel_active_row = hit_r;
                            st.sel_active_col = hit_c;
                            if (is_drillable && on_drill) {
                                on_drill(hit_c * total_rows + hit_r);
                            } else {
                                st.focus_formula_next = true;
                            }
                        } else if (ui.IsRightMouseClicked()) {
                            const keel::u64 r0 = keel::min(st.sel_anchor_row, st.sel_active_row);
                            const keel::u64 r1 = keel::max(st.sel_anchor_row, st.sel_active_row);
                            const keel::u64 c0 = keel::min(st.sel_anchor_col, st.sel_active_col);
                            const keel::u64 c1 = keel::max(st.sel_anchor_col, st.sel_active_col);
                            const bool inside = st.has_selection && hit_r >= r0 && hit_r <= r1 && hit_c >= c0 && hit_c <= c1;
                            if (!inside) {
                                st.has_selection = true;
                                st.sel_anchor_row = hit_r;
                                st.sel_anchor_col = hit_c;
                                st.sel_active_row = hit_r;
                                st.sel_active_col = hit_c;
                            }
                        }
                    }
                }
            }

            if (st.dragging_selection) {
                if (ui.IsMouseDown()) {
                    const keel::f32 rel_y = keel::max(0.0f, mouse.y - (body_rect.y + row_sub_off));
                    const keel::u64 hit_r = keel::min<keel::u64>(total_rows - 1u, first_row + keel::as<keel::u64>(rel_y / kRowHeight));
                    keel::u64 hit_c = st.sel_active_col;
                    keel::f32 cl = 0.0f;
                    keel::f32 cr = 0.0f;
                    if (findColAtX(st, keel::clamp(mouse.x - body_rect.x, 0.0f, body_rect.w - 1.0f),
                                   first_col, total_cols, col_sub_off, hit_c, cl, cr)) {
                        st.sel_active_row = hit_r;
                        st.sel_active_col = hit_c;
                    }
                } else {
                    st.dragging_selection = false;
                }
            }

            // Keyboard navigation when focused
            if (grid_res.focused) {
                const bool shift = ui.GetKeyModifiers().shift;
                auto moveActive = [&](keel::u64 nr, keel::u64 nc) {
                    st.has_selection = true;
                    st.sel_active_row = nr;
                    st.sel_active_col = nc;
                    if (!shift) {
                        st.sel_anchor_row = nr;
                        st.sel_anchor_col = nc;
                    }
                    if (keel::as<keel::f64>(nr) < st.scroll_row) {
                        st.scroll_row = keel::as<keel::f64>(nr);
                    } else if (keel::as<keel::f64>(nr + 1u) > st.scroll_row + vis_rows_exact) {
                        st.scroll_row = keel::max(0.0, keel::as<keel::f64>(nr + 1u) - vis_rows_exact);
                    }
                    if (keel::as<keel::f64>(nc) < st.scroll_col) {
                        st.scroll_col = keel::as<keel::f64>(nc);
                    } else if (keel::as<keel::f64>(nc + 1u) > st.scroll_col + est_vis_cols) {
                        st.scroll_col = keel::max(0.0, keel::as<keel::f64>(nc + 1u) - est_vis_cols);
                    }
                    ui.RequestRepaint(2);
                };

                const keel::u64 cur_r = st.has_selection ? st.sel_active_row : 0u;
                const keel::u64 cur_c = st.has_selection ? st.sel_active_col : 0u;

                if (ui.ConsumeKey(guikit::Key::Up)) {
                    moveActive((cur_r > 0u) ? (cur_r - 1u) : 0u, cur_c);
                } else if (ui.ConsumeKey(guikit::Key::Down)) {
                    moveActive(keel::min(total_rows - 1u, cur_r + 1u), cur_c);
                } else if (ui.ConsumeKey(guikit::Key::Left)) {
                    moveActive(cur_r, (cur_c > 0u) ? (cur_c - 1u) : 0u);
                } else if (ui.ConsumeKey(guikit::Key::Right)) {
                    moveActive(cur_r, keel::min(total_cols - 1u, cur_c + 1u));
                } else if (ui.ConsumeKey(guikit::Key::PageUp)) {
                    const keel::u64 step = keel::max<keel::u64>(1u, keel::as<keel::u64>(vis_rows_exact));
                    moveActive((cur_r > step) ? (cur_r - step) : 0u, cur_c);
                } else if (ui.ConsumeKey(guikit::Key::PageDown)) {
                    const keel::u64 step = keel::max<keel::u64>(1u, keel::as<keel::u64>(vis_rows_exact));
                    moveActive(keel::min(total_rows - 1u, cur_r + step), cur_c);
                } else if (ui.ConsumeKey(guikit::Key::Home)) {
                    moveActive(0u, 0u);
                } else if (ui.ConsumeKey(guikit::Key::End)) {
                    moveActive(total_rows - 1u, total_cols - 1u);
                } else if (ui.ConsumeKey(guikit::Key::F2) || ui.ConsumeKey(guikit::Key::Enter)) {
                    if (is_drillable && on_drill && st.has_selection) {
                        on_drill(cur_c * total_rows + cur_r);
                    } else if (st.has_selection) {
                        st.focus_formula_next = true;
                    }
                } else if (ui.ConsumeShortcut(guikit::Key::C, true)) {
                    copySelectionTsv(ui, st, page_val);
                }
            }
        }

        // Right-click context menu on grid
        if (auto menu = guikit::ContextMenuOnRightClick(ui, grid_res)) {
            if (is_drillable && on_drill && st.has_selection) {
                if (menu.Item("Drill Into Element", {.icon = guikit::Icon::ArrowRight()})) {
                    on_drill(st.sel_active_col * total_rows + st.sel_active_row);
                }
            } else {
                if (menu.Item("Edit Cell Expression", {.shortcut = "Enter", .icon = guikit::Icon::Edit(), .disabled = !st.has_selection})) {
                    st.focus_formula_next = true;
                }
            }
            if (menu.Item("Copy Selection (TSV)", {.shortcut = "Ctrl+C", .icon = guikit::Icon::Copy(), .disabled = !st.has_selection})) {
                copySelectionTsv(ui, st, page_val);
            }
            menu.Separator();
            if (menu.Item("Reset Column Widths")) {
                st.col_widths.clear();
            }
        }

        // ── 5. Bottom STAT_BAR ──────────────────────────────────────────────
        if (auto sbar = guikit::Row(ui, {
            .gap = 12.0f,
            .padding = guikit::Padding::Symmetric(6.0f, 3.0f),
            .align = guikit::Alignment::Center
        })) {
            keel::Arena& arena = ui.GetArena();
            const VarStatsData& sd = st.active_stats;
            if (sd.has_basic) {
                guikit::Text(ui, ui.Format("min: {}", formatStat(sd.min_val, true, arena)),
                             {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Secondary});
                guikit::Text(ui, ui.Format("max: {}", formatStat(sd.max_val, true, arena)),
                             {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Secondary});
                guikit::Text(ui, ui.Format("mean: {}", formatStat(sd.mean_val, true, arena)),
                             {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Secondary});
                guikit::Text(ui, ui.Format("med: {}", formatStat(sd.median_val, sd.has_order, arena)),
                             {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Secondary});
                guikit::Text(ui, ui.Format("std: {}", formatStat(sd.std_val, true, arena)),
                             {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Secondary});
                guikit::Text(ui, ui.Format("n: {}", sd.finite_count),
                             {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Muted});
            } else {
                guikit::Text(ui, ui.Format("{} elements", meta.numel),
                             {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Muted});
            }

            guikit::Spacer(ui);

            if (st.has_selection && total_rows > 0u && total_cols > 0u) {
                const keel::u64 r0 = keel::min(st.sel_anchor_row, st.sel_active_row);
                const keel::u64 r1 = keel::max(st.sel_anchor_row, st.sel_active_row);
                const keel::u64 c0 = keel::min(st.sel_anchor_col, st.sel_active_col);
                const keel::u64 c1 = keel::max(st.sel_anchor_col, st.sel_active_col);
                const keel::u64 sr = r1 - r0 + 1u;
                const keel::u64 sc = c1 - c0 + 1u;
                if (sr > 1u || sc > 1u) {
                    keel::f64 sum = 0.0;
                    keel::u64 cnt = 0u;
                    const keel::u64 cap_r1 = keel::min(r1, r0 + 63u);
                    const keel::u64 cap_c1 = keel::min(c1, c0 + 63u);
                    for (keel::u64 c = c0; c <= cap_c1; ++c) {
                        for (keel::u64 r = r0; r <= cap_r1; ++r) {
                            keel::u32 lr = 0u;
                            keel::u32 lc = 0u;
                            if (const VarTileResponse* tile = lookupCellInCache(st, page_val, r, c, lr, lc)) {
                                keel::f64 v = 0.0;
                                bool isn = false;
                                bool isi = false;
                                if (extractTileNumericScalar(*tile, lr, lc, v, isn, isi) && !isn && !isi) {
                                    sum += v;
                                    ++cnt;
                                }
                            }
                        }
                    }
                    if (cnt > 0u && sr * sc <= 4096u) {
                        guikit::Text(
                            ui,
                            ui.Format("Sel {}x{} | sum: {:.6g} | avg: {:.6g}",
                                      sr, sc, sum, sum / keel::as<keel::f64>(cnt)),
                            {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Primary}
                        );
                    } else {
                        guikit::Text(ui, ui.Format("Sel {}x{}", sr, sc),
                                     {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Primary});
                    }
                }
            }
        }
    }
}

} // namespace numkit::ide
