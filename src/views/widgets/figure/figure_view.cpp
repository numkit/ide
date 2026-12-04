#include <numkit/ide/views/widgets/figure/figure_view.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/display/canvas_widget.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/text.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/header_bar.hpp>
#include <keel/format.h>
#include <keel/math.h>
#include <numkit/ide/views/widgets/figure/axes_layout.hpp>
#include <numkit/ide/views/widgets/figure/cartesian_2d_renderer.hpp>
#include <numkit/ide/views/widgets/figure/figure_toolbar.hpp>
#include <numkit/ide/views/widgets/figure/marker_painter.hpp>
#include <numkit/ide/views/widgets/figure/matrix_contour_renderer.hpp>
#include <numkit/ide/views/widgets/figure/polar_renderer.hpp>
#include <numkit/ide/views/widgets/figure/statistical_renderer.hpp>
#include <numkit/ide/views/widgets/figure/surface_3d_renderer.hpp>
#include <numkit/ide/views/widgets/figure/tick_engine.hpp>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::u64 mixU64(keel::u64 h, keel::u64 v) noexcept {
    v ^= v >> 33u;
    v *= 0xFF51AFD7ED558CCDULL;
    v ^= v >> 33u;
    return h ^ (v + 0x9E3779B97F4A7C15ULL + (h << 6u) + (h >> 2u));
}

[[nodiscard]] keel::u64 hashF64Bits(keel::f64 d) noexcept {
    union {
        keel::f64 f;
        keel::u64 u;
    } conv{};
    conv.f = d;
    return conv.u;
}

void drawBasicLegend(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const ResolvedAxesBox& box,
    guikit::Color fig_bg
) {
    if (!box.has_legend || ax.legend_entries.empty()) return;
    const guikit::Rect lr = box.legend_rect;
    const keel::i32 luma = (keel::as<keel::i32>(fig_bg.r) * 299 + keel::as<keel::i32>(fig_bg.g) * 587 + keel::as<keel::i32>(fig_bg.b) * 114) / 1000;
    const bool dark = (luma < 110);
    const guikit::Color bg = dark ? guikit::Color(28u, 34u, 45u, 238u) : guikit::Color(255u, 255u, 255u, 240u);
    const guikit::Color border = ax.legend_box_on
        ? (dark ? guikit::Color(90u, 102u, 122u, 220u) : guikit::Color(60u, 60u, 60u, 200u))
        : guikit::Color(0u, 0u, 0u, 0u);
    const guikit::Color fg = dark ? guikit::Color(226u, 232u, 240u, 255u) : guikit::Color(33u, 33u, 33u, 255u);
    const guikit::Color fg_muted = dark ? guikit::Color(130u, 140u, 158u, 200u) : guikit::Color(150u, 150u, 150u, 200u);

    canvas.DrawRoundRect(lr, 3.0f, bg, border, ax.legend_box_on ? 1.0f : 0.0f);
    canvas.PushClip(lr);

    const keel::f32 fs = keel::max(10.0f, ax.font_size * 1.05f);
    const keel::f32 row_h = keel::ceil(fs * 1.55f);
    for (keel::usize i = 0u; i < ax.legend_entries.size(); ++i) {
        const WireLegendEntry& le = ax.legend_entries[i];
        const keel::f32 ry = lr.y + 5.0f + keel::as<keel::f32>(i) * row_h;
        const keel::f32 cy = ry + row_h * 0.5f;
        const keel::u8 alpha = le.series_visible ? 255u : 90u;
        const guikit::Color sc = toGuiColor(le.color, alpha);

        if (le.is_patch) {
            const guikit::Color fc = (le.face_mode == WireColorMode::None)
                ? guikit::Color(0u, 0u, 0u, 0u)
                : toGuiColor(le.face_color, le.series_visible ? 210u : 70u);
            canvas.DrawRoundRect(guikit::Rect(lr.x + 8.0f, cy - 5.0f, 20.0f, 10.0f), 1.5f, fc, sc, 1.0f);
        } else {
            if (le.line_style != WireLineStyle::None) {
                MarkerPainter::drawStyledSegment(
                    canvas,
                    guikit::Vec2(lr.x + 7.0f, cy),
                    guikit::Vec2(lr.x + 29.0f, cy),
                    le.line_style,
                    sc,
                    keel::max(1.2f, le.line_width)
                );
            }
            if (!le.marker.empty()) {
                MarkerPainter::drawMarker(
                    canvas,
                    guikit::Vec2(lr.x + 18.0f, cy),
                    le.marker.as_ref(),
                    3.8f,
                    sc,
                    true,
                    bg,
                    false,
                    1.2f
                );
            }
        }

        canvas.DrawTextBox(
            le.label.as_ref(),
            guikit::Rect(lr.x + 34.0f, ry, keel::max(12.0f, lr.w - 40.0f), row_h),
            fs,
            le.series_visible ? fg : fg_muted,
            0.0f,
            0.5f
        );
    }

    canvas.PopClip();
}

void drawBasicColorbar(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const ResolvedAxesBox& box,
    guikit::Color fig_bg
) {
    if (!box.has_colorbar || ax.colormap_lut.empty()) return;
    const guikit::Rect cr = box.colorbar_rect;
    const keel::i32 luma = (keel::as<keel::i32>(fig_bg.r) * 299 + keel::as<keel::i32>(fig_bg.g) * 587 + keel::as<keel::i32>(fig_bg.b) * 114) / 1000;
    const guikit::Color fg = (luma < 110) ? guikit::Color(218u, 224u, 234u, 255u) : guikit::Color(38u, 38u, 38u, 255u);

    const keel::usize n_steps = 64u;
    if (box.colorbar_horizontal) {
        const keel::f32 sw = cr.w / keel::as<keel::f32>(n_steps);
        for (keel::usize i = 0u; i < n_steps; ++i) {
            const keel::f64 t = keel::as<keel::f64>(i) / keel::as<keel::f64>(n_steps - 1u);
            const guikit::Color c = sampleColormapLut(ax.colormap_lut.as_ref(), t, 0.0, 1.0);
            canvas.DrawRect(guikit::Rect(cr.x + keel::as<keel::f32>(i) * sw, cr.y, sw + 1.0f, cr.h), c);
        }
    } else {
        const keel::f32 sh = cr.h / keel::as<keel::f32>(n_steps);
        for (keel::usize i = 0u; i < n_steps; ++i) {
            const keel::f64 t = 1.0 - keel::as<keel::f64>(i) / keel::as<keel::f64>(n_steps - 1u);
            const guikit::Color c = sampleColormapLut(ax.colormap_lut.as_ref(), t, 0.0, 1.0);
            canvas.DrawRect(guikit::Rect(cr.x, cr.y + keel::as<keel::f32>(i) * sh, cr.w, sh + 1.0f), c);
        }
    }
    canvas.DrawRoundRect(cr, 0.0f, guikit::Color(0u, 0u, 0u, 0u), fg, 1.0f);

    const keel::f32 fs = keel::clamp(ax.font_size, 9.0f, 13.0f);
    const ComputedAxisTicks ct = TickEngine::computeLinear(
        ax.c_lo, ax.c_hi,
        box.colorbar_horizontal ? cr.w : cr.h,
        box.colorbar_horizontal
    );
    for (keel::usize i = 0u; i < ct.major_values.size() && i < ct.major_labels.size(); ++i) {
        if (box.colorbar_horizontal) {
            const keel::f32 sx = TickEngine::dataToScreenX(ct.major_values[i], ax.c_lo, ax.c_hi, false, false, cr);
            canvas.DrawLine(guikit::Vec2(sx, cr.Bottom()), guikit::Vec2(sx, cr.Bottom() - 4.0f), fg, 1.0f);
            canvas.DrawTextBox(ct.major_labels[i].as_ref(), guikit::Rect(sx - 28.0f, cr.Bottom() + 2.0f, 56.0f, fs + 4.0f), fs, fg, 0.5f, 0.5f);
        } else {
            const keel::f32 sy = TickEngine::dataToScreenY(ct.major_values[i], ax.c_lo, ax.c_hi, false, false, cr);
            canvas.DrawLine(guikit::Vec2(cr.Right(), sy), guikit::Vec2(cr.Right() - 4.0f, sy), fg, 1.0f);
            canvas.DrawTextBox(ct.major_labels[i].as_ref(), guikit::Rect(cr.Right() + 4.0f, sy - fs * 0.65f, 54.0f, fs * 1.3f), fs, fg, 0.0f, 0.5f);
        }
    }
}

