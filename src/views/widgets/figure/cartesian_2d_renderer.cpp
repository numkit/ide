#include <numkit/ide/views/widgets/figure/cartesian_2d_renderer.hpp>

#include <keel/format.h>
#include <keel/math.h>
#include <numkit/ide/views/widgets/figure/marker_painter.hpp>
#include <numkit/ide/views/widgets/figure/tick_engine.hpp>

namespace numkit::ide {

namespace {

void resolveMarkerColors(
    const WireSeriesData& s,
    guikit::Color fig_bg,
    guikit::Color& out_edge,
    bool& out_draw_edge,
    guikit::Color& out_face,
    bool& out_draw_face
) noexcept {
    out_edge = toGuiColor(s.color);
    out_draw_edge = (s.marker_edge_mode != WireColorMode::None);
    if (s.marker_edge_mode == WireColorMode::Fixed) {
        out_edge = toGuiColor(s.marker_edge_color);
    }

    out_face = fig_bg;
    out_draw_face = false;
    if (s.marker_face_mode == WireColorMode::Fixed) {
        out_face = toGuiColor(s.marker_face_color);
        out_draw_face = true;
    } else if (s.marker_face_mode == WireColorMode::Auto) {
        out_face = toGuiColor(s.color);
        out_draw_face = true;
    }
}

} // namespace

void Cartesian2DRenderer::drawBackdropAndGrids(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const AxesInteractiveState& st,
    const ResolvedAxesBox& box,
    guikit::Color fig_bg
) {
    if (!ax.visible) return;
    const guikit::Rect pr = box.plot_rect;
    const bool dark = isDarkFigureSurface(fig_bg);
    const guikit::Color plot_bg = dark ? guikit::Color(22u, 27u, 36u, 255u) : guikit::Color::DefaultLightInk();
    const guikit::Color fg = resolveFigureInk(fig_bg);
    const guikit::Color grid_major_col = resolveFigureSubtleStroke(plot_bg, 34u);
    const guikit::Color grid_minor_col = resolveFigureSubtleStroke(plot_bg, 16u);

    canvas.DrawRect(pr, plot_bg);

    const ComputedAxisTicks xt = ax.x_log
        ? TickEngine::computeLog10(st.x_lo, st.x_hi, pr.w, ax.x_ticks.as_ref(), ax.x_tick_labels.as_ref())
        : TickEngine::computeLinear(st.x_lo, st.x_hi, pr.w, true, ax.x_ticks.as_ref(), ax.x_tick_labels.as_ref());
    const ComputedAxisTicks yt = ax.y_log
        ? TickEngine::computeLog10(st.y_lo, st.y_hi, pr.h, ax.y_ticks.as_ref(), ax.y_tick_labels.as_ref())
        : TickEngine::computeLinear(st.y_lo, st.y_hi, pr.h, false, ax.y_ticks.as_ref(), ax.y_tick_labels.as_ref());

    // Minor Grid
    if (ax.grid_minor) {
        for (keel::usize i = 0u; i < xt.minor_values.size(); ++i) {
            const keel::f32 sx = keel::round(TickEngine::dataToScreenX(xt.minor_values[i], st.x_lo, st.x_hi, ax.x_log, ax.x_reverse, pr));
            if (sx > pr.x + 0.5f && sx < pr.Right() - 0.5f) {
                MarkerPainter::drawStyledSegment(canvas, guikit::Vec2(sx, pr.y), guikit::Vec2(sx, pr.Bottom()), WireLineStyle::Dotted, grid_minor_col, 1.0f);
            }
        }
        for (keel::usize i = 0u; i < yt.minor_values.size(); ++i) {
            const keel::f32 sy = keel::round(TickEngine::dataToScreenY(yt.minor_values[i], st.y_lo, st.y_hi, ax.y_log, ax.y_reverse, pr));
            if (sy > pr.y + 0.5f && sy < pr.Bottom() - 0.5f) {
                MarkerPainter::drawStyledSegment(canvas, guikit::Vec2(pr.x, sy), guikit::Vec2(pr.Right(), sy), WireLineStyle::Dotted, grid_minor_col, 1.0f);
            }
        }
    }

    // Major Grid
    if (ax.x_grid) {
        for (keel::usize i = 0u; i < xt.major_values.size(); ++i) {
            const keel::f32 sx = keel::round(TickEngine::dataToScreenX(xt.major_values[i], st.x_lo, st.x_hi, ax.x_log, ax.x_reverse, pr));
            if (sx > pr.x + 0.5f && sx < pr.Right() - 0.5f) {
                canvas.DrawLine(guikit::Vec2(sx, pr.y), guikit::Vec2(sx, pr.Bottom()), grid_major_col, 1.0f);
            }
        }
    }
    if (ax.y_grid) {
        for (keel::usize i = 0u; i < yt.major_values.size(); ++i) {
            const keel::f32 sy = keel::round(TickEngine::dataToScreenY(yt.major_values[i], st.y_lo, st.y_hi, ax.y_log, ax.y_reverse, pr));
            if (sy > pr.y + 0.5f && sy < pr.Bottom() - 0.5f) {
                canvas.DrawLine(guikit::Vec2(pr.x, sy), guikit::Vec2(pr.Right(), sy), grid_major_col, 1.0f);
            }
        }
    }

    // Tick marks & tick labels
    const keel::f32 fs = keel::clamp(ax.font_size * 1.05f, 9.5f, 15.0f);
    const keel::f32 tick_len = keel::clamp(keel::min(pr.w, pr.h) * 0.015f, 4.0f, 6.5f);
    const guikit::Color y_left_col = (ax.yy_enabled && ax.has_y_left_color) ? toGuiColor(ax.y_left_color) : fg;

    // X ticks
    for (keel::usize i = 0u; i < xt.major_values.size(); ++i) {
        const keel::f32 sx = keel::round(TickEngine::dataToScreenX(xt.major_values[i], st.x_lo, st.x_hi, ax.x_log, ax.x_reverse, pr));
        if (sx < pr.x - 0.5f || sx > pr.Right() + 0.5f) continue;
        canvas.DrawLine(guikit::Vec2(sx, pr.Bottom()), guikit::Vec2(sx, pr.Bottom() - tick_len), fg, 1.0f);
        if (ax.box_on) {
            canvas.DrawLine(guikit::Vec2(sx, pr.y), guikit::Vec2(sx, pr.y + tick_len), fg, 1.0f);
        }
        if (i < xt.major_labels.size()) {
            const keel::StringRef lbl = xt.major_labels[i].as_ref();
            if (keel::abs(ax.x_tick_rot) > 1.0f) {
                canvas.DrawTextStyled(lbl, guikit::Vec2(sx - 6.0f, pr.Bottom() + fs + 4.0f), fs, fg, guikit::FontStyle::Regular, -ax.x_tick_rot);
            } else {
                const keel::f32 xbw = keel::max(72.0f, canvas.MeasureText(lbl, fs).x + 8.0f);
                canvas.DrawTextBox(lbl, guikit::Rect(sx - xbw * 0.5f, pr.Bottom() + 3.0f, xbw, fs + 6.0f), fs, fg, 0.5f, 0.5f);
            }
        }
    }
    if (xt.sci_exponent != 0) {
        const keel::String exp_str = keel::format("×10^{}", xt.sci_exponent);
        const keel::f32 ebw = keel::max(72.0f, canvas.MeasureText(exp_str.as_ref(), fs * 0.92f).x + 8.0f);
        canvas.DrawTextBox(exp_str.as_ref(), guikit::Rect(pr.Right() - ebw, pr.Bottom() + fs + 6.0f, ebw, fs + 4.0f), fs * 0.92f, fg, 1.0f, 0.5f);
    }

    // Left Y ticks
    for (keel::usize i = 0u; i < yt.major_values.size(); ++i) {
        const keel::f32 sy = keel::round(TickEngine::dataToScreenY(yt.major_values[i], st.y_lo, st.y_hi, ax.y_log, ax.y_reverse, pr));
        if (sy < pr.y - 0.5f || sy > pr.Bottom() + 0.5f) continue;
        canvas.DrawLine(guikit::Vec2(pr.x, sy), guikit::Vec2(pr.x + tick_len, sy), y_left_col, 1.0f);
        if (ax.box_on && !ax.yy_enabled) {
            canvas.DrawLine(guikit::Vec2(pr.Right(), sy), guikit::Vec2(pr.Right() - tick_len, sy), fg, 1.0f);
        }
        if (i < yt.major_labels.size()) {
            const keel::StringRef lbl = yt.major_labels[i].as_ref();
            const keel::f32 ybw = keel::max(61.0f, canvas.MeasureText(lbl, fs).x + 6.0f);
            canvas.DrawTextBox(lbl, guikit::Rect(pr.x - ybw - 5.0f, sy - (fs * 0.7f), ybw, fs * 1.4f), fs, y_left_col, 1.0f, 0.5f);
        }
    }
    if (yt.sci_exponent != 0) {
        const keel::String exp_str = keel::format("×10^{}", yt.sci_exponent);
        const keel::f32 ebw = keel::max(76.0f, canvas.MeasureText(exp_str.as_ref(), fs * 0.92f).x + 8.0f);
        canvas.DrawTextBox(exp_str.as_ref(), guikit::Rect(pr.x, pr.y - fs - 5.0f, ebw, fs + 4.0f), fs * 0.92f, y_left_col, 0.0f, 0.5f);
    }

    // Right Y ticks (`yyaxis right`)
    if (ax.yy_enabled) {
        const guikit::Color y_right_col = ax.has_y_right_color ? toGuiColor(ax.y_right_color) : guikit::Color(217u, 83u, 25u, 255u);
        const ComputedAxisTicks y2t = ax.y2_log
            ? TickEngine::computeLog10(st.y2_lo, st.y2_hi, pr.h)
            : TickEngine::computeLinear(st.y2_lo, st.y2_hi, pr.h, false);
        for (keel::usize i = 0u; i < y2t.major_values.size(); ++i) {
            const keel::f32 sy = keel::round(TickEngine::dataToScreenY(y2t.major_values[i], st.y2_lo, st.y2_hi, ax.y2_log, false, pr));
            if (sy < pr.y - 0.5f || sy > pr.Bottom() + 0.5f) continue;
            canvas.DrawLine(guikit::Vec2(pr.Right(), sy), guikit::Vec2(pr.Right() - tick_len, sy), y_right_col, 1.0f);
            if (i < y2t.major_labels.size()) {
                const keel::StringRef lbl = y2t.major_labels[i].as_ref();
                const keel::f32 y2bw = keel::max(64.0f, canvas.MeasureText(lbl, fs).x + 6.0f);
                canvas.DrawTextBox(lbl, guikit::Rect(pr.Right() + 5.0f, sy - (fs * 0.7f), y2bw, fs * 1.4f), fs, y_right_col, 0.0f, 0.5f);
            }
        }
    }
}

void Cartesian2DRenderer::drawSignalSeries(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const AxesInteractiveState& st,
    const ResolvedAxesBox& box,
    guikit::Color fig_bg
) {
    if (!ax.visible) return;
    const guikit::Rect pr = box.plot_rect;
    canvas.PushClip(pr);

    keel::Array<guikit::Vec2> seg_pts;
    seg_pts.reserve(4096u);

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const WireSeriesData& s = ax.series[si];
        if (!s.visible) continue;

        const keel::f64 y_lo = s.right_y_axis ? st.y2_lo : st.y_lo;
        const keel::f64 y_hi = s.right_y_axis ? st.y2_hi : st.y_hi;
        const bool y_log = s.right_y_axis ? ax.y2_log : ax.y_log;
        const bool y_rev = s.right_y_axis ? false : ax.y_reverse;
        const guikit::Color line_col = toGuiColor(s.color);
        const keel::f32 lw = keel::max(0.8f, s.line_width);

        auto mapPt = [&](keel::f64 x, keel::f64 y) -> guikit::Vec2 {
            return guikit::Vec2(
                TickEngine::dataToScreenX(x, st.x_lo, st.x_hi, ax.x_log, ax.x_reverse, pr),
                TickEngine::dataToScreenY(y, y_lo, y_hi, y_log, y_rev, pr)
            );
        };

        switch (s.kind) {
        case WireChartKind::ConstantLine: {
            if (s.x.empty()) break;
            const keel::f64 val = s.x[0u];
            const bool is_y = !s.aux1.empty() && (s.aux1[0u] > 0.5);
            if (is_y) {
                const keel::f32 sy = TickEngine::dataToScreenY(val, y_lo, y_hi, y_log, y_rev, pr);
                MarkerPainter::drawStyledSegment(canvas, guikit::Vec2(pr.x, sy), guikit::Vec2(pr.Right(), sy), s.line_style, line_col, lw);
                if (!s.label.empty()) {
                    canvas.DrawText(s.label.as_ref(), guikit::Vec2(pr.x + 6.0f, sy - 4.0f), 10.5f, line_col);
                }
            } else {
                const keel::f32 sx = TickEngine::dataToScreenX(val, st.x_lo, st.x_hi, ax.x_log, ax.x_reverse, pr);
                MarkerPainter::drawStyledSegment(canvas, guikit::Vec2(sx, pr.y), guikit::Vec2(sx, pr.Bottom()), s.line_style, line_col, lw);
                if (!s.label.empty()) {
                    canvas.DrawText(s.label.as_ref(), guikit::Vec2(sx + 4.0f, pr.y + 14.0f), 10.5f, line_col);
                }
            }
            break;
        }
        case WireChartKind::Line: {
            if (s.is_3d) break;
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;

            if (s.line_style != WireLineStyle::None && n >= 2u) {
                seg_pts.clear();
                for (keel::usize i = 0u; i < n; ++i) {
                    const keel::f64 xv = s.x[i];
                    const keel::f64 yv = s.y[i];
                    if (!keel::is_finite(xv) || !keel::is_finite(yv) ||
                        (ax.x_log && xv <= 0.0) || (y_log && yv <= 0.0)) {
                        if (seg_pts.size() >= 2u) {
                            MarkerPainter::drawStyledPolyline(canvas, seg_pts.as_ref(), s.line_style, line_col, lw);
                        }
                        seg_pts.clear();
                        continue;
                    }
                    seg_pts.push_back(mapPt(xv, yv));
                }
                if (seg_pts.size() >= 2u) {
                    MarkerPainter::drawStyledPolyline(canvas, seg_pts.as_ref(), s.line_style, line_col, lw);
                }
            } else if (n == 1u && s.marker.empty() && keel::is_finite(s.x[0u]) && keel::is_finite(s.y[0u])) {
                const guikit::Vec2 p = mapPt(s.x[0u], s.y[0u]);
                canvas.DrawRoundRect(guikit::Rect(p.x - 2.0f, p.y - 2.0f, 4.0f, 4.0f), 2.0f, line_col);
            }

            if (!s.marker.empty()) {
                guikit::Color me{}, mf{};
                bool de = false, df = false;
                resolveMarkerColors(s, fig_bg, me, de, mf, df);
                const keel::f32 mr = keel::clamp(s.marker_size * 0.55f, 2.0f, 16.0f);
                const keel::usize stride = (s.decimated && n > 1200u) ? (n / 600u) : 1u;
                for (keel::usize i = 0u; i < n; i += stride) {
                    if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i])) continue;
                    MarkerPainter::drawMarker(canvas, mapPt(s.x[i], s.y[i]), s.marker.as_ref(), mr, me, de, mf, df, lw);
                }
            }
            break;
        }
        case WireChartKind::Stairs: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;
            seg_pts.clear();
            for (keel::usize i = 0u; i < n; ++i) {
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i])) {
                    if (seg_pts.size() >= 2u) {
                        MarkerPainter::drawStyledPolyline(canvas, seg_pts.as_ref(), s.line_style, line_col, lw);
                    }
                    seg_pts.clear();
                    continue;
                }
                const guikit::Vec2 cur = mapPt(s.x[i], s.y[i]);
                if (!seg_pts.empty()) {
                    const guikit::Vec2 prev = seg_pts.back();
                    seg_pts.push_back(guikit::Vec2(cur.x, prev.y));
                }
                seg_pts.push_back(cur);
            }
            if (seg_pts.size() >= 2u) {
                MarkerPainter::drawStyledPolyline(canvas, seg_pts.as_ref(), s.line_style, line_col, lw);
            }
            if (!s.marker.empty()) {
                guikit::Color me{}, mf{};
                bool de = false, df = false;
                resolveMarkerColors(s, fig_bg, me, de, mf, df);
                const keel::f32 mr = keel::clamp(s.marker_size * 0.55f, 2.0f, 16.0f);
                for (keel::usize i = 0u; i < n; ++i) {
                    if (keel::is_finite(s.x[i]) && keel::is_finite(s.y[i])) {
                        MarkerPainter::drawMarker(canvas, mapPt(s.x[i], s.y[i]), s.marker.as_ref(), mr, me, de, mf, df, lw);
                    }
                }
            }
            break;
        }
        case WireChartKind::Stem: {
            if (s.is_3d) break;
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;
            const keel::f32 base_y = TickEngine::dataToScreenY(
                y_log ? keel::max(y_lo, s.base_value > 0.0 ? s.base_value : y_lo) : s.base_value,
                y_lo, y_hi, y_log, y_rev, pr
            );
            canvas.DrawLine(guikit::Vec2(pr.x, base_y), guikit::Vec2(pr.Right(), base_y), resolveFigureInk(fig_bg).WithAlpha(165u), 1.0f);

            guikit::Color me{}, mf{};
            bool de = false, df = false;
            resolveMarkerColors(s, fig_bg, me, de, mf, df);
            const keel::f32 mr = keel::clamp(s.marker_size * 0.55f, 2.5f, 14.0f);

            for (keel::usize i = 0u; i < n; ++i) {
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i])) continue;
                const guikit::Vec2 pt = mapPt(s.x[i], s.y[i]);
                MarkerPainter::drawStyledSegment(canvas, guikit::Vec2(pt.x, base_y), pt, s.line_style, line_col, lw);
                if (!s.marker.empty()) {
                    MarkerPainter::drawMarker(canvas, pt, s.marker.as_ref(), mr, me, de, mf, df, lw);
                }
            }
            break;
        }
        case WireChartKind::Area: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n < 2u) break;
            const keel::f32 base_y = TickEngine::dataToScreenY(
                y_log ? keel::max(y_lo, s.base_value > 0.0 ? s.base_value : y_lo) : s.base_value,
                y_lo, y_hi, y_log, y_rev, pr
            );
            const keel::u8 alpha = keel::as<keel::u8>(keel::clamp(s.face_alpha, 0.0f, 1.0f) * 210.0f);
            const guikit::Color fill_col = toGuiColor(s.face_color, alpha);

            guikit::VectorPath poly;
            seg_pts.clear();
            auto flushArea = [&]() {
                if (seg_pts.size() < 2u) { seg_pts.clear(); return; }
                poly.Clear();
                poly.MoveTo(guikit::Vec2(seg_pts[0u].x, base_y));
                for (keel::usize k = 0u; k < seg_pts.size(); ++k) {
                    poly.LineTo(seg_pts[k]);
                }
                poly.LineTo(guikit::Vec2(seg_pts.back().x, base_y));
                poly.Close();
                guikit::PathPaint pp{};
                pp.fillColor = fill_col;
                pp.renderFill = (s.face_mode != WireColorMode::None);
                canvas.DrawPath(poly, pp);
                if (s.edge_mode != WireColorMode::None && s.line_style != WireLineStyle::None) {
                    MarkerPainter::drawStyledPolyline(canvas, seg_pts.as_ref(), s.line_style, toGuiColor(s.edge_color), lw);
                }
                seg_pts.clear();
            };

            for (keel::usize i = 0u; i < n; ++i) {
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i])) {
                    flushArea();
                    continue;
                }
                seg_pts.push_back(mapPt(s.x[i], s.y[i]));
            }
            flushArea();
            break;
        }
        case WireChartKind::ErrorBar: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;
            const keel::f32 cap_half = 4.0f;
            seg_pts.clear();
            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 xv = s.x[i];
                const keel::f64 yv = s.y[i];
                if (!keel::is_finite(xv) || !keel::is_finite(yv)) {
                    if (seg_pts.size() >= 2u && s.line_style != WireLineStyle::None) {
                        MarkerPainter::drawStyledPolyline(canvas, seg_pts.as_ref(), s.line_style, line_col, lw);
                    }
                    seg_pts.clear();
                    continue;
                }
                const guikit::Vec2 pc = mapPt(xv, yv);
                seg_pts.push_back(pc);

                const keel::f64 en = (i < s.aux1.size() && keel::is_finite(s.aux1[i])) ? s.aux1[i] : 0.0;
                const keel::f64 ep = (i < s.aux2.size() && keel::is_finite(s.aux2[i])) ? s.aux2[i] : 0.0;
                const keel::f32 y_bot = TickEngine::dataToScreenY(yv - en, y_lo, y_hi, y_log, y_rev, pr);
                const keel::f32 y_top = TickEngine::dataToScreenY(yv + ep, y_lo, y_hi, y_log, y_rev, pr);
                canvas.DrawLine(guikit::Vec2(pc.x, y_bot), guikit::Vec2(pc.x, y_top), line_col, lw);
                canvas.DrawLine(guikit::Vec2(pc.x - cap_half, y_bot), guikit::Vec2(pc.x + cap_half, y_bot), line_col, lw);
                canvas.DrawLine(guikit::Vec2(pc.x - cap_half, y_top), guikit::Vec2(pc.x + cap_half, y_top), line_col, lw);
            }
            if (seg_pts.size() >= 2u && s.line_style != WireLineStyle::None) {
                MarkerPainter::drawStyledPolyline(canvas, seg_pts.as_ref(), s.line_style, line_col, lw);
            }
            if (!s.marker.empty()) {
                guikit::Color me{}, mf{};
                bool de = false, df = false;
                resolveMarkerColors(s, fig_bg, me, de, mf, df);
                const keel::f32 mr = keel::clamp(s.marker_size * 0.55f, 2.0f, 14.0f);
                for (keel::usize i = 0u; i < n; ++i) {
                    if (keel::is_finite(s.x[i]) && keel::is_finite(s.y[i])) {
                        MarkerPainter::drawMarker(canvas, mapPt(s.x[i], s.y[i]), s.marker.as_ref(), mr, me, de, mf, df, lw);
                    }
                }
            }
            break;
        }
        case WireChartKind::Text: {
            if (s.x.empty() || s.y.empty() || s.label.empty() || ax.is_3d) break;
            const guikit::Vec2 pt = mapPt(s.x[0u], s.y[0u]);
            const keel::f32 tfs = keel::clamp(s.font_size * 1.1f, 9.0f, 28.0f);
            const guikit::FontStyle fstyle = (s.font_bold && s.font_italic)
                ? guikit::FontStyle::BoldItalic
                : (s.font_bold ? guikit::FontStyle::Bold : (s.font_italic ? guikit::FontStyle::Italic : guikit::FontStyle::Regular));
            const keel::f32 tw = canvas.MeasureTextStyled(s.label.as_ref(), tfs, fstyle).x + 6.0f;
            keel::f32 tx = pt.x;
            if (s.halign == 1u) tx -= tw * 0.5f;
            else if (s.halign == 2u) tx -= tw;
            canvas.DrawTextBoxStyled(s.label.as_ref(), guikit::Rect(tx, pt.y - tfs * 0.65f, tw, tfs * 1.3f), tfs, toGuiColor(s.color), fstyle, 0.0f, 0.5f);
            break;
        }
        default:
            break;
        }
    }

    canvas.PopClip();
}