void drawDataTipCallout(
    guikit::ICanvas& canvas,
    const FigureDataTip& tip,
    const WireAxesData& ax,
    const AxesInteractiveState& st,
    const ResolvedAxesBox& box,
    guikit::Rect canvas_bounds,
    bool is_pinned
) {
    if (ax.polar || ax.is_3d) return;
    const keel::f64 y_lo = tip.right_y ? st.y2_lo : st.y_lo;
    const keel::f64 y_hi = tip.right_y ? st.y2_hi : st.y_hi;
    const bool y_log = tip.right_y ? ax.y2_log : ax.y_log;
    const bool y_rev = tip.right_y ? false : ax.y_reverse;

    const guikit::Vec2 pt(
        TickEngine::dataToScreenX(tip.x, st.x_lo, st.x_hi, ax.x_log, ax.x_reverse, box.plot_rect),
        TickEngine::dataToScreenY(tip.y, y_lo, y_hi, y_log, y_rev, box.plot_rect)
    );
    if (!box.plot_rect.Contains(pt)) return;

    const guikit::Color accent = toGuiColor(tip.color);
    canvas.DrawRoundRect(guikit::Rect(pt.x - 4.5f, pt.y - 4.5f, 9.0f, 9.0f), 4.5f, accent, guikit::Color(255u, 255u, 255u, 245u), 1.5f);

    const keel::String line1 = tip.label.empty()
        ? keel::format("X: {}", TickEngine::formatValueCompact(tip.x))
        : keel::format("{}  [#{}]", tip.label, tip.point_index + 1u);
    const keel::String line2 = tip.label.empty()
        ? keel::format("Y: {}", TickEngine::formatValueCompact(tip.y))
        : keel::format("X: {}   Y: {}", TickEngine::formatValueCompact(tip.x), TickEngine::formatValueCompact(tip.y));
    const keel::String line3 = tip.has_c
        ? keel::format("Val: {}", TickEngine::formatValueCompact(tip.c))
        : (tip.has_z ? keel::format("Z: {}", TickEngine::formatValueCompact(tip.z)) : keel::String{});

    const keel::f32 fs = 10.5f;
    const keel::f32 w1 = canvas.MeasureTextStyled(line1.as_ref(), fs, guikit::FontStyle::Monospace).x;
    const keel::f32 w2 = canvas.MeasureTextStyled(line2.as_ref(), fs, guikit::FontStyle::Monospace).x;
    const keel::f32 w3 = line3.empty() ? 0.0f : canvas.MeasureTextStyled(line3.as_ref(), fs, guikit::FontStyle::Monospace).x;
    const keel::f32 card_w = keel::max(108.0f, keel::max(w1, keel::max(w2, w3)) + 18.0f);
    const keel::f32 n_rows = line3.empty() ? 2.0f : 3.0f;
    const keel::f32 card_h = n_rows * 15.0f + 10.0f;

    keel::f32 cx = pt.x + 10.0f;
    keel::f32 cy = pt.y - card_h - 8.0f;
    if (cx + card_w > canvas_bounds.Right() - 6.0f) cx = pt.x - card_w - 10.0f;
    if (cy < canvas_bounds.y + 6.0f) cy = pt.y + 10.0f;

    const guikit::Rect card_r(keel::round(cx), keel::round(cy), keel::round(card_w), keel::round(card_h));
    const guikit::Color card_bg = is_pinned
        ? guikit::Color(20u, 25u, 34u, 242u)
        : guikit::Color(28u, 35u, 48u, 224u);
    canvas.DrawRoundRect(card_r, 4.0f, card_bg, accent, is_pinned ? 1.5f : 1.0f);
    canvas.DrawTextBoxStyled(line1.as_ref(), guikit::Rect(card_r.x + 8.0f, card_r.y + 4.0f, card_r.w - 14.0f, 15.0f), fs, guikit::Color(240u, 244u, 250u, 255u), guikit::FontStyle::Monospace, 0.0f, 0.5f);
    canvas.DrawTextBoxStyled(line2.as_ref(), guikit::Rect(card_r.x + 8.0f, card_r.y + 19.0f, card_r.w - 14.0f, 15.0f), fs, guikit::Color(205u, 214u, 228u, 255u), guikit::FontStyle::Monospace, 0.0f, 0.5f);
    if (!line3.empty()) {
        canvas.DrawTextBoxStyled(line3.as_ref(), guikit::Rect(card_r.x + 8.0f, card_r.y + 34.0f, card_r.w - 14.0f, 15.0f), fs, guikit::Color(205u, 214u, 228u, 255u), guikit::FontStyle::Monospace, 0.0f, 0.5f);
    }
}

void drawBaseFigureScene(
    guikit::ICanvas& canvas,
    guikit::Rect bounds,
    const FigureViewResponse& fig_data,
    keel::ArrayRef<AxesInteractiveState> axes_states,
    keel::ArrayRef<ResolvedAxesBox> layout_boxes,
    guikit::Rect super_title_rect,
    keel::i32 active_axes_id
) {
    const guikit::Color fig_bg = toGuiColor(fig_data.bg_color);
    const keel::i32 bg_luma = (keel::as<keel::i32>(fig_bg.r) * 299 + keel::as<keel::i32>(fig_bg.g) * 587 + keel::as<keel::i32>(fig_bg.b) * 114) / 1000;
    const guikit::Color super_fg = (bg_luma < 110) ? guikit::Color(230u, 236u, 245u, 255u) : guikit::Color(33u, 33u, 33u, 255u);

    canvas.DrawRect(bounds, fig_bg);

    if (!fig_data.super_title.empty() && super_title_rect.w > 4.0f) {
        canvas.DrawTextBoxStyled(
            fig_data.super_title.as_ref(),
            super_title_rect,
            keel::clamp(fig_data.super_title_font_size, 11.0f, 22.0f),
            super_fg,
            fig_data.super_title_bold ? guikit::FontStyle::Bold : guikit::FontStyle::Regular,
            0.5f,
            0.5f
        );
    }

    for (keel::usize i = 0u; i < fig_data.axes.size() && i < layout_boxes.size(); ++i) {
        const WireAxesData& ax = fig_data.axes[i];
        const ResolvedAxesBox& box = layout_boxes[i];
        AxesInteractiveState fallback_st;
        const AxesInteractiveState* st = nullptr;
        for (keel::usize s = 0u; s < axes_states.size(); ++s) {
            if (axes_states[s].axes_node_id == ax.node_id) {
                st = &axes_states[s];
                break;
            }
        }
        if (st == nullptr) {
            fallback_st.axes_node_id = ax.node_id;
            fallback_st.syncFromWireIfIdle(ax);
            st = &fallback_st;
        }
        const bool is_active = (active_axes_id >= 0) && (fig_data.axes.size() > 1u) && (ax.node_id == active_axes_id);

        if (ax.polar) {
            PolarRenderer::drawPolarAxes(canvas, ax, *st, box, is_active, fig_bg);
        } else if (!ax.is_3d) {
            Cartesian2DRenderer::drawBackdropAndGrids(canvas, ax, *st, box, fig_bg);
            MatrixContourRenderer::drawMatrixAndContourSeries(canvas, ax, *st, box);
            StatisticalRenderer::drawStatisticalSeries(canvas, ax, *st, box);
            Cartesian2DRenderer::drawSignalSeries(canvas, ax, *st, box, fig_bg);
            MatrixContourRenderer::drawScatterAndQuiverSeries(canvas, ax, *st, box);
            Cartesian2DRenderer::drawAxesBorderAndTitles(canvas, ax, *st, box, is_active, fig_bg);
        } else {
            Surface3DRenderer::drawAxes3D(canvas, ax, *st, box, is_active, fig_bg);
        }

        drawBasicColorbar(canvas, ax, box, fig_bg);
        drawBasicLegend(canvas, ax, box, fig_bg);
    }

    for (keel::usize a = 0u; a < fig_data.annotations.size(); ++a) {
        const WireAnnotationData& an = fig_data.annotations[a];
        const keel::f32 ax0 = bounds.x + keel::as<keel::f32>(an.x1) * bounds.w;
        const keel::f32 ay0 = bounds.y + bounds.h - keel::as<keel::f32>(an.y1) * bounds.h;
        const keel::f32 ax1 = bounds.x + keel::as<keel::f32>(an.x2) * bounds.w;
        const keel::f32 ay1 = bounds.y + bounds.h - keel::as<keel::f32>(an.y2) * bounds.h;
        const guikit::Color ac = toGuiColor(an.color);
        const guikit::Color fc = an.has_face_color ? toGuiColor(an.face_color, 235u) : guikit::Color(0u, 0u, 0u, 0u);

        auto drawArrowHead = [&](guikit::Vec2 from, guikit::Vec2 to) {
            const keel::f32 dx = to.x - from.x;
            const keel::f32 dy = to.y - from.y;
            const keel::f32 len = keel::sqrt(dx * dx + dy * dy);
            if (len < 1.0f) return;
            const keel::f32 ux = dx / len;
            const keel::f32 uy = dy / len;
            const keel::f32 hl = 8.5f;
            const guikit::Vec2 p1{to.x - ux * hl - uy * 4.2f, to.y - uy * hl + ux * 4.2f};
            const guikit::Vec2 p2{to.x - ux * hl + uy * 4.2f, to.y - uy * hl - ux * 4.2f};
            canvas.DrawTriangle(to, p1, p2, ac, ac, 0.5f);
        };

        if (an.shape_type == "line" || an.shape_type == "arrow" ||
            an.shape_type == "doublearrow" || an.shape_type == "textarrow") {
            canvas.DrawLine({ax0, ay0}, {ax1, ay1}, ac, 1.3f);
            if (an.shape_type == "arrow" || an.shape_type == "doublearrow" || an.shape_type == "textarrow") {
                drawArrowHead({ax0, ay0}, {ax1, ay1});
            }
            if (an.shape_type == "doublearrow") {
                drawArrowHead({ax1, ay1}, {ax0, ay0});
            }
            if (!an.text.empty()) {
                canvas.DrawTextBox(
                    an.text.as_ref(),
                    guikit::Rect(ax0 - 80.0f, ay0 - 18.0f, 160.0f, 18.0f),
                    keel::clamp(an.font_size, 9.0f, 20.0f),
                    ac,
                    0.5f,
                    0.5f
                );
            }
        } else if (an.shape_type == "ellipse") {
            const keel::f32 cx = 0.5f * (ax0 + ax1);
            const keel::f32 cy = 0.5f * (ay0 + ay1);
            const keel::f32 rx = keel::max(4.0f, 0.5f * keel::abs(ax1 - ax0));
            const keel::f32 ry = keel::max(4.0f, 0.5f * keel::abs(ay1 - ay0));
            guikit::VectorPath ep;
            ep.Reserve(50u, 48u);
            for (keel::usize k = 0u; k < 48u; ++k) {
                const keel::f32 ang = keel::as<keel::f32>(k) * (6.2831853f / 48.0f);
                const guikit::Vec2 pt{cx + rx * keel::cos(ang), cy + ry * keel::sin(ang)};
                if (k == 0u) ep.MoveTo(pt);
                else ep.LineTo(pt);
            }
            ep.Close();
            canvas.DrawPath(ep, guikit::PathPaint{
                .fillColor = fc,
                .strokeColor = ac,
                .strokeWidthPx = 1.1f,
                .renderFill = (fc.a > 0u),
                .renderStroke = true
            });
        } else {
            const guikit::Rect ar(
                keel::min(ax0, ax1),
                keel::min(ay0, ay1),
                keel::max(8.0f, keel::abs(ax1 - ax0)),
                keel::max(8.0f, keel::abs(ay1 - ay0))
            );
            canvas.DrawRoundRect(ar, 2.0f, fc, ac, 1.0f);
            if (!an.text.empty()) {
                canvas.DrawTextBox(
                    an.text.as_ref(),
                    guikit::Rect(ar.x + 6.0f, ar.y + 2.0f, keel::max(4.0f, ar.w - 12.0f), keel::max(4.0f, ar.h - 4.0f)),
                    keel::clamp(an.font_size, 9.0f, 20.0f),
                    ac,
                    0.0f,
                    0.5f
                );
            }
        }
    }
}

} // namespace

void FigureView::openFigure(keel::i32 fig_node_id) noexcept {
    if (m_targetFigId != fig_node_id) {
        m_targetFigId = fig_node_id;
        m_syncedSceneGen = 0u;
        m_axesStates.clear();
        m_pinnedTips.clear();
        m_hasHoverTip = false;
        m_baseCache.invalidate();
    }
}

void FigureView::clear() noexcept {
    m_targetFigId = -1;
    m_activeAxesId = -1;
    m_hasData = false;
    m_syncedSceneGen = 0u;
    m_axesStates.clear();
    m_layoutBoxes.clear();
    m_pinnedTips.clear();
    m_hasHoverTip = false;
    m_baseCache.invalidate();
}

keel::String FigureView::buildWindowTitle() const {
    if (m_hasData && !m_figData.display_title.empty()) {
        return keel::format("NumKit — {}", m_figData.display_title);
    }
    return keel::String::from("NumKit Figure");
}

AxesInteractiveState* FigureView::findOrCreateAxesState(const WireAxesData& ax) {
    for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
        if (m_axesStates[i].axes_node_id == ax.node_id) {
            return &m_axesStates[i];
        }
    }
    AxesInteractiveState st;
    st.axes_node_id = ax.node_id;
    st.syncFromWireIfIdle(ax);
    m_axesStates.push_back(keel::move(st));
    return &m_axesStates.back();
}

const AxesInteractiveState* FigureView::findAxesState(keel::i32 axes_node_id) const noexcept {
    for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
        if (m_axesStates[i].axes_node_id == axes_node_id) {
            return &m_axesStates[i];
        }
    }
    return nullptr;
}

const WireAxesData* FigureView::findWireAxes(keel::i32 axes_node_id) const noexcept {
    for (keel::usize i = 0u; i < m_figData.axes.size(); ++i) {
        if (m_figData.axes[i].node_id == axes_node_id) {
            return &m_figData.axes[i];
        }
    }
    return nullptr;
}

void FigureView::syncAxesStatesFromWire() {
    // Prune axes states belonging to axes removed via `clf` / `subplot` / `delete`
    keel::usize s_idx = 0u;
    while (s_idx < m_axesStates.size()) {
        if (findWireAxes(m_axesStates[s_idx].axes_node_id) == nullptr) {
            m_axesStates.swap_remove(s_idx);
        } else {
            ++s_idx;
        }
    }

    for (keel::usize i = 0u; i < m_figData.axes.size(); ++i) {
        AxesInteractiveState* st = findOrCreateAxesState(m_figData.axes[i]);
        st->syncFromWireIfIdle(m_figData.axes[i]);
    }
    if (m_activeAxesId < 0 || findWireAxes(m_activeAxesId) == nullptr) {
        if (m_figData.current_axes_id >= 0 && findWireAxes(m_figData.current_axes_id) != nullptr) {
            m_activeAxesId = m_figData.current_axes_id;
        } else if (!m_figData.axes.empty()) {
            m_activeAxesId = m_figData.axes[0u].node_id;
        } else {
            m_activeAxesId = -1;
        }
    }
    m_baseCache.invalidate();
}

void FigureView::requestViewRefresh(EngineSession& session, bool include_local_overrides) {
    if (!session.isConnected()) return;
    if (m_queryPending) {
        m_queuedRefresh = true;
        m_queuedIncludeOverrides = m_queuedIncludeOverrides || include_local_overrides;
        return;
    }

    FigureViewRequest req;
    req.fig_node_id = m_targetFigId;
    req.viewport_w_px = keel::max<keel::u32>(320u, m_lastQueryViewportW);
    req.viewport_h_px = keel::max<keel::u32>(240u, m_lastQueryViewportH);

    if (include_local_overrides) {
        for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
            const AxesInteractiveState& st = m_axesStates[i];
            if (!st.has_local_limits && !st.has_local_view) continue;
            WireAxesViewOverride ov;
            ov.axes_node_id = st.axes_node_id;
            for (keel::usize b = 0u; b < m_layoutBoxes.size(); ++b) {
                if (m_layoutBoxes[b].axes_node_id == st.axes_node_id) {
                    ov.plot_width_px = keel::as<keel::u32>(keel::max(64.0f, m_layoutBoxes[b].plot_rect.w));
                    ov.plot_height_px = keel::as<keel::u32>(keel::max(64.0f, m_layoutBoxes[b].plot_rect.h));
                    break;
                }
            }
            if (st.has_local_limits) {
                ov.has_xlim = true;  ov.x_lo = st.x_lo;   ov.x_hi = st.x_hi;
                ov.has_ylim = true;  ov.y_lo = st.y_lo;   ov.y_hi = st.y_hi;
                ov.has_y2lim = true; ov.y2_lo = st.y2_lo; ov.y2_hi = st.y2_hi;
                ov.has_zlim = true;  ov.z_lo = st.z_lo;   ov.z_hi = st.z_hi;
                ov.has_rlim = true;  ov.r_lo = st.r_lo;   ov.r_hi = st.r_hi;
            }
            if (st.has_local_view) {
                ov.has_view = true;
                ov.view_az = st.view_az;
                ov.view_el = st.view_el;
            }
            req.overrides.push_back(ov);
        }
    }

    m_queryPending = true;
    keel::Arc<bool> alive = m_alive;
    FigureView* self = this;
    EngineSession* sess_ptr = &session;
    const keel::u32 rid = session.queryFigureView(
        req,
        [alive, self, sess_ptr](keel::u32, bool ok, FigureViewResponse resp, keel::StringRef err) {
            if (!*alive) return;
            self->m_queryPending = false;
            if (ok && resp.ok) {
                const bool fig_switched = (self->m_targetFigId != resp.fig_node_id);
                if (fig_switched || resp.scene_generation >= self->m_syncedSceneGen) {
                    self->m_targetFigId = resp.fig_node_id;
                    self->m_syncedSceneGen = resp.scene_generation;
                    self->m_figData = keel::move(resp);
                    self->m_hasData = true;
                    if (fig_switched) {
                        self->m_axesStates.clear();
                    }
                    self->syncAxesStatesFromWire();
                }
            } else if (!err.empty()) {
                self->m_statusBanner = keel::String::from(err);
            }
            if (self->m_queuedRefresh) {
                const bool inc = self->m_queuedIncludeOverrides;
                self->m_queuedRefresh = false;
                self->m_queuedIncludeOverrides = false;
                self->requestViewRefresh(*sess_ptr, inc);
            }
        }
    );
    if (rid == 0u) {
        m_queryPending = false;
    }
}

void FigureView::commitAxesLimitsToEngine(EngineSession& session, AxesInteractiveState& st, const WireAxesData& ax) {
    st.pushHistorySnapshot();
    FigureInteractRequest ireq;
    ireq.kind = FigureInteractKind::SetLimits;
    ireq.fig_node_id = m_targetFigId;
    ireq.axes_node_id = st.axes_node_id;
    if (ax.polar) {
        ireq.has_rlim = true;
        ireq.r_lo = st.r_lo;
        ireq.r_hi = st.r_hi;
    } else {
        ireq.has_xlim = true;
        ireq.x_lo = st.x_lo;
        ireq.x_hi = st.x_hi;
        ireq.has_ylim = true;
        ireq.y_lo = st.y_lo;
        ireq.y_hi = st.y_hi;
        if (ax.yy_enabled) {
            ireq.has_y2lim = true;
            ireq.y2_lo = st.y2_lo;
            ireq.y2_hi = st.y2_hi;
        }
    }
    st.has_local_limits = true;
    ++m_inFlightInteracts;
    keel::Arc<bool> alive = m_alive;
    FigureView* self = this;
    EngineSession* sess_ptr = &session;
    const keel::u32 rid = session.figureInteract(ireq, [alive, self, sess_ptr](keel::u32, FigureInteractResponse ir) {
        if (!*alive) return;
        if (self->m_inFlightInteracts > 0u) {
            --self->m_inFlightInteracts;
        }
        if (ir.ok && self->m_inFlightInteracts == 0u && self->m_dragMode == DragMode::None && !self->m_wheelLodPending) {
            for (keel::usize i = 0u; i < self->m_axesStates.size(); ++i) {
                self->m_axesStates[i].has_local_limits = false;
            }
            self->requestViewRefresh(*sess_ptr, false);
        }
    });
    if (rid == 0u && m_inFlightInteracts > 0u) {
        --m_inFlightInteracts;
    }
}