void Cartesian2DRenderer::drawAxesBorderAndTitles(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const AxesInteractiveState& st,
    const ResolvedAxesBox& box,
    bool is_active_axes,
    guikit::Color fig_bg,
    guikit::Color active_accent
) {
    if (!ax.visible) return;
    const guikit::Rect pr = box.plot_rect;
    const guikit::Color fg = resolveFigureInk(fig_bg);
    const guikit::Color border_col = is_active_axes
        ? active_accent.WithAlpha(220u)
        : fg;
    const keel::f32 bw = keel::max(1.0f, ax.line_width);

    // Bottom & Left axis spines (always drawn) + Top & Right if box_on or yyaxis
    canvas.DrawLine(guikit::Vec2(pr.x, pr.Bottom()), guikit::Vec2(pr.Right(), pr.Bottom()), fg, bw);
    const guikit::Color y_left_col = (ax.yy_enabled && ax.has_y_left_color) ? toGuiColor(ax.y_left_color) : fg;
    canvas.DrawLine(guikit::Vec2(pr.x, pr.y), guikit::Vec2(pr.x, pr.Bottom()), y_left_col, bw);
    if (ax.box_on) {
        canvas.DrawLine(guikit::Vec2(pr.x, pr.y), guikit::Vec2(pr.Right(), pr.y), border_col, bw);
    }
    if (ax.yy_enabled) {
        const guikit::Color y_right_col = ax.has_y_right_color ? toGuiColor(ax.y_right_color) : guikit::Color(217u, 83u, 25u, 255u);
        canvas.DrawLine(guikit::Vec2(pr.Right(), pr.y), guikit::Vec2(pr.Right(), pr.Bottom()), y_right_col, bw);
    } else if (ax.box_on) {
        canvas.DrawLine(guikit::Vec2(pr.Right(), pr.y), guikit::Vec2(pr.Right(), pr.Bottom()), border_col, bw);
    }

    const keel::f32 base_fs = keel::clamp(ax.font_size * 1.05f, 9.5f, 15.0f);
    const keel::f32 lbl_fs = base_fs * 1.1f;
    const keel::f32 title_fs = base_fs * 1.2f;

    // Title & Subtitle
    if (!ax.title.empty() && !ax.subtitle.empty()) {
        canvas.DrawTextBoxStyled(
            ax.title.as_ref(),
            guikit::Rect(pr.x - 20.0f, pr.y - title_fs * 2.35f, pr.w + 40.0f, title_fs * 1.25f),
            title_fs, fg, guikit::FontStyle::Bold, 0.5f, 0.5f
        );
        canvas.DrawTextBox(
            ax.subtitle.as_ref(),
            guikit::Rect(pr.x - 20.0f, pr.y - title_fs * 1.15f, pr.w + 40.0f, base_fs * 1.2f),
            base_fs, fg, 0.5f, 0.5f
        );
    } else if (!ax.title.empty()) {
        canvas.DrawTextBoxStyled(
            ax.title.as_ref(),
            guikit::Rect(pr.x - 20.0f, pr.y - title_fs * 1.45f, pr.w + 40.0f, title_fs * 1.3f),
            title_fs, fg, guikit::FontStyle::Bold, 0.5f, 0.5f
        );
    }

    // XLabel
    if (!ax.xlabel.empty()) {
        canvas.DrawTextBox(
            ax.xlabel.as_ref(),
            guikit::Rect(pr.x, pr.Bottom() + base_fs + 8.0f, pr.w, lbl_fs * 1.35f),
            lbl_fs, fg, 0.5f, 0.5f
        );
    }

    // YLabel (rotated -90 deg), offset dynamically past measured Y tick labels
    if (!ax.ylabel.empty()) {
        const ComputedAxisTicks yt = ax.y_log
            ? TickEngine::computeLog10(st.y_lo, st.y_hi, pr.h, ax.y_ticks.as_ref(), ax.y_tick_labels.as_ref())
            : TickEngine::computeLinear(st.y_lo, st.y_hi, pr.h, false, ax.y_ticks.as_ref(), ax.y_tick_labels.as_ref());
        keel::f32 max_ytick_w = 24.0f;
        for (keel::usize i = 0u; i < yt.major_labels.size(); ++i) {
            max_ytick_w = keel::max(max_ytick_w, canvas.MeasureText(yt.major_labels[i].as_ref(), base_fs).x);
        }
        const keel::f32 tw = canvas.MeasureText(ax.ylabel.as_ref(), lbl_fs).x;
        canvas.DrawTextStyled(
            ax.ylabel.as_ref(),
            guikit::Vec2(keel::max(10.0f, pr.x - max_ytick_w - 16.0f), pr.Center().y + tw * 0.5f),
            lbl_fs, y_left_col, guikit::FontStyle::Regular, -90.0f
        );
    }

    // Right YLabel (`yyaxis right`)
    if (ax.yy_enabled && !ax.ylabel2.empty()) {
        const ComputedAxisTicks y2t = ax.y2_log
            ? TickEngine::computeLog10(st.y2_lo, st.y2_hi, pr.h)
            : TickEngine::computeLinear(st.y2_lo, st.y2_hi, pr.h, false);
        keel::f32 max_y2tick_w = 24.0f;
        for (keel::usize i = 0u; i < y2t.major_labels.size(); ++i) {
            max_y2tick_w = keel::max(max_y2tick_w, canvas.MeasureText(y2t.major_labels[i].as_ref(), base_fs).x);
        }
        const guikit::Color y_right_col = ax.has_y_right_color ? toGuiColor(ax.y_right_color) : guikit::Color(217u, 83u, 25u, 255u);
        const keel::f32 tw = canvas.MeasureText(ax.ylabel2.as_ref(), lbl_fs).x;
        canvas.DrawTextStyled(
            ax.ylabel2.as_ref(),
            guikit::Vec2(pr.Right() + max_y2tick_w + 16.0f, pr.Center().y - tw * 0.5f),
            lbl_fs, y_right_col, guikit::FontStyle::Regular, 90.0f
        );
    }
}

} // namespace numkit::ide