void FigureView::commitAxesView3DToEngine(EngineSession& session, AxesInteractiveState& st) {
    st.pushHistorySnapshot();
    FigureInteractRequest ireq;
    ireq.kind = FigureInteractKind::SetView3D;
    ireq.fig_node_id = m_targetFigId;
    ireq.axes_node_id = st.axes_node_id;
    ireq.view_az = st.view_az;
    ireq.view_el = st.view_el;
    st.has_local_view = true;
    ++m_inFlightInteracts;
    keel::Arc<bool> alive = m_alive;
    FigureView* self = this;
    EngineSession* sess_ptr = &session;
    const keel::u32 rid = session.figureInteract(ireq, [alive, self, sess_ptr](keel::u32, FigureInteractResponse ir) {
        if (!*alive) return;
        if (self->m_inFlightInteracts > 0u) {
            --self->m_inFlightInteracts;
        }
        if (ir.ok && self->m_inFlightInteracts == 0u && self->m_dragMode == DragMode::None) {
            for (keel::usize i = 0u; i < self->m_axesStates.size(); ++i) {
                self->m_axesStates[i].has_local_view = false;
            }
            self->requestViewRefresh(*sess_ptr, false);
        }
    });
    if (rid == 0u && m_inFlightInteracts > 0u) {
        --m_inFlightInteracts;
    }
}

void FigureView::restoreAxesAutoView(EngineSession& session, keel::i32 axes_node_id) {
    m_wheelLodPending = false;
    for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
        if (m_axesStates[i].axes_node_id == axes_node_id) {
            m_axesStates[i].has_local_limits = false;
            m_axesStates[i].has_local_view = false;
            m_axesStates[i].history.clear();
            m_axesStates[i].history_pos = 0u;
            break;
        }
    }
    FigureInteractRequest ireq;
    ireq.kind = FigureInteractKind::ResetView;
    ireq.fig_node_id = m_targetFigId;
    ireq.axes_node_id = axes_node_id;
    ++m_inFlightInteracts;
    keel::Arc<bool> alive = m_alive;
    FigureView* self = this;
    EngineSession* sess_ptr = &session;
    const keel::u32 rid = session.figureInteract(ireq, [alive, self, sess_ptr](keel::u32, FigureInteractResponse) {
        if (!*alive) return;
        if (self->m_inFlightInteracts > 0u) {
            --self->m_inFlightInteracts;
        }
        if (self->m_inFlightInteracts == 0u) {
            for (keel::usize i = 0u; i < self->m_axesStates.size(); ++i) {
                self->m_axesStates[i].has_local_limits = false;
                self->m_axesStates[i].has_local_view = false;
            }
            self->requestViewRefresh(*sess_ptr, false);
        }
    });
    if (rid == 0u && m_inFlightInteracts > 0u) {
        --m_inFlightInteracts;
    }
}

void FigureView::exportToFile(
    EngineSession& session,
    FigureExportFormat fmt,
    keel::StringRef file_path,
    keel::u32 width_px,
    keel::u32 height_px
) {
    if (!session.isConnected() || file_path.empty()) return;
    FigureExportRequest req;
    req.fig_node_id = m_targetFigId;
    req.format = fmt;
    req.width_px = width_px;
    req.height_px = height_px;
    req.dpi = 150u;
    req.return_bytes = false;
    req.file_path = keel::String::from(file_path);

    keel::Arc<bool> alive = m_alive;
    FigureView* self = this;
    (void)session.figureExport(req, [alive, self](keel::u32, FigureExportResponse er) {
        if (!*alive) return;
        if (er.ok) {
            self->m_statusBanner = keel::format("Exported '{}' ({}x{})", er.file_path, er.width_px, er.height_px);
        } else {
            self->m_statusBanner = keel::format("Export failed: {}", er.error_msg);
        }
    });
}

void FigureView::triggerSaveExportDialog(
    guikit::Context& ui,
    EngineSession& session,
    FigureExportFormat fmt
) {
    keel::StringRef title = "Export Figure as PNG";
    keel::StringRef ext = "png";
    guikit::FileDialogFilter filter{"PNG Images (*.png)", "*.png"};
    switch (fmt) {
    case FigureExportFormat::Png:
        title = "Export Figure as PNG";
        ext = "png";
        filter = {"PNG Images (*.png)", "*.png"};
        break;
    case FigureExportFormat::Svg:
        title = "Export Figure as Vector SVG";
        ext = "svg";
        filter = {"SVG Vector Graphics (*.svg)", "*.svg"};
        break;
    case FigureExportFormat::Pdf:
        title = "Export Figure as PDF";
        ext = "pdf";
        filter = {"PDF Documents (*.pdf)", "*.pdf"};
        break;
    case FigureExportFormat::Eps:
        title = "Export Figure as EPS";
        ext = "eps";
        filter = {"PostScript (*.eps)", "*.eps"};
        break;
    default:
        break;
    }

    const keel::i32 fnum = m_hasData ? m_figData.fig_number : 1;
    const keel::String def_name = keel::format("figure_{}.{}", fnum, ext);
    const guikit::FileDialogFilter filters[2] = {filter, {"All Files (*.*)", "*.*"}};

    guikit::FileDialogOptions dopts;
    dopts.kind = guikit::FileDialogKind::SaveFile;
    dopts.title = title;
    dopts.defaultPath = session.cwd();
    dopts.defaultName = def_name.as_ref();
    dopts.filters = keel::ArrayRef<guikit::FileDialogFilter>(filters, 2u);

    const guikit::FileDialogResult sel = guikit::ShowSaveFileDialog(ui, dopts);
    if (sel.accepted && !sel.paths.empty()) {
        exportToFile(session, fmt, sel.paths[0u].as_ref());
    }
}

void FigureView::render(
    guikit::Context& ui,
    EngineSession& session,
    const FigureViewOptions& opts
) {
    const auto figs = session.figures();

    // Auto-pick current figure if none targeted or targeted figure was closed
    if (session.isConnected() && !figs.empty()) {
        bool target_exists = false;
        for (keel::usize i = 0u; i < figs.size(); ++i) {
            if (figs[i].node_id == m_targetFigId) {
                target_exists = true;
                break;
            }
        }
        if (!target_exists) {
            m_targetFigId = (session.currentFigureId() > 0) ? session.currentFigureId() : figs[0u].node_id;
            m_syncedSceneGen = 0u;
        }
        if (!m_hasData ||
            (m_inFlightInteracts == 0u &&
             m_dragMode == DragMode::None &&
             !m_wheelLodPending &&
             m_syncedSceneGen != session.figureSceneGeneration())) {
            // Clear local overrides when script/console mutated the scene
            for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
                m_axesStates[i].has_local_limits = false;
                m_axesStates[i].has_local_view = false;
            }
            requestViewRefresh(session, false);
        }
    }

    // Debounced wheel-zoom commit + server M4 LOD refresh
    if (m_wheelLodPending && (ui.GetCurrentTimeSec() - m_lastWheelSec) >= 0.09) {
        m_wheelLodPending = false;
        if (const WireAxesData* wax = findWireAxes(m_wheelAxesId)) {
            for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
                if (m_axesStates[i].axes_node_id == m_wheelAxesId) {
                    commitAxesLimitsToEngine(session, m_axesStates[i], *wax);
                    break;
                }
            }
        }
    }

    const guikit::ThemePalette& pal = ui.GetTheme().palette;
    const keel::StringRef fig_title = (m_hasData && !m_figData.display_title.empty())
        ? m_figData.display_title.as_ref()
        : keel::StringRef("Figure");

    const WireAxesData* active_wire_ax = findWireAxes(m_activeAxesId);
    const AxesInteractiveState* active_st = findAxesState(m_activeAxesId);
    const bool can_back = (active_st != nullptr) && (active_st->history_pos > 0u);
    const bool can_fwd = (active_st != nullptr) && (active_st->history_pos + 1u < active_st->history.size());

    if (auto shell = guikit::Card(ui, {
        .gap = 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = opts.width,
        .height = opts.height,
        .border = opts.border,
        .surface = guikit::SurfaceRole::Flat,
        .clipChildren = true
    })) {
        // ── 1. Top Window / Modal Title Bar ─────────────────────────────────
        if (opts.show_title_bar) {
            const bool same_as_brand = (fig_title == "Figure");
            if (auto hb = guikit::HeaderBar(ui, {
                .title = "Figure",
                .icon = guikit::Icon::LineChart(),
                .showWindowTitle = false,
                .centerTitle = same_as_brand,
                .showWindowControls = opts.bind_to_window,
                .bindToWindow = opts.bind_to_window,
                .allowDrag = opts.bind_to_window,
                .allowDoubleClickMaximize = opts.bind_to_window,
                .size = guikit::UiSize::Sm,
                .centerText = same_as_brand ? guikit::UiText{} : guikit::UiText(fig_title)
            })) {
                hb.Spacer();

                if (!opts.bind_to_window) {
                    const guikit::Vec2 mouse_pos = ui.GetMousePos();
                    bool on_action_btn = false;

                    if (opts.show_popout_button && m_targetFigId > 0) {
                        const guikit::Response btn = guikit::Button(ui, {
                            .icon = guikit::Icon::ExternalLink(),
                            .square = true,
                            .tooltip = "Open Figure in separate window",
                            .disabled = !session.isConnected(),
                            .size = guikit::UiSize::Sm,
                            .style = guikit::ButtonStyle::Ghost
                        });
                        on_action_btn = on_action_btn || btn.hovered || btn.clicked || btn.rect.Contains(mouse_pos);
                        if (btn.clicked && opts.on_popout) {
                            opts.on_popout(m_targetFigId);
                        }
                    }

                    if (opts.show_fullscreen_button) {
                        const guikit::Response btn = guikit::Button(ui, {
                            .icon = opts.is_fullscreen ? guikit::Icon::Collapse() : guikit::Icon::Expand(),
                            .square = true,
                            .tooltip = opts.is_fullscreen ? "Restore modal size" : "Expand to full window",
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

        // ── 2. Scientific Figure Toolbar ────────────────────────────────────
        const guikit::Border tb_border = opts.show_title_bar
            ? guikit::Border{.width = 1.0f, .radius = 0.0f}
            : guikit::Border{.width = 1.0f};

        FigureToolbarCallbacks tcb{};
        tcb.on_select_figure = [this, &session](keel::i32 fid) {
            openFigure(fid);
            requestViewRefresh(session, false);
        };
        tcb.on_new_figure = [&session]() {
            (void)session.eval("figure;", true);
            (void)session.requestFigureList();
        };
        tcb.on_select_tool = [this](FigureTool t) {
            m_tool = t;
            if (t != FigureTool::DataCursor) {
                m_hasHoverTip = false;
            }
        };
        tcb.on_step_zoom = [this, &session](keel::f64 factor) {
            const WireAxesData* wax = findWireAxes(m_activeAxesId);
            if (!wax) return;
            AxesInteractiveState* st = findOrCreateAxesState(*wax);
            if (wax->polar) {
                st->r_hi = st->r_lo + keel::max(1e-12, (st->r_hi - st->r_lo) * factor);
            } else {
                TickEngine::zoomInterval(st->x_lo, st->x_hi, 0.5, factor, wax->x_log, wax->x_reverse);
                TickEngine::zoomInterval(st->y_lo, st->y_hi, 0.5, factor, wax->y_log, wax->y_reverse);
                if (wax->yy_enabled) {
                    TickEngine::zoomInterval(st->y2_lo, st->y2_hi, 0.5, factor, wax->y2_log, false);
                }
            }
            commitAxesLimitsToEngine(session, *st, *wax);
        };
        tcb.on_restore_view = [this, &session]() {
            if (m_activeAxesId >= 0) {
                restoreAxesAutoView(session, m_activeAxesId);
            }
        };
        tcb.on_history_back = [this, &session]() {
            const WireAxesData* wax = findWireAxes(m_activeAxesId);
            if (!wax) return;
            AxesInteractiveState* st = findOrCreateAxesState(*wax);
            if (st->history_pos > 0u) {
                --st->history_pos;
                st->applySnapshot(st->history[st->history_pos]);
                commitAxesLimitsToEngine(session, *st, *wax);
            }
        };
        tcb.on_history_forward = [this, &session]() {
            const WireAxesData* wax = findWireAxes(m_activeAxesId);
            if (!wax) return;
            AxesInteractiveState* st = findOrCreateAxesState(*wax);
            if (st->history_pos + 1u < st->history.size()) {
                ++st->history_pos;
                st->applySnapshot(st->history[st->history_pos]);
                commitAxesLimitsToEngine(session, *st, *wax);
            }
        };
        tcb.on_set_grid = [this, &session](bool maj, bool min_g) {
            if (m_activeAxesId < 0) return;
            FigureInteractRequest ireq;
            ireq.kind = FigureInteractKind::SetGrid;
            ireq.fig_node_id = m_targetFigId;
            ireq.axes_node_id = m_activeAxesId;
            ireq.flag_a = maj;
            ireq.flag_b = min_g;
            keel::Arc<bool> alive = m_alive;
            FigureView* self = this;
            EngineSession* sp = &session;
            (void)session.figureInteract(ireq, [alive, self, sp](keel::u32, FigureInteractResponse) {
                if (*alive) self->requestViewRefresh(*sp, false);
            });
        };
        tcb.on_toggle_legend = [this, &session]() {
            if (m_activeAxesId < 0) return;
            FigureInteractRequest ireq;
            ireq.kind = FigureInteractKind::ToggleLegend;
            ireq.fig_node_id = m_targetFigId;
            ireq.axes_node_id = m_activeAxesId;
            keel::Arc<bool> alive = m_alive;
            FigureView* self = this;
            EngineSession* sp = &session;
            (void)session.figureInteract(ireq, [alive, self, sp](keel::u32, FigureInteractResponse) {
                if (*alive) self->requestViewRefresh(*sp, false);
            });
        };
        tcb.on_toggle_colorbar = [this, &session]() {
            if (m_activeAxesId < 0) return;
            FigureInteractRequest ireq;
            ireq.kind = FigureInteractKind::ToggleColorbar;
            ireq.fig_node_id = m_targetFigId;
            ireq.axes_node_id = m_activeAxesId;
            keel::Arc<bool> alive = m_alive;
            FigureView* self = this;
            EngineSession* sp = &session;
            (void)session.figureInteract(ireq, [alive, self, sp](keel::u32, FigureInteractResponse) {
                if (*alive) self->requestViewRefresh(*sp, false);
            });
        };
        tcb.on_select_colormap = [this, &session](keel::StringRef cmap) {
            FigureInteractRequest ireq;
            ireq.kind = FigureInteractKind::SetColormap;
            ireq.fig_node_id = m_targetFigId;
            ireq.axes_node_id = m_activeAxesId;
            ireq.str_param = keel::String::from(cmap);
            keel::Arc<bool> alive = m_alive;
            FigureView* self = this;
            EngineSession* sp = &session;
            (void)session.figureInteract(ireq, [alive, self, sp](keel::u32, FigureInteractResponse) {
                if (*alive) self->requestViewRefresh(*sp, false);
            });
        };
        tcb.on_clear_figure = [this, &session]() {
            if (m_targetFigId < 0) return;
            m_pinnedTips.clear();
            m_hasHoverTip = false;
            FigureInteractRequest ireq;
            ireq.kind = FigureInteractKind::ClearFigure;
            ireq.fig_node_id = m_targetFigId;
            keel::Arc<bool> alive = m_alive;
            FigureView* self = this;
            EngineSession* sp = &session;
            (void)session.figureInteract(ireq, [alive, self, sp](keel::u32, FigureInteractResponse) {
                if (*alive) self->requestViewRefresh(*sp, false);
            });
        };
        tcb.on_export = [this, &ui, &session](FigureExportFormat fmt) {
            triggerSaveExportDialog(ui, session, fmt);
        };
        tcb.on_popout = [this, &opts]() {
            if (opts.on_popout && m_targetFigId > 0) {
                opts.on_popout(m_targetFigId);
            }
        };

        FigureToolbar::render(
            ui,
            session,
            m_targetFigId,
            active_wire_ax,
            m_tool,
            can_back,
            can_fwd,
            opts.show_fig_switcher,
            !opts.show_title_bar && opts.show_popout_button,
            tb_border,
            tcb
        );

        // ── 3. Main Figure Canvas (Retained Base Layer + 0ms Overlays) ──────
        if (!m_hasData || (m_figData.axes.empty() && m_figData.annotations.empty())) {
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
                    !session.isConnected()
                        ? "Not connected to a numkit engine session."
                        : (figs.empty() ? "No open figures. Run plot(...) or click + to create a Figure." : "Loading figure..."),
                    {.role = guikit::TextRole::BodySmall, .variant = guikit::UiVariant::Muted}
                );
            }
            return;
        }

        // Compute base-layer hash & total visual hash (including live overlays)
        keel::u64 base_hash = mixU64(0xCBF29CE484222325ULL, m_syncedSceneGen);
        base_hash = mixU64(base_hash, keel::as<keel::u64>(m_targetFigId));
        base_hash = mixU64(base_hash, keel::as<keel::u64>(m_activeAxesId));
        for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
            const AxesInteractiveState& s = m_axesStates[i];
            base_hash = mixU64(base_hash, hashF64Bits(s.x_lo));
            base_hash = mixU64(base_hash, hashF64Bits(s.x_hi));
            base_hash = mixU64(base_hash, hashF64Bits(s.y_lo));
            base_hash = mixU64(base_hash, hashF64Bits(s.y_hi));
            base_hash = mixU64(base_hash, hashF64Bits(s.y2_lo));
            base_hash = mixU64(base_hash, hashF64Bits(s.y2_hi));
            base_hash = mixU64(base_hash, hashF64Bits(s.r_lo));
            base_hash = mixU64(base_hash, hashF64Bits(s.r_hi));
            base_hash = mixU64(base_hash, hashF64Bits(s.view_az));
            base_hash = mixU64(base_hash, hashF64Bits(s.view_el));
        }

        keel::u64 total_hash = base_hash;
        total_hash = mixU64(total_hash, keel::as<keel::u64>(m_dragMode));
        total_hash = mixU64(total_hash, hashF64Bits(keel::as<keel::f64>(m_dragCurMouse.x)));
        total_hash = mixU64(total_hash, hashF64Bits(keel::as<keel::f64>(m_dragCurMouse.y)));
        total_hash = mixU64(total_hash, keel::as<keel::u64>(m_pinnedTips.size()));
        if (m_hasHoverTip) {
            total_hash = mixU64(total_hash, m_hoverTip.point_index + 1ULL);
        }

        FigureView* self = this;
        const guikit::Response cres = guikit::CanvasWidget(
            ui,
            {
                .intrinsicSize = {640.0f, 440.0f},
                .focusable = true,
                .clip = true,
                .contentHash = total_hash,
                .alwaysDirty = false,
                .size = guikit::UiSize::Sm,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch
            },
            [self, base_hash](
                guikit::ICanvas& canvas,
                guikit::Rect bounds,
                const guikit::Response&,
                const guikit::UiTheme&
            ) {
                AxesLayout::computeFigureLayout(
                    self->m_figData,
                    self->m_axesStates.as_ref(),
                    bounds,
                    &canvas,
                    self->m_superTitleRect,
                    self->m_layoutBoxes
                );

                bool restored = false;
                if (canvas.UsesCpuFramebuffer() &&
                    self->m_baseCache.valid &&
                    self->m_baseCache.state_hash == base_hash &&
                    self->m_baseCache.rect.x == bounds.x &&
                    self->m_baseCache.rect.y == bounds.y &&
                    self->m_baseCache.rect.w == bounds.w &&
                    self->m_baseCache.rect.h == bounds.h) {
                    const guikit::PixelRef px(self->m_baseCache.pixels.as_ref(), self->m_baseCache.width, self->m_baseCache.height);
                    if (!px.Empty()) {
                        restored = canvas.RestoreRegion(bounds, px);
                    }
                }

                if (!restored) {
                    for (keel::usize i = 0u; i < self->m_figData.axes.size(); ++i) {
                        (void)self->findOrCreateAxesState(self->m_figData.axes[i]);
                    }
                    drawBaseFigureScene(
                        canvas,
                        bounds,
                        self->m_figData,
                        self->m_axesStates.as_ref(),
                        self->m_layoutBoxes.as_ref(),
                        self->m_superTitleRect,
                        self->m_activeAxesId
                    );

                    if (canvas.UsesCpuFramebuffer()) {
                        if (canvas.CaptureRegion(bounds, self->m_baseCache.pixels, self->m_baseCache.width, self->m_baseCache.height)) {
                            self->m_baseCache.rect = bounds;
                            self->m_baseCache.state_hash = base_hash;
                            self->m_baseCache.valid = true;
                        }
                    }
                }

                // ── Dynamic Overlay Layer (Rubber-band Zoom, Crosshair, Data Tips) ──
                if (self->m_dragMode == DragMode::BoxZoom) {
                    const keel::f32 rx = keel::min(self->m_dragStartMouse.x, self->m_dragCurMouse.x);
                    const keel::f32 ry = keel::min(self->m_dragStartMouse.y, self->m_dragCurMouse.y);
                    const keel::f32 rw = keel::abs(self->m_dragCurMouse.x - self->m_dragStartMouse.x);
                    const keel::f32 rh = keel::abs(self->m_dragCurMouse.y - self->m_dragStartMouse.y);
                    if (rw > 2.0f && rh > 2.0f) {
                        canvas.DrawRoundRect(
                            guikit::Rect(rx, ry, rw, rh),
                            1.0f,
                            guikit::Color(0u, 122u, 204u, 42u),
                            guikit::Color(0u, 122u, 204u, 230u),
                            1.25f
                        );
                    }
                }

                auto drawTipFor = [&](const FigureDataTip& tip, bool pinned) {
                    for (keel::usize i = 0u; i < self->m_figData.axes.size() && i < self->m_layoutBoxes.size(); ++i) {
                        if (self->m_figData.axes[i].node_id == tip.axes_node_id) {
                            if (const AxesInteractiveState* st = self->findAxesState(tip.axes_node_id)) {
                                drawDataTipCallout(canvas, tip, self->m_figData.axes[i], *st, self->m_layoutBoxes[i], bounds, pinned);
                            }
                            break;
                        }
                    }
                };

                for (keel::usize t = 0u; t < self->m_pinnedTips.size(); ++t) {
                    drawTipFor(self->m_pinnedTips[t], true);
                }
                if (self->m_hasHoverTip && self->m_tool == FigureTool::DataCursor) {
                    drawTipFor(self->m_hoverTip, false);
                }
            }
        );

        m_canvasId = cres.id;
        m_lastCanvasBounds = cres.rect;

        // Refresh LOD if viewport resized substantially (> 20%)
        const keel::u32 cur_vw = keel::as<keel::u32>(keel::max(320.0f, cres.rect.w));
        const keel::u32 cur_vh = keel::as<keel::u32>(keel::max(240.0f, cres.rect.h));
        if (keel::abs(keel::as<keel::i32>(cur_vw) - keel::as<keel::i32>(m_lastQueryViewportW)) > 180 ||
            keel::abs(keel::as<keel::i32>(cur_vh) - keel::as<keel::i32>(m_lastQueryViewportH)) > 140) {
            m_lastQueryViewportW = cur_vw;
            m_lastQueryViewportH = cur_vh;
            requestViewRefresh(session, true);
        }

        // Ensure layout boxes are available on the very first layout frame even before paint callback runs
        if (m_layoutBoxes.size() != m_figData.axes.size() && cres.rect.w > 16.0f && cres.rect.h > 16.0f) {
            AxesLayout::computeFigureLayout(
                m_figData,
                m_axesStates.as_ref(),
                cres.rect,
                ui.GetCanvas(),
                m_superTitleRect,
                m_layoutBoxes
            );
        }

        // ── Interactive Hit-Testing & Pointer Handling ──────────────────────
        const guikit::Vec2 mouse = ui.GetMousePos();
        m_hasHoverReadout = false;

        keel::usize hit_idx = keel::kInvalidIndex;
        bool over_x_ruler = false;
        bool over_y_left_ruler = false;
        bool over_y_right_ruler = false;

        if (cres.hovered && !ui.GetOpenPopupId().IsValid()) {
            for (keel::usize i = 0u; i < m_layoutBoxes.size() && i < m_figData.axes.size(); ++i) {
                const ResolvedAxesBox& b = m_layoutBoxes[i];
                const guikit::Rect pr = b.plot_rect;
                const guikit::Rect x_band(pr.x, pr.Bottom(), pr.w, 34.0f);
                const guikit::Rect yl_band(pr.x - 56.0f, pr.y, 56.0f, pr.h);
                const guikit::Rect yr_band(pr.Right(), pr.y, 56.0f, pr.h);
                if (pr.Contains(mouse)) {
                    hit_idx = i;
                    break;
                }
                if (x_band.Contains(mouse)) {
                    hit_idx = i;
                    over_x_ruler = true;
                    break;
                }
                if (yl_band.Contains(mouse)) {
                    hit_idx = i;
                    over_y_left_ruler = true;
                    break;
                }
                if (m_figData.axes[i].yy_enabled && yr_band.Contains(mouse)) {
                    hit_idx = i;
                    over_y_right_ruler = true;
                    break;
                }
            }
        }

        if (hit_idx != keel::kInvalidIndex) {
            const WireAxesData& ax = m_figData.axes[hit_idx];
            const ResolvedAxesBox& box = m_layoutBoxes[hit_idx];
            AxesInteractiveState* st = findOrCreateAxesState(ax);

            if (box.plot_rect.Contains(mouse) && ax.polar) {
                if (PolarRenderer::screenToPolar(mouse, ax, *st, box, m_hoverDataX, m_hoverDataY)) {
                    m_hasHoverReadout = true;
                    m_hoverAxesId = ax.node_id;
                }
            } else if (box.plot_rect.Contains(mouse) && !ax.polar && !ax.is_3d) {
                m_hasHoverReadout = true;
                m_hoverAxesId = ax.node_id;
                m_hoverDataX = TickEngine::screenToDataX(mouse.x, st->x_lo, st->x_hi, ax.x_log, ax.x_reverse, box.plot_rect);
                m_hoverDataY = TickEngine::screenToDataY(mouse.y, st->y_lo, st->y_hi, ax.y_log, ax.y_reverse, box.plot_rect);

                if (m_tool == FigureTool::DataCursor && !m_hitTestPending) {
                    m_hitTestPending = true;
                    FigureHitTestRequest hreq;
                    hreq.fig_node_id = m_targetFigId;
                    hreq.axes_node_id = ax.node_id;
                    hreq.query_x = m_hoverDataX;
                    hreq.query_y = m_hoverDataY;
                    hreq.x_lo = st->x_lo; hreq.x_hi = st->x_hi;
                    hreq.y_lo = st->y_lo; hreq.y_hi = st->y_hi;
                    hreq.y2_lo = st->y2_lo; hreq.y2_hi = st->y2_hi;
                    hreq.x_log = ax.x_log; hreq.y_log = ax.y_log; hreq.y2_log = ax.y2_log;

                    keel::Arc<bool> alive = m_alive;
                    FigureView* self_ptr = this;
                    const keel::i32 target_ax_id = ax.node_id;
                    const keel::u32 hrid = session.figureHitTest(
                        hreq,
                        [alive, self_ptr, target_ax_id](keel::u32, bool ok, FigureHitTestResponse hr, keel::StringRef) {
                            if (!*alive) return;
                            self_ptr->m_hitTestPending = false;
                            if (ok && hr.found) {
                                self_ptr->m_hasHoverTip = true;
                                self_ptr->m_hoverTip.axes_node_id = target_ax_id;
                                self_ptr->m_hoverTip.series_node_id = hr.series_node_id;
                                self_ptr->m_hoverTip.point_index = hr.point_index;
                                self_ptr->m_hoverTip.x = hr.exact_x;
                                self_ptr->m_hoverTip.y = hr.exact_y;
                                self_ptr->m_hoverTip.z = hr.exact_z;
                                self_ptr->m_hoverTip.c = hr.exact_c;
                                self_ptr->m_hoverTip.has_z = hr.has_z;
                                self_ptr->m_hoverTip.has_c = hr.has_c;
                                self_ptr->m_hoverTip.right_y = hr.right_y_axis;
                                self_ptr->m_hoverTip.color = hr.series_color;
                                self_ptr->m_hoverTip.label = keel::move(hr.series_label);
                            } else {
                                self_ptr->m_hasHoverTip = false;
                            }
                        }
                    );
                    if (hrid == 0u) {
                        m_hitTestPending = false;
                    }
                }
            }

            // Wheel Zoom (axis-selective on rulers, 2D inside plot box)
            const guikit::Vec2 wheel = ui.GetMouseWheel();
            if (keel::abs(wheel.y) > 0.001f) {
                ui.ConsumeMouseWheel();
                m_activeAxesId = ax.node_id;
                const keel::f64 factor = (wheel.y > 0.0f) ? 0.82 : (1.0 / 0.82);
                const guikit::Rect pr = box.plot_rect;
                const keel::f64 ax_norm = keel::clamp(keel::as<keel::f64>((mouse.x - pr.x) / keel::max(1.0f, pr.w)), 0.0, 1.0);
                const keel::f64 ay_norm = keel::clamp(1.0 - keel::as<keel::f64>((mouse.y - pr.y) / keel::max(1.0f, pr.h)), 0.0, 1.0);

                if (ax.polar) {
                    st->r_hi = st->r_lo + keel::max(1e-12, (st->r_hi - st->r_lo) * factor);
                } else if (over_x_ruler) {
                    TickEngine::zoomInterval(st->x_lo, st->x_hi, ax_norm, factor, ax.x_log, ax.x_reverse);
                } else if (over_y_left_ruler) {
                    TickEngine::zoomInterval(st->y_lo, st->y_hi, ay_norm, factor, ax.y_log, ax.y_reverse);
                } else if (over_y_right_ruler) {
                    TickEngine::zoomInterval(st->y2_lo, st->y2_hi, ay_norm, factor, ax.y2_log, false);
                } else {
                    TickEngine::zoomInterval(st->x_lo, st->x_hi, ax_norm, factor, ax.x_log, ax.x_reverse);
                    TickEngine::zoomInterval(st->y_lo, st->y_hi, ay_norm, factor, ax.y_log, ax.y_reverse);
                    if (ax.yy_enabled) {
                        TickEngine::zoomInterval(st->y2_lo, st->y2_hi, ay_norm, factor, ax.y2_log, false);
                    }
                }
                st->has_local_limits = true;
                m_wheelLodPending = true;
                m_wheelAxesId = ax.node_id;
                m_lastWheelSec = ui.GetCurrentTimeSec();
                m_baseCache.invalidate();
                ui.RequestRepaint(2);
            }

            // Mouse Click / Legend Toggle / Double-Click Reset / Drag Start
            if (ui.IsMouseDoubleClicked() && box.plot_rect.Contains(mouse)) {
                ui.ConsumeMouseClick();
                m_activeAxesId = ax.node_id;
                restoreAxesAutoView(session, ax.node_id);
            } else if (ui.IsMouseClicked(guikit::MouseButton::Left)) {
                m_activeAxesId = ax.node_id;

                // Check interactive Legend click first!
                bool clicked_legend = false;
                if (box.has_legend && box.legend_rect.Contains(mouse) && !ax.legend_entries.empty()) {
                    const keel::f32 fs = keel::max(10.0f, ax.font_size * 1.05f);
                    const keel::f32 row_h = keel::ceil(fs * 1.55f);
                    const keel::i32 row_i = keel::as<keel::i32>(keel::floor((mouse.y - (box.legend_rect.y + 5.0f)) / row_h));
                    if (row_i >= 0 && keel::as<keel::usize>(row_i) < ax.legend_entries.size()) {
                        const keel::i32 sid = ax.legend_entries[keel::as<keel::usize>(row_i)].series_node_id;
                        if (sid > 0) {
                            clicked_legend = true;
                            FigureInteractRequest ireq;
                            ireq.kind = FigureInteractKind::ToggleSeriesVisible;
                            ireq.fig_node_id = m_targetFigId;
                            ireq.axes_node_id = ax.node_id;
                            ireq.target_node_id = sid;
                            keel::Arc<bool> alive = m_alive;
                            FigureView* self_ptr = this;
                            EngineSession* sp = &session;
                            (void)session.figureInteract(ireq, [alive, self_ptr, sp](keel::u32, FigureInteractResponse) {
                                if (*alive) self_ptr->requestViewRefresh(*sp, false);
                            });
                        }
                    }
                }

                if (!clicked_legend && box.plot_rect.Contains(mouse)) {
                    const bool shift = ui.GetKeyModifiers().shift;
                    if (m_tool == FigureTool::DataCursor) {
                        if (m_hasHoverTip && m_hoverTip.axes_node_id == ax.node_id) {
                            if (!shift) {
                                m_pinnedTips.clear();
                            }
                            m_pinnedTips.push_back(m_hoverTip.clone());
                            ui.RequestRepaint(2);
                        } else if (!ax.polar && !ax.is_3d) {
                            // Immediate click-to-pin hit-test (works even without prior hover dwell!)
                            FigureHitTestRequest hreq;
                            hreq.fig_node_id = m_targetFigId;
                            hreq.axes_node_id = ax.node_id;
                            hreq.query_x = TickEngine::screenToDataX(mouse.x, st->x_lo, st->x_hi, ax.x_log, ax.x_reverse, box.plot_rect);
                            hreq.query_y = TickEngine::screenToDataY(mouse.y, st->y_lo, st->y_hi, ax.y_log, ax.y_reverse, box.plot_rect);
                            hreq.x_lo = st->x_lo; hreq.x_hi = st->x_hi;
                            hreq.y_lo = st->y_lo; hreq.y_hi = st->y_hi;
                            hreq.y2_lo = st->y2_lo; hreq.y2_hi = st->y2_hi;
                            hreq.x_log = ax.x_log; hreq.y_log = ax.y_log; hreq.y2_log = ax.y2_log;

                            keel::Arc<bool> alive = m_alive;
                            FigureView* self_ptr = this;
                            const keel::i32 target_ax_id = ax.node_id;
                            (void)session.figureHitTest(
                                hreq,
                                [alive, self_ptr, target_ax_id, shift](keel::u32, bool ok, FigureHitTestResponse hr, keel::StringRef) {
                                    if (!*alive || !ok || !hr.found) return;
                                    if (!shift) {
                                        self_ptr->m_pinnedTips.clear();
                                    }
                                    FigureDataTip tip;
                                    tip.axes_node_id = target_ax_id;
                                    tip.series_node_id = hr.series_node_id;
                                    tip.point_index = hr.point_index;
                                    tip.x = hr.exact_x;
                                    tip.y = hr.exact_y;
                                    tip.z = hr.exact_z;
                                    tip.c = hr.exact_c;
                                    tip.has_z = hr.has_z;
                                    tip.has_c = hr.has_c;
                                    tip.right_y = hr.right_y_axis;
                                    tip.color = hr.series_color;
                                    tip.label = keel::move(hr.series_label);
                                    self_ptr->m_pinnedTips.push_back(keel::move(tip));
                                }
                            );
                        }
                    } else if (m_tool == FigureTool::ZoomIn || m_tool == FigureTool::ZoomOut) {
                        const keel::f64 factor = (m_tool == FigureTool::ZoomIn) ? 0.68 : (1.0 / 0.68);
                        const guikit::Rect pr = box.plot_rect;
                        const keel::f64 ax_norm = keel::clamp(keel::as<keel::f64>((mouse.x - pr.x) / keel::max(1.0f, pr.w)), 0.0, 1.0);
                        const keel::f64 ay_norm = keel::clamp(1.0 - keel::as<keel::f64>((mouse.y - pr.y) / keel::max(1.0f, pr.h)), 0.0, 1.0);
                        TickEngine::zoomInterval(st->x_lo, st->x_hi, ax_norm, factor, ax.x_log, ax.x_reverse);
                        TickEngine::zoomInterval(st->y_lo, st->y_hi, ay_norm, factor, ax.y_log, ax.y_reverse);
                        commitAxesLimitsToEngine(session, *st, ax);
                    } else if (m_tool == FigureTool::Orbit3D || (ax.is_3d && m_tool != FigureTool::BoxZoom && !shift)) {
                        m_dragMode = DragMode::Orbit3D;
                        m_dragAxesId = ax.node_id;
                        m_dragStartMouse = mouse;
                        m_dragCurMouse = mouse;
                        m_dragStartSnap = st->currentSnapshot();
                    } else if (m_tool == FigureTool::BoxZoom || shift) {
                        m_dragMode = DragMode::BoxZoom;
                        m_dragAxesId = ax.node_id;
                        m_dragStartMouse = mouse;
                        m_dragCurMouse = mouse;
                        m_dragStartSnap = st->currentSnapshot();
                    } else {
                        m_dragMode = DragMode::Pan;
                        m_dragAxesId = ax.node_id;
                        m_dragStartMouse = mouse;
                        m_dragCurMouse = mouse;
                        m_dragStartSnap = st->currentSnapshot();
                    }
                }
            } else if (ui.IsMouseClicked(guikit::MouseButton::Middle) && box.plot_rect.Contains(mouse)) {
                m_activeAxesId = ax.node_id;
                m_dragMode = DragMode::Pan;
                m_dragAxesId = ax.node_id;
                m_dragStartMouse = mouse;
                m_dragCurMouse = mouse;
                m_dragStartSnap = st->currentSnapshot();
            }
        }

        // Active Drag Update & Release
        if (m_dragMode != DragMode::None) {
            const bool held = ui.IsMouseDown(guikit::MouseButton::Left) || ui.IsMouseDown(guikit::MouseButton::Middle);
            m_dragCurMouse = mouse;

            const WireAxesData* wax = findWireAxes(m_dragAxesId);
            AxesInteractiveState* st = (wax != nullptr) ? findOrCreateAxesState(*wax) : nullptr;
            guikit::Rect pr{};
            for (keel::usize b = 0u; b < m_layoutBoxes.size(); ++b) {
                if (m_layoutBoxes[b].axes_node_id == m_dragAxesId) {
                    pr = m_layoutBoxes[b].plot_rect;
                    break;
                }
            }

            if (held && wax != nullptr && st != nullptr && pr.w > 8.0f && pr.h > 8.0f) {
                const keel::f32 dx = mouse.x - m_dragStartMouse.x;
                const keel::f32 dy = mouse.y - m_dragStartMouse.y;
                if (m_dragMode == DragMode::Pan) {
                    st->x_lo = m_dragStartSnap.x_lo;
                    st->x_hi = m_dragStartSnap.x_hi;
                    st->y_lo = m_dragStartSnap.y_lo;
                    st->y_hi = m_dragStartSnap.y_hi;
                    st->y2_lo = m_dragStartSnap.y2_lo;
                    st->y2_hi = m_dragStartSnap.y2_hi;
                    TickEngine::panInterval(st->x_lo, st->x_hi, -keel::as<keel::f64>(dx / pr.w), wax->x_log, wax->x_reverse);
                    TickEngine::panInterval(st->y_lo, st->y_hi, keel::as<keel::f64>(dy / pr.h), wax->y_log, wax->y_reverse);
                    if (wax->yy_enabled) {
                        TickEngine::panInterval(st->y2_lo, st->y2_hi, keel::as<keel::f64>(dy / pr.h), wax->y2_log, false);
                    }
                    st->has_local_limits = true;
                    m_baseCache.invalidate();
                } else if (m_dragMode == DragMode::Orbit3D) {
                    st->view_az = m_dragStartSnap.view_az - keel::as<keel::f64>(dx) * 0.45;
                    st->view_el = keel::clamp(m_dragStartSnap.view_el + keel::as<keel::f64>(dy) * 0.45, -89.9, 89.9);
                    st->has_local_view = true;
                    m_baseCache.invalidate();
                }
                ui.RequestRepaint(2);
            } else if (!held) {
                if (wax != nullptr && st != nullptr && pr.w > 8.0f && pr.h > 8.0f) {
                    if (m_dragMode == DragMode::Pan) {
                        if (keel::abs(m_dragCurMouse.x - m_dragStartMouse.x) > 1.5f ||
                            keel::abs(m_dragCurMouse.y - m_dragStartMouse.y) > 1.5f) {
                            commitAxesLimitsToEngine(session, *st, *wax);
                        }
                    } else if (m_dragMode == DragMode::Orbit3D) {
                        commitAxesView3DToEngine(session, *st);
                    } else if (m_dragMode == DragMode::BoxZoom) {
                        const keel::f32 x0_px = keel::clamp(keel::min(m_dragStartMouse.x, m_dragCurMouse.x), pr.x, pr.Right());
                        const keel::f32 x1_px = keel::clamp(keel::max(m_dragStartMouse.x, m_dragCurMouse.x), pr.x, pr.Right());
                        const keel::f32 y0_px = keel::clamp(keel::min(m_dragStartMouse.y, m_dragCurMouse.y), pr.y, pr.Bottom());
                        const keel::f32 y1_px = keel::clamp(keel::max(m_dragStartMouse.y, m_dragCurMouse.y), pr.y, pr.Bottom());
                        if ((x1_px - x0_px) > 6.0f && (y1_px - y0_px) > 6.0f && !wax->polar) {
                            const keel::f64 d_x0 = TickEngine::screenToDataX(x0_px, st->x_lo, st->x_hi, wax->x_log, wax->x_reverse, pr);
                            const keel::f64 d_x1 = TickEngine::screenToDataX(x1_px, st->x_lo, st->x_hi, wax->x_log, wax->x_reverse, pr);
                            const keel::f64 d_y0 = TickEngine::screenToDataY(y1_px, st->y_lo, st->y_hi, wax->y_log, wax->y_reverse, pr);
                            const keel::f64 d_y1 = TickEngine::screenToDataY(y0_px, st->y_lo, st->y_hi, wax->y_log, wax->y_reverse, pr);
                            st->x_lo = keel::min(d_x0, d_x1);
                            st->x_hi = keel::max(d_x0, d_x1);
                            st->y_lo = keel::min(d_y0, d_y1);
                            st->y_hi = keel::max(d_y0, d_y1);
                            commitAxesLimitsToEngine(session, *st, *wax);
                        }
                    }
                }
                m_dragMode = DragMode::None;
                ui.RequestRepaint(2);
            }
        }

        // Right-Click Context Menu on Figure Canvas
        if (auto cmenu = guikit::ContextMenuOnRightClick(ui, cres, {.size = guikit::UiSize::Sm})) {
            if (cmenu.Item("Restore Auto View", {.disabled = (m_activeAxesId < 0)})) {
                restoreAxesAutoView(session, m_activeAxesId);
            }
            if (cmenu.Item("Clear Pinned Data Tips", {.disabled = m_pinnedTips.empty()})) {
                m_pinnedTips.clear();
            }
            cmenu.Separator();
            if (cmenu.Item("Toggle Grid", {.disabled = (active_wire_ax == nullptr)})) {
                const bool gon = (active_wire_ax != nullptr) && (active_wire_ax->x_grid || active_wire_ax->y_grid);
                if (tcb.on_set_grid) tcb.on_set_grid(!gon, false);
            }
            if (cmenu.Item("Toggle Legend", {.disabled = (active_wire_ax == nullptr)})) {
                if (tcb.on_toggle_legend) tcb.on_toggle_legend();
            }
            cmenu.Separator();
            if (cmenu.Item("Export PNG Image...")) {
                triggerSaveExportDialog(ui, session, FigureExportFormat::Png);
            }
            if (cmenu.Item("Export Vector SVG...")) {
                triggerSaveExportDialog(ui, session, FigureExportFormat::Svg);
            }
        }

        // ── 4. Bottom Live Coordinates & LOD Readout Strip ──────────────────
        if (auto footer = guikit::Box(ui, {
            .direction = guikit::FlexDirection::Row,
            .gap = 12.0f,
            .padding = guikit::Padding::Symmetric(10.0f, 3.0f),
            .align = guikit::Alignment::Center,
            .width = guikit::SizeMode::Stretch,
            .height = 24.0f,
            .background = guikit::StateColor{pal.surface},
            .border = {.width = 1.0f, .radius = 0.0f, .color = guikit::StateColor{pal.borderSubtle}}
        })) {
            if (m_hasHoverReadout) {
                const WireAxesData* hax = findWireAxes(m_hoverAxesId);
                const bool is_polar_hover = (hax != nullptr) && hax->polar;
                guikit::Text(
                    ui,
                    is_polar_hover
                        ? ui.Format("Theta: {:.1f}°   R: {}", m_hoverDataX, TickEngine::formatValueCompact(m_hoverDataY))
                        : ui.Format("X: {}   Y: {}",
                                    TickEngine::formatValueCompact(m_hoverDataX),
                                    TickEngine::formatValueCompact(m_hoverDataY)),
                    {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Default}
                );
            } else if (active_wire_ax != nullptr && active_wire_ax->is_3d && active_st != nullptr) {
                guikit::Text(
                    ui,
                    ui.Format("Az: {:.1f}°   El: {:.1f}°", active_st->view_az, active_st->view_el),
                    {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Secondary}
                );
            } else {
                guikit::Text(ui, "Ready — Wheel: Zoom | Drag: Pan | Shift+Drag: Box Zoom | Double-click: Home", {
                    .role = guikit::TextRole::BodySmall,
                    .variant = guikit::UiVariant::Muted
                });
            }

            // Compute raw point count & decimation summary across active axes
            keel::u64 total_pts = 0u;
            keel::usize render_pts = 0u;
            bool any_decimated = false;
            for (keel::usize a = 0u; a < m_figData.axes.size(); ++a) {
                for (keel::usize s = 0u; s < m_figData.axes[a].series.size(); ++s) {
                    const WireSeriesData& sd = m_figData.axes[a].series[s];
                    total_pts += sd.raw_point_count;
                    render_pts += sd.x.size();
                    any_decimated = any_decimated || sd.decimated;
                }
            }

            if (!m_statusBanner.empty()) {
                guikit::Text(ui, m_statusBanner.as_ref(), {
                    .role = guikit::TextRole::BodySmall,
                    .variant = guikit::UiVariant::Info
                });
            } else if (total_pts > 0u) {
                guikit::Text(
                    ui,
                    any_decimated
                        ? ui.Format("({} pts → {} LOD)", total_pts, render_pts)
                        : ui.Format("({} pts)", total_pts),
                    {.role = guikit::TextRole::CodeSmall, .variant = guikit::UiVariant::Muted}
                );
            }
        }
    }
}

void FigureView::renderPreview(
    guikit::ICanvas& canvas,
    guikit::Rect bounds,
    const FigureViewResponse& fig_data
) {
    if (bounds.w < 4.0f || bounds.h < 4.0f) return;

    keel::Array<AxesInteractiveState> states;
    states.reserve(fig_data.axes.size());
    for (keel::usize i = 0u; i < fig_data.axes.size(); ++i) {
        AxesInteractiveState st;
        st.axes_node_id = fig_data.axes[i].node_id;
        st.syncFromWireIfIdle(fig_data.axes[i]);
        states.push_back(keel::move(st));
    }

    guikit::Rect super_title_rect{};
    keel::Array<ResolvedAxesBox> layout_boxes{};
    AxesLayout::computeFigureLayout(
        fig_data,
        states.as_ref(),
        bounds,
        &canvas,
        super_title_rect,
        layout_boxes
    );

    drawBaseFigureScene(
        canvas,
        bounds,
        fig_data,
        states.as_ref(),
        layout_boxes.as_ref(),
        super_title_rect,
        -1
    );
}

} // namespace numkit::ide
